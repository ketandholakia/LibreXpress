// ImageInspection: Qt-free data model for image inspection (Phase 7.1 foundation).
//
// Four separate concepts (plan section 4, amended by the Phase 7.1 approval):
//
//   ImageResource     one image *resource*: an image XObject (keyed by xref) or one inline image
//                     (keyed by container and ordinal). Pixel size, colour, encoding, masks.
//   ImagePlacement    pure geometry of one paint: the device CTM and everything derived from it
//                     (ImageGeometry.h). No identity, no selection link.
//   ImageObservation  one image paint the scan *observed* at the device level: a placement, the
//                     resource it came from (if attributable), what the production object scanner did
//                     with it (its disposition), and an OPTIONAL PageObject id. An observation exists
//                     whether or not the object scanner made a selectable PageObject from it: clipped-
//                     away paints, pattern tiles and soft-mask definitions are observed but have no id.
//                     PageObject ids are never fabricated.
//   ImageInventory    resources + observations for a document or page range, with per-page scan
//                     state and an explicit completeness status. A partial or cancelled inventory is
//                     never reported as complete.
//
// Metadata is never a bare value: Meta<T> distinguishes Known / ConfirmedAbsent / Unavailable /
// Unsupported / Malformed. "No mask" is ConfirmedAbsent and only when the dictionary was actually read;
// a mask that could not be determined is Unavailable, never None.
//
// Nothing in this header refers to MuPDF. Inventory data are plain values: no fz_/pdf_ pointer can be
// stored, so no inventory can outlive the document it came from in a dangerous way.
#pragma once

#include "PdfSeparationEngine.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ImageGeometry.h"
#include "ObjectModel.h"  // ColorSpaceKind

namespace pdffix {

// ---------------------------------------------------------------------------------------------
// Metadata states
// ---------------------------------------------------------------------------------------------
enum class MetaState {
    Known,            // value read from the file (or derived by a documented rule)
    ConfirmedAbsent,  // the source was read and the entry is not there (e.g. no /Filter, no mask)
    Unavailable,      // could not be determined; see reason
    Unsupported,      // present, but a kind this version does not interpret
    Malformed,        // present but invalid (wrong type, out of range, undecodable)
};

enum class MetaReason {
    None,                       // used with Known / ConfirmedAbsent
    InlineDictionaryDiscarded,  // MuPDF parses inline images without keeping their dictionary
    ResourceUnresolved,         // name not found / object could not be loaded
    IdentityDisabled,           // the operator adapter is off (capability self-test failed: Option C)
    NoOperatorContext,          // device callback could not be attributed to an operator
    NotReadYet,                 // deferred: not requested by this scan
    ScanFailed,                 // the page failed or was cancelled before the value was read
    NotApplicable,              // the property does not exist for this kind of image
    Other,
};

const char* metaStateName(MetaState s);
const char* metaReasonName(MetaReason r);

template <class T>
class Meta {
public:
    Meta() = default;  // Unavailable(NotReadYet)
    static Meta known(T v) { Meta m; m.state_ = MetaState::Known; m.value_ = std::move(v); m.reason_ = MetaReason::None; return m; }
    static Meta absent() { Meta m; m.state_ = MetaState::ConfirmedAbsent; m.reason_ = MetaReason::None; return m; }
    static Meta unavailable(MetaReason r, std::string detail = {}) { return make(MetaState::Unavailable, r, std::move(detail)); }
    static Meta unsupported(std::string detail, MetaReason r = MetaReason::Other) { return make(MetaState::Unsupported, r, std::move(detail)); }
    static Meta malformed(std::string detail, MetaReason r = MetaReason::Other) { return make(MetaState::Malformed, r, std::move(detail)); }

