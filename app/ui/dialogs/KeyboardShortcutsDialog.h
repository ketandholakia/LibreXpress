#pragma once

#include <QDialog>

class QTreeWidget;

namespace librexpress::ui {

class ActionRegistry;

/**
 * Help > Keyboard shortcuts reference generated from the ActionRegistry so the
 * dialog always matches the live action set (no duplicated shortcut metadata).
 */
class KeyboardShortcutsDialog : public QDialog {
    Q_OBJECT
public:
    explicit KeyboardShortcutsDialog(const ActionRegistry& registry, QWidget* parent = nullptr);

private:
    QTreeWidget* table_ = nullptr;
};

}  // namespace librexpress::ui
