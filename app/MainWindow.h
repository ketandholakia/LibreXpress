#pragma once

#include <QDateTime>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QPointer>
#include <QPoint>
#include <QRectF>
#include <QPointF>
#include <QTimer>
#include <QString>

#include <QStringList>
#include <QTemporaryDir>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "BarcodeCheck.h"
#include "Cancellation.h"
#include "ColorReplace.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "ObjectProperties.h"
#include "PdfSeparationEngine.h"
#include "PlateCompositor.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "PageBoxes.h"
#include "TextOutline.h"
#include "Fixups.h"
#include "InkMerge.h"
#include "PageView.h"
#include "PdfCompare.h"
#include "ui/panels/FixupsPanel.h"
#include "ui/panels/ObjectsPanel.h"
#include "ui/panels/OverlaysSection.h"
#include "ui/panels/PreflightPanel.h"
#include "ui/panels/SeparationsPanel.h"
#include "ui/widgets/HoverInfoCard.h"
#include "ui/widgets/ToolbarGroup.h"
#include "ui/workspace/WorkspaceManager.h"

class CompareReferenceView;
class ImageInventoryController;
class PrintJob;
class QPrinter;
namespace librexpress::ui {
class ImagesPanel;
class ExportForPrintDialog;
}
class QAction;
class QCheckBox;
class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;
class QTabWidget;

namespace librexpress::ui {
class ActionRegistry;
class BarcodePanel;
class ComparePanel;
class OverlaysSection;
class SegmentedControl;
class SeparationsPanel;
class StatusInfoBar;
class ObjectPropertiesPanel;
}  // namespace librexpress::ui

namespace pdffix {
struct PdfxResult;
}

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    /** `from`: take over that window's panel layout instead of the saved one; see createWindow(). */
    /** Told each startup step just before it runs, with how far along startup is (percent). */
    using StartupProgress = std::function<void(const QString& step, int percent)>;
    explicit MainWindow(const MainWindow* from = nullptr, const StartupProgress& progress = {});
    ~MainWindow() override;

    /**
     * Makes a window that deletes itself once closed. It starts with the settings of `from`
     * (preflight profile, display profile, panel layout and so on) when that is given.
     */
    static MainWindow* createWindow(const MainWindow* from = nullptr,
                                    const StartupProgress& progress = {});
    /** Every window that has not been closed, oldest first. */
    static QList<MainWindow*> openWindows();
    /** Ends what closed windows still have running and deletes every window; for main(). */
    static void deleteAllWindows();

    /**
     * Opens each PDF in a window of its own: an empty window first, otherwise a new one. A file
     * that is already open comes to the front, and is read again if it changed on disk.
     */
    void openFiles(const QStringList& paths);

    /** Opens a PDF in this window, replacing the one it shows. */
    void openPath(const QString& path);

    const librexpress::ui::ActionRegistry* actionRegistry() const { return actionRegistry_; }
    librexpress::ui::WorkspaceManager* workspaceManager() const { return workspaceManager_; }
    librexpress::ui::ToolbarDisplayMode toolbarDisplayMode() const { return toolbarMode_; }
    void setToolbarDisplayMode(librexpress::ui::ToolbarDisplayMode mode, bool persist = true);
    void ensureWorkspaceAccessible();

    // Read-only state views used by the regression tests.
    int selectedCountForTest() const { return static_cast<int>(selected_.size()); }
    int findingsCountForTest() const { return static_cast<int>(findings_.size()); }
    PageView* pageViewForTest() const { return view_; }
    librexpress::ui::ObjectPropertiesPanel* objectPropertiesPanelForTest() const { return propertiesPanel_; }
    /** Test-only deterministic selection mutation through the production selection path. */
    void selectObjectIdsForTest(const std::vector<int>& ids) {
        selected_ = ids;
        primary_ = ids.empty() ? -1 : ids.back();
        updateSelectionUi();
    }
    const pdffix::PageObjects& objectsForTest() const { return objects_; }
    librexpress::ui::ImagesPanel* imagesPanelForTest() const { return imagesPanel_; }
    ImageInventoryController* imageInventoryControllerForTest() const { return imageInventoryController_; }
    int currentPageIndexForTest() const { return pageIndex_; }
    bool engineBusyForTest() const { return busy_; }
    const pdffix::PlacementLocator& activeImageLocatorForTest() const { return activeImageLocator_; }
    void setPreviewViewForTest(bool after) { setPreviewView(after); }
    void setRenderUsageForTest(pdffix::RenderUsage usage) { setRenderUsage(usage); }
    pdffix::RenderUsage renderUsageForTest() const { return viewerUsage_; }
    librexpress::ui::SegmentedControl* usageSegmentForTest() const { return usageSegment_; }

    bool printingForTest() const { return printJob_ != nullptr; }
    /** File > Print... after its dialog: prints the pages chosen in `printer`. */
    void startPrinting(std::unique_ptr<QPrinter> printer);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    bool firstShowDone_ = false;

