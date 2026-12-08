#pragma once

#include <QFutureWatcher>
#include <QMainWindow>
#include <QPoint>
#include <QRectF>
#include <QPointF>
#include <QTimer>
#include <QString>

#include <atomic>
#include <string>
#include <vector>

#include "ColorReplace.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "PlateCompositor.h"
#include "Preflight.h"
#include "PreflightProfile.h"
#include "PageBoxes.h"
#include "TextOutline.h"
#include "Fixups.h"

class PageView;
class QCheckBox;
class QComboBox;
class QDialog;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;
class QTabWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    /** Opens a PDF and renders its first page. Safe to call from main(). */
    void openPath(const QString& path);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void chooseFile();
    void onHoverPoint(const QPointF& imagePos);
    void onChannelItemChanged(QTreeWidgetItem* item, int column);
    void onRenderFinished();
    void recomposite(bool resetView = false);
    void onClickedPoint(const QPointF& imagePos, Qt::KeyboardModifiers modifiers);

    void scheduleDetail();
    void startDetailRender();
    void onDetailFinished();
    void clearDetail();
    void updateZoomLabel();
    double basePxPerPt() const;
    void selectSame(pdffix::ColorRole role);
    void clearSelection();
    void onColorActivated(QTreeWidgetItem* item, int column);
    void showColorsContextMenu(const QPoint& pos);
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
    void convertTextToOutlines();
    void onOutlineFinished();

private:
    // Sharper re-render of the visible region while zoomed in.
    struct DetailResult {
        bool ok = false;
        std::string error;
        int pageIndex = -1;
        QRectF regionPt;  // region rendered, page points from the crop box's top-left
        pdffix::PageSeparation page;
    };

    struct RenderResult {
        bool ok = false;
        std::string error;
        int pageIndex = 0;
        pdffix::PageSeparation page;
        bool objectsOk = false;
        std::string objectsError;
        pdffix::PageObjects objects;
        bool geometryOk = false;
        pdffix::PageGeometry geometry;
    };

    void buildUi();
    void renderCurrentPage();
    void rebuildChannelTree();
    void readStatesFromTree();
    void setReadout(const QString& text);
    void rebuildColorTable();
    void runPreflightChecks();
    pdffix::PreflightLimits currentLimits() const;
    void onFindingActivated(QTreeWidgetItem* item);
    void copyReport();
    void startDocumentCheck();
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
    void refreshRuleList();
    void addRule(const pdffix::ReplaceRule& rule);
    void addReplaceRuleFor(const pdffix::ObjColor& source);
    void addConvertRuleFor(const pdffix::ObjColor& source);
    bool askCmykTarget(const pdffix::ObjColor& source, float cmykOut[4]);
    void updateSelectionUi();
    void updateHoverObject(const QPointF& imagePos);
    QRectF objectImageRect(const pdffix::PageObject& object) const;
    float toleranceFraction() const;

    // The engine serialises its own calls, but a render holds its lock for the whole
    // rasterisation, so the UI never calls it while `busy_` is true.
    pdffix::PdfSeparationEngine engine_;
    pdffix::PageSeparation page_;
    std::vector<pdffix::PlateState> states_;
    bool havePage_ = false;

    // Object model of the current page (page points) and the user's selection.
    pdffix::PageObjects objects_;
    pdffix::PageGeometry geometry_;
    bool haveGeometry_ = false;
    std::vector<pdffix::ColorUsage> colorTable_;
    std::vector<pdffix::PreflightFinding> findings_;
    pdffix::PreflightProfile activeProfile_ = pdffix::labelFlexoProfile();
    QString activeProfilePath_;
    bool syncingProfileControls_ = false;
    std::vector<int> selected_;
    int primary_ = -1;  // object whose colours "select same ..." uses
    int pageIndex_ = 0;
    int pageCount_ = 0;
    QString planeSignature_;
    QString currentPath_;

    bool busy_ = false;
    bool pendingRender_ = false;
    bool pendingResetView_ = false;
    bool updatingTree_ = false;

    struct ReplaceResult {
        bool ok = false;
        std::string error;
        pdffix::ReplaceStats stats;
        QString outPath;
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
    QFutureWatcher<std::vector<pdffix::PageReport>> docWatcher_;
    std::atomic<bool> docCancel_{false};
    bool docBusy_ = false;
    std::vector<pdffix::PageReport> docReports_;
    QDialog* docDialog_ = nullptr;
    QTreeWidget* docTree_ = nullptr;
    QLabel* docSummary_ = nullptr;
    // Selection to apply once the render of `pendingSelectPage_` arrives.
    int pendingSelectPage_ = -1;
    std::vector<int> pendingSelect_;
    bool replaceBusy_ = false;
    std::vector<pdffix::ReplaceRule> rules_;

    PageView* view_ = nullptr;
    QTreeWidget* channels_ = nullptr;
    QSpinBox* pageSpin_ = nullptr;
    QLabel* pageCountLabel_ = nullptr;
    QComboBox* resolutionCombo_ = nullptr;
    QComboBox* profileCombo_ = nullptr;
    QCheckBox* tacCheck_ = nullptr;
    QDoubleSpinBox* tacSpin_ = nullptr;
    QDoubleSpinBox* lineSpin_ = nullptr;
    QSpinBox* ppiSpin_ = nullptr;
    QCheckBox* rgbCheck_ = nullptr;
    QDoubleSpinBox* bleedSpin_ = nullptr;
    QLabel* summaryLabel_ = nullptr;
    QTreeWidget* findingsTree_ = nullptr;
    QLabel* readout_ = nullptr;
    QLabel* zoomLabel_ = nullptr;
    QLabel* infoLabel_ = nullptr;
    QLabel* hoverInfo_ = nullptr;
    QPlainTextEdit* selectionInfo_ = nullptr;
    QTreeWidget* colorsTree_ = nullptr;
    QDoubleSpinBox* toleranceSpin_ = nullptr;
    QListWidget* rulesList_ = nullptr;
    QCheckBox* allPagesCheck_ = nullptr;
    QCheckBox* fixHairlines_ = nullptr;
    QCheckBox* fixBlackText_ = nullptr;
    QCheckBox* fixDielines_ = nullptr;
    QCheckBox* fixSpots_ = nullptr;
    QCheckBox* fixBleed_ = nullptr;
    QComboBox* bleedModeCombo_ = nullptr;
    QLabel* bleedAmountLabel_ = nullptr;
    QPlainTextEdit* spotMappingEdit_ = nullptr;
    QPlainTextEdit* fixupReportEdit_ = nullptr;
    QPushButton* editProfileButton_ = nullptr;
    QTabWidget* leftTabs_ = nullptr;
    QCheckBox* boxChecks_[5] = {};
    QCheckBox* safeCheck_ = nullptr;
    QCheckBox* dielineCheck_ = nullptr;
    QCheckBox* wireframeCheck_ = nullptr;
};
