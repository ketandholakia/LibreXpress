#pragma once

#include <QAction>
#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QWidget;

namespace librexpress::ui {

namespace actions {

inline constexpr const char* kFileOpen = "file.open";
inline constexpr const char* kFileSave = "file.save";
inline constexpr const char* kFilePrint = "file.print";
inline constexpr const char* kFileExportForPrint = "file.exportForPrint";
inline constexpr const char* kFileStepRepeat = "file.stepRepeat";
inline constexpr const char* kFileImposition = "file.imposition";
inline constexpr const char* kFileGangLabels = "file.gangLabels";
inline constexpr const char* kFileWhitePlate = "file.whitePlate";
inline constexpr const char* kFileTrapping = "file.trapping";
inline constexpr const char* kFileCropPages = "file.cropPages";
inline constexpr const char* kFileClose = "file.close";
inline constexpr const char* kFileQuit = "file.quit";

inline constexpr const char* kViewFit = "view.fit";
inline constexpr const char* kViewFitWidth = "view.fitWidth";
inline constexpr const char* kViewActual = "view.actual";
inline constexpr const char* kViewZoomIn = "view.zoomIn";
inline constexpr const char* kViewZoomOut = "view.zoomOut";
inline constexpr const char* kViewBefore = "view.before";
inline constexpr const char* kViewAfter = "view.after";
inline constexpr const char* kViewLivePreview = "view.livePreview";
inline constexpr const char* kViewToggleBeforeAfter = "view.toggleBeforeAfter";
inline constexpr const char* kViewCmykProfile = "view.cmykProfile";
inline constexpr const char* kViewSimpleCmyk = "view.simpleCmyk";
inline constexpr const char* kViewHoverInspector = "view.hoverInspector";

inline constexpr const char* kViewCompare = "view.compare";
inline constexpr const char* kViewShowReference = "view.showReference";
inline constexpr const char* kViewPreviousDifference = "view.previousDifference";
inline constexpr const char* kViewNextDifference = "view.nextDifference";

inline constexpr const char* kViewThemeLight = "view.themeLight";
inline constexpr const char* kViewThemeDark = "view.themeDark";
inline constexpr const char* kViewThemeSystem = "view.themeSystem";

inline constexpr const char* kViewCanvasNeutral = "view.canvasNeutral";
inline constexpr const char* kViewCanvasDark = "view.canvasDark";
inline constexpr const char* kViewCanvasLight = "view.canvasLight";
inline constexpr const char* kViewCanvasWhite = "view.canvasWhite";
inline constexpr const char* kViewCanvasCustom = "view.canvasCustom";
inline constexpr const char* kViewCanvasTheme = "view.canvasTheme";

inline constexpr const char* kViewToolbarIconsOnly = "view.toolbarIconsOnly";
inline constexpr const char* kViewToolbarIconsAndText = "view.toolbarIconsAndText";
inline constexpr const char* kViewToolbarCompact = "view.toolbarCompact";

inline constexpr const char* kWorkspaceDefault = "workspace.default";
inline constexpr const char* kWorkspaceInspect = "workspace.inspect";
inline constexpr const char* kWorkspaceFixups = "workspace.fixups";
inline constexpr const char* kWorkspaceFocus = "workspace.focus";
inline constexpr const char* kWorkspaceRestorePrevious = "workspace.restorePrevious";
inline constexpr const char* kWorkspaceSaveLayout = "workspace.saveLayout";
inline constexpr const char* kWorkspaceRestoreLayout = "workspace.restoreLayout";
inline constexpr const char* kWorkspaceReset = "workspace.reset";

inline constexpr const char* kPanelsSeparations = "panels.separations";
inline constexpr const char* kPanelsObjects = "panels.objects";
inline constexpr const char* kPanelsPreflight = "panels.preflight";
inline constexpr const char* kPanelsFixups = "panels.fixups";
inline constexpr const char* kPanelsImages = "panels.images";
inline constexpr const char* kPanelsProperties = "panels.properties";
inline constexpr const char* kPanelsCompare = "panels.compare";
inline constexpr const char* kPanelsBarcodes = "panels.barcodes";
inline constexpr const char* kViewCanvasFocus = "view.canvasFocus";

inline constexpr const char* kHelpShortcuts = "help.shortcuts";

inline constexpr const char* kSelectSameFill = "select.sameFill";
inline constexpr const char* kSelectSameStroke = "select.sameStroke";
inline constexpr const char* kSelectClear = "select.clear";

inline constexpr const char* kEditReplaceColor = "edit.replaceColor";
inline constexpr const char* kEditConvertSpots = "edit.convertSpots";
inline constexpr const char* kEditAllowSpotToCmyk = "edit.allowSpotToCmyk";
inline constexpr const char* kEditTextToOutlines = "edit.textToOutlines";
inline constexpr const char* kEditSaveReplacements = "edit.saveReplacements";
inline constexpr const char* kEditSettings = "edit.settings";

inline constexpr const char* kPreflightEditProfile = "preflight.editProfile";

inline constexpr const char* kHelpAbout = "help.about";
inline constexpr const char* kHelpAboutQt = "help.aboutQt";

}  // namespace actions

struct ActionSpec {
    QString id;
    QString text;
    QString iconText;
    QString iconName;
    QKeySequence shortcut;
    QString toolTip;
    QString accessibleName;
    QString accessibleDescription;
    QString objectName;
    bool checkable = false;
    bool checked = false;
    bool enabled = true;
    bool keepLabelVisible = false;
};

/**
 * Centralized registry of application QActions shared across menus and toolbars.
 *
 * Guarantees unique action IDs, consistent icons/shortcuts/tooltips/accessibility
 * metadata, and single-source-of-truth QAction instances without absorbing PDF
 * processing or orchestration logic from MainWindow.
 */
class ActionRegistry : public QObject {
    Q_OBJECT
public:
    static constexpr const char* kPropActionId = "lxActionId";
    static constexpr const char* kPropAccessibleName = "lxAccessibleName";
    static constexpr const char* kPropAccessibleDescription = "lxAccessibleDescription";
    static constexpr const char* kPropKeepLabelVisible = "lxKeepLabelVisible";

    explicit ActionRegistry(QObject* parent = nullptr);

    /**
     * Registers a new QAction under `spec.id`. Returns nullptr if `spec.id` is empty
     * or already registered (duplicate IDs are rejected).
     */
    QAction* registerAction(const ActionSpec& spec);

    QAction* action(const QString& id) const;
    const ActionSpec* spec(const QString& id) const;
    bool contains(const QString& id) const;
    int count() const { return actions_.size(); }

    QStringList allIds() const { return order_; }
    QList<QAction*> allActions() const;

    /** Returns any non-empty keyboard shortcuts shared by more than one registered action. */
    QStringList conflictingShortcuts() const;

    /** Applies the action's registered accessible name/description to a widget (e.g. QToolButton). */
    static void applyAccessibility(QWidget* target, const QAction* action);

    /** Gives `widget` the tooltip "`text` (key)" and keeps the key up to date with `action`. */
    static void followShortcut(QWidget* widget, QAction* action, const QString& text);

private:
    QStringList order_;
    QHash<QString, QAction*> actions_;
    QHash<QString, ActionSpec> specs_;
};

}  // namespace librexpress::ui
