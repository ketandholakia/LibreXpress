#pragma once

#include <QHBoxLayout>
#include <QLabel>
#include <QString>
#include <QWidget>

namespace librexpress::ui {

/**
 * Compact, theme-styled section header bar with a title, optional muted badge,
 * and optional right-aligned compact action controls.
 */
class SectionHeader : public QWidget {
    Q_OBJECT
public:
    explicit SectionHeader(const QString& title, QWidget* parent = nullptr) : QWidget(parent) {
        setProperty("lxSectionHeader", true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        layout_ = new QHBoxLayout(this);
        layout_->setContentsMargins(0, 2, 0, 4);
        layout_->setSpacing(6);

        titleLabel_ = new QLabel(title, this);
        titleLabel_->setProperty("lxSectionTitle", true);
        titleLabel_->setToolTip(title);
        layout_->addWidget(titleLabel_);

        badgeLabel_ = new QLabel(this);
        badgeLabel_->setProperty("lxSectionBadge", true);
        badgeLabel_->hide();
        layout_->addWidget(badgeLabel_);

        layout_->addStretch(1);
    }

    void setTitle(const QString& title) {
        titleLabel_->setText(title);
        titleLabel_->setToolTip(title);
    }

    QString title() const { return titleLabel_->text(); }

    void setBadge(const QString& text) {
        badgeLabel_->setText(text);
        badgeLabel_->setVisible(!text.isEmpty());
    }

    QString badge() const { return badgeLabel_->text(); }

    void addTrailingWidget(QWidget* widget) {
        if (widget) layout_->addWidget(widget);
    }

private:
    QHBoxLayout* layout_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QLabel* badgeLabel_ = nullptr;
};

}  // namespace librexpress::ui
