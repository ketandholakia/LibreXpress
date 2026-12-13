#include "ui/workspace/WorkspaceManager.h"

#include "ui/workspace/ScreenGeometryUtils.h"

#include <QDockWidget>
#include <QGuiApplication>
#include <QMainWindow>
#include <QScreen>
#include <QSettings>
#include <QVariant>

#include <algorithm>

namespace librexpress::ui {

WorkspaceManager::WorkspaceManager(QMainWindow* window, QObject* parent)
    : QObject(parent), window_(window) {}

void WorkspaceManager::registerDock(QDockWidget* dock) {
    if (!dock || docks_.contains(dock)) return;
    docks_.append(dock);
}

QDockWidget* WorkspaceManager::dock(const QString& objectName) const {
    for (QDockWidget* d : docks_) {
        if (d && d->objectName() == objectName) return d;
    }
    return nullptr;
}

QString WorkspaceManager::presetId(WorkspacePreset preset) {
    switch (preset) {
        case WorkspacePreset::Default:
            return QStringLiteral("default");
        case WorkspacePreset::Inspect:
            return QStringLiteral("inspect");
        case WorkspacePreset::Fixups:
            return QStringLiteral("fixups");
        case WorkspacePreset::Focus:
            return QStringLiteral("focus");
    }
    return QStringLiteral("default");
}

WorkspacePreset WorkspaceManager::presetFromId(const QString& id, bool* ok) {
    const QString norm = id.trimmed().toLower();
    if (ok) *ok = true;
    if (norm == QLatin1String("default")) return WorkspacePreset::Default;
    if (norm == QLatin1String("inspect")) return WorkspacePreset::Inspect;
    if (norm == QLatin1String("fixups")) return WorkspacePreset::Fixups;
    if (norm == QLatin1String("focus")) return WorkspacePreset::Focus;
    if (ok) *ok = false;
    return WorkspacePreset::Default;
}

QString WorkspaceManager::presetTitle(WorkspacePreset preset) {
    switch (preset) {
        case WorkspacePreset::Default:
            return WorkspaceManager::tr("Default");
        case WorkspacePreset::Inspect:
            return WorkspaceManager::tr("Inspect");
        case WorkspacePreset::Fixups:
            return WorkspaceManager::tr("Fix-ups");
        case WorkspacePreset::Focus:
            return WorkspaceManager::tr("Focus");
    }
    return WorkspaceManager::tr("Default");
}

void WorkspaceManager::applyPreset(WorkspacePreset preset) {
    if (!window_) return;

    if (preset == WorkspacePreset::Focus) {
        if (!inFocusMode_) {
            focusSnapshot_ = window_->saveState();
            previousPreset_ = activePreset_;
            inFocusMode_ = true;
        }
        for (QDockWidget* d : docks_) {
            if (d) d->hide();
        }
        activePreset_ = WorkspacePreset::Focus;
        QSettings().setValue(QString::fromLatin1(kActivePresetKey), presetId(preset));
        emit presetApplied(preset);
        emit layoutChanged();
        return;
    }

    if (inFocusMode_) inFocusMode_ = false;

    const QList<QDockWidget*> all = docks_;
    if (all.size() < 4) return;
    QDockWidget* seps = dock(QStringLiteral("dockSeparations"));
    QDockWidget* objects = dock(QStringLiteral("dockObjects"));
    QDockWidget* preflight = dock(QStringLiteral("dockPreflight"));
    QDockWidget* fixups = dock(QStringLiteral("dockFixups"));
    QDockWidget* images = dock(QStringLiteral("dockImages"));  // Phase 7.6: optional fifth dock
    QDockWidget* properties = dock(QStringLiteral("dockProperties"));  // OE-1A: optional sixth dock
    if (!seps || !objects || !preflight || !fixups) return;

    // Participants per preset; every other dock stays hidden.
    QList<QDockWidget*> left;
    QList<QDockWidget*> right;
    QList<QDockWidget*> participants;
    switch (preset) {
        case WorkspacePreset::Default:
            left = {seps, objects, preflight, fixups};
            break;
        case WorkspacePreset::Inspect:
            left = {seps};
            // Properties is tabified with Objects (Objects stays the active tab).
            right = {objects};
            if (properties) right.append(properties);
            if (images) right.append(images);
            right.append(preflight);
            break;
        case WorkspacePreset::Fixups:
            left = {seps};
            right = {fixups, preflight};
            break;
        case WorkspacePreset::Focus:
            break;
    }
    participants = left + right;

    // 1. Hide everything, then re-add participating docks to their target areas while hidden
    //    so stale tab groups dissolve and Qt's tab promotion cannot resurrect hidden docks.
    for (QDockWidget* d : all) {
        if (d) d->hide();
    }
    const auto placeArea = [this](const QList<QDockWidget*>& group, Qt::DockWidgetArea area) {
        for (QDockWidget* d : group) {
            if (!d) continue;
            d->setFloating(false);
            window_->addDockWidget(area, d);
        }
    };
    placeArea(left, Qt::LeftDockWidgetArea);
    placeArea(right, Qt::RightDockWidgetArea);

    // 2. Show every participant, then tabify each column (first dock stays the active tab).
    for (QDockWidget* d : participants) {
        if (d) d->show();
    }
    const auto tabifyColumn = [this](const QList<QDockWidget*>& group) {
        if (group.isEmpty()) return;
        for (qsizetype i = 1; i < group.size(); ++i) {
            window_->tabifyDockWidget(group.first(), group[i]);
        }
        group.first()->raise();
    };
    tabifyColumn(left);
    tabifyColumn(right);

    // 3. Hide non-participating docks last, after groups have settled.
    for (QDockWidget* d : all) {
        if (d && !participants.contains(d)) d->hide();
    }

    // 4. Give the left column roughly 45% of the central width once sizes are known.
    const int total = std::max(0, window_->centralWidget() ? window_->centralWidget()->width() : 0);
    const int leftW = total * 45 / 100;
    if (leftW > 120 && !left.isEmpty()) {
        window_->resizeDocks({left.first()}, {leftW}, Qt::Horizontal);
    }

    activePreset_ = preset;
    QSettings().setValue(QString::fromLatin1(kActivePresetKey), presetId(preset));
    emit presetApplied(preset);
    emit layoutChanged();
}

bool WorkspaceManager::restorePrevious() {
    if (!inFocusMode_ || focusSnapshot_.isEmpty()) {
        if (inFocusMode_) applyPreset(WorkspacePreset::Default);
        return false;
    }
    const bool ok = window_ && window_->restoreState(focusSnapshot_);
    inFocusMode_ = false;
    activePreset_ = previousPreset_;
    QSettings().setValue(QString::fromLatin1(kActivePresetKey), presetId(activePreset_));
    ensureDocksAccessible();
    emit presetApplied(activePreset_);
    emit layoutChanged();
    return ok;
}

bool WorkspaceManager::saveCurrentLayout(QString* error) {
    if (!window_) {
        if (error) *error = WorkspaceManager::tr("No main window.");
        return false;
    }
    QSettings settings;
    settings.setValue(QString::fromLatin1(kStateV3Key), window_->saveState());
    settings.setValue(QString::fromLatin1(kSchemaVersionKey), kSchemaVersion);
    settings.setValue(QString::fromLatin1(kActivePresetKey),
                      presetId(inFocusMode_ ? previousPreset_ : activePreset_));
    return true;
}

bool WorkspaceManager::validateStateV3(const QByteArray& data, int schemaVersion) {
    return schemaVersion == kSchemaVersion && !data.isEmpty();
}

bool WorkspaceManager::restorePersisted(QString* error) {
    QSettings settings;
    const QByteArray v3 = settings.value(QString::fromLatin1(kStateV3Key)).toByteArray();
    const int version = settings.value(QString::fromLatin1(kSchemaVersionKey), 0).toInt();

    if (validateStateV3(v3, version)) {
        if (window_ && window_->restoreState(v3)) {
            // Restore the recorded active preset label without re-arranging (state is authoritative).
            bool ok = false;
            const WorkspacePreset saved = presetFromId(
                settings.value(QString::fromLatin1(kActivePresetKey)).toString(), &ok);
            if (ok && saved != WorkspacePreset::Focus) activePreset_ = saved;
            ensureDocksAccessible();
            emit presetApplied(activePreset_);
            emit layoutChanged();
            return true;
        }
        if (error) *error = WorkspaceManager::tr("Saved workspace state is corrupt.");
    } else {
        // Legacy stateV2: preserve the value untouched, but its single-Tools-dock topology is
        // incompatible with the independent docks, so fall back to the Default arrangement.
        if (error) {
            *error = WorkspaceManager::tr(
                "No compatible saved workspace (legacy stateV2 is preserved but not applied).");
        }
    }

    applyPreset(WorkspacePreset::Default);
    return false;
}

void WorkspaceManager::resetLayout() {
    QSettings settings;
    settings.remove(QString::fromLatin1(kStateV3Key));
    settings.remove(QString::fromLatin1(kSchemaVersionKey));
    // Intentionally keep window/stateV2 (legacy) and all unrelated keys.
    applyPreset(WorkspacePreset::Default);
}

void WorkspaceManager::ensureDocksAccessible() {
    const QList<QScreen*> screens = QGuiApplication::screens();
    bool anyVisible = false;
    for (QDockWidget* d : docks_) {
        if (!d) continue;
        if (d->isVisible()) {
            anyVisible = true;
            if (d->isFloating()) {
                const QRect fixed = screen_geometry::sanitizedGeometry(
                    d->frameGeometry(), screens,
                    QGuiApplication::primaryScreen()
                        ? QGuiApplication::primaryScreen()->availableGeometry()
                        : QRect());
                if (fixed != d->frameGeometry()) d->setGeometry(fixed);
            }
        }
    }
    if (!anyVisible && !docks_.isEmpty()) {
        if (QDockWidget* first = docks_.first()) {
            first->setVisible(true);
            first->raise();
        }
    }
}

}  // namespace librexpress::ui
