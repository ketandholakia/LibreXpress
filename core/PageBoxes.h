#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Cancellation.h"
#include "PdfPublication.h"
#include "export/ExportFileOps.h"

namespace pdffix {

/** Rectangles in page-view points, relative to the rotated CropBox top-left, y down. */
struct BoxChange {
    int pageIndex = 0;
    bool setCrop = false;
    bool setTrim = false;
    bool setBleed = false;
    bool setArt = false;
    float crop[4] = {};
    float trim[4] = {};
    float bleed[4] = {};
    float art[4] = {};
};

/** Expands a trim rectangle by a distance in points on all four sides. */
void bleedFromTrim(const float trim[4], float distancePt, float bleed[4]);

/** Inset all sides; returns false if the resulting safe zone has no area. */
bool insetPageBox(const float trim[4], float distancePt, float safe[4]);

/** Validates a page-view rectangle before applying it to a PDF page dictionary. */
bool validPageBox(const float rect[4]);

/** Verifies that `stagedPath` reflects `changes` relative to `input` and leaves untargeted pages unchanged. */
bool verifyPageBoxes(const std::string& input, const std::string& stagedPath,
                     const std::vector<BoxChange>& changes, std::string* error);

/** Only modifies requested page dictionary box entries; writes and verifies a NEW PDF. */
bool writePageBoxes(const std::string& input, const std::string& output,
                    const std::vector<BoxChange>& changes, std::string* error);
bool writePageBoxes(const std::string& input, const std::string& output,
                    const std::vector<BoxChange>& changes,
                    const CancellationToken& cancel,
                    const std::shared_ptr<pexport::IFileOps>& ops,
                    const pexport::FileStat* expectedSource,
                    PdfPublishResult* publishResult,
                    std::string* error);

}  // namespace pdffix
