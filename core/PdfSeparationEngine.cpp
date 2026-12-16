#include "PdfSeparationEngine.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

#include "ColorManagement.h"
#include "ImageMetadataReader.h"
#include "MupdfContext.h"

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#endif

namespace pdffix {
namespace {
std::atomic<std::uint64_t> nextSamplingId{1};

constexpr uint32_t kWireMagic = 0x50444658u;  // 'PDFX'
constexpr uint32_t kWireVersion = 1u;

void putU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}

void putI32(std::vector<uint8_t>& b, int32_t v) { putU32(b, static_cast<uint32_t>(v)); }

void putF32(std::vector<uint8_t>& b, float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    putU32(b, bits);
}

void putBytes(std::vector<uint8_t>& b, const uint8_t* data, size_t len) {
    if (len > 0) b.insert(b.end(), data, data + len);
}

void setError(std::string* error, const char* what) {
    if (error) *error = what ? what : "unknown native error";
}

#if PDFFIX_HAVE_MUPDF
/**
 * Copies `src` into `dst` (up to `dstSize - 1` bytes) without splitting a
 * multi-byte UTF-8 sequence at the truncation boundary.
 */
void copyUtf8Truncated(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const size_t maxBytes = dstSize - 1;
    const size_t srcLen = std::strlen(src);
    if (srcLen <= maxBytes) {
        std::memcpy(dst, src, srcLen);
        dst[srcLen] = '\0';
        return;
    }

    size_t len = maxBytes;
    // Walk back past any trailing UTF-8 continuation bytes (10xxxxxx).
    while (len > 0 && (static_cast<unsigned char>(src[len - 1]) & 0xC0u) == 0x80u) {
        --len;
    }
    if (len > 0) {
        const unsigned char lead = static_cast<unsigned char>(src[len - 1]);
        if (lead >= 0x80u) {
            size_t seqLen = 0;
            if ((lead & 0xE0u) == 0xC0u) seqLen = 2;
            else if ((lead & 0xF0u) == 0xE0u) seqLen = 3;
            else if ((lead & 0xF8u) == 0xF0u) seqLen = 4;
            if (seqLen == 0 || (len - 1) + seqLen > maxBytes) {
                --len;
            }
        }
    }
    std::memcpy(dst, src, len);
    dst[len] = '\0';
}
/**
 * CMYK colour space the plate pixmap is rendered in.
 *
 * With ICC enabled, MuPDF converts DeviceCMYK to the destination with an identity transform only
 * when both are the same profile, and it uses a CMYK output intent both as DeviceCMYK's default
 * profile and as the blending/separation target. Rendering straight into the output intent therefore
 * keeps every DeviceCMYK value on its own plate (no re-separation of 100% Cyan into C+M+Y+K), while
 * RGB, Lab and ICC-based content is colour managed into the press profile, as a RIP or ArtPro does.
 * This matters for transparency flattened into RGB tiles: converted without ICC they no longer
 * match the CMYK artwork they were flattened against. DeviceGray still maps to K only
 * (PDF 1.7 section 6.3, handled by MuPDF). Without a CMYK output intent, MuPDF's built-in CMYK
 * profile is used. The returned colour space is owned by the document.
 */
fz_colorspace* plateColorspace(fz_context* ctx, fz_document* doc) {
    fz_colorspace* oi = fz_document_output_intent(ctx, doc);
    if (oi && fz_colorspace_type(ctx, oi) == FZ_COLORSPACE_CMYK && fz_colorspace_n(ctx, oi) == 4) {
        return oi;
    }
    return fz_device_cmyk(ctx);
}

/**
 * Resolves the printed appearance of spot plate `s` into POD arrays.
 *
 * Device RGB is tried first: converting a spot's CMYK/Gray/RGB alternate to device RGB works with
 * or without ICC. Lab is kept as a second source (it may legitimately fail for some alternates).
 * Only POD locals, so a MuPDF longjmp cannot skip a destructor.
 */
void stageSpotAppearance(fz_context* ctx, fz_separations* seps, int s, float lab[3], bool* hasLab,
                         float rgb[3], bool* hasRgb) {
    *hasLab = false;
    *hasRgb = false;

    fz_try(ctx) {
        float v[FZ_MAX_COLORS] = {0.f, 0.f, 0.f, 0.f};
        fz_separation_equivalent(ctx, seps, s, fz_device_rgb(ctx), v, nullptr,
                                 fz_default_color_params);
        for (int i = 0; i < 3; ++i) rgb[i] = v[i] < 0.f ? 0.f : (v[i] > 1.f ? 1.f : v[i]);
        *hasRgb = true;
    }
    fz_catch(ctx) {
        fz_report_error(ctx);
        *hasRgb = false;
    }

    fz_try(ctx) {
        float v[FZ_MAX_COLORS] = {0.f, 0.f, 0.f, 0.f};
        fz_separation_equivalent(ctx, seps, s, fz_device_lab(ctx), v, nullptr,
                                 fz_default_color_params);
        lab[0] = v[0];
        lab[1] = v[1];
        lab[2] = v[2];
        *hasLab = true;
    }
    fz_catch(ctx) {
        // Expected for alternates that need ICC while ICC is disabled; RGB covers the swatch.
        fz_report_error(ctx);
        *hasLab = false;
    }
}

/**
 * Copies one component plane out of a raw pixmap buffer.
 *
 * Subtractive pixmaps hold ink coverage directly: 0 = no ink, 255 = solid.
 * Component layout is four process inks, then the spot inks, then alpha.
 */
void extractPlane(const uint8_t* samples, int width, int height, int components, int stride,
                  int component, std::vector<uint8_t>& out, float* coveragePercent) {
    const size_t w = static_cast<size_t>(width);
    const size_t h = static_cast<size_t>(height);
    const size_t n = static_cast<size_t>(components);
    out.resize(w * h);

    uint64_t sum = 0;
    for (size_t y = 0; y < h; ++y) {
        const uint8_t* row = samples + y * static_cast<size_t>(stride);
        uint8_t* dst = out.data() + y * w;
        for (size_t x = 0; x < w; ++x) {
            const uint8_t v = row[x * n + static_cast<size_t>(component)];
            dst[x] = v;
            sum += v;
        }
    }

    const size_t count = w * h;
    *coveragePercent = count ? static_cast<float>(sum) / static_cast<float>(count) * (100.f / 255.f)
                            : 0.f;
}
#endif  // PDFFIX_HAVE_MUPDF

}  // namespace

