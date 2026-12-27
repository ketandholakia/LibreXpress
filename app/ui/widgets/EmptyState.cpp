#include "ui/widgets/EmptyState.h"

#include "ui/actions/ActionRegistry.h"

#include "ui/icons/IconProvider.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace librexpress::ui {

EmptyState::EmptyState(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("emptyState"));
    setAcceptDrops(false);  // let drag-and-drop reach MainWindow unchanged
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(24, 24, 24, 24);
    outer->addStretch(1);

    auto* hCenter = new QHBoxLayout();
    hCenter->addStretch(1);

    card_ = new QFrame(this);
    card_->setObjectName(QStringLiteral("emptyStateCard"));
    card_->setMinimumWidth(300);
    card_->setMaximumWidth(420);
    auto* cardLayout = new QVBoxLayout(card_);
    cardLayout->setContentsMargins(28, 24, 28, 22);
    cardLayout->setSpacing(10);

    iconLabel_ = new QLabel(card_);
    iconLabel_->setAlignment(Qt::AlignCenter);
    cardLayout->addWidget(iconLabel_);

    headingLabel_ = new QLabel(tr("Open a PDF document"), card_);
    headingLabel_->setProperty("lxEmptyHeading", true);
    headingLabel_->setAlignment(Qt::AlignCenter);
    headingLabel_->setWordWrap(true);
    cardLayout->addWidget(headingLabel_);

    hintLabel_ =
        new QLabel(tr("Drag and drop a PDF file here, or double-click the workspace."), card_);
    hintLabel_->setProperty("lxEmptyHint", true);
    hintLabel_->setAlignment(Qt::AlignCenter);
    hintLabel_->setWordWrap(true);
    cardLayout->addWidget(hintLabel_);

    cardLayout->addSpacing(4);

    auto* buttonRow = new QHBoxLayout();
    buttonRow->addStretch(1);
    openButton_ = new QPushButton(tr("Open PDF..."), card_);
    openButton_->setObjectName(QStringLiteral("emptyOpenButton"));
    openButton_->setProperty("lxPrimaryAction", true);
    openButton_->setAccessibleName(tr("Open PDF"));
    openButton_->setAccessibleDescription(tr("Choose a PDF file to inspect and prepare for press"));
    openButton_->setToolTip(tr("Open a PDF document (Ctrl+O)"));
    openButton_->setFocusPolicy(Qt::StrongFocus);
    buttonRow->addWidget(openButton_);
    buttonRow->addStretch(1);
    cardLayout->addLayout(buttonRow);

    auto* shortcutRow = new QHBoxLayout();
    shortcutRow->addStretch(1);
    shortcutLabel_ = new QLabel(tr("Shortcut: Ctrl+O"), card_);
    shortcutLabel_->setProperty("lxEmptyShortcut", true);
    shortcutLabel_->setAlignment(Qt::AlignCenter);
    shortcutRow->addWidget(shortcutLabel_);
    shortcutRow->addStretch(1);
    cardLayout->addLayout(shortcutRow);

    // Lightweight optional recent files block (hidden when empty).
    recentContainer_ = new QWidget(card_);
    recentContainer_->setObjectName(QStringLiteral("emptyRecentContainer"));
    auto* recentOuter = new QVBoxLayout(recentContainer_);
    recentOuter->setContentsMargins(0, 10, 0, 0);
    recentOuter->setSpacing(4);

    auto* recentHeader = new QHBoxLayout();
    recentHeader->setContentsMargins(0, 0, 0, 0);
    auto* recentTitle = new QLabel(tr("Recent files"), recentContainer_);
    recentTitle->setProperty("lxSectionTitle", true);
    recentHeader->addWidget(recentTitle);
    recentHeader->addStretch(1);
    clearRecentButton_ = new QToolButton(recentContainer_);
    clearRecentButton_->setObjectName(QStringLiteral("clearRecentButton"));
    clearRecentButton_->setProperty("lxPanelAction", true);
    clearRecentButton_->setText(tr("Clear"));
    clearRecentButton_->setToolTip(tr("Clear the recent files list"));
    clearRecentButton_->setAccessibleName(tr("Clear recent files"));
    clearRecentButton_->setFocusPolicy(Qt::StrongFocus);
    recentHeader->addWidget(clearRecentButton_);
    recentOuter->addLayout(recentHeader);

    recentListLayout_ = new QVBoxLayout();
    recentListLayout_->setContentsMargins(0, 0, 0, 0);
    recentListLayout_->setSpacing(2);
    recentOuter->addLayout(recentListLayout_);
    recentContainer_->hide();
    cardLayout->addWidget(recentContainer_);

    hCenter->addWidget(card_);
    hCenter->addStretch(1);
    outer->addLayout(hCenter);
    outer->addStretch(1);

    connect(openButton_, &QPushButton::clicked, this, [this]() {
        if (openAction_) {
            openAction_->trigger();
        } else {
            emit openRequested();
        }
    });
    connect(clearRecentButton_, &QToolButton::clicked, this, [this]() {
        clearRecentFiles();
        setRecentFiles({});
        emit clearRecentRequested();
    });
    connect(&IconProvider::instance(), &IconProvider::iconsInvalidated, this,
            &EmptyState::refreshIcon);

    refreshIcon();
}

