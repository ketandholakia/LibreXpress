#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace pdffix {

struct PageObjects;
struct PageGeometry;  // see ObjectModel.h
struct ScanOptions;   // see ImageInspection.h
struct ImageResource;
namespace imgmeta {
struct MetadataCache;  // see ImageMetadataReader.h
}
struct PageImageScan;

/** PDF rendering usage intent (ISO 32000-1 §8.11.4.4, §12.5.3). */
enum class RenderUsage {
    View = 0,
    Print = 1
};

inline const char* renderUsageName(RenderUsage usage) {
    return usage == RenderUsage::Print ? "Print" : "View";
}

/** The five plate families LibreXpress understands. Mirrors `InkKind` on the Kotlin side. */
enum InkKind : int32_t {
    kInkCyan = 0,
    kInkMagenta = 1,
    kInkYellow = 2,
    kInkBlack = 3,
    kInkSpot = 4,
};

struct RgbF {
    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
};

struct LabF {
    float l = 0.f;
    float a = 0.f;
    float b = 0.f;
};

/** One rendered ink plate: an 8-bit grayscale buffer where 0 = no ink, 255 = solid. */
struct InkPlane {
    InkKind kind = kInkSpot;
    /** Spot/Pantone name, e.g. "PANTONE 485 C". Empty for process inks. */
    std::string name;
    RgbF rgb;
    LabF lab;
    /** Mean ink coverage over the whole plate, 0..100. */
    float coveragePercent = 0.f;
    /** width * height bytes, row-major, no padding. */
    std::vector<uint8_t> pixels;
};

/** Everything the UI needs about a single page. */
struct PageSeparation {
    /** Opaque sampling identity, unique across engines, documents and render calls.
     * Not serialized and not part of the rendered plate data. Zero = not cached. */
    std::uint64_t samplingId = 0;
    RenderUsage usage = RenderUsage::View;
    int pageIndex = 0;
    int widthPx = 0;
    int heightPx = 0;
    /** Page bounds in PostScript points (1/72 in) as MuPDF reports them. */
    float pageWidthPt = 0.f;
    float pageHeightPt = 0.f;
    std::vector<InkPlane> planes;

    /**
     * Encodes this page for a single JNI crossing. Layout is documented in
     * PdfSeparationEngine.cpp and mirrored by PdfWireFormat.kt:
     *
     *   u32 magic 'PDFX' | u32 version | i32 w | i32 h | f32 wPt | f32 hPt
     *   i32 channelCount
     *   per channel: i32 kind | i32 nameLen | name bytes | f32 r,g,b | f32 L,a,b
     *                | f32 coverage
     *   payload: width*height bytes per channel, in declaration order
     */
    std::vector<uint8_t> toWireFormat() const;
};

/** What a comparison has to know about a document besides its pages. */
struct PdfFileFacts {
    bool isPdf = false;
    /** The file was damaged and MuPDF rebuilt its object table. Can become true while pages are read. */
    bool repaired = false;
    /** Identifies the output intent's profile; "" without one. Equal profiles give equal text. */
    std::string outputIntent;
};

/** Ink percentages under a single pixel, plus Total Area Coverage. */
struct InkSample {
    static constexpr int kMaxChannels = 32;
    int channelCount = 0;
    /** Per-channel ink coverage 0..100, in page channel order. */
    float values[kMaxChannels] = {};
    /** Sum of all channel coverages 0..100*n (the TAC metric). */
    float tac = 0.f;
};

/**
 * Page separation engine.
 *
 * Owns the `fz_context` / `fz_document` pair and is safe to call from any thread;
 * MuPDF itself is single threaded per context so every entry point that uses it takes `mutex_`.
 *
 * Rendering strategy: a page is rasterised exactly once into a
 * device-CMYK pixmap that carries one extra plane per active spot separation.
 * MuPDF's subtractive pixmaps store ink coverage directly (0 = paper, 255 =
 * solid), so each plane is a straight copy-out of that buffer. Toggling plates,
 * soloing and TAC analysis are done later by the compositor and never
 * re-rasterise the document.
 */
class PdfSeparationEngine {
public:
    PdfSeparationEngine();
    ~PdfSeparationEngine();

    PdfSeparationEngine(const PdfSeparationEngine&) = delete;
    PdfSeparationEngine& operator=(const PdfSeparationEngine&) = delete;

    /** True when the build was linked against a real libmupdf. */
    static bool isMupdfLinked();

    /** MuPDF version string (for example "1.28.0"), or "" when built without libmupdf. */
    static const char* mupdfVersion();

    /**
     * Opens (and holds) a document. On failure returns false and fills `error`.
     * A previously open document is closed first.
     */
    bool loadDocument(const std::string& path, std::string* error);

    /** Releases the open document and its file handle; pageCount() becomes 0. */
    void closeDocument();

    int pageCount() const;

    /**
     * Rasterises one page and extracts every ink plate.
     *
     * @param targetWidthPx Raster width in pixels; height follows the page aspect.
     *                      Clamped to [64, kMaxRasterWidth].
     * @param out           Filled on success.
     * @param error         Filled on failure.
     * @param cacheForSampling False for background/inspection passes; preserves
     *                      both displayed base and region sampling rasters.
     */
    bool extractPage(int pageIndex, int targetWidthPx, PageSeparation* out, std::string* error,
                     bool cacheForSampling = true, RenderUsage usage = RenderUsage::View);