std::vector<uint8_t> PageSeparation::toWireFormat() const {
    std::vector<uint8_t> b;
    b.reserve(64 + planes.size() * 56 + static_cast<size_t>(widthPx) *
                                           static_cast<size_t>(heightPx) * planes.size());

    putU32(b, kWireMagic);
    putU32(b, kWireVersion);
    putI32(b, pageIndex);
    putI32(b, widthPx);
    putI32(b, heightPx);
    putF32(b, pageWidthPt);
    putF32(b, pageHeightPt);
    putI32(b, static_cast<int32_t>(planes.size()));

    for (const InkPlane& plane : planes) {
        putI32(b, static_cast<int32_t>(plane.kind));
        putI32(b, static_cast<int32_t>(plane.name.size()));
        putBytes(b, reinterpret_cast<const uint8_t*>(plane.name.data()), plane.name.size());
        putF32(b, plane.rgb.r);
        putF32(b, plane.rgb.g);
        putF32(b, plane.rgb.b);
        putF32(b, plane.lab.l);
        putF32(b, plane.lab.a);
        putF32(b, plane.lab.b);
        putF32(b, plane.coveragePercent);
    }

    for (const InkPlane& plane : planes) {
        putBytes(b, plane.pixels.data(), plane.pixels.size());
    }

    return b;
}

PdfSeparationEngine::PdfSeparationEngine() = default;

PdfSeparationEngine::~PdfSeparationEngine() {
    std::lock_guard<std::mutex> lock(mutex_);
    closeDocumentLocked();
}

bool PdfSeparationEngine::isMupdfLinked() {
#if PDFFIX_HAVE_MUPDF
    return true;
#else
    return false;
#endif
}

const char* PdfSeparationEngine::mupdfVersion() {
#if PDFFIX_HAVE_MUPDF
    return FZ_VERSION;
#else
    return "";
#endif
}

size_t PdfSeparationEngine::imageMetadataCacheEntries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return metaCache_ ? metaCache_->byXref.size() : 0;
}

void runFzPageWithUsage(fz_context* ctx, fz_page* page, fz_device* dev, fz_matrix ctm,
                        RenderUsage usage, fz_cookie* cookie) {
    if (pdf_page* pdfPage = pdf_page_from_fz_page(ctx, page)) {
        pdf_run_page_with_usage(ctx, pdfPage, dev, ctm, renderUsageName(usage), cookie);
    } else {
        fz_run_page(ctx, page, dev, ctm, cookie);
    }
}

void PdfSeparationEngine::closeDocumentLocked() {
#if PDFFIX_HAVE_MUPDF
    auto* ctx = static_cast<fz_context*>(ctx_);
    if (ctx && doc_) {
        fz_drop_document(ctx, static_cast<fz_document*>(doc_));
    }
    doc_ = nullptr;
    if (metaCache_) metaCache_->clear();  // never outlives the document it describes
    if (ctx) {
        fz_drop_context(ctx);
    }
#else
    (void)doc_;
#endif
    ctx_ = nullptr;
    baseRaster_ = CachedRaster{};
    regionRaster_ = CachedRaster{};
}

void PdfSeparationEngine::closeDocument() {
    std::lock_guard<std::mutex> lock(mutex_);
    closeDocumentLocked();
}

