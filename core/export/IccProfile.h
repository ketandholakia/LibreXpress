// IccProfile: structural validation and identity of ICC profiles used for export (Phase 8.2 Stage G).
//
// Pure C++ (no MuPDF, no libtiff, no Qt). This is an INDEPENDENT structural check of the profile bytes; it does not prove
// that a colour engine converts well with the profile. It answers: is this a well-formed ICC profile of the right
// colour space and class, small enough, with the tags a colour engine needs, and what is its identity (SHA-256)?
//
// What is checked (every failure is an error with a stable code "icc.*"):
//   size limits, header size field, 'acsp' signature, version, profile class, data colour space, PCS, rendering-intent
//   field, D50 illuminant, tag table bounds/overlap/duplicates, required tags for the declared model (matrix/TRC, gray TRC or
//   LUT), and for destination use the inverse (B2A) LUT or matrix/TRC. Reserved header bytes and padding differences are warnings.
//
// This module never embeds or ships a profile. Whether a profile MAY be embedded in output is decided by TiffExportBackend
// (policy D10): only a profile that describes the actual output pixel values AND whose provenance is the document's own
// OutputIntent or a profile the user supplied explicitly.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "export/ExportTypes.h"

namespace pdffix::pexport {

constexpr std::size_t kMaxIccProfileBytes = 16u << 20;  // 16 MiB; real output profiles are 0.5-3 MiB
constexpr std::size_t kMinIccProfileBytes = 128 + 4;

enum class IccSpace { Gray, Rgb, Cmyk, Lab, Xyz, Other };
enum class IccClass { Input, Display, Output, DeviceLink, ColorSpace, Abstract, NamedColor, Unknown };
const char* toString(IccSpace);
const char* toString(IccClass);

struct IccProfileInfo {
    std::uint32_t declaredSize = 0;
    int versionMajor = 0, versionMinor = 0;
    IccClass profileClass = IccClass::Unknown;
    IccSpace dataSpace = IccSpace::Other;
    IccSpace pcs = IccSpace::Other;
    std::uint32_t headerIntent = 0;  // 0 perceptual, 1 relative colorimetric, 2 saturation, 3 absolute
    int tagCount = 0;
    bool hasA2B0 = false, hasA2B1 = false, hasB2A0 = false, hasB2A1 = false;
    bool hasMatrixTrc = false, hasGrayTrc = false;
    std::string description;  // best effort from 'desc' (empty if absent or unreadable)
    std::string sha256;       // identity of the exact bytes
    std::size_t sizeBytes = 0;
};

struct IccValidation {
    bool ok = false;
    IccProfileInfo info;
    std::vector<ExportIssue> issues;  // errors and warnings, codes "icc.*"
};

/**
 * Validates `data`. `requiredSpace`: Other = any supported space (Gray/RGB/CMYK); otherwise the profile must declare exactly that data
 * space. `asDestination`: the profile will be the OUTPUT profile of a conversion (needs B2A or matrix/TRC, never DeviceLink/NamedColor).
 */
IccValidation validateIccProfile(const std::uint8_t* data, std::size_t size, IccSpace requiredSpace, bool asDestination);
IccValidation validateIccProfile(const std::vector<std::uint8_t>& bytes, IccSpace requiredSpace, bool asDestination);

/** Reads a profile file (UTF-8 path, long-path safe). Errors: icc.read, icc.too_large. */
bool readIccFile(const std::string& utf8Path, std::vector<std::uint8_t>* bytes, std::vector<ExportIssue>* issues);

/** The colour space a colour mode's output pixels are in. */
IccSpace iccSpaceForColorMode(TiffColorMode mode);

}  // namespace pdffix::pexport
