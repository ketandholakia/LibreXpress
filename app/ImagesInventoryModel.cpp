// See ImagesInventoryModel.h for the presentation contracts.
#include "ImagesInventoryModel.h"

#include <algorithm>
#include <map>
#include <set>

#include "ImageGeometry.h"

namespace librexpress::ui {

namespace {

QString pixelText(double w, double h) {
    if (w <= 0 || h <= 0) return QStringLiteral("Unknown");
    return QStringLiteral("%1 × %2").arg(static_cast<qlonglong>(w)).arg(static_cast<qlonglong>(h));
}

/** User-facing label of a colour-space classification; never invents a value. */
QString colourTextOfKind(pdffix::ColorSpaceKind kind, const pdffix::Meta<std::string>& name) {
    using CK = pdffix::ColorSpaceKind;
    if (name.isKnown() && !name.value().empty()) {
        QString text = QString::fromStdString(name.value());
        if (kind == CK::Indexed) text += QStringLiteral(" (Indexed)");
        return text;
    }
    switch (kind) {
        case CK::Gray: return QStringLiteral("Grayscale");
        case CK::Rgb: return QStringLiteral("RGB");
        case CK::Cmyk: return QStringLiteral("CMYK");
        case CK::Lab: return QStringLiteral("Lab");
        case CK::Indexed: return QStringLiteral("Indexed");
        case CK::Separation: return QStringLiteral("Separation");
        case CK::DeviceN: return QStringLiteral("DeviceN");
        default: return QStringLiteral("Unknown");
    }
}

bool isOneBit(const pdffix::ImageResource& r) {
    return r.bitsPerComponent.isKnown() && r.bitsPerComponent.value() == 1;
}

bool isGrayish(const pdffix::ImageResource& r) {
    return !isOneBit(r) && r.colorSpaceKind.isKnown() && r.colorSpaceKind.value() == pdffix::ColorSpaceKind::Gray;
}

double thresholdFor(const pdffix::ImageResource& r, const double thresholds[3]) {
    if (isOneBit(r)) return thresholds[2];
    if (isGrayish(r)) return thresholds[1];
    return thresholds[0];
}

}  // namespace

ImagesInventoryModel::ImagesInventoryModel(QObject* parent) : QAbstractTableModel(parent) {}

void ImagesInventoryModel::setThresholds(double colorPpi, double grayPpi, double bitmapPpi) {
    if (thresholds_[0] == colorPpi && thresholds_[1] == grayPpi && thresholds_[2] == bitmapPpi) return;
    thresholds_[0] = colorPpi;
    thresholds_[1] = grayPpi;
    thresholds_[2] = bitmapPpi;
    rebuildRows();
}

void ImagesInventoryModel::clear() {
    beginResetModel();
    inventory_ = pdffix::ImageInventory{};
    complete_ = false;
    placementRows_.clear();
    resourceRows_.clear();
    endResetModel();
}

void ImagesInventoryModel::setInventory(const pdffix::ImageInventory& inventory) {
    beginResetModel();
    inventory_ = inventory;
    complete_ = inventory.isComplete();
    rebuildRows();
    endResetModel();
}

void ImagesInventoryModel::setViewMode(ViewMode mode) {
    if (viewMode_ == mode) return;
    beginResetModel();
    viewMode_ = mode;
    endResetModel();
}

void ImagesInventoryModel::rebuildRows() {
    placementRows_.clear();
    resourceRows_.clear();
    rebuildPlacementRows();
    rebuildResourceRows();
}

void ImagesInventoryModel::rebuildPlacementRows() {
    // Reuse bookkeeping per key: observations in the inventory and distinct pages, plus whether
    // the inventory covers the whole requested scope (plan amendment 6: incomplete scans are
    // reported as "in scope", never as a document total).
    std::map<std::string, std::pair<int, std::set<int>>> reuse;
    for (const pdffix::ImageObservation& o : inventory_.observations) {
        if (!o.resourceKey) continue;
        auto& entry = reuse[*o.resourceKey];
        entry.first += 1;
        entry.second.insert(o.pageIndex);
    }

    for (int index = 0; index < static_cast<int>(inventory_.observations.size()); ++index) {
        const pdffix::ImageObservation& o = inventory_.observations[static_cast<size_t>(index)];
        PlacementRow row;
        row.pageIndex = o.pageIndex;
        row.observationIndex = index;
        row.selectable = o.disposition == pdffix::ObservationDisposition::Selectable;
        row.dispositionText = QString::fromLatin1(dispositionName(o.disposition));

        const pdffix::ImageResource* resource = nullptr;
        if (o.resourceKey) {
            const auto found = std::find_if(inventory_.resources.begin(), inventory_.resources.end(),
                                            [&](const pdffix::ImageResource& r) { return r.key == *o.resourceKey; });
            if (found != inventory_.resources.end()) resource = &*found;
        }

        if (!o.resourceKey) {
            row.idText = o.origin == pdffix::ImageOrigin::Inline ? QStringLiteral("Inline") : QStringLiteral("Unknown");
            row.unknownIdentity = true;
        } else {
            row.idText = QString::fromStdString(*o.resourceKey);
            row.unknownIdentity = resource == nullptr;
        }

        if (resource && resource->widthPx.isKnown() && resource->heightPx.isKnown()) {
            row.pixels[0] = resource->widthPx.value();
            row.pixels[1] = resource->heightPx.value();
            row.pixelText = pixelText(row.pixels[0], row.pixels[1]);
        } else if (o.placement.geometry.widthPx > 0 && o.placement.geometry.heightPx > 0) {
            // Geometry rows carry the device-side pixel size even without metadata.
            row.pixels[0] = o.placement.geometry.widthPx;
            row.pixels[1] = o.placement.geometry.heightPx;
            row.pixelText = pixelText(row.pixels[0], row.pixels[1]);
        } else {
            row.pixelText = QStringLiteral("Unknown");
        }

        row.colourText = resource ? colourTextOf(*resource) : QStringLiteral("Unknown");

        const auto& g = o.placement.geometry;
        if (g.ppiMin) {
            row.hasPpi = true;
            row.ppiMin = *g.ppiMin;
            row.ppiU = g.ppiU.value_or(0.0);
            row.ppiV = g.ppiV.value_or(0.0);
        }

        // Resolution status against the ACTIVE profile thresholds (a panel-level comparison,
        // labelled as such — never presented as a preflight verdict). Unknown identities have no
        // classification source: "Unknown", not "passing".
        if (!row.hasPpi) {
            row.status = resource ? ResolutionStatus::Unavailable : ResolutionStatus::Unknown;
        } else if (resource) {
            const double threshold = thresholdFor(*resource, thresholds_);
            row.status = classifyResolution(row.ppiMin, threshold);
        } else {
            row.status = ResolutionStatus::Unknown;
        }
        row.belowThreshold = row.status == ResolutionStatus::Below;

        // Filter tags (checked by the proxy; no invented classifications for missing data).
        QStringList tags;
        tags << QStringLiteral("all");
        if (row.belowThreshold) tags << QStringLiteral("below");
        if (o.resourceKey && reuse[*o.resourceKey].first > 1) tags << QStringLiteral("reused");
        if (row.unknownIdentity || row.status == ResolutionStatus::Unavailable || row.status == ResolutionStatus::Unknown)
            tags << QStringLiteral("unknown");
        if (row.selectable) tags << QStringLiteral("selectable");
        else tags << QStringLiteral("nonselectable");
        if (o.origin == pdffix::ImageOrigin::Inline) tags << QStringLiteral("inline");
        else if (o.origin == pdffix::ImageOrigin::XObject) tags << QStringLiteral("embedded");
        else tags << QStringLiteral("unknownorigin");
        if (resource && resource->mask.isKnown()) tags << QStringLiteral("mask");
        row.filterTags = tags.join(QLatin1Char(','));

        placementRows_.push_back(row);
    }
}

void ImagesInventoryModel::rebuildResourceRows() {
    for (int index = 0; index < static_cast<int>(inventory_.resources.size()); ++index) {
        const pdffix::ImageResource& r = inventory_.resources[static_cast<size_t>(index)];
        ResourceRow row;
        row.resourceIndex = index;
        row.key = QString::fromStdString(r.key);
        row.objectText = r.xref ? QStringLiteral("x%1").arg(*r.xref) : row.key;

        if (r.widthPx.isKnown() && r.heightPx.isKnown()) {
            row.pixels[0] = r.widthPx.value();
            row.pixels[1] = r.heightPx.value();
            row.pixelText = pixelText(row.pixels[0], row.pixels[1]);
        } else {
            row.pixelText = QStringLiteral("Unknown");
        }
        row.colourText = colourTextOf(r);
        row.bitsPerComponent = r.bitsPerComponent.isKnown() ? r.bitsPerComponent.value() : -1;
        row.compressionText = compressionTextOf(r);

        // Scope-aware reuse (amendment 6): counts come from THIS inventory's observations; the
        // completeness flag says whether they may be called document-wide.
        int placements = 0;
        std::set<int> pages;
        bool hasLowest = false;
        row.lowestPpi = 0;
        for (const pdffix::ImageObservation& o : inventory_.observations) {
            if (!o.resourceKey || *o.resourceKey != r.key) continue;
            ++placements;
            pages.insert(o.pageIndex);
            if (o.placement.geometry.ppiMin && (!hasLowest || *o.placement.geometry.ppiMin < row.lowestPpi)) {
                row.lowestPpi = *o.placement.geometry.ppiMin;
                hasLowest = true;
            }
        }
        row.placementsInScope = placements;
        row.pagesUsed = static_cast<int>(pages.size());
        row.documentComplete = complete_;
        row.hasLowestPpi = hasLowest;
        row.hasMask = r.mask.isKnown();

        if (!hasLowest) {
            row.status = ResolutionStatus::Unavailable;
        } else {
            const double threshold = thresholdFor(r, thresholds_);
            row.status = classifyResolution(row.lowestPpi, threshold);
        }
        row.belowThreshold = row.status == ResolutionStatus::Below;
        row.unknownIdentity = !r.xref.has_value() && row.key.startsWith(QLatin1String("i:"));

        QStringList tags;
        tags << QStringLiteral("all");
        if (row.belowThreshold) tags << QStringLiteral("below");
        if (row.status == ResolutionStatus::Unavailable) tags << QStringLiteral("unknown");
        if (placements > 1) tags << QStringLiteral("reused");
        if (r.origin == pdffix::ImageOrigin::Inline) tags << QStringLiteral("inline");
        else tags << QStringLiteral("embedded");
        if (row.hasMask) tags << QStringLiteral("mask");
        row.filterTags = tags.join(QLatin1Char(','));

        resourceRows_.push_back(row);
    }
}

QString ImagesInventoryModel::colourTextOf(const pdffix::ImageResource& r) const {
    const pdffix::ColorSpaceKind kind =
        r.colorSpaceKind.isKnown() ? r.colorSpaceKind.value() : pdffix::ColorSpaceKind::Other;
    return colourTextOfKind(kind, r.colorSpaceName);
}

QString ImagesInventoryModel::compressionTextOf(const pdffix::ImageResource& r) const {
    // The final codec classification from the 7.3 reader. Five states, five labels.
    if (r.encoding.isKnown()) {
        QString text = QString::fromStdString(r.encoding.value());
        text[0] = text.at(0).toUpper();
        return text;
    }
    // ConfirmedAbsent reaches here only when the dictionary was read and carries no entry;
    // "None" is the honest label (the "raw" codec name appears only as a Known value).
    return metaStateLabel(r.encoding.state(), QString());
}

int ImagesInventoryModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return viewMode_ == ViewMode::Placements ? static_cast<int>(placementRows_.size())
                                             : static_cast<int>(resourceRows_.size());
}

int ImagesInventoryModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    return viewMode_ == ViewMode::Placements ? 7 : 9;
}

QVariant ImagesInventoryModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    if (viewMode_ == ViewMode::Placements) {
        if (index.row() >= placementRows_.size()) return {};
        const PlacementRow& row = placementRows_[static_cast<size_t>(index.row())];
        if (role == kPointerRole) return row.observationIndex;
        if (role == kFilterRole) return row.filterTags;
        switch (index.column()) {
            case 0:  // Page
                if (role == kSortRole) return row.pageIndex;
                return row.pageIndex + 1;
            case 1:  // Image (identity)
                if (role == Qt::DisplayRole) return row.idText;
                if (role == kSortRole) return row.idText;
                return {};
            case 2:  // Pixels
                if (role == kSortRole) return row.pixels[0] * row.pixels[1];
                return row.pixelText;
            case 3:  // Colour
                if (role == kSortRole || role == Qt::DisplayRole) return row.colourText;
                return {};
            case 4:  // Worst-direction PPI
                if (role == kSortRole) return row.hasPpi ? row.ppiMin : -1.0;  // unavailable sorts last
                return row.hasPpi ? QString::number(row.ppiMin, 'f', 0) : QStringLiteral("Unavailable");
            case 5:  // Resolution status
                if (role == kSortRole) return static_cast<int>(row.status);
                if (role == Qt::DisplayRole) return resolutionStatusText(row.status);
                return {};
            case 6:  // Usage
                if (role == kSortRole || role == Qt::DisplayRole) return row.dispositionText;
                return {};
        }
        return {};
    }

    if (index.row() >= resourceRows_.size()) return {};
    const ResourceRow& row = resourceRows_[static_cast<size_t>(index.row())];
    if (role == kPointerRole) return -row.resourceIndex - 1;  // negative = resource row
    if (role == kFilterRole) return row.filterTags;
    switch (index.column()) {
        case 0:  // Object
            if (role == kSortRole || role == Qt::DisplayRole) return row.objectText;
            return {};
        case 1:  // Pixels
            if (role == kSortRole) return row.pixels[0] * row.pixels[1];
            return row.pixelText;
        case 2:  // Colour
            if (role == kSortRole || role == Qt::DisplayRole) return row.colourText;
            return {};
        case 3:  // Bits/component
            if (role == kSortRole) return row.bitsPerComponent < 0 ? -1 : row.bitsPerComponent;
            return row.bitsPerComponent < 0 ? QStringLiteral("Unknown") : QVariant(row.bitsPerComponent);
        case 4:  // Compression
            if (role == kSortRole || role == Qt::DisplayRole) return row.compressionText;
            return {};
        case 5:  // Placements
            if (role == kSortRole) return row.placementsInScope;
            // Scope-aware wording: incomplete inventories may not claim a document total.
            return row.placementsInScope;
        case 6:  // Pages
            if (role == kSortRole) return row.pagesUsed;
            return row.pagesUsed;
        case 7:  // Lowest PPI
            if (role == kSortRole) return row.hasLowestPpi ? row.lowestPpi : -1.0;
            return row.hasLowestPpi ? QString::number(row.lowestPpi, 'f', 0) : QStringLiteral("Unavailable");
        case 8:  // Resolution status
            if (role == kSortRole) return static_cast<int>(row.status);
            if (role == Qt::DisplayRole) return resolutionStatusText(row.status);
            return {};
    }
    return {};
}