int PdfSeparationEngine::pageCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
#if PDFFIX_HAVE_MUPDF
    if (!ctx_ || !doc_) return 0;
    auto* ctx = static_cast<fz_context*>(ctx_);
    auto* doc = static_cast<fz_document*>(doc_);

    int count = 0;
    fz_try(ctx) { count = fz_count_pages(ctx, doc); }
    fz_catch(ctx) {
        fz_report_error(ctx);
        count = 0;
    }
    return count;
#else
    return 0;
#endif
}

bool PdfSeparationEngine::loadDocument(const std::string& path, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    closeDocumentLocked();

#if !PDFFIX_HAVE_MUPDF
    (void)path;
    setError(error,
             "The LibreXpress native engine was built without libmupdf. Drop the MuPDF payload into "
             "app/src/main/cpp/third_party/mupdf and rebuild.");
    return false;
#else
    if (path.empty()) {
        setError(error, "Empty document path.");
        return false;
    }

    constexpr size_t kMupdfStoreBytes = 64u * 1024u * 1024u;
    fz_context* ctx = newMupdfContext(kMupdfStoreBytes);
    if (!ctx) {
        setError(error, "Cannot create the MuPDF context.");
        return false;
    }
    // ICC stays enabled so RGB/Lab content is colour managed into CMYK. DeviceCMYK inks
    // (e.g. 100% Cyan) still stay on their exact plates because pages are rendered into
    // the document's CMYK output intent; see plateColorspace().
    ctx_ = ctx;

    bool ok = false;
    fz_try(ctx) {
        fz_register_document_handlers(ctx);

        fz_document* doc = fz_open_document(ctx, path.c_str());
        if (!doc) fz_throw(ctx, FZ_ERROR_GENERIC, "Cannot open document.");
        doc_ = doc;

        if (fz_needs_password(ctx, doc)) {
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Document is encrypted and requires a password.");
        }
        if (fz_count_pages(ctx, doc) <= 0) {
            fz_throw(ctx, FZ_ERROR_GENERIC, "Document contains no pages.");
        }
        ok = true;
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        if (error) *error = message ? message : "Cannot open document.";
    }

    if (!ok) {
        closeDocumentLocked();
        return false;
    }

    if (error) error->clear();
    return true;
#endif
}

