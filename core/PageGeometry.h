#pragma once

#include <string>
#include <vector>

namespace pdffix {

/** A font referenced by a page (or by a form on it). */
struct FontInfo {
    std::string name;  // BaseFont, e.g. "ABCDEF+Helvetica-Bold"
    bool embedded = false;
    bool type3 = false;  // Type 3 fonts live in the file by construction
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
    bool hasTrim = false;
    bool hasBleed = false;
    bool hasArt = false;
    bool transparencyUsed = false;
    /** An encountered /BM value could not be validated. Never a verified Normal result. */
    bool blendInspectionIncomplete = false;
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
