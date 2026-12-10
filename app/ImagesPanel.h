// Phase 7.6: the professional Images dock panel (presentation only).
//
// Follows the established panel conventions (typed data in, intent signals out, no MuPDF or
// preflight logic). The source of truth is the accepted Phase 7.4 inventory result consumed
// through ImagesInventoryModel; the proxy adds filtering and numeric sorting without ever
// modifying the inventory.
//
// Scope semantics (documented; plan section 17 of the handover):
//   Current page  one scan of the visible page; replaced on page change only when the user
//                 requests it again (no implicit rescans).
//   All pages     one document scan; superseded requests never surface.
// The panel inspects the ORIGINAL document (engine_). When Before/After preview is showing, the
// panel keeps describing the original PDF and says so — full preview-version routing is 7.7.
//
// Resolution status is a THRESHOLD comparison against the active profile (labelled "Resolution"),
// not a preflight verdict: no row implies the document passes preflight.
#pragma once

#include <QSortFilterProxyModel>
#include <QString>
#include <QWidget>

#include "ImagesInventoryModel.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableView;
class QToolButton;

namespace librexpress::ui {

class SectionHeader;
class SegmentedControl;

/** Numeric-aware sorting plus classification/search filtering over ImagesInventoryModel. */
class ImagesProxyModel : public QSortFilterProxyModel {
    Q_OBJECT
public:
    enum class Filter {
        All,
        BelowThreshold,
        Colour,
        Gray,
        OneBit,
        Reused,
        Embedded,
        Inline,
        UnknownIncomplete,
        MaskBearing,
    };

    explicit ImagesProxyModel(QObject* parent = nullptr);

    void setFilter(Filter filter);
    Filter filter() const { return filter_; }
    void setSearchText(const QString& text);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;

private:
    Filter filter_ = Filter::All;
    QString search_;
};

class ImagesPanel : public QWidget {
    Q_OBJECT
public:
    enum class PanelState {
        NoDocument,
        Ready,           // document open; no scan requested yet
        Scanning,
        Completed,       // completed (with images or without; failures shown separately)
        Cancelled,
        Failed,
        Superseded,
    };

    explicit ImagesPanel(QWidget* parent = nullptr);

    void setHasDocument(bool hasDocument);
    void setState(PanelState state);
    PanelState state() const { return state_; }

    /** Replaces the displayed inventory (an accepted, immutable result) and refreshes the summary. */
    void setInventory(const pdffix::ImageInventory& inventory, const QString& scopeLabel);
    /** Bounded per-page progress while scanning. */
    void setProgress(int pagesDone, int pagesTotal, int observations);
    void setThresholds(double colorPpi, double grayPpi, double bitmapPpi);
    void clear();

    bool isWholeDocumentScope() const;
    void setScopeWholeDocument(bool wholeDocument);
    /** Switches the placement/resource view programmatically (tests; grabs). */
    void setViewMode(ImagesInventoryModel::ViewMode mode);
    ImagesInventoryModel::ViewMode viewMode() const;

    int visibleRowCount() const;
    ImagesInventoryModel* model() const { return model_; }
    ImagesProxyModel* proxy() const { return proxy_; }

    /** Programmatic canvas-to-panel sync (respects active view/filters; no recursive signal). */
    bool selectPlacement(int pageIndex, int paintOrdinal);
    void clearImageSelection();

    QTableView* tableView() const { return table_; }
    QToolButton* prevPlacementButton() const { return prevPlacementButton_; }
    QToolButton* nextPlacementButton() const { return nextPlacementButton_; }
    QToolButton* revealButton() const { return revealButton_; }
    QToolButton* zoomButton() const { return zoomButton_; }
    QPlainTextEdit* detailsView() const { return details_; }
    QLabel* summaryLabel() const { return summaryLabel_; }
    QLabel* statusLabel() const { return statusLabel_; }

signals:
    /** User changed the scope selector: wholeDocument = "All pages". */
    void scopeChanged(bool wholeDocument);
    void scanRequested();
    void cancelRequested();
    /** Row activation hooks (Phase 7.7). */
    void placementActivated(int pageIndex, int paintOrdinal);
    void resourceActivated(QString resourceKey);
    void placementRevealRequested(int pageIndex, int paintOrdinal);
    void placementZoomRequested(int pageIndex, int paintOrdinal);

private:
    void updateStateDisplay();
    void updateSummary();
    void updateControlsEnabled();
    void showDetails(int row);
    void showObservationDetailsDirect(const pdffix::ImageObservation* observation, const QString& note);
    void appendObservationLines(QStringList& lines, const pdffix::ImageObservation* observation, int placementRow) const;
    void appendResourceLines(QStringList& lines, const pdffix::ImageResource* resource) const;
    void activateProxyIndex(const QModelIndex& proxyIndex);
    void updateNavigationState(int sourceRow);
    void updateNavButtonsOnly();
    void navigatePlacementDelta(int delta);
    void triggerRevealOrZoom(bool zoom);
    bool currentTargetPlacement(int* pageOut, int* ordinalOut) const;

    PanelState state_ = PanelState::NoDocument;
    bool hasDocument_ = false;
    bool syncingSelection_ = false;
    double thresholds_[3] = {300.0, 300.0, 600.0};
    QString scopeLabel_;
    int lastProgressDone_ = 0;
    int lastProgressTotal_ = 0;
    QString activeResourceKey_;
    QVector<QPair<int, int>> activeResourcePlacements_;
    int activeResourcePlacementIdx_ = -1;

    ImagesInventoryModel* model_ = nullptr;
    ImagesProxyModel* proxy_ = nullptr;
    SegmentedControl* scopeSelector_ = nullptr;
    SegmentedControl* viewSelector_ = nullptr;
    QComboBox* filterCombo_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QTableView* table_ = nullptr;
    QToolButton* prevPlacementButton_ = nullptr;
    QToolButton* nextPlacementButton_ = nullptr;
    QLabel* placementCounterLabel_ = nullptr;
    QToolButton* revealButton_ = nullptr;
    QToolButton* zoomButton_ = nullptr;
    QPlainTextEdit* details_ = nullptr;
    SectionHeader* summaryHeader_ = nullptr;
    QLabel* summaryLabel_ = nullptr;
    SectionHeader* propertiesHeader_ = nullptr;
    SectionHeader* imagesHeader_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* scanButton_ = nullptr;
};

}  // namespace librexpress::ui

