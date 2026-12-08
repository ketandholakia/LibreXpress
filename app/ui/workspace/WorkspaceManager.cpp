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

void WorkspaceManager::tabifyAllLeft(const QList<QDockWidget*>& docksInOrder) {
    if (!window_ || docksInOrder.isEmpty()) return;
    for (QDockWidget* d : docksInOrder) {
        d->setFloating(false);
        window_->addDockWidget(Qt::LeftDockWidgetArea, d);
        d->setVisible(true);
        d->raise();
    }
    // Qt keeps the first dock's tab selected; raise the first for a familiar default.
    if (QDockWidget* first = docksInOrder.first()) first->raise();
    for (qsizetype i = 1; i < docksInOrder.size(); ++i) {
        window_->tabifyDockWidget(docksInOrder.first(), docksInOrder[i]);
    }
    docksInOrder.first()->raise();
}

void WorkspaceManager::columnLayout(const QList<QDockWidget*>& left,
                                    const QList<QDockWidget*>& right) {
    if (!window_) return;
    const auto place = [this](const QList<QDockWidget*>& group, Qt::DockWidgetArea area) {
        for (QDockWidget* d : group) {
            d->setFloating(false);
            window_->addDockWidget(area, d);
            d->setVisible(true);
            d->raise();
        }
        if (!group.isEmpty()) {
            for (qsizetype i = 1; i < group.size(); ++i) {
                window_->splitDockWidget(group.first(), group[i], Qt::Vertical);
            }
            for (qsizetype i = 1; i < group.size(); ++i) {
                window_->tabifyDockWidget(group.first(), group[i]);
                group[i]->raise();
            }
            group.first()->raise();
        }
    };
    place(left, Qt::LeftDockWidgetArea);
    place(right, Qt::RightDockWidgetArea);

    // Give the left column roughly 45% of the central width once sizes are known.
    const int total = std::max(0, window_->centralWidget() ? window_->centralWidget()->width() : 0);
    const int leftW = total * 45 / 100;
    if (leftW > 120) {
        window_->resizeDocks({left.first()}, {leftW}, Qt::Horizontal);
    }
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
    if (!seps || !objects || !preflight || !fixups) return;

    switch (preset) {
        case WorkspacePreset::Default:
            // Familiar left-side tabbed arrangement.
            for (QDockWidget* d : all) {
                if (d) d->setVisible(true);
            }
            tabifyAllLeft({seps, objects, preflight, fixups});
            break;
        case WorkspacePreset::Inspect:
            // Separations left; Objects + Preflight tab-stacked right.
            for (QDockWidget* d : all) {
                if (d) d->setVisible(true);
            }
            columnLayout({seps}, {objects, preflight});
            break;
        case WorkspacePreset::Fixups:
            // Separations left; Fix-ups + Preflight tab-stacked right.
            for (QDockWidget* d : all) {
                if (d) d->setVisible(true);
            }
            columnLayout({seps}, {fixups, preflight});
            break;
        case WorkspacePreset::Focus:
            break;  // handled above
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