void EmptyState::setOpenAction(QAction* action) {
    openAction_ = action;
    if (!openAction_) return;
    ActionRegistry::followShortcut(openButton_, openAction_, tr("Open a PDF document"));
    const auto showKey = [this] {
        const QString shortcut = openAction_->shortcut().toString(QKeySequence::NativeText);
        shortcutLabel_->setText(tr("Shortcut: %1").arg(shortcut));
        shortcutLabel_->setVisible(!shortcut.isEmpty());
    };
    connect(openAction_, &QAction::changed, this, showKey);
    showKey();
}

void EmptyState::setRecentFiles(const QStringList& paths) {
    QStringList trimmed;
    for (const QString& p : paths) {
        if (!p.isEmpty() && !trimmed.contains(p)) {
            trimmed.append(p);
            if (trimmed.size() >= kMaxRecentFiles) break;
        }
    }
    recentPaths_ = trimmed;
    rebuildRecentList();
}

QStringList EmptyState::loadRecentFiles() {
    const QStringList raw = QSettings().value(QString::fromLatin1(kRecentFilesKey)).toStringList();
    QStringList out;
    for (const QString& p : raw) {
        if (!p.isEmpty() && !out.contains(p)) {
            out.append(p);
            if (out.size() >= kMaxRecentFiles) break;
        }
    }
    return out;
}

void EmptyState::recordRecentFile(const QString& path) {
    if (path.isEmpty()) return;
    const QString canonical = QDir::cleanPath(path);
    QStringList list = loadRecentFiles();
    list.removeAll(canonical);
    list.prepend(canonical);
    while (list.size() > kMaxRecentFiles) list.removeLast();
    QSettings().setValue(QString::fromLatin1(kRecentFilesKey), list);
}

void EmptyState::removeRecentFile(const QString& path) {
    if (path.isEmpty()) return;
    QStringList list = loadRecentFiles();
    list.removeAll(path);
    list.removeAll(QDir::cleanPath(path));
    QSettings().setValue(QString::fromLatin1(kRecentFilesKey), list);
}

void EmptyState::clearRecentFiles() {
    QSettings().remove(QString::fromLatin1(kRecentFilesKey));
}

void EmptyState::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit doubleClicked();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void EmptyState::refreshIcon() {
    const qreal dpr = devicePixelRatioF();
    iconLabel_->setPixmap(
        IconProvider::instance().pixmap(QStringLiteral("file-text"), 36, dpr, IconState::Selected));
}

void EmptyState::rebuildRecentList() {
    while (QLayoutItem* child = recentListLayout_->takeAt(0)) {
        if (QWidget* w = child->widget()) w->deleteLater();
        delete child;
    }
    for (const QString& path : recentPaths_) {
        const QFileInfo fi(path);
        auto* btn = new QToolButton(recentContainer_);
        btn->setProperty("lxRecentFile", true);
        btn->setAutoRaise(true);
        btn->setFocusPolicy(Qt::StrongFocus);
        btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        btn->setText(fi.fileName().isEmpty() ? path : fi.fileName());
        btn->setToolTip(QDir::toNativeSeparators(path));
        btn->setAccessibleName(tr("Open recent file %1").arg(btn->text()));
        connect(btn, &QToolButton::clicked, this, [this, path]() {
            emit recentFileRequested(path);
        });
        recentListLayout_->addWidget(btn);
    }
    recentContainer_->setVisible(!recentPaths_.isEmpty());
}

}  // namespace librexpress::ui