private slots:
    void chooseFile();
    void exportForPrint();
    void printDocument();
    void onHoverPoint(const QPointF& imagePos);
    void onRenderFinished();
    void recomposite(bool resetView = false);
    pdffix::CompositeOptions compositeOptions() const;
    void onClickedPoint(const QPointF& imagePos, Qt::KeyboardModifiers modifiers);

    void scheduleDetail();
    void startDetailRender();
    void onDetailFinished();
    void clearDetail();
    void updateZoomLabel();
    double basePxPerPt() const;
    void selectSame(pdffix::ColorRole role);
    void clearSelection();
    void onColorActivatedIndex(int colorIndex);
    void showColorsContextMenuAt(int colorIndex, const QPoint& globalPos);
    void replaceReferenceColor();
    void convertAllSpotsToCmyk();
    void removeSelectedRule();
    void clearRules();
    void saveWithReplacements();
    void previewDocumentFixups();
    void saveDocumentFixups();
    void previewBleedInViewer();
    pdffix::FixupSelection currentFixupSelection(bool* valid = nullptr);
    void updateFixupReport(const pdffix::FixupReport& report);
    void updateBleedAmountLabel();
    void onReplaceFinished();
    void schedulePreview();
    void startPreview(bool switchToAfter);
    void onPreviewFinished();
    void finishPreviewSwap();
    void setPreviewView(bool after);
    void setRenderUsage(pdffix::RenderUsage usage);
    void convertTextToOutlines();
    void onOutlineFinished();

