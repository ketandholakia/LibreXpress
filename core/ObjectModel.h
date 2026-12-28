#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "PdfSeparationEngine.h"  // RgbF
#include "ObservedColor.h"

// MuPDF's own typedef names; forward-declared so this header needs no MuPDF include.
struct fz_context;
struct fz_colorspace;

namespace pdffix {

/** Colour space family of an object's fill or stroke, as the PDF declared it. */
enum class ColorSpaceKind {
    None,
    Gray,
    Rgb,
    Cmyk,
    Lab,
    Indexed,
    Separation,  // one named colorant: spot / Pantone
    DeviceN,     // several named colorants
    Other,
};

/**
 * A colour exactly as the PDF specifies it (original colour space and components),
 * plus device-space equivalents for display.
 */
struct ObjColor {
    bool present = false;
    ColorSpaceKind kind = ColorSpaceKind::None;
    /** Colour space name reported by MuPDF, e.g. "DeviceCMYK", "Separation", or an ICC profile name. */
    std::string csName;
    /** Colorant names for Separation / DeviceN (e.g. "PANTONE 485 C"). */
    std::vector<std::string> colorants;
    /** Original components, 0..1 (Lab uses its natural ranges; Indexed holds the index). */
    std::vector<float> comps;
    /** DeviceCMYK equivalent (0..1), e.g. the alternate of a spot color at this tint. */
    bool hasCmyk = false;
    float cmyk[4] = {0.f, 0.f, 0.f, 0.f};
    /** sRGB-ish device RGB equivalent (0..1). */
    bool hasRgb = false;
    RgbF rgb;
    // OE-2: owned immutable callback provenance; independent of legacy display/
    // matching fields above. No borrowed interpreter pointers leave the scan.
    std::shared_ptr<const ObservedColorSpace> observedSpace;
};

enum class ObjKind { Path, Text, Image, ImageMask, Shading };

struct PointF {
    float x = 0.f;
    float y = 0.f;
};

/** One flattened subpath in page points. */
struct PolyLine {
    std::vector<PointF> pts;
    bool closed = false;
};

/**
 * One painted object. All coordinates are PDF points measured from the top-left of the
 * page's crop box (y grows downward), i.e. page pixel = point * widthPx / pageWidthPt.
 */
struct PageObject {
    int id = 0;
    ObjKind kind = ObjKind::Path;

    ObjColor fill;    // present for filled paths, text, image masks
    ObjColor stroke;  // present for stroked paths / text
    float strokeWidthPt = 0.f;
    float strokeWidthMaxPt = 0.f;
    bool strokeWidthKnown = true;
    bool isHairlineOperator = false;
    float alpha = 1.f;
    bool overprint = false;
    // OE-1 observation metadata: the actual paint callback's effective channel
    // params. Do not infer the other channel or a source operator identity.
    bool fillOverprintKnown = false;
    bool fillOverprint = false;
    bool strokeOverprintKnown = false;
    bool strokeOverprint = false;
    bool opmKnown = false;
    int opm = 0;
    float fontSizePt = 0.f;
    /** Text only: the font is a Type 3 font (glyph programs, not a simple/CID font). */
    bool type3Font = false;

    /** Bounds after intersecting with the active clip. */
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;

    bool evenOdd = false;
    /** Flattened geometry for paths (fill outline or stroke centre line). Empty = bounds only. */
    std::vector<PolyLine> polys;

    // Images only.
    std::string imageColorspace;
    int imageWidthPx = 0;
    int imageHeightPx = 0;
    float imagePpiX = 0.f;
    float imagePpiY = 0.f;
    int imageBitsPerComponent = 0;
    ColorSpaceKind imageColorSpaceKind = ColorSpaceKind::Other;
    bool imageIccBased = false;
    bool imageIndexed = false;
    /** OE-2: callback inside a runtime tile container, not a uniform pattern tint. */
    bool inPatternTile = false;

    // Shadings only: the colour space the gradient is defined in (no single colour exists).
    ColorSpaceKind shadingSpaceKind = ColorSpaceKind::None;
    std::vector<std::string> shadingColorants;
};

struct CmykReplacementAdmission {
    /** Empty when DeviceCMYK colour replacement is admitted for this page. */
    std::string colourRestriction = "Page colour-replacement admission was not evaluated.";
    /** Empty when overprint-only editing is admitted for this page. */
    std::string overprintRestriction = "Page overprint admission was not evaluated.";
    /** The page's DefaultCMYK is an ICC profile, so observed ICC CMYK paint is its DeviceCMYK operands. */
    bool cmykFromIccDefault = false;
};

struct PageObjects {
    int pageIndex = -1;
    float pageWidthPt = 0.f;
    float pageHeightPt = 0.f;
    /** In paint order: later objects are on top. */
    std::vector<PageObject> objects;
    /**
     * Tiling-pattern artwork whose page position is unknown: MuPDF replays one tile in pattern
     * space, where the page clip does not apply. Kept apart from `objects` (no ids, not
     * selectable, bounds not meaningful) so preflight can still check the colours it uses.
     */
    std::vector<PageObject> patternArtwork;
    /** True when the scan stopped early (object limit or an internal error). */
    bool truncated = false;
    /** Capability-specific admission derived from actual substitution hazards. */
    CmykReplacementAdmission cmykAdmission;
    /** Retained compatibility flag: true when both CMYK capabilities are admitted. */
    bool cmykReplacementSampleSafe = false;
};

enum class ColorRole { Fill, Stroke };

/** Compares two colours: same family, same colorants, every component within `tol` (0..1). */
bool sameColor(const ObjColor& a, const ObjColor& b, float tol);

/** Index of the topmost object under the point, or -1. `tolerancePt` widens thin shapes/strokes. */
int hitTest(const PageObjects& page, float xPt, float yPt, float tolerancePt);

/** All objects under the point, topmost first. */
std::vector<int> hitTestAll(const PageObjects& page, float xPt, float yPt, float tolerancePt);

/** Ids of every object whose fill (or stroke) matches the reference object's. */
std::vector<int> selectSameColor(const PageObjects& page, const PageObject& reference,
                                 ColorRole role, float tol);

/** One distinct colour used on the page and the objects that use it. */
struct ColorUsage {
    ObjColor color;
    std::vector<int> fillIds;
    std::vector<int> strokeIds;
    int total() const { return static_cast<int>(fillIds.size() + strokeIds.size()); }
};

/** Distinct colours (grouped to ~0.1 % per component), most used first. */
std::vector<ColorUsage> buildColorTable(const PageObjects& page);

/**
 * Captures a colour exactly as the scanner does (original colour space, components, colorants,
 * CMYK/RGB equivalents). Used by the replace pass so both agree on what "the same colour" is.
 * Returns false when MuPDF is not linked or the colour cannot be read.
 */
bool captureObjColor(fz_context* ctx, fz_colorspace* cs, const float* color, ObjColor* out);

/** Human-readable colour, e.g. `Separation "PANTONE 485 C" 100%  (CMYK 0/91/76/0)`. */
std::string describeColor(const ObjColor& color);

/**
 * The pieces describeObject() joins, so other views (the hover card) show the very same strings.
 * `fill` / `stroke` are empty when the object has none; `stroke` includes its width.
 */
struct ObjectDescription {
    std::string header;  // kind, plus colour space / pixel size / ppi for images
    std::string fill;
    std::string stroke;
    bool overprint = false;
};
ObjectDescription describeObjectParts(const PageObject& object);

/** Human-readable object summary (kind, fill, stroke, size). */
std::string describeObject(const PageObject& object);

}  // namespace pdffix