    /**
     * Rasterises a sub-region of [pageIndex] (in page points relative to CropBox
     * origin) at [scale] pixels per point. `cacheForSampling` as in extractPage.
     * MuPDF leaves out content it cannot read and still succeeds; `contentErrors` (optional)
     * receives how often that happened.
     */
    bool extractRegion(int pageIndex, float x0Pt, float y0Pt, float x1Pt, float y1Pt, float scale,
                       PageSeparation* out, std::string* error,
                       RenderUsage usage = RenderUsage::View, bool cacheForSampling = true,
                       int* contentErrors = nullptr);

    /**
     * extractRegion for many regions of one page: the page is read once and kept until another page, usage or
     * document is asked for. With many copies of one artwork on a page, reading it again for every region is slow.
     * Never cached for sampling. The height is drawn at scale * heightScale: a page that was made shorter by a factor
     * is drawn in its first proportions with 1 / factor.
     */
    bool extractRegionKeepingPage(int pageIndex, float x0Pt, float y0Pt, float x1Pt, float y1Pt, float scale,
                                  PageSeparation* out, std::string* error, RenderUsage usage = RenderUsage::Print,
                                  int* contentErrors = nullptr, double heightScale = 1);

    /**
     * Shows only `areaPt` (x0, y0, x1, y1 in points from the visible page's top-left) of a page, turned clockwise by
     * another `rotation` degrees. Changes the loaded document in memory, never the file; loading it again undoes it.
     */
    bool showOnlyArea(int pageIndex, const float areaPt[4], int rotation, std::string* error);

    bool fileFacts(PdfFileFacts* out, std::string* error);

    bool detectUnsupportedVisibility(int pageIndex, std::vector<std::string>* warningsOut,
                                     std::string* error) const;

    /** Shared MuPDF-level visibility-limitation check (ctx/doc are fz_context* / fz_document*). */
    static bool detectPrintVisibilityLimitations(void* fzCtx, void* fzDoc, int pageIndex,
                                                 std::vector<std::string>* warningsOut,
                                                 std::string* error);

    /**
     * Reads ink percentages only for the exact displayed render (including its
     * engine/document generation, region origin and scale via samplingId).
     * Returns false on any cache identity/dimension/channel mismatch or invalid coordinates.
     * Takes only `rasterMutex_`, so it never waits for a scan or render running on another thread.
     */
    bool sampleInk(const PageSeparation& displayed, int x, int y, bool fromRegion, InkSample* out) const;

    /**
     * Object-model pass: records every painted object of a page (original colour space and
     * values, clipped bounds, flattened path geometry). Coordinates are page points from the
     * crop box's top-left, independent of any raster width. Implemented in ObjectScanner.cpp.
     */
    bool scanObjects(int pageIndex, PageObjects* out, std::string* error);

    /**
     * Same scan with optional image detail (Phase 7.2). options.imageDetail == None is exactly the call above.
     * Geometry adds one ImageObservation per observed image paint; Identity also attributes each paint to its
     * resource through the image identity adapter (self-test gated; Option C fallback to Geometry).
     * PageObjects are identical in every mode. `images` may be null only for ImageDetail::None.
     */
    bool scanObjects(int pageIndex, const ScanOptions& options, PageObjects* out, PageImageScan* images,
                     std::string* error);

    /** Page boxes (Trim / Bleed) and fonts of a PDF page. Implemented in PageGeometry.cpp. */
    bool pageGeometry(int pageIndex, PageGeometry* out, std::string* error);

    /**
     * Declared metadata of one image XObject by object number, without painting it (Phase 7.3). Works for objects that
     * are not images or not streams: every field is then Unavailable with the reason. Never cached, never decodes
     * pixels. Intended for tests and for the 7.4 inventory of resources that no page paints.
     */
    bool describeImageObject(int xref, ImageResource* out, std::string* error);

    /** Number of image XObject resources whose metadata is cached for the loaded document (Phase 7.3; tests). */
    size_t imageMetadataCacheEntries() const;

    static constexpr int kMaxRasterWidth = 4096;

private:
    struct CachedRaster {
        std::uint64_t samplingId = 0;
        RenderUsage usage = RenderUsage::View;
        int pageIndex = -1;
        int width = 0;
        int height = 0;
        int stride = 0;
        int components = 0;
        int spots = 0;
        std::vector<uint8_t> samples;
    };

    void closeDocumentLocked();
    void dropKeptPageLocked();
    bool extractRegionImpl(int pageIndex, float x0Pt, float y0Pt, float x1Pt, float y1Pt, float scale,
                           PageSeparation* out, std::string* error, RenderUsage usage, bool cacheForSampling,
                           bool keepPage, int* contentErrors, double heightScale);

    mutable std::mutex mutex_;
    void* ctx_ = nullptr;  // fz_context*
    void* doc_ = nullptr;  // fz_document*
    /** The page of extractRegionKeepingPage. Guarded by mutex_. */
    void* keptPage_ = nullptr;  // fz_display_list*
    int keptPageIndex_ = -1;
    RenderUsage keptPageUsage_ = RenderUsage::View;
    int keptPageErrors_ = 0;
    /** Guards only the two rasters below, for short copies. Lock order: `mutex_`, then `rasterMutex_`. */
    mutable std::mutex rasterMutex_;
    CachedRaster baseRaster_;
    CachedRaster regionRaster_;
    /** Image resource metadata of the loaded document; cleared on load/close (Phase 7.3). Guarded by mutex_. */
    std::unique_ptr<imgmeta::MetadataCache> metaCache_;
};

}  // namespace pdffix
