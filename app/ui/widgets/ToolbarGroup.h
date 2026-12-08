#pragma once

#include <QList>
#include <QString>
#include <QWidget>

class QAction;
class QHBoxLayout;
class QLabel;
class QToolButton;

namespace librexpress::ui {

class SegmentedControl;

enum class ToolbarDisplayMode {
    IconsOnly,
    IconsAndText,
    Compact,
};

/**
 * Logical toolbar group widget providing consistent spacing, display-mode
 * switching (IconsOnly / IconsAndText / Compact), and guaranteed label
 * visibility for technical controls across all modes.
 */
class ToolbarGroup : public QWidget {
    Q_OBJECT
public:
    static constexpr const char* kToolbarModeKey = "ui/toolbarMode";

    explicit ToolbarGroup(const QString& groupName, QWidget* parent = nullptr);

    QToolButton* addAction(QAction* action, bool keepLabelVisible = false);
    QLabel* addCaption(const QString& text, QWidget* buddy = nullptr);
    void addWidget(QWidget* widget);

    void setDisplayMode(ToolbarDisplayMode mode);
    ToolbarDisplayMode displayMode() const { return mode_; }

    const QList<QToolButton*>& buttons() const { return buttons_; }

    static QString toolbarModeToString(ToolbarDisplayMode mode);
    static ToolbarDisplayMode toolbarModeFromString(const QString& text, bool* ok = nullptr);

private:
    struct ButtonEntry {
        QToolButton* button = nullptr;
        bool keepLabelVisible = false;
    };

    void applyModeToButton(const ButtonEntry& entry);

    QHBoxLayout* layout_ = nullptr;
    ToolbarDisplayMode mode_ = ToolbarDisplayMode::IconsAndText;
    QList<ButtonEntry> entries_;
    QList<QToolButton*> buttons_;
    QList<SegmentedControl*> segmentedControls_;
};

}  // namespace librexpress::ui
