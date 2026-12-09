#include "ui/dialogs/KeyboardShortcutsDialog.h"

#include "ui/actions/ActionRegistry.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace librexpress::ui {

KeyboardShortcutsDialog::KeyboardShortcutsDialog(const ActionRegistry& registry, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Keyboard shortcuts"));
    setObjectName(QStringLiteral("keyboardShortcutsDialog"));
    setMinimumSize(520, 420);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(8);

    auto* intro = new QLabel(
        tr("Every shortcut registered in the application. Panels use Ctrl+Shift+1…4; "
           "workspaces are available from the View menu."), this);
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
    table_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    layout->addWidget(table_, 1);

    for (const QString& id : registry.allIds()) {
        const QAction* action = registry.action(id);
        const ActionSpec* spec = registry.spec(id);
        if (!action || !spec) continue;
        auto* item = new QTreeWidgetItem(table_);
        item->setText(0, action->property(ActionRegistry::kPropAccessibleName).toString());
        const QString shortcut =
            action->shortcut().isEmpty() ? tr("—") : action->shortcut().toString(QKeySequence::NativeText);
        item->setText(1, shortcut);
        item->setText(2, action->property(ActionRegistry::kPropAccessibleDescription).toString());
        item->setToolTip(2, action->property(ActionRegistry::kPropAccessibleDescription).toString());
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    layout->addWidget(buttons);
}

}  // namespace librexpress::ui