bool PdfSeparationEngine::extractPage(int pageIndex, int targetWidthPx, PageSeparation* out,
                                       std::string* error, bool cacheForSampling,
                                       RenderUsage usage) {
    std::lock_guard<std::mutex> lock(mutex_);

#if !PDFFIX_HAVE_MUPDF
    (void)pageIndex;
    (void)targetWidthPx;
    (void)out;
    setError(error, "The LibreXpress native engine was built without libmupdf.");
    return false;
#else
    if (!out) {
        setError(error, "Null output page.");
        return false;
    }
    if (!ctx_ || !doc_) {
        setError(error, "No document is loaded.");
        return false;
    }

    auto* ctx = static_cast<fz_context*>(ctx_);
    auto* doc = static_cast<fz_document*>(doc_);

    // ------------------------------------------------------------------
    // fz_try/fz_catch are setjmp/longjmp, so a longjmp would skip C++
    // destructors. All throwing work below uses plain C storage only; the
    // std::vector copies happen after the protected block, where nothing
    // can throw.
    // ------------------------------------------------------------------
    fz_page* pageHandle = nullptr;
    fz_separations* seps = nullptr;
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;

    // Spot metadata staged as fixed-size arrays so longjmp stays safe.
    char spotNames[FZ_MAX_SEPARATIONS][96];
    float spotLab[FZ_MAX_SEPARATIONS][3];
    bool spotHasLab[FZ_MAX_SEPARATIONS];
    float spotRgb[FZ_MAX_SEPARATIONS][3];
    bool spotHasRgb[FZ_MAX_SEPARATIONS];

    int width = 0;
    int height = 0;
    int components = 0;
    int spots = 0;
    int stride = 0;
    float pageWidthPt = 0.f;
    float pageHeightPt = 0.f;
    bool rendered = false;

    fz_var(pageHandle);
    fz_var(seps);
    fz_var(pix);
    fz_var(dev);

    std::memset(spotNames, 0, sizeof(spotNames));
    std::memset(spotLab, 0, sizeof(spotLab));
    std::memset(spotHasLab, 0, sizeof(spotHasLab));
    std::memset(spotRgb, 0, sizeof(spotRgb));
    std::memset(spotHasRgb, 0, sizeof(spotHasRgb));

    fz_try(ctx) {
        pageHandle = fz_load_page(ctx, doc, pageIndex);

        /*
         * pdf_page_separations() reports only true spot colorants; Cyan,
         * Magenta, Yellow and Black are filtered out as process inks, so they
         * always occupy the first four planes. Every entry returned here
         * becomes its own plate.
         */
        seps = fz_page_separations(ctx, pageHandle);
        if (seps) {
            spots = fz_count_separations(ctx, seps);
            /*
             * Separations default to FZ_SEPARATION_COMPOSITE, which folds them
             * into the process planes. FZ_SEPARATION_SPOT is what produces a
             * distinct ink plane in the pixmap (equivalent to mutool draw -M 2).
             */
            for (int i = 0; i < spots; ++i) {
                fz_set_separation_behavior(ctx, seps, i, FZ_SEPARATION_SPOT);
            }
        } else {
            // Force overprint simulation for pages that declare OP but no spots.
            seps = fz_new_separations(ctx, 0);
        }

        const fz_rect bounds = fz_bound_page(ctx, pageHandle);  // CropBox at 72 dpi, y down
        pageWidthPt = bounds.x1 - bounds.x0;
        pageHeightPt = bounds.y1 - bounds.y0;
        if (!std::isfinite(bounds.x0) || !std::isfinite(bounds.y0) ||
            !std::isfinite(pageWidthPt) || !std::isfinite(pageHeightPt) ||
            pageWidthPt <= 1.f || pageHeightPt <= 1.f) {
            fz_throw(ctx, FZ_ERROR_GENERIC, "Page has degenerate dimensions.");
        }

        width = std::clamp(targetWidthPx, 64, kMaxRasterWidth);
        const float zoom = static_cast<float>(width) / pageWidthPt;
        const double scaledHeight = static_cast<double>(pageHeightPt) * zoom;
        if (!std::isfinite(scaledHeight) || scaledHeight > std::numeric_limits<int>::max() - 1.0)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page raster height is not representable.");
        height = std::max(1, static_cast<int>(std::lround(scaledHeight)));

        pix = fz_new_pixmap(ctx, plateColorspace(ctx, doc), width, height, seps, 0);
        // Subtractive pixmaps clear to 0, i.e. no ink on paper.
        fz_clear_pixmap(ctx, pix);

        dev = fz_new_draw_device(ctx, fz_identity, pix);
        const fz_matrix ctm =
            fz_concat(fz_scale(zoom, zoom), fz_translate(-bounds.x0, -bounds.y0));
        runFzPageWithUsage(ctx, pageHandle, dev, ctm, usage, nullptr);
        fz_close_device(ctx, dev);

        components = fz_pixmap_components(ctx, pix);
        spots = fz_pixmap_spots(ctx, pix);
        stride = fz_pixmap_stride(ctx, pix);
        if (components != 4 + spots) {
            fz_throw(ctx, FZ_ERROR_GENERIC,
                     "Unexpected pixmap layout: %d components for 4 process + %d spot planes.",
                     components, spots);
        }

        // Stage spot names and alternate tint colours.
        for (int s = 0; s < spots; ++s) {
            const char* name = seps ? fz_separation_name(ctx, seps, s) : nullptr;
            copyUtf8Truncated(spotNames[s], sizeof(spotNames[s]), name ? name : "Spot");

            /*
             * The alternate (tint) colour is what the designer intended this spot
             * to look like when printed. MuPDF resolves the PDF tint transform
             * into CIE Lab; lcms2 turns that into sRGB for the swatch.
             */
            stageSpotAppearance(ctx, seps, s, spotLab[s], &spotHasLab[s], spotRgb[s],
                                &spotHasRgb[s]);
        }

        rendered = true;
    }
    fz_always(ctx) {
        fz_drop_device(ctx, dev);
        if (!rendered) {
            fz_drop_pixmap(ctx, pix);
            pix = nullptr;
        }
        fz_drop_page(ctx, pageHandle);
        // `seps` owns our behaviour overrides; the pixmap kept its own reference.
        fz_drop_separations(ctx, seps);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        if (error) *error = message ? message : "Failed to rasterise the page.";
    }

    if (!rendered || !pix) {
        return false;
    }

    // ---- Nothing below uses fz_try/fz_throw; safe to use C++ containers. ----
    const uint8_t* samples = fz_pixmap_samples(ctx, pix);
    if (!samples) {
        fz_drop_pixmap(ctx, pix);
        setError(error, "Pixmap has no sample buffer.");
        return false;
    }

    PageSeparation page;
    page.usage = usage;
    page.pageIndex = pageIndex;
    page.widthPx = width;
    page.heightPx = height;
    page.pageWidthPt = pageWidthPt;
    page.pageHeightPt = pageHeightPt;
    page.planes.reserve(static_cast<size_t>(components));

    static const InkKind kProcessKinds[4] = {kInkCyan, kInkMagenta, kInkYellow, kInkBlack};
    static const char* kProcessNames[4] = {"Cyan", "Magenta", "Yellow", "Black"};
    /*
     * Solid sRGB appearance of each process ink. The compositor uses these as
     * multiplicative absorption filters, so a plate value of 255 removes the
     * complementary primary completely.
     */
    static const RgbF kProcessSolids[4] = {
        {0.f, 1.f, 1.f},   // Cyan absorbs red
        {1.f, 0.f, 1.f},   // Magenta absorbs green
        {1.f, 1.f, 0.f},   // Yellow absorbs blue
        {0.05f, 0.05f, 0.05f},
    };

    try {
        for (int i = 0; i < 4; ++i) {
            InkPlane plane;
            plane.kind = kProcessKinds[i];
            plane.name = kProcessNames[i];
            plane.rgb = kProcessSolids[i];
            extractPlane(samples, width, height, components, stride, i, plane.pixels,
                         &plane.coveragePercent);
            page.planes.push_back(std::move(plane));
        }

        for (int s = 0; s < spots; ++s) {
            InkPlane plane;
            plane.kind = kInkSpot;
            plane.name = spotNames[s];

            if (spotHasLab[s]) {
                plane.lab = LabF{spotLab[s][0], spotLab[s][1], spotLab[s][2]};
            }
            if (spotHasRgb[s]) {
                plane.rgb = RgbF{spotRgb[s][0], spotRgb[s][1], spotRgb[s][2]};
            } else if (spotHasLab[s]) {
                plane.rgb = labToSrgb(plane.lab);
            } else {
                plane.rgb = RgbF{0.55f, 0.55f, 0.55f};
            }

            extractPlane(samples, width, height, components, stride, 4 + s, plane.pixels,
                         &plane.coveragePercent);
            page.planes.push_back(std::move(plane));
        }

        // Build the new cache completely before touching `raster_`, so a failure
        // leaves the previous cached raster intact.
        CachedRaster nextRaster;
        nextRaster.usage = usage;
        nextRaster.pageIndex = pageIndex;
        nextRaster.width = width;
        nextRaster.height = height;
        nextRaster.stride = stride;
        nextRaster.components = components;
        nextRaster.spots = spots;
        const size_t sampleBytes = static_cast<size_t>(stride) * static_cast<size_t>(height);
        if (cacheForSampling) {
            nextRaster.samples.assign(samples, samples + sampleBytes);
            nextRaster.samplingId = nextSamplingId.fetch_add(1);
            page.samplingId = nextRaster.samplingId;
        }

        fz_drop_pixmap(ctx, pix);
        pix = nullptr;

        if (cacheForSampling) {
            baseRaster_ = std::move(nextRaster);
            regionRaster_ = CachedRaster{};
        }
        *out = std::move(page);
    } catch (...) {
        if (pix) fz_drop_pixmap(ctx, pix);
        setError(error, "Out of memory while extracting page separations.");
        return false;
    }

    if (error) error->clear();
    return true;
#endif
}