private:
    friend struct QualityQr1TestAccess;
    friend struct QualityQr7TestAccess;
    friend struct MultiWindowTestAccess;
    friend struct InPlaceSaveTestAccess;

    // --- one window per PDF (MainWindowDocuments.cpp) -----------------------------
    static bool canOpen(const QString& path, std::string* error);
    /** `keepPage` >= 0 stays on that page and keeps the zoom: the same document after a save. */
    void loadPath(const QString& path, int keepPage = -1);
    void registerWindow();
    void unregisterWindow();
    friend struct BarcodeTestAccess;
    friend struct CompareTestAccess;
    void inheritFrom(const MainWindow& from);
    void adoptCmykDisplay(const MainWindow& from);
    void shareCmykDisplay();
    bool fileChangedOnDisk() const;
    void bringToFront();
    void rebuildWindowMenu();
    void quitApplication();
    void saveWindowSettings();
    void stopBackgroundWork();
    bool backgroundWorkRunning() const;
    QMenu* windowMenu_ = nullptr;
    bool managed_ = false;  // made by createWindow(): deletes itself after closing
    bool closing_ = false;
    qint64 openedSize_ = -1;
    QDateTime openedModified_;

    // --- saving into the open file (MainWindowSave.cpp) ----------------------------
    struct InPlaceResult {
        bool ok = false;
        bool nothingChanged = false;
        std::string error;
        QString staged;    // the finished PDF, inside the temporary folder
        QString notes;     // shown after the save
        QString question;  // asked before the original is replaced
        std::optional<pdffix::FixupReport> fixups;
    };
    struct InPlaceJob {
        QStringList changes;  // what the confirmation lists
        bool savesRules = false;
        bool savesFixups = false;
        /** Worker thread: writes the new PDF into the folder without touching the original. */
        std::function<InPlaceResult(const std::string& input, const QString& folder,
                                    const pdffix::CancellationToken& cancel)> write;
    };
    /** The ticked fix-ups that the open file does not have yet. */
    pdffix::FixupSelection pendingFixupSelection(bool* valid = nullptr);
    void saveInPlace();
    void startInPlaceSave(InPlaceJob job);
    void onInPlaceWritten();
    void finishInPlaceSave();
    void endInPlaceSave();
    InPlaceJob inPlaceJob_;
    InPlaceResult inPlaceResult_;
    QFutureWatcher<InPlaceResult> inPlaceWatcher_;
    std::unique_ptr<QTemporaryDir> inPlaceFolder_;
    bool inPlaceSaving_ = false;

    // --- printing (MainWindowPrint.cpp) ----------------------------------------------
    /** False, with a message, while the shown version cannot be printed. */
    bool readyToPrint();
    PrintJob* printJob_ = nullptr;  // child of this window; set while a job runs

    bool fixupsSaved_ = false;  // the ticked fix-ups are already in the open file

    /** The backup that holds the open file as it was before it was first saved in place; "" without one. */
    QString knownOriginal() const;

    // --- comparing with a reference PDF (MainWindowCompare.cpp) ---------------------
    struct CompareResult {
        bool ok = false;
        std::string error;
        pdffix::PdfCompareReport report;
    };
    void createCompareActions(QMenu* viewMenu);
    void bindShortcuts();
    void followShortcutsInWidgets();
    QString previewBannerText() const;
    void connectComparePanel();
    void showComparePanel();
    /** Asks for the reference and compares. */
    void chooseReference();
    void startComparison(const QString& reference);
    void onCompareFinished();
    void closeComparison();
    /** The open PDF was saved or read again: the result stays, marked as out of date. */
    void markComparisonStale();
    /** Lets go of `path` in every window, so that Windows can replace the file. */
    static void releaseComparedFile(const QString& path);
    void showReference(bool on);
    /** True, with a message, while the canvas shows the reference: nothing may be edited then. */
    bool referenceInTheWay();
    /** Brings the reference canvas, outlines, labels and actions in line with the shown page. */
    void syncComparison();
    void stepDifference(int direction);
    void goToDifference(int page, int area);
    void showCurrentDifference();
    QList<PageView::OverlayRect> compareOverlays() const;
    librexpress::ui::ComparePanel* comparePanel_ = nullptr;
    CompareReferenceView* referenceView_ = nullptr;
    QLabel* compareLabel_ = nullptr;
    QAction* compareAction_ = nullptr;
    QAction* showReferenceAction_ = nullptr;
    QAction* previousDifferenceAction_ = nullptr;
    QAction* nextDifferenceAction_ = nullptr;
    QAction* panelCompareAction_ = nullptr;
    QFutureWatcher<CompareResult> compareWatcher_;
    pdffix::CancellationSource compareCancel_;
    std::shared_ptr<std::atomic<double>> compareProgress_;
    QTimer compareProgressTimer_;
    bool comparing_ = false;
    bool compareDiscard_ = false;  // the running comparison is no longer wanted
    bool compareStale_ = false;
    QString referencePath_;
    std::optional<pdffix::PdfCompareReport> compareReport_;
    int comparePage_ = -1;  // position in the report
    int compareArea_ = -1;
    bool pendingDifferenceZoom_ = false;  // once the page has been rendered

    // --- barcodes of the page on screen (MainWindowBarcodes.cpp) --------------------
    struct BarcodeResult {
        int run = 0;
        bool ok = false;
        std::string error;
        pdffix::BarcodeReport report;
    };
    /** The file and page that a result belongs to. */
    struct BarcodePage {
        QString path;
        int page = -1;
        bool operator==(const BarcodePage& other) const { return path == other.path && page == other.page; }
    };
    void connectBarcodePanel();
    /** False, with a message, while the page on screen cannot be checked. */
    bool canCheckBarcodes();
    BarcodePage barcodePageOnScreen() const;
    /** `imageArea` in pixels of the page image; null = the whole page. */
    void startBarcodeCheck(const QRectF& imageArea);
    void onBarcodesFinished();
    /** Waits until the check has let go of its file. */
    void stopBarcodeCheck();
    /** Drops the result and ends a running check. */
    void clearBarcodes();
    /** The same, if the result belongs to another page than the one on screen. */
    void syncBarcodes();
    void showCurrentBarcode();
    static QRectF barcodeBox(const pdffix::FoundBarcode& code);
    QList<PageView::OverlayRect> barcodeOverlays() const;
    librexpress::ui::BarcodePanel* barcodePanel_ = nullptr;
    QAction* panelBarcodesAction_ = nullptr;
    QFutureWatcher<BarcodeResult> barcodeWatcher_;
    pdffix::CancellationSource barcodeCancel_;
    std::shared_ptr<std::atomic<double>> barcodeProgress_;
    QTimer barcodeProgressTimer_;
    bool checkingBarcodes_ = false;
    int barcodeRun_ = 0;
    BarcodePage barcodePage_;
    QRectF barcodeArea_;  // points; null = the whole page
    QString barcodeSearched_;
    std::vector<pdffix::FoundBarcode> barcodeCodes_;

    // Sharper re-render of the visible region while zoomed in.
    struct DetailResult {
        bool ok = false;
        std::string error;
        int pageIndex = -1;
        pdffix::RenderUsage usage = pdffix::RenderUsage::View;
        QRectF regionPt;  // region rendered, page points from the crop box's top-left
        pdffix::PageSeparation page;
    };

    struct RenderResult {
        bool ok = false;
        std::string error;
        int pageIndex = 0;
        pdffix::PropertyContext propertyContext;
        pdffix::PageSeparation page;
        bool objectsOk = false;
        std::string objectsError;
        pdffix::PageObjects objects;
        bool geometryOk = false;
        pdffix::PageGeometry geometry;
        // Image observations at the detail level the ACTIVE profile's image rules require
        // (decision D2 production wiring; see requiredImageDetail).
        pdffix::PageImageScan images;
        pdffix::ImageDetail detail = pdffix::ImageDetail::None;
        std::vector<std::string> visibilityWarnings;
    };

    void buildUi();
    void renderCurrentPage();
    void rebuildChannelTree();
    void applyInkRowsToPanel();
    void onPanelVisibilityToggled(int row, bool visible);
    void onPanelSoloToggled(int row, bool solo);
    void onPanelShowAll();
    void onPanelHideAll();
    void setReadout(const QString& text);
    static QString positionReadout(const QPointF& positionPt);
    static QString inkReadout(const pdffix::PageSeparation& page, const pdffix::InkSample& sample);
    void showStatusMessage(const QString& text, int timeoutMs = 0);
    void clearStatusMessage();
    void rebuildColorTable();
    void runPreflightChecks();
    // Ink coverage of the shown page, measured in the background exactly like the all-pages check.
    struct InkResult {
        pdffix::PropertyContext key;
        pdffix::TacMeasurement tac;
        std::string error;
        bool cancelled = false;
    };
    static bool inkCoverageEnabled(const pdffix::PreflightProfile& profile);
    pdffix::PropertyContext shownPageInkKey() const;
    void startInkMeasurement();
    /** Asks a running measurement to stop; `wait` also blocks until it has left the engine. */
    void cancelInkMeasurement(bool wait);
    void cancelPreviewInkMeasurement();
    void onInkMeasured();
    /** Findings of the shown page for a report; says so when the ink measurement is unfinished. */
    std::vector<pdffix::PreflightFinding> currentPageReportFindings() const;
    /** Least expensive scan detail supplying every image rule the profile has enabled. */
    static pdffix::ImageDetail requiredImageDetail(const pdffix::PreflightProfile& profile);
    void startImageScan();
    void syncImagesThresholds();
    pdffix::DocumentVersion activeDocumentVersion() const;
    void activateImagePlacement(int pageIndex, int paintOrdinal, bool zoomToImage);
    void applyImageLocator(const pdffix::PlacementLocator& locator, bool zoomToImage);
    void updateImageHighlight();
    const pdffix::ImageObservation* findObservationForObject(int pageIndex, int objectId) const;
    QPolygonF observationHighlightPolygon(const pdffix::ImageObservation* obs,
                                          const pdffix::PageObject* fallbackObj,
                                          bool* approximateOut) const;
    bool haveDocument() const;
    /** Enables or disables the commands and controls that act on the open PDF. */
    void setDocumentActionsEnabled(bool enabled);
    pdffix::PreflightLimits currentLimits() const;
    void onFindingActivatedIndex(int findingIndex);
    void copyReport();
    void startDocumentCheck();
    void startPdfxCheck();
    void showPdfxResult(const pdffix::PdfxResult& result);
    void onDocumentCheckFinished();
    void showDocumentReport();
    void onDocFindingActivated(QTreeWidgetItem* item);
    void copyDocumentReport();
    void exportReport();
    void selectProfile(int index);
    void loadProfileFromFile();
    void saveProfileAs();
    void editProfile();
    void applyProfileToControls();
    void refreshOverlays();
    void editPageBoxes();
    void editPageBoxesRequested();
    /** File > Crop Pages... (MainWindowCropPages.cpp). */
    void cropPages();
    void cropPagesRequested();
    void refreshRuleList();
    /** Asks which ink receives the artwork of `ink` and adds the merge to the pending changes. */
    void mergeInk(const QString& ink);
    /** File > Step and repeat (MainWindowStepRepeat.cpp). */
    void stepAndRepeat();
    /** File > Imposition (MainWindowImposition.cpp). */
    void imposition();
    void gangLabels();
    /** File > White plate (MainWindowWhitePlate.cpp). */
    void whitePlate();
    /** File > Trapping (MainWindowTrapping.cpp). */
    void trapping();
    static bool applyPendingMerges(const pdffix::InkMergeRequest& merges, const std::string& input,
                                   const std::string& output, const pdffix::pexport::FileStat* stamp,
                                   const pdffix::CancellationToken& cancel, QStringList* notes, std::string* error);
    /** Colour replacements or ink merges that are not in the open PDF yet. */
    bool hasPendingColourChanges() const { return !rules_.empty() || !inkMerges_.sourceToTarget.empty(); }
    /** Which replaced spots are still in the result, and where; empty when none are. */
    static QString spotsLeftNote(const pdffix::ReplaceStats& stats);
    void addRule(const pdffix::ReplaceRule& rule);
    void showReplacementEditor(const pdffix::ColorUsage* paletteSample = nullptr);
    void addConvertRuleFor(const pdffix::ObjColor& source);
    void updateSelectionUi();
    void updateObjectProperties();
    pdffix::PropertyContext currentPropertyContext() const;
    /** Updates the hover outline and "Under cursor" panel; returns the hit object index or -1. */
    int updateHoverObject(const QPointF& imagePos);
    static librexpress::ui::HoverCardContent hoverCardFor(const pdffix::PageObject& object);
    QRectF objectImageRect(const pdffix::PageObject& object) const;
    float toleranceFraction() const;

    // --- CMYK display profile (soft proof of the process plates) ----------------
    void loadCmykDisplayProfile(const QString& path, bool report);
    void chooseCmykProfile();
    void useSimpleCmykDisplay(bool simple);
    void updateCmykLabel();
    void syncThemeMenuChecks();
    void syncCanvasMenuChecks();
    void syncToolbarModeMenuChecks();
    void syncWorkspaceMenuChecks();
    void syncPanelActions();
    void chooseCustomCanvasColor();
    void restyleSeverityItems();
    std::shared_ptr<const pdffix::CmykDisplayTransform> cmykDisplay_;
    QString cmykProfilePath_;
    librexpress::ui::ActionRegistry* actionRegistry_ = nullptr;
    QToolBar* mainToolBar_ = nullptr;
    QMenu* panelsMenu_ = nullptr;
    QMenu* toolbarModeMenu_ = nullptr;
    QList<librexpress::ui::ToolbarGroup*> toolbarGroups_;
    librexpress::ui::SegmentedControl* compareSegment_ = nullptr;
    librexpress::ui::SegmentedControl* usageSegment_ = nullptr;
    pdffix::RenderUsage viewerUsage_ = pdffix::RenderUsage::View;
    std::vector<std::string> visibilityWarnings_;
    librexpress::ui::ToolbarDisplayMode toolbarMode_ = librexpress::ui::ToolbarDisplayMode::IconsAndText;
    QAction* simpleCmykAction_ = nullptr;
    QAction* hoverInspectorAction_ = nullptr;
    QAction* themeLightAction_ = nullptr;
    QAction* themeDarkAction_ = nullptr;
    QAction* themeSystemAction_ = nullptr;
    QAction* canvasNeutralAction_ = nullptr;
    QAction* canvasDarkAction_ = nullptr;
    QAction* canvasLightAction_ = nullptr;
    QAction* canvasWhiteAction_ = nullptr;
    QAction* canvasCustomAction_ = nullptr;
    QAction* canvasThemeAction_ = nullptr;
    QAction* toolbarIconsOnlyAction_ = nullptr;
    QAction* toolbarIconsAndTextAction_ = nullptr;
    QAction* toolbarCompactAction_ = nullptr;
    QAction* editProfileAction_ = nullptr;
    QAction* workspaceDefaultAction_ = nullptr;
    QAction* workspaceInspectAction_ = nullptr;
    QAction* workspaceFixupsAction_ = nullptr;
    QAction* workspaceFocusAction_ = nullptr;
    QAction* workspaceRestorePrevAction_ = nullptr;
    QAction* workspaceSaveLayoutAction_ = nullptr;
    QAction* workspaceRestoreLayoutAction_ = nullptr;
    QAction* workspaceResetAction_ = nullptr;
    QAction* panelSeparationsAction_ = nullptr;
    QAction* panelObjectsAction_ = nullptr;
    QAction* panelPreflightAction_ = nullptr;
    QAction* panelFixupsAction_ = nullptr;
    QAction* panelImagesAction_ = nullptr;
    QAction* panelPropertiesAction_ = nullptr;
    librexpress::ui::ImagesPanel* imagesPanel_ = nullptr;
    bool imagesWholeDocumentScope_ = false;
    QAction* canvasFocusAction_ = nullptr;
    QAction* shortcutsHelpAction_ = nullptr;
    QPointer<librexpress::ui::ExportForPrintDialog> exportDialog_;
    QList<QAction*> panelToggleActions_;

    // --- live preview of pending edits ------------------------------------------
    // The original file and engine_ are never touched. Pending rules / fix-ups are applied
    // to temporary PDFs in a background thread; previewEngine_ renders the result.
    struct PreviewResult {
        bool ok = false;
        std::string error;
        QString path;          // final temporary PDF ("" when nothing was pending)
        uint64_t generation = 0;
        QStringList stageFiles;  // every temporary file this job created
        QString summary;
    };
    void closePreviewEngineSafely();
    void onFixupTaskFinished();
    bool hasPendingChanges() const;
    pdffix::PdfSeparationEngine* activeEngine();
    void resetPreviewState();
    void updateViewTitle();
    void removePreviewFile(const QString& path);
    std::unique_ptr<QTemporaryDir> previewDir_;  // declared before previewEngine_: outlives it
    pdffix::PdfSeparationEngine previewEngine_;
    QFutureWatcher<PreviewResult> previewWatcher_;
    pdffix::CancellationSource previewCancel_;
    QTimer previewTimer_;
    QTimer previewSwapTimer_;
    PreviewResult pendingSwap_;
    bool haveSwap_ = false;
    bool pendingPreviewClose_ = false;
    bool previewRunning_ = false;
    bool previewDirty_ = false;
    bool previewWantSwitch_ = false;
    bool previewStale_ = false;
    bool previewLoaded_ = false;
    bool showingPreview_ = false;
    uint64_t previewGeneration_ = 0;
    uint64_t runningPreviewGeneration_ = 0;
    int previewCounter_ = 0;
    std::uint64_t previewRevision_ = 0;
    QString previewPath_;
    QAction* beforeAction_ = nullptr;
    QAction* afterAction_ = nullptr;
    QAction* liveAction_ = nullptr;

    // Phase 7.4: document-wide image inventory foundation (the Images dock arrives in 7.6).
    // The generation counter makes every inventory result of a replaced/closed document stale at
    // the acceptance boundary; the controller owns the request/cancel/worker pattern.
    pdffix::GenerationCounter inventoryGeneration_;
    ImageInventoryController* imageInventoryController_ = nullptr;

    // The engine serialises its own calls, but a render holds its lock for the whole
    // rasterisation, so the UI never calls it while `busy_` is true.
    pdffix::PdfSeparationEngine engine_;
    pdffix::PageSeparation page_;
    std::vector<pdffix::PlateState> states_;
    bool havePage_ = false;

    // Object model of the current page (page points) and the user's selection.
    pdffix::PageObjects objects_;
    // Image observations of the CURRENT page at `observationDetail_` (Phase 7.5 closure: the
    // current-page preflight evaluates the same worst-direction semantics as the all-pages run).
    pdffix::PageImageScan pageImages_;
    pdffix::ImageDetail observationDetail_ = pdffix::ImageDetail::None;
    pdffix::PageGeometry geometry_;
    bool haveGeometry_ = false;
    std::vector<pdffix::ColorUsage> colorTable_;
    std::vector<pdffix::PreflightFinding> findings_;
    pdffix::PreflightProfile activeProfile_ = pdffix::labelFlexoProfile();
    QString activeProfilePath_;
    bool syncingProfileControls_ = false;
    std::vector<int> selected_;
    librexpress::ui::ObjectPropertiesPanel* propertiesPanel_ = nullptr;
    pdffix::PropertyContext propertyContext_;
    std::uint64_t scannerRevision_ = 0;
    int primary_ = -1;  // object whose colours "select same ..." uses
    int pageIndex_ = 0;
    int pageCount_ = 0;
    QString planeSignature_;
    QString currentPath_;

    bool busy_ = false;
    // True only for a full-page object-scan render. Detail renders and document
    // checks also set busy_, but do not invalidate the current scan summary.
    bool objectScanBusy_ = false;
    bool pendingRender_ = false;
    bool pendingResetView_ = false;
    bool updatingTree_ = false;

    struct ReplaceResult {
        bool ok = false;
        std::string error;
        pdffix::ReplaceStats stats;
        QString outPath;
        QStringList merges;  // the ink merges in the file, and their warnings
        bool replaced = true;  // colour rules ran
    };

    QFutureWatcher<RenderResult> watcher_;
    QFutureWatcher<ReplaceResult> replaceWatcher_;
    struct OutlineResult {
        bool ok = false;
        std::string error;
        pdffix::TextOutlineStats stats;
        QString outPath;
    };
    QFutureWatcher<OutlineResult> outlineWatcher_;
    QFutureWatcher<DetailResult> detailWatcher_;
    QTimer detailTimer_;
    bool detailBusy_ = false;      // a detail render is running (busy_ is also set)
    bool detailActive_ = false;    // detailPage_ holds a valid raster for detailPageIndex_
    int detailPageIndex_ = -1;
    QRectF detailRegionPt_;
    pdffix::PageSeparation detailPage_;
    double zoomPercent_ = 100.0;
    QFutureWatcher<InkResult> inkWatcher_;
    std::atomic<bool> inkCancel_{false};
    pdffix::PropertyContext inkRunningKey_;
    bool inkBusy_ = false;          // a measurement is running; does not set busy_
    bool inkRestart_ = false;       // measure the shown page when the running one has stopped
    bool inkPending_ = false;       // the shown findings use the displayed raster until it is done
    bool inkRefreshDeferred_ = false;  // finished during an all-pages check
    bool haveInk_ = false;
    InkResult ink_;
    QFutureWatcher<std::vector<pdffix::PageReport>> docWatcher_;
    std::atomic<bool> docCancel_{false};
    bool docBusy_ = false;
    bool docCancelled_ = false;
    int docReportPageCount_ = 0;
    pdffix::DocumentGeneration docReportGeneration_ = 0;
    std::vector<pdffix::PageReport> docReports_;
    QDialog* docDialog_ = nullptr;
    QTreeWidget* docTree_ = nullptr;
    QLabel* docSummary_ = nullptr;
    // Selection to apply once the render of `pendingSelectPage_` arrives.
    int pendingSelectPage_ = -1;
    std::vector<int> pendingSelect_;
    pdffix::PlacementLocator activeImageLocator_;
    pdffix::PlacementLocator pendingImageLocator_;
    bool pendingImageZoom_ = false;
    int pendingCanvasSyncObjectId_ = -1;
    bool syncingImagePanel_ = false;
    struct FixupTaskResult {
        enum class Kind { PreviewFixups, SaveFixups, WriteBoxes };
        Kind kind = Kind::PreviewFixups;
        bool ok = false;
        std::string error;
        pdffix::FixupReport report;
        QString outPath;
    };
    QFutureWatcher<FixupTaskResult> fixupWatcher_;
    bool fixupBusy_ = false;
    bool replaceBusy_ = false;
    std::vector<pdffix::ReplaceRule> rules_;
    pdffix::InkMergeRequest inkMerges_;  // pending, applied after rules_ and before the fix-ups
    uint64_t replacementRuleRevision_ = 0;
    std::optional<pdffix::pexport::FileStat> replacementSource_;
    pdffix::CancellationSource replaceCancel_;
    QPointer<QDialog> replaceProgress_;
    // File > Crop Pages... writing a new file (fixupWatcher_ path); cancelled from its progress dialog.
    pdffix::CancellationSource cropCancel_;
    QPointer<QDialog> cropProgress_;

    PageView* view_ = nullptr;
    librexpress::ui::SeparationsPanel* separationsPanel_ = nullptr;
    librexpress::ui::OverlaysSection* overlays_ = nullptr;
    QSpinBox* pageSpin_ = nullptr;
    QLabel* pageCountLabel_ = nullptr;
    QComboBox* resolutionCombo_ = nullptr;
    QComboBox* profileCombo_ = nullptr;
    librexpress::ui::PreflightPanel* preflightPanel_ = nullptr;
    librexpress::ui::StatusInfoBar* statusInfoBar_ = nullptr;
    librexpress::ui::ObjectsPanel* objectsPanel_ = nullptr;
    librexpress::ui::FixupsPanel* fixupsPanel_ = nullptr;
    librexpress::ui::WorkspaceManager* workspaceManager_ = nullptr;
    QList<QDockWidget*> toolDocks_;
    // Overlay toggles owned by OverlaysSection; non-owning mirrors used by refreshOverlays().
    QCheckBox* boxChecks_[5] = {};
    QCheckBox* safeCheck_ = nullptr;
    QCheckBox* dielineCheck_ = nullptr;
    QCheckBox* wireframeCheck_ = nullptr;
};
