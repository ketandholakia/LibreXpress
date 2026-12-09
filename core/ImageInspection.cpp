#include "ImageInspection.h"

#include <cstdlib>
#include <map>
#include <set>

namespace pdffix {

const char* metadataStatusName(MetadataStatus s) {
    switch (s) {
        case MetadataStatus::NotRequested: return "NotRequested";
        case MetadataStatus::Read: return "Read";
        case MetadataStatus::Unavailable: return "Unavailable";
    }
    return "?";
}

const char* metaStateName(MetaState s) {
    switch (s) {
        case MetaState::Known: return "Known";
        case MetaState::ConfirmedAbsent: return "ConfirmedAbsent";
        case MetaState::Unavailable: return "Unavailable";
        case MetaState::Unsupported: return "Unsupported";
        case MetaState::Malformed: return "Malformed";
    }
    return "Unavailable";
}

const char* metaReasonName(MetaReason r) {
    switch (r) {
        case MetaReason::None: return "None";
        case MetaReason::InlineDictionaryDiscarded: return "InlineDictionaryDiscarded";
        case MetaReason::ResourceUnresolved: return "ResourceUnresolved";
        case MetaReason::IdentityDisabled: return "IdentityDisabled";
        case MetaReason::NoOperatorContext: return "NoOperatorContext";
        case MetaReason::NotReadYet: return "NotReadYet";
        case MetaReason::ScanFailed: return "ScanFailed";
        case MetaReason::NotApplicable: return "NotApplicable";
        case MetaReason::Other: return "Other";
    }
    return "Other";
}

const char* imageOriginName(ImageOrigin o) {
    switch (o) {
        case ImageOrigin::XObject: return "XObject";
        case ImageOrigin::Inline: return "Inline";
        case ImageOrigin::Unknown: return "Unknown";
    }
    return "Unknown";
}

const char* maskKindName(MaskKind k) {
    switch (k) {
        case MaskKind::Stencil: return "Stencil";
        case MaskKind::ExplicitMask: return "ExplicitMask";
        case MaskKind::ColorKey: return "ColorKey";
        case MaskKind::SoftMask: return "SoftMask";
        case MaskKind::SoftMaskInData: return "SoftMaskInData";
    }
    return "Unknown";
}

const char* paintKindName(PaintKind k) {
    switch (k) {
        case PaintKind::FillImage: return "fill_image";
        case PaintKind::FillImageMask: return "fill_image_mask";
        case PaintKind::ClipImageMask: return "clip_image_mask";
    }
    return "?";
}

const char* dispositionName(ObservationDisposition d) {
    switch (d) {
        case ObservationDisposition::Selectable: return "Selectable";
        case ObservationDisposition::ClippedAway: return "ClippedAway";
        case ObservationDisposition::InsidePatternTile: return "InsidePatternTile";
        case ObservationDisposition::InsideSoftMask: return "InsideSoftMask";
        case ObservationDisposition::StencilClipOnly: return "StencilClipOnly";
        case ObservationDisposition::Degenerate: return "Degenerate";
        case ObservationDisposition::Unrecorded: return "Unrecorded";
    }
    return "Unrecorded";
}

const char* pageScanStateName(PageScanState s) {
    switch (s) {
        case PageScanState::NotScanned: return "NotScanned";
        case PageScanState::Scanned: return "Scanned";
        case PageScanState::Failed: return "Failed";
        case PageScanState::Cancelled: return "Cancelled";
    }
    return "NotScanned";
}

const char* inventoryStatusName(InventoryStatus s) {
    switch (s) {
        case InventoryStatus::NotStarted: return "NotStarted";
        case InventoryStatus::Complete: return "Complete";
        case InventoryStatus::CompleteWithFailures: return "CompleteWithFailures";
        case InventoryStatus::Cancelled: return "Cancelled";
    }
    return "NotStarted";
}

// ---------------------------------------------------------------------------------------------
// Keys
// ---------------------------------------------------------------------------------------------
std::string xobjectKey(int xref) { return "x" + std::to_string(xref); }
std::string pageContainer(int pageIndex) { return "p" + std::to_string(pageIndex); }
std::string formContainer(int formXref) { return "f" + std::to_string(formXref); }
std::string inlineKey(const std::string& container, int ordinal) {
    return "i:" + container + ":" + std::to_string(ordinal);
}

namespace {

/** Strict non-negative decimal (no sign, no leading '+', no spaces, no leading zeros except "0"). */
bool parseCount(const std::string& s, int* out) {
    if (s.empty() || s.size() > 9) return false;
    if (s.size() > 1 && s[0] == '0') return false;
    for (char ch : s)
        if (ch < '0' || ch > '9') return false;
    *out = std::atoi(s.c_str());
    return true;
}

bool validContainer(const std::string& c) {
    if (c == kUnscopedContainer) return true;
    int n = 0;
    if (c.size() >= 2 && c[0] == 'p') return parseCount(c.substr(1), &n);
    if (c.size() >= 2 && c[0] == 'f') return parseCount(c.substr(1), &n) && n > 0;
    return false;
}

}  // namespace

std::optional<ParsedKey> parseImageKey(const std::string& key) {
    ParsedKey k;
    if (key.size() >= 2 && key[0] == 'x') {
        if (!parseCount(key.substr(1), &k.xref) || k.xref <= 0) return std::nullopt;
        k.origin = ImageOrigin::XObject;
        return k;
    }
    if (key.rfind("i:", 0) == 0) {
        const size_t last = key.rfind(':');
        if (last <= 2) return std::nullopt;
        k.container = key.substr(2, last - 2);
        if (!validContainer(k.container) || !parseCount(key.substr(last + 1), &k.ordinal)) return std::nullopt;
        k.origin = ImageOrigin::Inline;
        return k;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
// Inventory
// ---------------------------------------------------------------------------------------------
bool ImageInventory::isComplete() const {
    if (status != InventoryStatus::Complete || pageStates.size() != requestedPages.size()) return false;
    for (PageScanState s : pageStates)
        if (s != PageScanState::Scanned) return false;
    return true;
}

const ImageResource* ImageInventory::findResource(const std::string& key) const {
    for (const ImageResource& r : resources)
        if (r.key == key) return &r;
    return nullptr;
}

ReuseCount reuseCount(const ImageInventory& inv, const std::string& key, int pageIndex) {
    ReuseCount c;
    for (size_t i = 0; i < inv.requestedPages.size() && i < inv.pageStates.size(); ++i)
        if (inv.requestedPages[i] == pageIndex) c.pageScanned = inv.pageStates[i] == PageScanState::Scanned;
    for (const ImageObservation& o : inv.observations) {
        if (!o.resourceKey || *o.resourceKey != key) continue;
        ++c.inDocument;
        if (o.pageIndex == pageIndex) {
            ++c.onPage;
            if (o.disposition == ObservationDisposition::Selectable) ++c.selectableOnPage;
        }
    }
    c.documentCountComplete = inv.isComplete();
    return c;
}

namespace {

template <class T>
void checkMeta(const Meta<T>& m, const std::string& what, std::vector<std::string>* out) {
    if (!m.consistent()) out->push_back(what + ": Known/value mismatch");
    if ((m.state() == MetaState::Known || m.state() == MetaState::ConfirmedAbsent) && m.reason() != MetaReason::None)
        out->push_back(what + ": Known/ConfirmedAbsent with a reason");
    if ((m.state() == MetaState::Unavailable) && m.reason() == MetaReason::None)
        out->push_back(what + ": Unavailable without a reason");
}

}  // namespace

const char* imageDetailName(ImageDetail d) {
    switch (d) {
        case ImageDetail::None: return "None";
        case ImageDetail::Geometry: return "Geometry";
        case ImageDetail::Identity: return "Identity";
        case ImageDetail::Metadata: return "Metadata";
    }
    return "?";
}

const char* identityStatusName(IdentityStatus s) {
    switch (s) {
        case IdentityStatus::NotRequested: return "NotRequested";
        case IdentityStatus::Verified: return "Verified";
        case IdentityStatus::Disabled: return "Disabled";
        case IdentityStatus::Degraded: return "Degraded";
    }
    return "?";
}

std::vector<std::string> validateInventory(const ImageInventory& inv) {
    std::vector<std::string> out;
    if (inv.pageStates.size() != inv.requestedPages.size()) out.push_back("pageStates/requestedPages size mismatch");

    // Status vs page states
    std::map<int, PageScanState> stateOf;
    bool anyFailed = false, anyMissing = false;
    for (size_t i = 0; i < inv.requestedPages.size() && i < inv.pageStates.size(); ++i) {
        if (stateOf.count(inv.requestedPages[i])) out.push_back("page " + std::to_string(inv.requestedPages[i]) + " requested twice");
        stateOf[inv.requestedPages[i]] = inv.pageStates[i];
        anyFailed = anyFailed || inv.pageStates[i] == PageScanState::Failed;
        anyMissing = anyMissing || inv.pageStates[i] == PageScanState::NotScanned || inv.pageStates[i] == PageScanState::Cancelled;
    }
    switch (inv.status) {
        case InventoryStatus::NotStarted:
            if (!inv.observations.empty() || !inv.resources.empty()) out.push_back("NotStarted inventory has data");
            break;
        case InventoryStatus::Complete:
            if (anyFailed || anyMissing) out.push_back("Complete inventory with unscanned or failed pages");
            break;
        case InventoryStatus::CompleteWithFailures:
            if (anyMissing) out.push_back("CompleteWithFailures inventory with unscanned pages");
            if (!anyFailed) out.push_back("CompleteWithFailures inventory without a failed page");
            break;
        case InventoryStatus::Cancelled:
            if (!anyMissing) out.push_back("Cancelled inventory with every page scanned");
            break;
    }

    // Resources
    std::set<std::string> keys;
    for (const ImageResource& r : inv.resources) {
        const std::string at = "resource " + r.key + ": ";
        if (!keys.insert(r.key).second) out.push_back(at + "duplicate key");
        const auto pk = parseImageKey(r.key);
        if (!pk) { out.push_back(at + "unparseable key"); continue; }
        if (pk->origin != r.origin) out.push_back(at + "origin does not match key");
        if (r.origin == ImageOrigin::XObject && (!r.xref || *r.xref != pk->xref)) out.push_back(at + "xref does not match key");
        if (r.origin != ImageOrigin::XObject && r.xref) out.push_back(at + "xref on a non-XObject resource");
        if (r.origin == ImageOrigin::Inline && r.filterChain.isKnown())
            out.push_back(at + "inline filter chain claimed Known (MuPDF discards the inline dictionary)");
        checkMeta(r.widthPx, at + "widthPx", &out);
        checkMeta(r.heightPx, at + "heightPx", &out);
        checkMeta(r.bitsPerComponent, at + "bitsPerComponent", &out);
        checkMeta(r.colorSpaceKind, at + "colorSpaceKind", &out);
        checkMeta(r.colorSpaceName, at + "colorSpaceName", &out);
        checkMeta(r.components, at + "components", &out);
        checkMeta(r.filterChain, at + "filterChain", &out);
        checkMeta(r.encoding, at + "encoding", &out);
        checkMeta(r.encodedBytes, at + "encodedBytes", &out);
        checkMeta(r.mask, at + "mask", &out);
        checkMeta(r.maskWidthPx, at + "maskWidthPx", &out);
        checkMeta(r.maskHeightPx, at + "maskHeightPx", &out);
        checkMeta(r.maskBitsPerComponent, at + "maskBitsPerComponent", &out);
        checkMeta(r.interpolate, at + "interpolate", &out);
        checkMeta(r.decodeArray, at + "decodeArray", &out);
        checkMeta(r.renderingIntent, at + "renderingIntent", &out);
    }

    // Observations
    std::set<std::pair<int, int>> ordinals;
    std::set<std::pair<int, int>> objectIds;
    for (size_t i = 0; i < inv.observations.size(); ++i) {
        const ImageObservation& o = inv.observations[i];
        const std::string at = "observation " + std::to_string(i) + ": ";
        auto st = stateOf.find(o.pageIndex);
        if (st == stateOf.end()) out.push_back(at + "page not requested");
        else if (st->second != PageScanState::Scanned) out.push_back(at + "on a page that is not Scanned");
        if (o.paintOrdinal < 0 || !ordinals.insert({o.pageIndex, o.paintOrdinal}).second)
            out.push_back(at + "paint ordinal missing or duplicated");
        const bool selectable = o.disposition == ObservationDisposition::Selectable;
        if (selectable != o.objectId.has_value()) out.push_back(at + "objectId must be present exactly when Selectable");
        if (selectable != o.clippedBounds.has_value()) out.push_back(at + "clippedBounds must be present exactly when Selectable");
        if (o.objectId && (*o.objectId < 0 || !objectIds.insert({o.pageIndex, *o.objectId}).second))
            out.push_back(at + "objectId negative or shared by two observations");
        if (o.origin == ImageOrigin::Unknown && o.resourceKey) out.push_back(at + "Unknown origin with a resource key");
        if (o.resourceKey) {
            const auto pk = parseImageKey(*o.resourceKey);
            if (!pk) out.push_back(at + "unparseable resource key");
            else if (pk->origin != o.origin) out.push_back(at + "origin does not match key");
            if (!keys.count(*o.resourceKey)) out.push_back(at + "resource key not in inventory");
        }
        if (!o.resourceKey && o.identityReason == MetaReason::None)
            out.push_back(at + "no resource key but identityReason None (missing key must say why)");
        checkMeta(o.formPath, at + "formPath", &out);
    }
    return out;
}

}  // namespace pdffix