bool PdfSeparationEngine::extractRegion(int pageIndex, float x0Pt, float y0Pt, float x1Pt,
                                         float y1Pt, float scale, PageSeparation* out,
                                         std::string* error, RenderUsage usage) {
    std::lock_guard<std::mutex> lock(mutex_);

#if !PDFFIX_HAVE_MUPDF
    (void)pageIndex;
    (void)x0Pt;
    (void)y0Pt;
    (void)x1Pt;
    (void)y1Pt;
    (void)scale;
    (void)out;
    setError(error, "The LibreXpress native engine was built without libmupdf.");
    return false;
#else
    if (!out) {
        setError(error, "Null output page.");
        return false;
    }
    if (!ctx_ || !doc_) {
        setError(error, "No document is loaded.");
        return false;
    }
    if (scale <= 0.f || !std::isfinite(scale)) {
        setError(error, "Invalid region scale.");
        return false;
    }
    if (!std::isfinite(x0Pt) || !std::isfinite(y0Pt) ||
        !std::isfinite(x1Pt) || !std::isfinite(y1Pt) || x1Pt <= x0Pt || y1Pt <= y0Pt) {
        setError(error, "Invalid region bounds.");
        return false;
    }

    auto* ctx = static_cast<fz_context*>(ctx_);
    auto* doc = static_cast<fz_document*>(doc_);

    fz_page* pageHandle = nullptr;
    fz_separations* seps = nullptr;
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;

    char spotNames[FZ_MAX_SEPARATIONS][96];
    float spotLab[FZ_MAX_SEPARATIONS][3];
    bool spotHasLab[FZ_MAX_SEPARATIONS];
    float spotRgb[FZ_MAX_SEPARATIONS][3];
    bool spotHasRgb[FZ_MAX_SEPARATIONS];

    int width = 0;
    int height = 0;
    int components = 0;
    int spots = 0;
    int stride = 0;
    float pageWidthPt = 0.f;
    float pageHeightPt = 0.f;
    bool rendered = false;

    fz_var(pageHandle);
    fz_var(seps);
    fz_var(pix);
    fz_var(dev);

    std::memset(spotNames, 0, sizeof(spotNames));
    std::memset(spotLab, 0, sizeof(spotLab));
    std::memset(spotHasLab, 0, sizeof(spotHasLab));
    std::memset(spotRgb, 0, sizeof(spotRgb));
    std::memset(spotHasRgb, 0, sizeof(spotHasRgb));

    fz_try(ctx) {
        pageHandle = fz_load_page(ctx, doc, pageIndex);
        seps = fz_page_separations(ctx, pageHandle);
        if (seps) {
            spots = fz_count_separations(ctx, seps);
            for (int i = 0; i < spots; ++i) {
                fz_set_separation_behavior(ctx, seps, i, FZ_SEPARATION_SPOT);
            }
        } else {
            seps = fz_new_separations(ctx, 0);
        }

        const fz_rect bounds = fz_bound_page(ctx, pageHandle);
        pageWidthPt = bounds.x1 - bounds.x0;
        pageHeightPt = bounds.y1 - bounds.y0;
        if (!std::isfinite(bounds.x0) || !std::isfinite(bounds.y0) ||
            !std::isfinite(pageWidthPt) || !std::isfinite(pageHeightPt) ||
            pageWidthPt <= 1.f || pageHeightPt <= 1.f) {
            fz_throw(ctx, FZ_ERROR_GENERIC, "Page has degenerate dimensions.");
        }

        const float rx0 = std::clamp(x0Pt, 0.f, pageWidthPt);
        const float ry0 = std::clamp(y0Pt, 0.f, pageHeightPt);
        // Validate before std::clamp: at the far page edge its lower
        // bound would otherwise exceed the upper bound (undefined behaviour).
        if (rx0 >= pageWidthPt || ry0 >= pageHeightPt ||
            rx0 + 1e-3f > pageWidthPt || ry0 + 1e-3f > pageHeightPt)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Region lies outside the page.");
        const float rx1 = std::clamp(x1Pt, rx0 + 1e-3f, pageWidthPt);
        const float ry1 = std::clamp(y1Pt, ry0 + 1e-3f, pageHeightPt);
        const float regionWPt = rx1 - rx0;
        const float regionHPt = ry1 - ry0;
        if (regionWPt <= 0.f || regionHPt <= 0.f)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Region has degenerate dimensions.");

        width = static_cast<int>(std::lround(std::clamp(
            static_cast<double>(regionWPt) * scale, 64.0, static_cast<double>(kMaxRasterWidth))));
        height = static_cast<int>(std::lround(std::clamp(
            static_cast<double>(regionHPt) * scale, 64.0, static_cast<double>(kMaxRasterWidth))));
        const float sx = static_cast<float>(width) / regionWPt;
        const float sy = static_cast<float>(height) / regionHPt;

        pix = fz_new_pixmap(ctx, plateColorspace(ctx, doc), width, height, seps, 0);
        fz_clear_pixmap(ctx, pix);

        dev = fz_new_draw_device(ctx, fz_identity, pix);
        // fz_concat(a, b) applies a first: move the region's corner to the origin (in points), then scale.
        const fz_matrix ctm =
            fz_concat(fz_translate(-(bounds.x0 + rx0), -(bounds.y0 + ry0)), fz_scale(sx, sy));
        runFzPageWithUsage(ctx, pageHandle, dev, ctm, usage, nullptr);
        fz_close_device(ctx, dev);

        components = fz_pixmap_components(ctx, pix);
        spots = fz_pixmap_spots(ctx, pix);
        stride = fz_pixmap_stride(ctx, pix);
        if (components != 4 + spots) {
            fz_throw(ctx, FZ_ERROR_GENERIC,
                     "Unexpected pixmap layout: %d components for 4 process + %d spot planes.",
                     components, spots);
        }

        for (int s = 0; s < spots; ++s) {
            const char* name = seps ? fz_separation_name(ctx, seps, s) : nullptr;
            copyUtf8Truncated(spotNames[s], sizeof(spotNames[s]), name ? name : "Spot");

            stageSpotAppearance(ctx, seps, s, spotLab[s], &spotHasLab[s], spotRgb[s],
                                &spotHasRgb[s]);
        }

        rendered = true;
    }
    fz_always(ctx) {
        fz_drop_device(ctx, dev);
        if (!rendered) {
            fz_drop_pixmap(ctx, pix);
            pix = nullptr;
        }
        fz_drop_page(ctx, pageHandle);
        fz_drop_separations(ctx, seps);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        if (error) *error = message ? message : "Failed to rasterise the region.";
    }

    if (!rendered || !pix) {
        return false;
    }

    const uint8_t* samples = fz_pixmap_samples(ctx, pix);
    if (!samples) {
        fz_drop_pixmap(ctx, pix);
        setError(error, "Pixmap has no sample buffer.");
        return false;
    }

    PageSeparation page;
    page.usage = usage;
    page.pageIndex = pageIndex;
    page.widthPx = width;
    page.heightPx = height;
    page.pageWidthPt = pageWidthPt;
    page.pageHeightPt = pageHeightPt;
    page.planes.reserve(static_cast<size_t>(components));

    static const InkKind kProcessKinds[4] = {kInkCyan, kInkMagenta, kInkYellow, kInkBlack};
    static const char* kProcessNames[4] = {"Cyan", "Magenta", "Yellow", "Black"};
    static const RgbF kProcessSolids[4] = {
        {0.f, 1.f, 1.f},
        {1.f, 0.f, 1.f},
        {1.f, 1.f, 0.f},
        {0.05f, 0.05f, 0.05f},
    };

    try {
        for (int i = 0; i < 4; ++i) {
            InkPlane plane;
            plane.kind = kProcessKinds[i];
            plane.name = kProcessNames[i];
            plane.rgb = kProcessSolids[i];
            extractPlane(samples, width, height, components, stride, i, plane.pixels,
                         &plane.coveragePercent);
            page.planes.push_back(std::move(plane));
        }

        for (int s = 0; s < spots; ++s) {
            InkPlane plane;
            plane.kind = kInkSpot;
            plane.name = spotNames[s];

            if (spotHasLab[s]) {
                plane.lab = LabF{spotLab[s][0], spotLab[s][1], spotLab[s][2]};
            }
            if (spotHasRgb[s]) {
                plane.rgb = RgbF{spotRgb[s][0], spotRgb[s][1], spotRgb[s][2]};
            } else if (spotHasLab[s]) {
                plane.rgb = labToSrgb(plane.lab);
            } else {
                plane.rgb = RgbF{0.55f, 0.55f, 0.55f};
            }

            extractPlane(samples, width, height, components, stride, 4 + s, plane.pixels,
                         &plane.coveragePercent);
            page.planes.push_back(std::move(plane));
        }

        CachedRaster nextRaster;
        nextRaster.usage = usage;
        nextRaster.pageIndex = pageIndex;
        nextRaster.width = width;
        nextRaster.height = height;
        nextRaster.stride = stride;
        nextRaster.components = components;
        nextRaster.spots = spots;
        const size_t sampleBytes = static_cast<size_t>(stride) * static_cast<size_t>(height);
        nextRaster.samples.assign(samples, samples + sampleBytes);
        nextRaster.samplingId = nextSamplingId.fetch_add(1);
        page.samplingId = nextRaster.samplingId;

        fz_drop_pixmap(ctx, pix);
        pix = nullptr;

        regionRaster_ = std::move(nextRaster);
        *out = std::move(page);
    } catch (...) {
        if (pix) fz_drop_pixmap(ctx, pix);
        setError(error, "Out of memory while extracting region separations.");
        return false;
    }

    if (error) error->clear();
    return true;
#endif
}

