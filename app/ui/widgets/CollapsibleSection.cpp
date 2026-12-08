#include "ui/widgets/CollapsibleSection.h"

#include "ui/icons/IconProvider.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace librexpress::ui {

CollapsibleSection::CollapsibleSection(const QString& title, const QString& settingsKey,
                                       bool defaultExpanded, QWidget* parent)
    : QWidget(parent), settingsKey_(settingsKey) {
    setProperty("lxCollapsibleSection", true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* headerRow = new QWidget(this);
    headerRow->setProperty("lxCollapsibleHeader", true);
    auto* headerLayout = new QHBoxLayout(headerRow);
    headerLayout->setContentsMargins(2, 2, 4, 2);
    headerLayout->setSpacing(6);

    toggleButton_ = new QToolButton(headerRow);
    toggleButton_->setProperty("lxCollapsibleToggle", true);
    toggleButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggleButton_->setAutoRaise(true);
    toggleButton_->setCheckable(true);
    toggleButton_->setFocusPolicy(Qt::StrongFocus);
    toggleButton_->setIconSize(QSize(14, 14));
    toggleButton_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    toggleButton_->setText(title);
    toggleButton_->setAccessibleName(title);
    toggleButton_->setToolTip(tr("Expand or collapse %1").arg(title));
    headerLayout->addWidget(toggleButton_, 1);

    badgeLabel_ = new QLabel(headerRow);
    badgeLabel_->setProperty("lxSectionBadge", true);
    badgeLabel_->hide();
    headerLayout->addWidget(badgeLabel_);

    root->addWidget(headerRow);

    content_ = new QWidget(this);
    content_->setProperty("lxCollapsibleBody", true);
    contentLayout_ = new QVBoxLayout(content_);
    contentLayout_->setContentsMargins(6, 6, 6, 8);
    contentLayout_->setSpacing(6);
    root->addWidget(content_);

    bool initial = defaultExpanded;
    if (!settingsKey_.isEmpty()) {
        const QVariant saved = QSettings().value(settingsKeyFor(settingsKey_));
        if (saved.isValid() && saved.canConvert<bool>()) {
            initial = saved.toBool();
        }
    }
    expanded_ = initial;
    toggleButton_->setChecked(expanded_);
    content_->setVisible(expanded_);
    updateHeaderVisuals();

    connect(toggleButton_, &QToolButton::toggled, this,
            [this](bool checked) { setExpanded(checked, true); });
    connect(&IconProvider::instance(), &IconProvider::iconsInvalidated, this,
            [this]() { updateHeaderVisuals(); });
}

void CollapsibleSection::setTitle(const QString& title) {
    toggleButton_->setText(title);
    toggleButton_->setAccessibleName(title);
    toggleButton_->setToolTip(tr("Expand or collapse %1").arg(title));
}

QString CollapsibleSection::title() const { return toggleButton_->text(); }

void CollapsibleSection::setBadge(const QString& text) {
    badgeLabel_->setText(text);
    badgeLabel_->setVisible(!text.isEmpty());
}

QString CollapsibleSection::badge() const { return badgeLabel_->text(); }

void CollapsibleSection::setExpanded(bool expanded, bool persist) {
    if (expanded_ == expanded && content_->isVisible() == expanded) {
        if (toggleButton_->isChecked() != expanded) {
            toggleButton_->blockSignals(true);
            toggleButton_->setChecked(expanded);
            toggleButton_->blockSignals(false);
        }
        return;
    }
    expanded_ = expanded;
    if (toggleButton_->isChecked() != expanded) {
        toggleButton_->blockSignals(true);
        toggleButton_->setChecked(expanded);
        toggleButton_->blockSignals(false);
    }
    content_->setVisible(expanded_);
    updateHeaderVisuals();

    if (persist && !settingsKey_.isEmpty()) {
        QSettings().setValue(settingsKeyFor(settingsKey_), expanded_);
    }
    updateGeometry();
    emit expandedChanged(expanded_);
}

QString CollapsibleSection::settingsKeyFor(const QString& sectionKey) {
    return QStringLiteral("ui/sections/%1").arg(sectionKey);
}

void CollapsibleSection::updateHeaderVisuals() {
    const QString iconId =
        expanded_ ? QStringLiteral("chevron-down") : QStringLiteral("chevron-right");
    toggleButton_->setIcon(IconProvider::instance().icon(iconId));
    toggleButton_->setAccessibleDescription(
        expanded_ ? tr("Expanded. Press Space or Enter to collapse.")
                  : tr("Collapsed. Press Space or Enter to expand."));
}

}  // namespace librexpress::ui
