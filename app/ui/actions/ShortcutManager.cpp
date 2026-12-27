#include "ui/actions/ShortcutManager.h"

#include <QSettings>

namespace librexpress::ui {

ShortcutManager& ShortcutManager::instance() {
    static ShortcutManager manager;
    return manager;
}

void ShortcutManager::registerCommand(const QString& id, const QString& description,
                                      const QKeySequence& defaultSequence) {
    if (id.isEmpty() || entries_.contains(id)) return;
    entries_.insert(id, ShortcutEntry{description, defaultSequence, {}, {}});
    order_.append(id);
    update();
}

void ShortcutManager::bindAction(const QString& id, QAction* action) {
    const auto it = entries_.find(id);
    if (it == entries_.end() || !action) return;
    it->actions.removeIf([](const QPointer<QAction>& a) { return a.isNull(); });
    if (!it->actions.contains(action)) it->actions.append(action);
    action->setShortcut(it->currentSequence);
}

QString ShortcutManager::findConflict(const QKeySequence& sequence, const QString& ignoreId) const {
    if (sequence.isEmpty()) return {};
    for (const QString& id : order_) {
        if (id != ignoreId && entries_.value(id).currentSequence == sequence) return id;
    }
    return {};
}

bool ShortcutManager::setShortcut(const QString& id, const QKeySequence& sequence, bool force) {
    if (!entries_.contains(id)) return false;
    // Several commands can hold the same sequence only if their defaults clash; clear them all.
    for (QString other = findConflict(sequence, id); !other.isEmpty(); other = findConflict(sequence, id)) {
        if (!force) return false;
        overrides_.insert(other, QKeySequence());
        update();
    }
    if (sequence == entries_.value(id).defaultSequence) {
        overrides_.remove(id);
    } else {
        overrides_.insert(id, sequence);
    }
    update();
    return true;
}

void ShortcutManager::resetToDefault(const QString& id) {
    if (entries_.contains(id)) setShortcut(id, entries_.value(id).defaultSequence, true);
}

void ShortcutManager::resetAll() {
    overrides_.clear();
    update();
}

void ShortcutManager::loadSettings(QSettings& settings) {
    overrides_.clear();
    settings.beginGroup(QLatin1String(kSettingsGroup));
    const QStringList ids = settings.childKeys();
    for (const QString& id : ids) {
        const QString text = settings.value(id).toString();
        const QKeySequence sequence = QKeySequence::fromString(text, QKeySequence::PortableText);
        // Skip a value that was edited by hand into something that is not a key.
        if (!text.isEmpty() && (sequence.isEmpty() || sequence[0].key() == Qt::Key_unknown)) continue;
        overrides_.insert(id, sequence);
    }
    settings.endGroup();
    update();
}

void ShortcutManager::saveSettings(QSettings& settings) const {
    settings.beginGroup(QLatin1String(kSettingsGroup));
    settings.remove(QString());
    for (auto it = overrides_.cbegin(); it != overrides_.cend(); ++it) {
        settings.setValue(it.key(), it.value().toString(QKeySequence::PortableText));
    }
    settings.endGroup();
}

void ShortcutManager::update() {
    // The user's choices claim their sequences first.
    QHash<QKeySequence, QString> claimed;
    for (const QString& id : std::as_const(order_)) {
        const QKeySequence sequence = overrides_.value(id);
        if (!sequence.isEmpty() && !claimed.contains(sequence)) claimed.insert(sequence, id);
    }

    QStringList changed;
    for (const QString& id : std::as_const(order_)) {
        ShortcutEntry& entry = entries_[id];
        const bool overridden = overrides_.contains(id);
        QKeySequence next = overridden ? overrides_.value(id) : entry.defaultSequence;
        const QString owner = claimed.value(next);
        if (!owner.isEmpty() && owner != id) next = QKeySequence();
        if (next == entry.currentSequence) continue;
        entry.currentSequence = next;
        changed.append(id);
    }

    // Apply and report only after every entry is settled, so no window sees a key twice.
    for (const QString& id : std::as_const(changed)) {
        ShortcutEntry& entry = entries_[id];
        entry.actions.removeIf([](const QPointer<QAction>& a) { return a.isNull(); });
        for (const QPointer<QAction>& action : std::as_const(entry.actions)) {
            action->setShortcut(entry.currentSequence);
        }
    }
    for (const QString& id : std::as_const(changed)) {
        emit shortcutChanged(id, sequence(id));
    }
}

}  // namespace librexpress::ui
