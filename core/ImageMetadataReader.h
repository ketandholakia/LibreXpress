// Phase 7.3: declared image resource metadata read from the PDF dictionaries.
//
// What this module does
//   For every image XObject the identity adapter attributed a paint to ("x<xref>"), read the image dictionary
//   (and ONE hop of its mask dictionary) and fill the Phase 7.1 ImageResource fields with the DECLARED values,
//   each as a Meta<T> in one of five states. Image data is never decoded or read: only dictionaries are touched.
//   Inline images keep only what the painted fz_image proves (their dictionary is discarded by MuPDF).
//
// What it deliberately does not do
//   * no pixel decoding, no JPEG "quality", no guess for a missing /Filter, no identity from pixel equality;
//   * no recursion: masks are read one hop; a mask pointing back is reported as Malformed (circular);
//   * colour spaces are described to depth 4; filter chains to 16 entries; /Decode to 32 numbers.
//
// MuPDF discipline (same as ObjectScanner.cpp): the MuPDF part reads into a POD struct inside one fz_try; all
// C++ (strings, vectors, Meta) is built afterwards by noexcept helpers; no context is dropped inside a frame.
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "ImageInspection.h"

struct fz_context;
struct fz_document;

namespace pdffix::imgmeta {

constexpr int kMaxFilters = 16;
constexpr int kMaxColorSpaceDepth = 4;
constexpr int kMaxDecodeValues = 32;
constexpr int kMaxMaskHops = 1;  // /SMask and /Mask streams are read one level; their own masks are never followed

// ----- pure helpers (no MuPDF; unit tested) -------------------------------------------------------------------

/** "Fl" -> "FlateDecode", "AHx" -> "ASCIIHexDecode", ... Unknown names are returned unchanged. */
std::string canonicalFilterName(const std::string& name);

enum class FilterClass { Generic, Dct, Jpx, Ccitt, Jbig2, Crypt, Unknown };
/** Class of a canonical filter name. Generic = ASCIIHex/ASCII85/LZW/Flate/RunLength (output is raw samples). */
FilterClass filterClass(const std::string& canonicalName);

/**
 * Codec class of a whole chain: "raw" (only generic filters), "jpeg", "jpx", "ccitt" or "jbig2".
 * Unsupported for a Crypt filter or an unknown name; Unavailable(NotApplicable) for an empty chain is not produced
 * (an empty chain is "raw").
 */
Meta<std::string> encodingOfChain(const std::vector<std::string>& canonicalChain);

/**
 * Size of the decoded sample data: rowBytes = ceil(w * bpc * comps / 8), total = rowBytes * h. Overflow-safe (all
 * intermediate products are checked against 2^63-1). Malformed when a dimension is <= 0, bpc is not 1/2/4/8/16 or the
 * product overflows; Unavailable when the component count is unknown.
 */
Meta<long long> decodedImageBytes(long long width, long long height, long long bitsPerComponent, long long components);

// ----- document-scoped cache ----------------------------------------------------------------------------------

/**
 * Finished ImageResource values by XObject number for ONE loaded document. Owned data only (no MuPDF pointer).
 * Owned by the engine and cleared whenever the document is loaded, replaced or closed, so a cached entry can never
 * describe another document or another version of the same file. Access is serialized by the engine mutex.
 */
struct MetadataCache {
    std::unordered_map<int, ImageResource> byXref;
    unsigned long long hits = 0, misses = 0;  // lifetime counters of this document
    void clear() {
        byXref.clear();
        hits = misses = 0;
    }
};

/**
 * Completes `resources` (the resources of one page scan, already carrying key, origin, xref and the painted-image
 * facts) with the declared metadata. XObject resources are served from `cache` when present, otherwise read from
 * `doc` and stored. Never throws; failures become Unavailable / Malformed fields and counters.
 */
void completeResources(fz_context* ctx, fz_document* doc, MetadataCache* cache, std::vector<ImageResource>* resources,
                       MetadataDiagnostics* diagnostics) noexcept;

}  // namespace pdffix::imgmeta