    MetaState state() const { return state_; }
    MetaReason reason() const { return reason_; }
    const std::string& detail() const { return detail_; }
    bool isKnown() const { return state_ == MetaState::Known; }
    bool isConfirmedAbsent() const { return state_ == MetaState::ConfirmedAbsent; }
    /** Only valid when isKnown(). */
    const T& value() const { return *value_; }
    const T* get() const { return value_ ? &*value_ : nullptr; }
    /** Known <=> value present. Always true for objects built through the factories. */
    bool consistent() const { return (state_ == MetaState::Known) == value_.has_value(); }

private:
    static Meta make(MetaState s, MetaReason r, std::string detail) {
        Meta m; m.state_ = s; m.reason_ = r; m.detail_ = std::move(detail); return m;
    }
    MetaState state_ = MetaState::Unavailable;
    MetaReason reason_ = MetaReason::NotReadYet;
    std::optional<T> value_;
    std::string detail_;
};

// ---------------------------------------------------------------------------------------------
// Resources
// ---------------------------------------------------------------------------------------------
enum class ImageOrigin { XObject, Inline, Unknown };
const char* imageOriginName(ImageOrigin o);

/** Mask kinds. "No mask" is Meta<MaskKind>::absent(), not an enumerator. */
enum class MaskKind {
    Stencil,         // the image itself is an /ImageMask
    ExplicitMask,    // /Mask is a stream
    ColorKey,        // /Mask is an array
    SoftMask,        // /SMask stream
    SoftMaskInData,  // /SMaskInData (JPX)
};
const char* maskKindName(MaskKind k);

/**
 * Resource keys (stable for one file version, per session; never persisted):
 *   image XObject       "x<xref>"                 e.g. "x45"
 *   inline image        "i:<container>:<ordinal>" container "p<pageIndex>" (page content),
 *                                                 "f<formXref>" (form XObject content) or "?" (a scope the
 *                                                 adapter could not name, e.g. a pattern tile); ordinal counts
 *                                                 inline images per invocation of that container, so an
 *                                                 inline image in a form reused N times is one key, N observations.
 * An observation whose identity is unknown has NO key (std::nullopt), never a guessed one.
 */
std::string xobjectKey(int xref);
std::string pageContainer(int pageIndex);
std::string formContainer(int formXref);
constexpr const char* kUnscopedContainer = "?";
std::string inlineKey(const std::string& container, int ordinal);

struct ParsedKey {
    ImageOrigin origin = ImageOrigin::Unknown;
    int xref = 0;              // XObject
    std::string container;     // Inline
    int ordinal = -1;          // Inline
};
/** Parses a key produced by the functions above; nullopt for anything else. */
std::optional<ParsedKey> parseImageKey(const std::string& key);

struct ImageResource {
    std::string key;
    ImageOrigin origin = ImageOrigin::Unknown;
    std::optional<int> xref;                 // XObject only
    Meta<int> widthPx, heightPx, bitsPerComponent;
    Meta<ColorSpaceKind> colorSpaceKind;
    Meta<std::string> colorSpaceName;
    Meta<int> components;
    Meta<std::vector<std::string>> filterChain;  // outermost first; ConfirmedAbsent = no /Filter
    Meta<std::string> encoding;                  // final codec class: "raw", "flate", "jpeg", "jpx", ...
    Meta<long long> encodedBytes;
    Meta<MaskKind> mask;                         // ConfirmedAbsent = read, and no mask
    Meta<int> maskWidthPx, maskHeightPx, maskBitsPerComponent;
    Meta<bool> interpolate, decodeArray;
    Meta<std::string> renderingIntent;

