#pragma once

#include <QList>
#include <QObject>
#include <QString>

class QDockWidget;
class QMainWindow;

namespace librexpress::ui {

enum class WorkspacePreset {
    Default,
    Inspect,
    Fixups,
    Focus,
};

/**
 * Centralized UI layout manager: registers tool docks, applies built-in
 * workspace presets, and owns stateV3 persistence plus Focus-mode snapshot
 * restore. Strictly presentation: never owns PDF documents, edit rules,
 * separation states, preflight processing, or rendering engines.
 */
class WorkspaceManager : public QObject {
    Q_OBJECT
public:
    static constexpr const char* kStateV3Key = "window/stateV3";
    static constexpr const char* kStateV2LegacyKey = "window/stateV2";  // preserved, never deleted
    static constexpr const char* kSchemaVersionKey = "workspace/schemaVersion";
    static constexpr const char* kActivePresetKey = "workspace/activePreset";
    static constexpr int kSchemaVersion = 3;

    explicit WorkspaceManager(QMainWindow* window, QObject* parent = nullptr);

    void registerDock(QDockWidget* dock);
    QList<QDockWidget*> docks() const { return docks_; }
    QDockWidget* dock(const QString& objectName) const;
    QMainWindow* window() const { return window_; }

    WorkspacePreset activePreset() const { return activePreset_; }
    /** Names the preset of a layout that is restored from another window; moves no panel. */
    void adoptPreset(WorkspacePreset preset) { activePreset_ = preset; }
    bool inFocusMode() const { return inFocusMode_; }

    /** Arranges docks for `preset`. Never writes settings (Focus never overwrites a saved layout). */
    void applyPreset(WorkspacePreset preset);

    /** Leaves Focus mode, restoring the exact in-memory arrangement captured on entering. */
    bool restorePrevious();

    // --- stateV3 persistence ------------------------------------------------
    /** Writes the current arrangement as stateV3 + schema version + active preset. */
    bool saveCurrentLayout(QString* error = nullptr);
    /**
     * Restores stateV3 when valid. Legacy stateV2 data is preserved untouched but its
     * single-Tools-dock topology is incompatible, so the Default preset is applied instead.
     * Missing, corrupt, or incompatible data falls back to Default safely.
     */
    bool restorePersisted(QString* error = nullptr);
    /** Clears stateV3 (stateV2 preserved) and applies the Default preset. */
    void resetLayout();

    /** True when `data` is non-empty and matches kSchemaVersion. */
    static bool validateStateV3(const QByteArray& data, int schemaVersion);

    static QString presetId(WorkspacePreset preset);
    static WorkspacePreset presetFromId(const QString& id, bool* ok = nullptr);
    static QString presetTitle(WorkspacePreset preset);

    /** Guarantees at least one tool dock is visible and every floating dock is on-screen. */
    void ensureDocksAccessible();

signals:
    void presetApplied(librexpress::ui::WorkspacePreset preset);
    void layoutChanged();

private:
    void tabifyAllLeft(const QList<QDockWidget*>& docksInOrder);
    void columnLayout(const QList<QDockWidget*>& left, const QList<QDockWidget*>& right);
    void showAllDocks();

    QMainWindow* window_ = nullptr;
    QList<QDockWidget*> docks_;
    WorkspacePreset activePreset_ = WorkspacePreset::Default;
    WorkspacePreset previousPreset_ = WorkspacePreset::Default;
    QByteArray focusSnapshot_;
    bool inFocusMode_ = false;
};

}  // namespace librexpress::ui