QVariant ImagesInventoryModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    if (viewMode_ == ViewMode::Placements) {
        static const QStringList headers = {QStringLiteral("Page"), QStringLiteral("Image"),
                                            QStringLiteral("Pixels"), QStringLiteral("Colour"),
                                            QStringLiteral("PPI (worst)"), QStringLiteral("Resolution"),
                                            QStringLiteral("Usage")};
        return section < headers.size() ? headers.at(section) : QVariant();
    }
    static const QStringList headers = {
        QStringLiteral("Object"),   QStringLiteral("Pixels"),  QStringLiteral("Colour"),
        QStringLiteral("BPC"),      QStringLiteral("Compression"), QStringLiteral("Placements"),
        QStringLiteral("Pages"),    QStringLiteral("Lowest PPI"),  QStringLiteral("Resolution")};
    return section < headers.size() ? headers.at(section) : QVariant();
}

const pdffix::ImageObservation* ImagesInventoryModel::observationAt(int row) const {
    if (viewMode_ != ViewMode::Placements || row < 0 || row >= placementRows_.size()) return nullptr;
    const int index = placementRows_[static_cast<size_t>(row)].observationIndex;
    return index >= 0 && index < static_cast<int>(inventory_.observations.size())
               ? &inventory_.observations[static_cast<size_t>(index)]
               : nullptr;
}

