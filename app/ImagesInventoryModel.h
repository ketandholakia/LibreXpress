// Phase 7.6: presentation model for the Images panel.
//
// Source of truth is the immutable Phase 7.4 inventory result (pdffix::ImageInventory inside an
// accepted ImageInventoryJobResult). The model NEVER touches MuPDF objects: everything shown is
// plain data from the accepted result, plus the active profile's resolution thresholds for the
// panel-level status column (labelled "threshold", never presented as a preflight verdict).
//
// Two view modes over the SAME inventory (never duplicated scans):
//   Placements  one row per observed paint (every ImageObservation, selectable or not).
//   Resources   one row per verified resource (unique key); counts derived from the observations
//               with the model's documented scope semantics (see ResourcesInScope below).
//
// Five-state metadata presentation (Phase 7.3/7.5 rules, plan section 12 of the 7.6 handover):
//   Known            -> the value
//   ConfirmedAbsent  -> "None" (only used where the dictionary was actually read)
//   Unavailable      -> "Unavailable"
//   Unsupported      -> "Unsupported"
//   Malformed        -> "Malformed"
// An unset Meta (NotReadYet) and missing sources present as "Unknown", never as zero or None.
//
// Sorting/filtering: DisplayRole strings are for humans; kSortRole carries typed values
// (double/int) so numeric columns sort numerically and unavailable values sort last instead of
// behaving as zero. kFilterRole carries classification flags for the proxy model. Sorting and
// filtering never modify the inventory.
#pragma once

#include <QAbstractTableModel>
#include <QString>
#include <QStringList>
#include <QVector>

#include "ImageInventory.h"

namespace librexpress::ui {

class ImagesInventoryModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum class ViewMode {
        Placements,
        Resources,
    };

    enum class ResolutionStatus {
        Meets,
        Below,
        Unavailable,
        NotApplicable,
        Unknown,
    };

    // Extra data roles beyond Qt::DisplayRole.
    static constexpr int kSortRole = Qt::UserRole + 1;    // double / int / QString (typed)
    static constexpr int kFilterRole = Qt::UserRole + 2;  // QString classification tags
    static constexpr int kPointerRole = Qt::UserRole + 3; // int: placement index or -1

    explicit ImagesInventoryModel(QObject* parent = nullptr);

    /** Replaces the displayed inventory (an accepted, immutable result). Empty inventory clears. */
    void setInventory(const pdffix::ImageInventory& inventory);
    void clear();

    void setViewMode(ViewMode mode);
    ViewMode viewMode() const { return viewMode_; }

    /** Active profile thresholds for the panel-level resolution status (colour/gray/1-bit). */
    void setThresholds(double colorPpi, double grayPpi, double bitmapPpi);

    // QAbstractItemModel
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    // Row payloads for the property inspector and the future 7.7 selection hook.
    const pdffix::ImageObservation* observationAt(int row) const;
    const pdffix::ImageResource* resourceAt(int row) const;
    /** Reuse information of the resource behind a placement row (page-scoped + document scope). */
    pdffix::ReuseCount reuseForPlacement(int row) const;

    // Phase 7.7 lookups over the accepted inventory (independent of proxy sorting/filtering).
    const pdffix::ImageInventory& inventory() const { return inventory_; }
    int findPlacementRow(int pageIndex, int paintOrdinal) const;
    int findPlacementRowByObjectId(int pageIndex, int objectId) const;
    int findResourceRow(const QString& resourceKey) const;
    const pdffix::ImageObservation* observationFor(int pageIndex, int paintOrdinal) const;
    const pdffix::ImageObservation* observationForObject(int pageIndex, int objectId) const;
    /** All observations of `resourceKey` in deterministic (pageIndex, paintOrdinal) order. */
    QVector<const pdffix::ImageObservation*> placementsForResource(const QString& resourceKey) const;

    // Summary numbers for the panel header (scope-aware; see the notes for the semantics).
    int observedPlacements() const { return static_cast<int>(placementRows_.size()); }
    int verifiedResources() const { return static_cast<int>(resourceRows_.size()); }
    int belowThresholdCount() const;
    int unknownCount() const;
    bool inventoryComplete() const { return complete_; }

    static QString resolutionStatusText(ResolutionStatus status);
    static ResolutionStatus classifyResolution(double ppi, double threshold);
    static QString metaStateLabel(const pdffix::MetaState state, const QString& knownText,
                                  const QString& absentText = QStringLiteral("None"));

private:
    struct PlacementRow {
        int pageIndex = -1;
        int observationIndex = -1;  // index into the inventory's observation vector
        QString idText;             // resource key, "inline", or "Unknown"
        QString pixelText;
        double pixels[2] = {0, 0};
        QString colourText;
        bool hasPpi = false;
        double ppiMin = 0;          // worst-direction (approved D2 semantics)
        double ppiU = 0, ppiV = 0;
        ResolutionStatus status = ResolutionStatus::Unknown;
        QString dispositionText;
        bool selectable = false;
        QString filterTags;
        bool belowThreshold = false;
        bool unknownIdentity = false;
    };

    struct ResourceRow {
        int resourceIndex = -1;     // index into the inventory's resource vector
        QString key;
        QString objectText;         // "x123" style reference or the key itself for inline
        QString pixelText;
        double pixels[2] = {0, 0};
        QString colourText;
        int bitsPerComponent = -1;  // -1 = unknown
        QString compressionText;
        int placementsInScope = 0;
        int pagesUsed = 0;
        bool documentComplete = false;
        bool hasLowestPpi = false;
        double lowestPpi = 0;
        ResolutionStatus status = ResolutionStatus::Unknown;
        bool hasMask = false;
        bool belowThreshold = false;
        bool unknownIdentity = false;  // inline without a resolvable dictionary etc.
        QString filterTags;
    };

    void rebuildRows();
    void rebuildPlacementRows();
    void rebuildResourceRows();
    QString colourTextOf(const pdffix::ImageResource& resource) const;
    QString compressionTextOf(const pdffix::ImageResource& resource) const;

    pdffix::ImageInventory inventory_;
    bool complete_ = false;
    ViewMode viewMode_ = ViewMode::Placements;
    double thresholds_[3] = {300.0, 300.0, 600.0};  // colour, gray, 1-bit
    QVector<PlacementRow> placementRows_;
    QVector<ResourceRow> resourceRows_;
};

}  // namespace librexpress::ui
