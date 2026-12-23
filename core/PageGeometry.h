#pragma once

#include <string>
#include <vector>

namespace pdffix {

/** Qualification status of an inspected PDF font resource. */
enum class FontStatus {
    Embedded,
    NotEmbedded,
    NotApplicable,
    Unknown,
    Malformed
};

/** A font referenced by a page (or by a nested Form, Pattern, Type 3, or Annotation AP). */
struct FontInfo {
    std::string name;  // BaseFont, e.g. "ABCDEF+Helvetica-Bold"
    bool embedded = false;
    bool type3 = false;  // Type 3 glyph programs live in the PDF when CharProcs are valid
    FontStatus status = FontStatus::NotEmbedded;
    std::string subtype;
    bool inAnnotation = false;
    bool fromNestedForm = false;
};

/**
 * Page boxes and fonts. Boxes are rectangles in the same space as the object model:
 * points from the crop box's top-left, y down (x0 < x1, y0 < y1).
 */
struct PageGeometry {
    /** False when the document is not a PDF or the read failed; geometry checks are skipped. */
    bool available = false;
    float cropWidthPt = 0.f;
    float cropHeightPt = 0.f;
    bool hasCrop = false;
    bool hasTrim = false;
    bool hasBleed = false;
    bool hasArt = false;
    int rotate = 0;
    float userUnit = 1.f;
    bool mediaValid = true;
    bool boxesOutsideMedia = false;
    bool transparencyUsed = false;
    /** An encountered /BM value could not be validated. Never a verified Normal result. */
    bool blendInspectionIncomplete = false;
    /** Resource traversal hit a cycle, depth cap, or budget during font inspection. */
    bool fontInspectionIncomplete = false;
    /** Active recursion cycle detected during font resource traversal. */
    bool fontCycleDetected = false;
    /** Resource traversal hit a cycle, depth cap, or budget during transparency inspection. */
    bool transparencyInspectionIncomplete = false;
    /** Per-page spot resource cap (kMaxSpots) was reached during resource traversal. */
    bool spotInspectionIncomplete = false;
    int resourceVisits = 0;
    float media[4] = {0.f, 0.f, 0.f, 0.f};
    float crop[4] = {0.f, 0.f, 0.f, 0.f};
    float trim[4] = {0.f, 0.f, 0.f, 0.f};
    float bleed[4] = {0.f, 0.f, 0.f, 0.f};
    float art[4] = {0.f, 0.f, 0.f, 0.f};
    std::vector<FontInfo> fonts;
    /** Separation / DeviceN colorant names declared in the page resources (All and None excluded). */
    std::vector<std::string> spotNames;
};

}  // namespace pdffix