const pdffix::ImageResource* ImagesInventoryModel::resourceAt(int row) const {
    const ResourceRow* out = nullptr;
    if (viewMode_ == ViewMode::Resources && row >= 0 && row < resourceRows_.size()) {
        out = &resourceRows_[static_cast<size_t>(row)];
    } else if (viewMode_ == ViewMode::Placements && row >= 0 && row < placementRows_.size()) {
        // The inspector for a placement row resolves its resource through the key.
        const QString key = placementRows_[static_cast<size_t>(row)].idText;
        for (const ResourceRow& candidate : resourceRows_)
            if (candidate.key == key) out = &candidate;
    }
    if (!out) return nullptr;
    const int index = out->resourceIndex;
    return index >= 0 && index < static_cast<int>(inventory_.resources.size())
               ? &inventory_.resources[static_cast<size_t>(index)]
               : nullptr;
}

pdffix::ReuseCount ImagesInventoryModel::reuseForPlacement(int row) const {
    if (viewMode_ != ViewMode::Placements || row < 0 || row >= placementRows_.size()) return {};
    const pdffix::ImageObservation* o = observationAt(row);
    if (!o || !o->resourceKey) return {};
    return pdffix::reuseCount(inventory_, *o->resourceKey, o->pageIndex);
}

int ImagesInventoryModel::findPlacementRow(int pageIndex, int paintOrdinal) const {
    for (int i = 0; i < placementRows_.size(); ++i) {
        const int obsIdx = placementRows_[i].observationIndex;
        if (obsIdx < 0 || obsIdx >= static_cast<int>(inventory_.observations.size())) continue;
        const auto& obs = inventory_.observations[static_cast<size_t>(obsIdx)];
        if (obs.pageIndex == pageIndex && obs.paintOrdinal == paintOrdinal) return i;
    }
    return -1;
}