bool PdfSeparationEngine::sampleInk(const PageSeparation& displayed, int x, int y, bool fromRegion,
                                    InkSample* out) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!out) return false;
    const CachedRaster& raster = fromRegion ? regionRaster_ : baseRaster_;
    if (!displayed.samplingId || raster.samplingId != displayed.samplingId ||
        raster.usage != displayed.usage ||
        raster.pageIndex != displayed.pageIndex || raster.width != displayed.widthPx ||
        raster.height != displayed.heightPx ||
        raster.components != static_cast<int>(displayed.planes.size())) return false;
    if (x < 0 || y < 0 || x >= raster.width || y >= raster.height) return false;
    if (raster.samples.empty()) return false;

    const size_t components = static_cast<size_t>(raster.components);
    const size_t stride = raster.stride > 0
                              ? static_cast<size_t>(raster.stride)
                              : static_cast<size_t>(raster.width) * components;
    const size_t offset = static_cast<size_t>(y) * stride + static_cast<size_t>(x) * components;
    if (offset + components > raster.samples.size()) return false;

    InkSample sample;
    sample.channelCount = std::min(raster.components, InkSample::kMaxChannels);

    float tac = 0.f;
    for (int i = 0; i < sample.channelCount; ++i) {
        const float percent = static_cast<float>(raster.samples[offset + static_cast<size_t>(i)]) *
                              (100.f / 255.f);
        sample.values[i] = percent;
        // Standard TAC sums the four process inks only; spot inks are reported
        // separately because they are not part of the process build-up limit.
        if (i < 4) tac += percent;
    }
    sample.tac = tac;

    *out = sample;
    return true;
}