    // ---- Phase 7.3 (declared dictionary values; see docs/prepress/PHASE7_3_NOTES.md) --------------------------
    /** Object generation from the cross-reference table. Known for XObjects only. */
    Meta<int> generation;
    /** Human-readable colour-space structure, e.g. "ICCBased(N=3, Alternate=DeviceRGB)", "Indexed(base=DeviceRGB, hival=255)". */
    Meta<std::string> colorSpaceDetail;
    /** Filter names exactly as written in the file (outermost first). `filterChain` holds the canonical full names. */
    Meta<std::vector<std::string>> filterChainAsWritten;
    /** One entry per filter: "" when it has no /DecodeParms, else "Key=value;..." of the recognised keys. */
    Meta<std::vector<std::string>> filterParms;
    /** /Decode values (at most 32). `decodeArray` says whether the entry exists. */
    Meta<std::vector<double>> decodeValues;
    /** Size of the fully decoded samples (rowBytes * height) computed from width, height, bpc and components. NOT the file size. */
    Meta<long long> decodedBytes;
    /** Mask description kept apart from the base image: kind specific note (e.g. colour-key array length, self reference). */
    Meta<std::string> maskDetail;
    /** Matte colour of a pre-multiplied soft mask is not read in 7.3: stays Unsupported when /Matte is present. */
    Meta<bool> matte;
};

// ---------------------------------------------------------------------------------------------
// Placements and observations
// ---------------------------------------------------------------------------------------------
enum class PaintKind { FillImage, FillImageMask, ClipImageMask };
const char* paintKindName(PaintKind k);

/** Geometry of one paint (see ImageGeometry.h). Kept apart from the clipped bounds on purpose. */
struct ImagePlacement {
    PaintKind paint = PaintKind::FillImage;
    PlacementGeometry geometry;
};

/** What the production object scanner did with an observed paint. */
enum class ObservationDisposition {
    Selectable,          // became a PageObject: objectId is set
    ClippedAway,         // painted entirely outside the current clip: no PageObject
    InsidePatternTile,   // painted while rendering a tiling pattern cell
    InsideSoftMask,      // painted while building a soft mask (luminosity/alpha group)
    StencilClipOnly,     // stencil mask used as a clip (pattern/shading fill): no fill callback
    Degenerate,          // invalid or collapsed placement the scanner does not record
    Unrecorded,          // not recorded for a reason the adapter could not classify
};
const char* dispositionName(ObservationDisposition d);

struct BoundsPt {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

struct ImageObservation {
    int pageIndex = -1;
    int paintOrdinal = -1;                  // order of image paints on this page, 0-based, unique per page
    ObservationDisposition disposition = ObservationDisposition::Unrecorded;
    std::optional<int> objectId;            // PageObject::id, ONLY when disposition == Selectable
    std::optional<BoundsPt> clippedBounds;  // the PageObject's clipped AABB, only when Selectable
    std::optional<std::string> resourceKey; // nullopt when identity is unavailable
    /** Why resourceKey is absent (Phase 7.2). Never None for an observation without a key. */
    MetaReason identityReason = MetaReason::NotReadYet;
    ImageOrigin origin = ImageOrigin::Unknown;
    Meta<std::vector<int>> formPath;        // enclosing form xrefs, outermost first
    ImagePlacement placement;
};

// ---------------------------------------------------------------------------------------------
// Per-page scan output (Phase 7.2)
// ---------------------------------------------------------------------------------------------

/** How much image detail a page scan collects. The default keeps the existing lightweight scan unchanged. */
enum class ImageDetail {
    None,      // PageObjects only (existing behaviour; no observation bookkeeping, no hooks)
    Geometry,  // + one observation per observed image paint: placement geometry, disposition, optional object id
    Identity,  // + resource identity and form path from the operator adapter (falls back to Geometry: Option C)
    Metadata,  // + declared resource metadata (Phase 7.3): needs identity; Option C -> Geometry, metadata Unavailable
};
const char* imageDetailName(ImageDetail d);

struct ScanOptions {
    ImageDetail imageDetail = ImageDetail::None;
    bool qualifyCmykReplacementSample = false;
    RenderUsage usage = RenderUsage::View;
};

/** Trust level of the resource identities in one page result. */
enum class IdentityStatus {
    NotRequested,  // ImageDetail::Geometry (or None)
    Verified,      // adapter attached, self-test passed, no adapter failure on this page
    Disabled,      // Option C: self-test failed or MuPDF version unsupported; no keys
    Degraded,      // adapter failure during this page: every key removed, never partially trusted
};
const char* identityStatusName(IdentityStatus s);

/** Adapter counters for one page (also filled, mostly zero, for Geometry scans). */
struct IdentityDiagnostics {
    int imageOperators = 0;           // wrapped Do (image) + BI invocations
    int formOperators = 0;            // wrapped Do (form) invocations, incl. annotation appearances
    int processorsAttached = 0;
    int processorsDetached = 0;
    int callbacks = 0;                // device image callbacks seen by the adapter
    int pointerMatched = 0;           // ... attributed to the innermost operator by fz_image pointer
    int maskClipCallbacks = 0;        // clip_image_mask of an operator image's own mask (no observation)
    int unattributed = 0;             // no pending operator, or pointer mismatch (Type 3 glyphs, unknown paths)
    int operatorsWithoutCallback = 0; // e.g. hidden by optional content, or failed
    int operatorsWithSeveralCallbacks = 0;
    int unscopedInline = 0;           // inline images in a container the adapter cannot name (pattern, soft mask)
    int unresolvedXObjects = 0;       // Do image whose resource could not be resolved to an indirect object
    int registryMisses = 0;
    bool adapterFailed = false;
    std::string failure;              // first adapter failure, if any
};

/** Outcome of the metadata step of one page scan. */
enum class MetadataStatus {
    NotRequested,  // ImageDetail != Metadata
    Read,          // every resource of the page was completed (individual fields may still be Unavailable/Malformed)
    Unavailable,   // identity is not Verified: no resource can be resolved, no metadata is claimed
};
const char* metadataStatusName(MetadataStatus s);

/** Counters of the metadata step (also useful as cache evidence). */
struct MetadataDiagnostics {
    int resources = 0;           // resources of this page
    int cacheHits = 0;           // XObject resources served from the document cache
    int cacheMisses = 0;         // XObject resources whose dictionary was read
    int inlineResources = 0;     // inline images: facts of the painted image only, no dictionary
    int dictionaryFailures = 0;  // dictionary missing / not an image stream / load error
    int maskLookups = 0;         // mask dictionaries read (one hop, never followed further)
};

struct PageImageScan {
    int pageIndex = -1;
    ImageDetail detail = ImageDetail::None;
    IdentityStatus identity = IdentityStatus::NotRequested;
    std::string identityNote;          // one line: why Disabled/Degraded, or the qualification when unqualified
    bool observationsComplete = true;  // false if bookkeeping failed (an observation may be missing)
    std::vector<ImageResource> resources;        // one per key observed on this page
    std::vector<ImageObservation> observations;  // paint order
    IdentityDiagnostics diagnostics;
    MetadataStatus metadata = MetadataStatus::NotRequested;
    MetadataDiagnostics metadataDiagnostics;
};

// ---------------------------------------------------------------------------------------------
// Inventory, completeness
// ---------------------------------------------------------------------------------------------
enum class PageScanState { NotScanned, Scanned, Failed, Cancelled };
const char* pageScanStateName(PageScanState s);

enum class InventoryStatus {
    NotStarted,
    Complete,              // every requested page Scanned
    CompleteWithFailures,  // ran to the end, at least one page Failed
    Cancelled,             // stopped at a checkpoint; some pages NotScanned/Cancelled
};
const char* inventoryStatusName(InventoryStatus s);

struct ImageInventory {
    std::uint64_t generation = 0;            // DocumentGeneration the scan ran against
    std::vector<int> requestedPages;         // page indices the scan was asked to cover
    std::vector<PageScanState> pageStates;   // parallel to requestedPages
    InventoryStatus status = InventoryStatus::NotStarted;
    std::vector<ImageResource> resources;    // unique keys
    std::vector<ImageObservation> observations;