int ImagesInventoryModel::findPlacementRowByObjectId(int pageIndex, int objectId) const {
    for (int i = 0; i < placementRows_.size(); ++i) {
        const int obsIdx = placementRows_[i].observationIndex;
        if (obsIdx < 0 || obsIdx >= static_cast<int>(inventory_.observations.size())) continue;
        const auto& obs = inventory_.observations[static_cast<size_t>(obsIdx)];
        if (obs.pageIndex == pageIndex && obs.objectId && *obs.objectId == objectId) return i;
    }
    return -1;
}

int ImagesInventoryModel::findResourceRow(const QString& resourceKey) const {
    for (int i = 0; i < resourceRows_.size(); ++i) {
        if (resourceRows_[i].key == resourceKey) return i;
    }
    return -1;
}

const pdffix::ImageObservation* ImagesInventoryModel::observationFor(int pageIndex, int paintOrdinal) const {
    for (const pdffix::ImageObservation& obs : inventory_.observations) {
        if (obs.pageIndex == pageIndex && obs.paintOrdinal == paintOrdinal) return &obs;
    }
    return nullptr;
}

const pdffix::ImageObservation* ImagesInventoryModel::observationForObject(int pageIndex, int objectId) const {
    for (const pdffix::ImageObservation& obs : inventory_.observations) {
        if (obs.pageIndex == pageIndex && obs.objectId && *obs.objectId == objectId) return &obs;
    }
    return nullptr;
}

QVector<const pdffix::ImageObservation*> ImagesInventoryModel::placementsForResource(
    const QString& resourceKey) const {
    QVector<const pdffix::ImageObservation*> result;
    if (resourceKey.isEmpty()) return result;
    const std::string key = resourceKey.toStdString();
    for (const pdffix::ImageObservation& obs : inventory_.observations) {
        if (obs.resourceKey && *obs.resourceKey == key) result.append(&obs);
    }
    std::sort(result.begin(), result.end(), [](const pdffix::ImageObservation* a, const pdffix::ImageObservation* b) {
        if (a->pageIndex != b->pageIndex) return a->pageIndex < b->pageIndex;
        return a->paintOrdinal < b->paintOrdinal;
    });
    return result;
}

int ImagesInventoryModel::belowThresholdCount() const {
    int n = 0;
    for (const PlacementRow& r : placementRows_)
        if (r.belowThreshold) ++n;
    return n;
}

int ImagesInventoryModel::unknownCount() const {
    int n = 0;
    for (const PlacementRow& r : placementRows_)
        if (r.unknownIdentity || r.status == ResolutionStatus::Unavailable || r.status == ResolutionStatus::Unknown)
            ++n;
    return n;
}

QString ImagesInventoryModel::resolutionStatusText(ResolutionStatus status) {
    switch (status) {
        case ResolutionStatus::Meets: return QStringLiteral("Meets threshold");
        case ResolutionStatus::Below: return QStringLiteral("Below threshold");
        case ResolutionStatus::Unavailable: return QStringLiteral("Unavailable");
        case ResolutionStatus::NotApplicable: return QStringLiteral("N/A");
        case ResolutionStatus::Unknown: return QStringLiteral("Unknown");
    }
    return QStringLiteral("Unknown");
}

ImagesInventoryModel::ResolutionStatus ImagesInventoryModel::classifyResolution(double ppi, double threshold) {
    if (!(ppi > 0) || !(threshold > 0)) return ResolutionStatus::Unavailable;
    return ppi < threshold ? ResolutionStatus::Below : ResolutionStatus::Meets;
}

QString ImagesInventoryModel::metaStateLabel(const pdffix::MetaState state, const QString& knownText,
                                             const QString& absentText) {
    switch (state) {
        case pdffix::MetaState::Known: return knownText;
        case pdffix::MetaState::ConfirmedAbsent: return absentText;
        case pdffix::MetaState::Unavailable: return QStringLiteral("Unavailable");
        case pdffix::MetaState::Unsupported: return QStringLiteral("Unsupported");
        case pdffix::MetaState::Malformed: return QStringLiteral("Malformed");
    }
    return QStringLiteral("Unknown");
}

}  // namespace librexpress::ui
