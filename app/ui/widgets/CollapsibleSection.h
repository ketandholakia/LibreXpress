#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QToolButton;
class QVBoxLayout;

namespace librexpress::ui {

/**
 * Reusable accessible collapsible panel section with theme-aware Lucide chevron,
 * optional badge label, keyboard Space/Enter toggling, and optional QSettings
 * expanded-state persistence.
 */
class CollapsibleSection : public QWidget {
    Q_OBJECT
public:
    explicit CollapsibleSection(const QString& title, const QString& settingsKey = {},
                                bool defaultExpanded = true, QWidget* parent = nullptr);

    void setTitle(const QString& title);
    QString title() const;

    void setBadge(const QString& text);
    QString badge() const;

    void setExpanded(bool expanded, bool persist = true);
    bool isExpanded() const { return expanded_; }

    /** Vertical layout inside the collapsible body for adding child widgets/layouts. */
    QVBoxLayout* contentLayout() const { return contentLayout_; }
    QWidget* contentWidget() const { return content_; }
    QToolButton* toggleButton() const { return toggleButton_; }

    static QString settingsKeyFor(const QString& sectionKey);

signals:
    void expandedChanged(bool expanded);

private:
    void updateHeaderVisuals();

    QString settingsKey_;
    bool expanded_ = true;
    QToolButton* toggleButton_ = nullptr;
    QLabel* badgeLabel_ = nullptr;
    QWidget* content_ = nullptr;
    QVBoxLayout* contentLayout_ = nullptr;
};

}  // namespace librexpress::ui
