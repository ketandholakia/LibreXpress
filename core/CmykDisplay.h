#pragma once

#include <memory>
#include <string>
#include <vector>

namespace pdffix {

/**
 * CMYK -> sRGB display transform built from a CMYK ICC profile (for example ISO Coated v2 300 %).
 *
 * The profile is sampled once into a 17^4 lookup table through MuPDF's colour management, so
 * per-pixel work in the compositor is a plain 4-D interpolation and never calls MuPDF.
 * Instances are immutable and safe to share between threads.
 */
class CmykDisplayTransform {
public:
    /** Loads a CMYK ICC profile. Returns null and fills `error` on failure. */
    static std::shared_ptr<const CmykDisplayTransform> fromIccFile(const std::string& path,
                                                                   std::string* error);

    /** Inputs 0..1 ink amounts; output sRGB 0..1. */
    void toRgb(float c, float m, float y, float k, float rgb[3]) const;

    const std::string& name() const { return name_; }

    /** Test hook: builds a transform from a ready table (grid^4 * 3 floats). */
    static std::shared_ptr<const CmykDisplayTransform> fromTable(std::vector<float> table,
                                                                 int grid, std::string name);

    static constexpr int kGrid = 17;

private:
    CmykDisplayTransform() = default;
    std::vector<float> table_;
    int grid_ = kGrid;
    std::string name_;
};

}  // namespace pdffix
