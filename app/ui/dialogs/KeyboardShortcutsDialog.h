#pragma once

#include <QDialog>
#include <QHash>
#include <QString>

class QKeySequenceEdit;
class QTreeWidget;

namespace librexpress::ui {

class ActionRegistry;

/**
 * Help > Keyboard shortcuts: every action of the registry with its shortcut, which can be
 * changed here. Changes apply to all windows at once and are saved as they are made.
 * Commands unknown to the ShortcutManager are listed read-only.
 */
class KeyboardShortcutsDialog : public QDialog {
    Q_OBJECT
public:
    explicit KeyboardShortcutsDialog(const ActionRegistry& registry, QWidget* parent = nullptr);

private:
    void commit(const QString& id);
    void save() const;

    QTreeWidget* table_ = nullptr;
    QHash<QString, QKeySequenceEdit*> editors_;
    bool committing_ = false;  // the question box takes focus, which reports editing again
};

}  // namespace librexpress::ui
