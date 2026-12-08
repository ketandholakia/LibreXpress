#include "ui/widgets/ToolbarGroup.h"

#include "ui/actions/ActionRegistry.h"
#include "ui/theme/ThemeManager.h"
#include "ui/widgets/SegmentedControl.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QToolButton>

namespace librexpress::ui {

ToolbarGroup::ToolbarGroup(const QString& groupName, QWidget* parent) : QWidget(parent) {
    setAccessibleName(groupName);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    layout_ = new QHBoxLayout(this);
    const auto& t = ThemeManager::instance().tokens();
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(t.spaceXs);
}

QToolButton* ToolbarGroup::addAction(QAction* action, bool keepLabelVisible) {
    if (!action) return nullptr;
    auto* button = new QToolButton(this);
    button->setDefaultAction(action);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::StrongFocus);
    ActionRegistry::applyAccessibility(button, action);

    const bool keepLabel =
        keepLabelVisible || action->property(ActionRegistry::kPropKeepLabelVisible).toBool();

    connect(action, &QAction::changed, button, [button, action]() {
        ActionRegistry::applyAccessibility(button, action);
    });

    layout_->addWidget(button);
    ButtonEntry entry{button, keepLabel};
    entries_.append(entry);
    buttons_.append(button);
    applyModeToButton(entry);
    return button;
}

QLabel* ToolbarGroup::addCaption(const QString& text, QWidget* buddy) {
    auto* label = new QLabel(text, this);
    label->setProperty("lxToolbarCaption", true);
    if (buddy) label->setBuddy(buddy);
    layout_->addWidget(label);
    return label;
}

void ToolbarGroup::addWidget(QWidget* widget) {
    if (!widget) return;
    layout_->addWidget(widget);
    if (auto* seg = qobject_cast<SegmentedControl*>(widget)) {
        seg->setCompact(mode_ == ToolbarDisplayMode::Compact);
        segmentedControls_.append(seg);
    }
}

void ToolbarGroup::setDisplayMode(ToolbarDisplayMode mode) {
    mode_ = mode;
    const auto& t = ThemeManager::instance().tokens();
    const bool compact = (mode == ToolbarDisplayMode::Compact);
    layout_->setSpacing(compact ? 2 : t.spaceXs);

    for (const ButtonEntry& entry : entries_) {
        applyModeToButton(entry);
    }
    for (SegmentedControl* seg : segmentedControls_) {
        seg->setCompact(compact);
    }
    updateGeometry();
}

void ToolbarGroup::applyModeToButton(const ButtonEntry& entry) {
    QToolButton* btn = entry.button;
    if (!btn) return;

    const auto& t = ThemeManager::instance().tokens();
    const bool compact = (mode_ == ToolbarDisplayMode::Compact);
    btn->setProperty("lxCompact", compact);

    if (entry.keepLabelVisible) {
        btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        btn->setIconSize(QSize(t.iconSm, t.iconSm));
    } else {
        switch (mode_) {
            case ToolbarDisplayMode::IconsOnly:
                btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
                btn->setIconSize(QSize(t.iconMd, t.iconMd));
                break;
            case ToolbarDisplayMode::IconsAndText:
                btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                btn->setIconSize(QSize(t.iconSm, t.iconSm));
                break;
            case ToolbarDisplayMode::Compact:
                btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
                btn->setIconSize(QSize(t.iconSm, t.iconSm));
                break;
        }
    }

    if (btn->style()) {
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    }
    btn->updateGeometry();
}

QString ToolbarGroup::toolbarModeToString(ToolbarDisplayMode mode) {
    switch (mode) {
        case ToolbarDisplayMode::IconsOnly:
            return QStringLiteral("icons-only");
        case ToolbarDisplayMode::IconsAndText:
            return QStringLiteral("icons-and-text");
        case ToolbarDisplayMode::Compact:
            return QStringLiteral("compact");
    }
    return QStringLiteral("icons-and-text");
}

ToolbarDisplayMode ToolbarGroup::toolbarModeFromString(const QString& text, bool* ok) {
    const QString norm = text.trimmed().toLower();
    if (norm == QLatin1String("icons-only")) {
        if (ok) *ok = true;
        return ToolbarDisplayMode::IconsOnly;
    }
    if (norm == QLatin1String("icons-and-text")) {
        if (ok) *ok = true;
        return ToolbarDisplayMode::IconsAndText;
    }
    if (norm == QLatin1String("compact")) {
        if (ok) *ok = true;
        return ToolbarDisplayMode::Compact;
    }
    if (ok) *ok = false;
    return ToolbarDisplayMode::IconsAndText;
}

}  // namespace librexpress::ui