    /** True only for status Complete with every requested page Scanned. */
    bool isComplete() const;
    const ImageResource* findResource(const std::string& key) const;
};

/**
 * Which document version an inventory or selection locator belongs to.
 * Never persisted; session-scoped only.
 */
enum class DocumentVersion {
    Original,
    Preview,
};

/**
 * Session-scoped placement locator (Phase 7.7 selection identity contract).
 * Never uses table row indexes or confuses PDF resource xrefs with PageObject ids.
 * Stale locators are rejected whenever generation, version or previewRevision changes.
 */
struct PlacementLocator {
    std::uint64_t generation = 0;
    DocumentVersion version = DocumentVersion::Original;
    std::uint64_t previewRevision = 0;
    std::uint64_t requestId = 0;
    RenderUsage usage = RenderUsage::View;
    int pageIndex = -1;
    int paintOrdinal = -1;
    std::optional<std::string> resourceKey;
    std::optional<int> objectId;
    ImageDetail scanDetail = ImageDetail::None;

    bool isValid() const { return generation != 0 && pageIndex >= 0 && paintOrdinal >= 0; }
    bool matchesContext(std::uint64_t gen, DocumentVersion ver, std::uint64_t rev,
                        RenderUsage u = RenderUsage::View) const {
        return isValid() && generation == gen && version == ver && previewRevision == rev && usage == u;
    }
    bool operator==(const PlacementLocator& other) const {
        return generation == other.generation && version == other.version &&
               previewRevision == other.previewRevision && usage == other.usage &&
               pageIndex == other.pageIndex && paintOrdinal == other.paintOrdinal;
    }
    bool operator!=(const PlacementLocator& other) const { return !(*this == other); }
};

/** Reuse counts, always with their scope (amendment 6). */
struct ReuseCount {
    int onPage = 0;              // observations of the key on the given page
    int selectableOnPage = 0;    // ... of which became PageObjects
    int inDocument = 0;          // observations in the whole inventory
    bool documentCountComplete = false;  // false => the UI must say "at least inDocument"
    bool pageScanned = false;            // false => onPage means nothing
};
ReuseCount reuseCount(const ImageInventory& inv, const std::string& key, int pageIndex);

/**
 * Structural validation. Returns one message per violated rule (empty = valid):
 * Meta consistency; objectId/clippedBounds only and always for Selectable; keys parse and match
 * origin/xref; every observation key has a resource; observations only on Scanned pages; paint
 * ordinals unique per page; status agrees with page states; no fabricated identity
 * (origin Unknown => no key).
 */
std::vector<std::string> validateInventory(const ImageInventory& inv);

}  // namespace pdffix
