#pragma once
#include "ObjectModel.h"
#include <cstdint>
#include <string>
#include <vector>

namespace pdffix {

enum class PropertyState { Known, Mixed, Unknown, NotApplicable };
template <typename T> struct Property {
    PropertyState state = PropertyState::Unknown;
    T value{};
};

// Scan indexes are ephemeral: they only belong to this document/version/page
// and the scan that created them. This is NOT a PDF source-operator locator.
struct PropertyContext {
    uint64_t documentGeneration = 0;
    uint64_t previewRevision = 0;
    uint64_t scannerRevision = 0;
    int documentVersion = 0; // original / temporary preview
    int pageIndex = -1;
    int renderUsage = 0;     // 0 = View, 1 = Print
    bool operator==(const PropertyContext& o) const {
        return documentGeneration == o.documentGeneration &&
               previewRevision == o.previewRevision &&
               scannerRevision == o.scannerRevision &&
               documentVersion == o.documentVersion && pageIndex == o.pageIndex &&
               renderUsage == o.renderUsage;
    }
};
struct PropertySelection {
    PropertyContext context;
    std::vector<int> ids;
};
struct ObjectPropertySummary {
    PropertyContext context;
    int count = 0;
    bool selectionBounds = false; // true = union of clipped scanner paint bounds
    std::vector<ObjKind> types;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // crop-relative page points
    Property<ObjColor> fill, stroke;
    Property<float> strokeWidthPt, opacity;
    Property<bool> fillOverprint, strokeOverprint;
    Property<int> sharedOpm;
    Property<std::string> blendMode;
    Property<float> imagePpiX, imagePpiY;
    Property<std::string> imageColorspace;
    Property<int> imageWidthPx, imageHeightPx, imageBitsPerComponent;
};

// Returns false for empty, truncated, duplicate/invalid IDs or mismatched
// generation/page/scan/version; never returns partial properties.
bool summarizeObjectProperties(const PageObjects& page, const PropertyContext& current,
                               const PropertySelection& selection, ObjectPropertySummary* out);
}