bool PdfSeparationEngine::detectUnsupportedVisibility(int pageIndex,
                                                        std::vector<std::string>* warningsOut,
                                                        std::string* error) const {
    if (warningsOut) warningsOut->clear();
    std::lock_guard<std::mutex> lock(mutex_);
#if !PDFFIX_HAVE_MUPDF
    (void)pageIndex;
    setError(error, "The LibreXpress native engine was built without libmupdf.");
    return false;
#else
    if (!ctx_ || !doc_) {
        setError(error, "No document is loaded.");
        return false;
    }
    auto* ctx = static_cast<fz_context*>(ctx_);
    auto* doc = static_cast<fz_document*>(doc_);
    pdf_document* pdf = pdf_specifics(ctx, doc);
    if (!pdf) return true;

    bool hasBaseOffPrintOn = false;
    bool hasOcmdVe = false;
    fz_page* pageHandle = nullptr;
    fz_var(pageHandle);

    fz_try(ctx) {
        pdf_obj* root = pdf_dict_get(ctx, pdf_trailer(ctx, pdf), PDF_NAME(Root));
        pdf_obj* ocProps = pdf_dict_get(ctx, root, PDF_NAME(OCProperties));
        if (ocProps) {
            pdf_obj* d = pdf_dict_get(ctx, ocProps, PDF_NAME(D));
            pdf_obj* baseState = d ? pdf_dict_get(ctx, d, PDF_NAME(BaseState)) : nullptr;
            const bool baseOff = baseState && pdf_name_eq(ctx, baseState, PDF_NAME(OFF));
            pdf_obj* offArr = d ? pdf_dict_get(ctx, d, PDF_NAME(OFF)) : nullptr;
            pdf_obj* onArr = d ? pdf_dict_get(ctx, d, PDF_NAME(ON)) : nullptr;
            pdf_obj* ocgs = pdf_dict_get(ctx, ocProps, PDF_NAME(OCGs));
            const int n = pdf_is_array(ctx, ocgs) ? std::min(pdf_array_len(ctx, ocgs), 512) : 0;
            for (int i = 0; i < n; ++i) {
                pdf_obj* ocg = pdf_array_get(ctx, ocgs, i);
                if (!pdf_is_dict(ctx, ocg)) continue;
                bool isOff = baseOff;
                if (pdf_is_array(ctx, offArr)) {
                    const int m = std::min(pdf_array_len(ctx, offArr), 512);
                    for (int j = 0; j < m; ++j) {
                        if (pdf_objcmp(ctx, pdf_array_get(ctx, offArr, j), ocg) == 0) {
                            isOff = true;
                            break;
                        }
                    }
                }
                if (pdf_is_array(ctx, onArr)) {
                    const int m = std::min(pdf_array_len(ctx, onArr), 512);
                    for (int j = 0; j < m; ++j) {
                        if (pdf_objcmp(ctx, pdf_array_get(ctx, onArr, j), ocg) == 0) {
                            isOff = false;
                            break;
                        }
                    }
                }
                if (isOff) {
                    pdf_obj* usageDict = pdf_dict_get(ctx, ocg, PDF_NAME(Usage));
                    pdf_obj* printDict = usageDict ? pdf_dict_get(ctx, usageDict, PDF_NAME(Print)) : nullptr;
                    pdf_obj* printState = printDict ? pdf_dict_gets(ctx, printDict, "PrintState") : nullptr;
                    if (printState && pdf_name_eq(ctx, printState, PDF_NAME(ON))) {
                        hasBaseOffPrintOn = true;
                        break;
                    }
                }
            }
        }
        if (pageIndex >= 0 && pageIndex < fz_count_pages(ctx, doc)) {
            pageHandle = fz_load_page(ctx, doc, pageIndex);
            if (pdf_page* pp = pdf_page_from_fz_page(ctx, pageHandle)) {
                pdf_obj* res = pdf_page_resources(ctx, pp);
                pdf_obj* props = res ? pdf_dict_get(ctx, res, PDF_NAME(Properties)) : nullptr;
                const int pn = pdf_is_dict(ctx, props) ? std::min(pdf_dict_len(ctx, props), 512) : 0;
                for (int i = 0; i < pn; ++i) {
                    pdf_obj* val = pdf_dict_get_val(ctx, props, i);
                    if (pdf_is_dict(ctx, val) && pdf_name_eq(ctx, pdf_dict_get(ctx, val, PDF_NAME(Type)), PDF_NAME(OCMD)) &&
                        pdf_is_array(ctx, pdf_dict_get(ctx, val, PDF_NAME(VE)))) {
                        hasOcmdVe = true;
                        break;
                    }
                }
            }
        }
    }
    fz_always(ctx) {
        if (pageHandle) fz_drop_page(ctx, pageHandle);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        setError(error, message ? message : "Failed to inspect visibility metadata.");
        return false;
    }

    if (warningsOut) {
        if (hasBaseOffPrintOn) {
            warningsOut->push_back(
                "Unsupported OCG configuration: a layer that is OFF by default with PrintState=ON "
                "remains hidden in MuPDF 1.28.7 Print rendering.");
        }
        if (hasOcmdVe) {
            warningsOut->push_back(
                "Unsupported OCMD visibility expression (/VE): MuPDF 1.28.7 treats /VE as visible.");
        }
    }
    return true;
#endif
}

}  // namespace pdffix
