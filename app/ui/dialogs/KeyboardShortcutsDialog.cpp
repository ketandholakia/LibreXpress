#include "ui/dialogs/KeyboardShortcutsDialog.h"

#include "ui/actions/ActionRegistry.h"
#include "ui/actions/ShortcutManager.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace librexpress::ui {

KeyboardShortcutsDialog::KeyboardShortcutsDialog(const ActionRegistry& registry, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Keyboard shortcuts"));
    setObjectName(QStringLiteral("keyboardShortcutsDialog"));
    setMinimumSize(680, 420);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(8);

    auto* intro = new QLabel(
        tr("To change a shortcut, click it and press the new keys. Use the clear button to remove it."),
        this);
    intro->setProperty("lxPanelMuted", true);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    table_ = new QTreeWidget(this);
    table_->setObjectName(QStringLiteral("shortcutsTable"));
    table_->setColumnCount(3);
    table_->setHeaderLabels({tr("Action"), tr("Shortcut"), tr("Description")});
    table_->setRootIsDecorated(false);
    table_->setUniformRowHeights(true);
    table_->setAllColumnsShowFocus(true);
    table_->setAlternatingRowColors(true);
    table_->setAccessibleName(tr("Keyboard shortcut list"));
    table_->header()->setStretchLastSection(false);
    table_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    table_->header()->resizeSection(1, 200);
    table_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(table_, 1);

    auto& shortcuts = ShortcutManager::instance();
    for (const QString& id : registry.allIds()) {
        const QAction* action = registry.action(id);
        if (!action) continue;
        const QString name = action->property(ActionRegistry::kPropAccessibleName).toString();
        // Some descriptions end in the current key; the key has its own column.
        QString description = action->property(ActionRegistry::kPropAccessibleDescription).toString();
        const QString suffix =
            QStringLiteral(" (%1)").arg(action->shortcut().toString(QKeySequence::NativeText));
        if (description.endsWith(suffix)) description.chop(suffix.size());

        auto* item = new QTreeWidgetItem(table_);
        item->setText(0, name);
        item->setText(2, description);
        item->setToolTip(2, description);
        if (!shortcuts.contains(id)) {
            item->setText(1, action->shortcut().isEmpty()
                                 ? tr("—")
                                 : action->shortcut().toString(QKeySequence::NativeText));
            continue;
        }

        auto* edit = new QKeySequenceEdit(shortcuts.sequence(id), table_);
        edit->setObjectName(QStringLiteral("shortcutEdit_") + id);
        edit->setAccessibleName(tr("Shortcut for %1").arg(name));
        edit->setClearButtonEnabled(true);
        edit->setMaximumSequenceLength(1);
        table_->setItemWidget(item, 1, edit);
        editors_.insert(id, edit);

        connect(edit, &QKeySequenceEdit::editingFinished, this, [this, id] { commit(id); });
        // The clear button does not report the end of editing.
        if (auto* line = edit->findChild<QLineEdit*>()) {
            connect(line, &QLineEdit::textEdited, this, [this, id](const QString& text) {
                if (text.isEmpty()) commit(id);
            });
        }
    }

    connect(&shortcuts, &ShortcutManager::shortcutChanged, this,
            [this](const QString& id, const QKeySequence& sequence) {
                if (QKeySequenceEdit* edit = editors_.value(id)) edit->setKeySequence(sequence);
            });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton* reset =
        buttons->addButton(tr("Reset All to Defaults"), QDialogButtonBox::ResetRole);
    reset->setObjectName(QStringLiteral("resetAllShortcutsButton"));
    reset->setAutoDefault(false);
    connect(reset, &QPushButton::clicked, this, [this] {
        ShortcutManager::instance().resetAll();
        save();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    layout->addWidget(buttons);
}

void KeyboardShortcutsDialog::commit(const QString& id) {
    QKeySequenceEdit* edit = editors_.value(id);
    auto& shortcuts = ShortcutManager::instance();
    if (committing_ || !edit || edit->keySequence() == shortcuts.sequence(id)) return;
    committing_ = true;

    const QKeySequence sequence = edit->keySequence();
    const QString other = shortcuts.findConflict(sequence, id);
    bool apply = true;
    if (!other.isEmpty()) {
        QMessageBox box(QMessageBox::Question, tr("Shortcut already in use"),
                        tr("%1 is already used by \"%2\".")
                            .arg(sequence.toString(QKeySequence::NativeText), shortcuts.description(other)),
                        QMessageBox::NoButton, this);
        box.setTextFormat(Qt::PlainText);
        QPushButton* reassign = box.addButton(tr("Reassign"), QMessageBox::AcceptRole);
        reassign->setObjectName(QStringLiteral("reassignShortcutButton"));
        box.setEscapeButton(box.addButton(QMessageBox::Cancel));
        box.exec();
        apply = box.clickedButton() == reassign;
    }

    if (apply) {
        shortcuts.setShortcut(id, sequence, true);
        save();
    } else {
        edit->setKeySequence(shortcuts.sequence(id));
    }
    committing_ = false;
}

void KeyboardShortcutsDialog::save() const {
    QSettings settings;
    ShortcutManager::instance().saveSettings(settings);
}

}  // namespace librexpress::ui
