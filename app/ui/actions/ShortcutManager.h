#pragma once

#include <QAction>
#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QSettings;

namespace librexpress::ui {

/**
 * The user's keyboard shortcuts, shared by every window.
 *
 * Each window has its own QActions; the manager keeps one entry per action ID and applies the
 * current sequence to all of them. Only the user's changes are stored, so a new default in a
 * later version still reaches everyone who did not change that command. A user's choice wins
 * over a default: a command whose default the user gave to another one is left without a key.
 */
class ShortcutManager : public QObject {
    Q_OBJECT
public:
    static constexpr const char* kSettingsGroup = "Shortcuts";

    static ShortcutManager& instance();

    /** Adds a command. A second registration of the same ID (another window) changes nothing. */
    void registerCommand(const QString& id, const QString& description, const QKeySequence& defaultSequence);
    /** Applies the current sequence to `action` now and after every change. */
    void bindAction(const QString& id, QAction* action);

    bool contains(const QString& id) const { return entries_.contains(id); }
    QString description(const QString& id) const { return entries_.value(id).description; }
    QKeySequence defaultSequence(const QString& id) const { return entries_.value(id).defaultSequence; }
    QKeySequence sequence(const QString& id) const { return entries_.value(id).currentSequence; }

    /** The other command that uses `sequence`, or an empty string. Empty sequences never conflict. */
    QString findConflict(const QKeySequence& sequence, const QString& ignoreId = {}) const;
    /**
     * Changes a command's shortcut. Returns false, changing nothing, for an unknown ID or when
     * another command uses `sequence` and `force` is false. With `force` that command loses it.
     */
    bool setShortcut(const QString& id, const QKeySequence& sequence, bool force = false);
    /** Gives the command its default again, taking it back from any command that now has it. */
    void resetToDefault(const QString& id);
    void resetAll();

    /** Replaces the user's changes with the ones stored in `settings`. */
    void loadSettings(QSettings& settings);
    void saveSettings(QSettings& settings) const;

signals:
    void shortcutChanged(const QString& id, const QKeySequence& sequence);

private:
    struct ShortcutEntry {
        QString description;
        QKeySequence defaultSequence;
        QKeySequence currentSequence;
        QList<QPointer<QAction>> actions;
    };

    ShortcutManager() = default;
    /** Recomputes every current sequence from the defaults and the user's changes. */
    void update();

    QHash<QString, ShortcutEntry> entries_;
    QStringList order_;                         // registration order, so ties resolve the same way
    QHash<QString, QKeySequence> overrides_;    // the user's changes; an empty one means "no key"
};

}  // namespace librexpress::ui
