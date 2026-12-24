// Phase 8.0 Stage C spike: MuPDF banded raster / separation feasibility for print export.
// Development spike: not a CTest target, never packaged. Uses an INDEPENDENT fz_context (newMupdfContext) and
// never touches PdfSeparationEngine state except in the `engine` / `concurrent` subcommands (own engine instance).
//
//   phase8_raster_spike equiv  <pdf> <page> <dpi> <box>
//   phase8_raster_spike engine <pdf> <page> <width>
//   phase8_raster_spike boxes  <pdf>
//   phase8_raster_spike fold   <pdf> <page> <dpi>
//   phase8_raster_spike colour <pdf> <pdf_with_outputintent> <page> <dpi>
//   phase8_raster_spike tiffout <pdf> <page> <dpi> <box> <outdir> <name> <mode> [flags]
//   phase8_raster_spike perf   <pdf> <page> <dpi> <compression>
//   phase8_raster_spike cancel <pdf> <page> <dpi> <delay_ms> <cookie:0|1>
//   phase8_raster_spike limits
//   phase8_raster_spike concurrent <pdf>
//
// All MuPDF calls that can throw live in small helpers that use only POD locals (fz_try/longjmp safety).
#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#include <tiffio.h>

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "CmykDisplay.h"
#include "MupdfContext.h"
#include "PdfSeparationEngine.h"

using Clock = std::chrono::steady_clock;
static double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

// ---------------------------------------------------------------------------------------------------------------
// MuPDF helpers (POD locals only inside fz_try)
// ---------------------------------------------------------------------------------------------------------------
struct PageRender {
    fz_page* page = nullptr;
    fz_display_list* dl = nullptr;
    fz_separations* seps = nullptr;
    fz_rect box{};         // selected box in device space (CropBox top-left origin), 72 dpi
    fz_rect crop{};
    fz_matrix ctm{};
    int W = 0, H = 0;
    int nspots = 0;        // separations known on the page (any behaviour)
    char names[32][96];
    int beh[32];
    int overprint = 0;
};

static fz_context* gctx = nullptr;
static char gerr[512];

static fz_document* openDoc(const char* path) {
    fz_document* doc = nullptr;
    fz_try(gctx) {
        fz_register_document_handlers(gctx);
        doc = fz_open_document(gctx, path);
    }
    fz_catch(gctx) {
        std::snprintf(gerr, sizeof gerr, "%s", fz_caught_message(gctx));
        doc = nullptr;
    }
    return doc;
}

static int pageCount(fz_document* doc) {
    int n = 0;
    fz_try(gctx) { n = fz_count_pages(gctx, doc); }
    fz_catch(gctx) { n = 0; }
    return n;
}

static fz_colorspace* planeCs(fz_document* doc) {
    // identical rule to PdfSeparationEngine::plateColorspace
    fz_colorspace* oi = fz_document_output_intent(gctx, doc);
    if (oi && fz_colorspace_type(gctx, oi) == FZ_COLORSPACE_CMYK && fz_colorspace_n(gctx, oi) == 4) return oi;
    return fz_device_cmyk(gctx);
}

enum BoxSel { BoxMedia = FZ_MEDIA_BOX, BoxCrop = FZ_CROP_BOX, BoxBleed = FZ_BLEED_BOX, BoxTrim = FZ_TRIM_BOX, BoxArt = FZ_ART_BOX };
static int parseBox(const std::string& s) {
    if (s == "media") return BoxMedia;
    if (s == "crop") return BoxCrop;
    if (s == "bleed") return BoxBleed;
    if (s == "trim") return BoxTrim;
    if (s == "art") return BoxArt;
    return BoxCrop;
}

// scale<=0: scale = dpi/72. fixedW>0: scale = fixedW / box width and W,H forced (engine comparison)
static int prepPage(fz_document* doc, int idx, int box, double dpi, int fixedW, int fixedH, PageRender* r) {
    int ok = 0;
    fz_page* page = nullptr;
    fz_display_list* dl = nullptr;
    fz_separations* seps = nullptr;
    fz_try(gctx) {
        page = fz_load_page(gctx, doc, idx);
        r->crop = fz_bound_page(gctx, page);
        r->box = fz_bound_page_box(gctx, page, (fz_box_type)box);
        double bw = r->box.x1 - r->box.x0, bh = r->box.y1 - r->box.y0;
        double s = fixedW > 0 ? fixedW / bw : dpi / 72.0;
        r->W = fixedW > 0 ? fixedW : (int)std::lround(bw * s);
        r->H = fixedH > 0 ? fixedH : (int)std::lround(bh * s);
        r->ctm = fz_concat(fz_translate(-r->box.x0, -r->box.y0), fz_scale((float)s, (float)s));
        dl = fz_new_display_list_from_page(gctx, page);
        seps = fz_page_separations(gctx, page);
        r->overprint = fz_page_uses_overprint(gctx, page);
        r->nspots = 0;
        if (seps) {
            r->nspots = std::min(fz_count_separations(gctx, seps), 32);
            for (int i = 0; i < r->nspots; ++i) {
                const char* n = fz_separation_name(gctx, seps, i);
                std::snprintf(r->names[i], sizeof r->names[i], "%s", n ? n : "?");
                r->beh[i] = FZ_SEPARATION_COMPOSITE;
            }
        } else if (r->overprint) {
            seps = fz_new_separations(gctx, 0);
        }
        ok = 1;
    }
    fz_catch(gctx) {
        std::snprintf(gerr, sizeof gerr, "%s", fz_caught_message(gctx));
        ok = 0;
    }
    r->page = page; r->dl = dl; r->seps = seps;
    return ok;
}

static void applyBehaviours(PageRender* r) {
    if (!r->seps) return;
    fz_try(gctx) {
        for (int i = 0; i < r->nspots; ++i) fz_set_separation_behavior(gctx, r->seps, i, (fz_separation_behavior)r->beh[i]);
    }
    fz_catch(gctx) { std::snprintf(gerr, sizeof gerr, "%s", fz_caught_message(gctx)); }
}

static void freePage(PageRender* r) {
    fz_try(gctx) {
        if (r->seps) fz_drop_separations(gctx, r->seps);
        if (r->dl) fz_drop_display_list(gctx, r->dl);
        if (r->page) fz_drop_page(gctx, r->page);
    }
    fz_catch(gctx) {}
    r->seps = nullptr; r->dl = nullptr; r->page = nullptr;
}

static fz_pixmap* renderBand(PageRender* r, fz_colorspace* cs, bool useSeps, int y0, int y1, int aa, fz_cookie* cookie) {
    fz_pixmap* pix = nullptr;
    fz_device* dev = nullptr;
    fz_try(gctx) {
        fz_set_aa_level(gctx, aa);
        fz_irect bb = {0, y0, r->W, y1};
        pix = fz_new_pixmap_with_bbox(gctx, cs, bb, useSeps ? r->seps : nullptr, 0);
        fz_clear_pixmap(gctx, pix);
        dev = fz_new_draw_device(gctx, fz_identity, pix);
        static int mode = std::getenv("P8_SCISSOR") ? std::atoi(std::getenv("P8_SCISSOR")) : 0;
        fz_rect scissor = {0.f, (float)y0, (float)r->W, (float)y1};
        if (mode == 1) scissor = fz_infinite_rect;
        if (mode == 2) scissor = {-1e6f, (float)y0 - 2, 1e6f, (float)y1 + 2};
        fz_run_display_list(gctx, r->dl, dev, r->ctm, scissor, cookie);
        fz_close_device(gctx, dev);
    }
    fz_always(gctx) { fz_drop_device(gctx, dev); }
    fz_catch(gctx) {
        std::snprintf(gerr, sizeof gerr, "%s", fz_caught_message(gctx));
        if (pix) fz_drop_pixmap(gctx, pix);
        pix = nullptr;
    }
    return pix;
}

// Copies a band into a growing interleaved buffer. Returns components per pixel.
struct Img { int W = 0, H = 0, n = 0; std::vector<uint8_t> d; };

static bool renderImage(PageRender* r, fz_colorspace* cs, bool useSeps, int bandRows, int aa, Img* out, int margin = 0) {
    out->W = r->W; out->H = r->H; out->n = 0;
    for (int y0 = 0; y0 < r->H; y0 += bandRows) {
        int y1 = std::min(r->H, y0 + bandRows);
        int ry0 = std::max(0, y0 - margin), ry1 = std::min(r->H, y1 + margin);   // overlapped render, interior kept
        fz_pixmap* p = renderBand(r, cs, useSeps, ry0, ry1, aa, nullptr);
        if (!p) return false;
        int n = fz_pixmap_components(gctx, p), st = fz_pixmap_stride(gctx, p);
        if (out->n == 0) { out->n = n; out->d.assign(size_t(r->W) * r->H * n, 0); }
        const uint8_t* s = fz_pixmap_samples(gctx, p);
        for (int y = y0; y < y1; ++y) std::memcpy(&out->d[size_t(y) * r->W * n], s + size_t(y - ry0) * st, size_t(r->W) * n);
        fz_drop_pixmap(gctx, p);
    }
    return true;
}

static std::string firstDiff(const Img& a, const Img& b) {
    if (a.W != b.W || a.H != b.H || a.n != b.n) return "dimension/component mismatch";
    for (size_t i = 0; i < a.d.size(); ++i)
        if (a.d[i] != b.d[i]) {
            size_t px = i / a.n; char buf[160];
            std::snprintf(buf, sizeof buf, "first diff at x=%zu y=%zu comp=%zu (%d vs %d)", px % a.W, px / a.W, i % a.n, a.d[i], b.d[i]);
            return buf;
        }
    return "";
}

static std::wstring widen(const std::string& u8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, nullptr, 0);
    std::wstring w(n ? n - 1 : 0, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), -1, w.data(), n);
    return w;
}

// ---------------------------------------------------------------------------------------------------------------
// subcommands
// ---------------------------------------------------------------------------------------------------------------
static int cmdEquiv(const char* pdf, int pg, double dpi, int box) {
    fz_document* doc = openDoc(pdf);
    if (!doc) { std::printf("open failed: %s\n", gerr); return 2; }
    int fails = 0;
    struct M { const char* n; int cs; bool seps; int policy; } modes[] = {
        {"cmyk-fold", 0, true, 0}, {"sep-all", 0, true, 1}, {"rgb-direct", 1, false, 0}, {"gray-direct", 2, false, 0}};
    for (auto& m : modes)
        for (int aa : {8, 0}) {
            PageRender r;
            if (!prepPage(doc, pg, box, dpi, 0, 0, &r)) { std::printf("prep failed: %s\n", gerr); return 2; }
            for (int i = 0; i < r.nspots; ++i) r.beh[i] = m.policy == 1 ? FZ_SEPARATION_SPOT : FZ_SEPARATION_COMPOSITE;
            applyBehaviours(&r);
            fz_colorspace* cs = m.cs == 0 ? planeCs(doc) : (m.cs == 1 ? fz_device_rgb(gctx) : fz_device_gray(gctx));
            Img full;
            if (!renderImage(&r, cs, m.seps, r.H, aa, &full)) { std::printf("full render failed: %s\n", gerr); ++fails; freePage(&r); continue; }
            for (int rows : {37, 500}) {
                Img band;
                static int margin = std::getenv("P8_MARGIN") ? std::atoi(std::getenv("P8_MARGIN")) : 0;
                renderImage(&r, cs, m.seps, rows, aa, &band, margin);
                std::string d = firstDiff(full, band);
                if (!d.empty()) {   // where do the differences sit relative to band edges?
                    size_t nd = 0, atEdge = 0, maxd = 0;
                    for (size_t i = 0; i < full.d.size(); ++i) if (full.d[i] != band.d[i]) {
                        ++nd; int y = int(i / full.n / full.W); int ry = y % rows; if (ry < 2 || ry >= rows - 2) ++atEdge;
                        maxd = std::max<size_t>(maxd, std::abs(int(full.d[i]) - int(band.d[i])));
                    }
                    char extra[160]; std::snprintf(extra, sizeof extra, " [diff samples=%zu, within 2 rows of a band edge=%zu, max|d|=%zu]", nd, atEdge, maxd);
                    d += extra;
                }
                std::printf("EQUIV %-22s page=%d %dx%d comps=%d mode=%-11s aa=%d band=%-4d %s\n", pdf + std::string(pdf).find_last_of("/\\") + 1,
                            pg, r.W, r.H, full.n, m.n, aa, rows, d.empty() ? "IDENTICAL" : ("DIFFERENT: " + d).c_str());
                if (!d.empty()) ++fails;
            }
            freePage(&r);
        }
    fz_drop_document(gctx, doc);
    return fails ? 1 : 0;
}

static int cmdEngine(const char* pdf, int pg, int width) {
    pdffix::PdfSeparationEngine eng;
    std::string err;
    if (!eng.loadDocument(pdf, &err)) { std::printf("engine load: %s\n", err.c_str()); return 2; }
    pdffix::PageSeparation ps;
    if (!eng.extractPage(pg, width, &ps, &err)) { std::printf("engine extract: %s\n", err.c_str()); return 2; }
    fz_document* doc = openDoc(pdf);
    PageRender r;
    prepPage(doc, pg, BoxCrop, 0, ps.widthPx, ps.heightPx, &r);
    for (int i = 0; i < r.nspots; ++i) r.beh[i] = FZ_SEPARATION_SPOT;
    applyBehaviours(&r);
    Img img;
    renderImage(&r, planeCs(doc), true, 211, 8, &img);
    std::printf("engine planes=%zu  spike comps=%d  size %dx%d\n", ps.planes.size(), img.n, img.W, img.H);
    int bad = 0;
    for (size_t k = 0; k < ps.planes.size() && int(k) < img.n; ++k) {
        size_t diff = 0, maxd = 0;
        for (size_t i = 0; i < size_t(img.W) * img.H; ++i) {
            int a = ps.planes[k].pixels[i], b = img.d[i * img.n + k];
            if (a != b) { ++diff; maxd = std::max<size_t>(maxd, std::abs(a - b)); }
        }
        std::printf("ENGINE plane %zu %-16s differing pixels=%zu max|d|=%zu %s\n", k, ps.planes[k].name.empty() ? "(process)" : ps.planes[k].name.c_str(),
                    diff, maxd, diff ? "DIFFERENT" : "IDENTICAL");
        bad += diff != 0;
    }
    if (int(ps.planes.size()) != img.n) { std::printf("component count differs\n"); ++bad; }
    freePage(&r);
    fz_drop_document(gctx, doc);
    return bad ? 1 : 0;
}

// which of the 4 corner markers (BL cyan, BR magenta, TL yellow, TR black in unrotated user space) are where
static int cmdBoxes(const char* pdf) {
    fz_document* doc = openDoc(pdf);
    if (!doc) return 2;
    int np = pageCount(doc);
    const char* bn[] = {"media", "crop", "bleed", "trim", "art"};
    int bt[] = {BoxMedia, BoxCrop, BoxBleed, BoxTrim, BoxArt};
    for (int p = 0; p < np; ++p)
        for (int b = 0; b < 5; ++b) {
            PageRender r;
            if (!prepPage(doc, p, bt[b], 72.0, 0, 0, &r)) { std::printf("prep fail %s\n", gerr); continue; }
            Img img;
            renderImage(&r, planeCs(doc), true, r.H, 8, &img);
            // dominant ink in 4 small windows near the corners (device orientation: top-left = (0,0))
            auto dom = [&](int x0, int y0) {
                long sum[4] = {0, 0, 0, 0};
                for (int y = y0; y < std::min(y0 + 6, img.H); ++y)
                    for (int x = x0; x < std::min(x0 + 6, img.W); ++x)
                        for (int k = 0; k < 4; ++k) sum[k] += img.d[(size_t(y) * img.W + x) * img.n + k];
                int best = 0; for (int k = 1; k < 4; ++k) if (sum[k] > sum[best]) best = k;
                return sum[best] > 6 * 6 * 200 ? "CMYK"[best] : '.';
            };
            int m = 4;
            std::printf("BOX page=%d %-5s rect=[%.2f %.2f %.2f %.2f] pt  size=%.2fx%.2f pt  px@72=%dx%d  corners(TL,TR,BL,BR)=%c%c%c%c\n", p + 1, bn[b],
                        r.box.x0, r.box.y0, r.box.x1, r.box.y1, r.box.x1 - r.box.x0, r.box.y1 - r.box.y0, r.W, r.H,
                        dom(m, m), dom(img.W - 6 - m, m), dom(m, img.H - 6 - m), dom(img.W - 6 - m, img.H - 6 - m));
            freePage(&r);
        }
    fz_drop_document(gctx, doc);
    return 0;
}

// spot folding / omission policies
static int cmdFold(const char* pdf, int pg, double dpi) {
    fz_document* doc = openDoc(pdf);
    if (!doc) return 2;
    PageRender probe;
    prepPage(doc, pg, BoxCrop, dpi, 0, 0, &probe);
    std::printf("page has %d separations:", probe.nspots);
    for (int i = 0; i < probe.nspots; ++i) std::printf(" [%s]", probe.names[i]);
    std::printf("\n");
    freePage(&probe);
    const char* pol[] = {"all-fold", "all-spot", "all-disabled", "first-spot-rest-fold", "first-spot-rest-disabled"};
    for (int p = 0; p < 5; ++p) {
        PageRender r;
        prepPage(doc, pg, BoxCrop, dpi, 0, 0, &r);
        for (int i = 0; i < r.nspots; ++i) {
            int b = FZ_SEPARATION_COMPOSITE;
            if (p == 1) b = FZ_SEPARATION_SPOT;
            if (p == 2) b = FZ_SEPARATION_DISABLED;
            if (p == 3) b = i == 0 ? FZ_SEPARATION_SPOT : FZ_SEPARATION_COMPOSITE;
            if (p == 4) b = i == 0 ? FZ_SEPARATION_SPOT : FZ_SEPARATION_DISABLED;
            r.beh[i] = b;
        }
        applyBehaviours(&r);
        Img img;
        renderImage(&r, planeCs(doc), true, 400, 8, &img);
        std::printf("FOLD policy=%-26s comps=%d (%d spot planes)  ink sums:", pol[p], img.n, img.n - 4);
        for (int k = 0; k < img.n; ++k) {
            unsigned long long s = 0;
            for (size_t i = 0; i < size_t(img.W) * img.H; ++i) s += img.d[i * img.n + k];
            std::printf(" %.0f", double(s) / (double(img.W) * img.H * 2.55));
        }
        std::printf("  (sum = mean coverage %% * 100 per plane)\n");
        freePage(&r);
    }
    fz_drop_document(gctx, doc);
    return 0;
}

static void centreSample(const Img& im, double s, double xpt, double ypt, const char* label, int rows_pt, std::vector<int>* vals) {
    int x = (int)(xpt * s), y = (int)((rows_pt - ypt) * s);
    vals->clear();
    for (int k = 0; k < im.n; ++k) vals->push_back(im.d[(size_t(y) * im.W + x) * im.n + k]);
    std::printf("   %-14s", label);
    for (int v : *vals) std::printf(" %3d", v);
    std::printf("\n");
}

static int cmdColour(const char* pdf, const char* pdfOi, int pg, double dpi) {
    const char* files[2] = {pdf, pdfOi};
    Img comp[2], rgb[2], gray[2], rgbProof;
    for (int f = 0; f < 2; ++f) {
        fz_document* doc = openDoc(files[f]);
        if (!doc) { std::printf("cannot open %s: %s\n", files[f], gerr); return 2; }
        fz_colorspace* oi = fz_document_output_intent(gctx, doc);
        std::printf("COLOUR file=%s outputIntent=%s\n", files[f], oi ? "present (CMYK)" : "none");
        PageRender r;
        prepPage(doc, pg, BoxMedia, dpi, 0, 0, &r);
        renderImage(&r, planeCs(doc), true, 400, 8, &comp[f]);
        renderImage(&r, fz_device_rgb(gctx), false, 400, 8, &rgb[f]);
        renderImage(&r, fz_device_gray(gctx), false, 400, 8, &gray[f]);
        if (f == 0) {
            // RGB proof of the separated CMYK planes through a profile (CmykDisplayTransform LUT from MuPDF)
            std::string e;
            auto xf = pdffix::CmykDisplayTransform::fromIccFile("C:/src/mupdf/resources/icc/cmyk.icc", &e);
            if (xf) {
                rgbProof.W = comp[0].W; rgbProof.H = comp[0].H; rgbProof.n = 3;
                rgbProof.d.resize(size_t(rgbProof.W) * rgbProof.H * 3);
                for (size_t i = 0; i < size_t(rgbProof.W) * rgbProof.H; ++i) {
                    float o[3];
                    xf->toRgb(comp[0].d[i * 4] / 255.f, comp[0].d[i * 4 + 1] / 255.f, comp[0].d[i * 4 + 2] / 255.f, comp[0].d[i * 4 + 3] / 255.f, o);
                    for (int k = 0; k < 3; ++k) rgbProof.d[i * 3 + k] = (uint8_t)std::lround(std::clamp(o[k], 0.f, 1.f) * 255.f);
                }
            }
        }
        double s = dpi / 72.0; std::vector<int> v;
        std::printf(" composite CMYK in plate colour space:\n");
        centreSample(comp[f], s, 470, 730, "C 100%", 842, &v); centreSample(comp[f], s, 310, 640, "M 50%", 842, &v);
        centreSample(comp[f], s, 70, 310, "400% rich black", 842, &v); centreSample(comp[f], s, 170, 310, "RGB .2 .4 .6", 842, &v);
        centreSample(comp[f], s, 270, 310, "gray 0.5", 842, &v);
        std::printf(" direct RGB:\n");
        centreSample(rgb[f], s, 470, 730, "C 100%", 842, &v); centreSample(rgb[f], s, 170, 310, "RGB .2 .4 .6 (src)", 842, &v);
        std::printf(" direct gray:\n");
        centreSample(gray[f], s, 470, 730, "C 100%", 842, &v); centreSample(gray[f], s, 270, 310, "gray 0.5", 842, &v);
        freePage(&r);
        fz_drop_document(gctx, doc);
    }
    std::printf("COLOUR CMYK DeviceCMYK patch identical with/without OutputIntent: ");
    bool same = true;
    double s = dpi / 72.0;
    for (int ink = 0; ink < 4; ++ink)
        for (int k = 0; k < 6; ++k) {
            int x = (int)((70 + k * 80) * s), y = (int)((842 - (730 - ink * 90)) * s);
            for (int c = 0; c < 4; ++c)
                if (comp[0].d[(size_t(y) * comp[0].W + x) * 4 + c] != comp[1].d[(size_t(y) * comp[1].W + x) * 4 + c]) same = false;
        }
    std::printf("%s\n", same ? "YES (all 24 step patches)" : "NO");
    if (rgbProof.n) { std::vector<int> v; std::printf(" RGB proof via cmyk.icc LUT:\n"); centreSample(rgbProof, s, 470, 730, "C 100%", 842, &v); centreSample(rgbProof, s, 70, 310, "400% rich black", 842, &v); }
    return same ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------------------------
// TIFF streaming writer used by tiffout / perf / cancel
// ---------------------------------------------------------------------------------------------------------------
struct TiffOut {
    TIFF* t = nullptr;
    int W = 0, H = 0, spp = 1, bps = 8, rowsPerStrip = 0;
    int strip = 0;
    double tWrite = 0;
    bool open(const std::string& path, bool big, int w, int h, int spp_, int bps_, int photo, int comp, int predictor, double dpi, int rps,
              const std::string& desc, const std::vector<uint8_t>* icc, bool cmykInk) {
        t = TIFFOpenW(widen(path).c_str(), big ? "w8" : "w");
        if (!t) return false;
        W = w; H = h; spp = spp_; bps = bps_; rowsPerStrip = rps;
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, (uint32_t)w); TIFFSetField(t, TIFFTAG_IMAGELENGTH, (uint32_t)h);
        TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, (uint16_t)bps); TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, (uint16_t)spp);
        TIFFSetField(t, TIFFTAG_PHOTOMETRIC, (uint16_t)photo); TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(t, TIFFTAG_COMPRESSION, (uint16_t)comp);
        if (predictor == 2 && bps == 8) TIFFSetField(t, TIFFTAG_PREDICTOR, (uint16_t)2);
        TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, (uint32_t)rps);
        TIFFSetField(t, TIFFTAG_FILLORDER, FILLORDER_MSB2LSB);
        TIFFSetField(t, TIFFTAG_XRESOLUTION, (float)dpi); TIFFSetField(t, TIFFTAG_YRESOLUTION, (float)dpi);
        TIFFSetField(t, TIFFTAG_RESOLUTIONUNIT, (uint16_t)RESUNIT_INCH); TIFFSetField(t, TIFFTAG_ORIENTATION, (uint16_t)ORIENTATION_TOPLEFT);
        TIFFSetField(t, TIFFTAG_SOFTWARE, "LibreXpress phase8 spike");
        if (!desc.empty()) TIFFSetField(t, TIFFTAG_IMAGEDESCRIPTION, desc.c_str());
        if (cmykInk) TIFFSetField(t, TIFFTAG_INKSET, (uint16_t)INKSET_CMYK);
        if (icc && !icc->empty()) TIFFSetField(t, TIFFTAG_ICCPROFILE, (uint32_t)icc->size(), icc->data());
        return true;
    }
    bool writeRows(const uint8_t* rows, int nrows) {  // nrows must equal rowsPerStrip except for the last strip
        auto t0 = Clock::now();
        int rowBytes = (W * spp * bps + 7) / 8;
        bool ok = TIFFWriteEncodedStrip(t, strip++, (void*)rows, (tmsize_t)nrows * rowBytes) >= 0;
        tWrite += msSince(t0);
        return ok;
    }
    bool close() { if (!t) return true; bool ok = TIFFWriteDirectory(t) != 0; TIFFClose(t); t = nullptr; return ok; }
};

struct ExportOpts {
    std::string mode = "cmyk";   // cmyk | rgb | gray | plate:<k> | bit1:<k>
    int comp = COMPRESSION_LZW;
    bool mirrorH = false, mirrorV = false, negative = false;
    int threshold = 50;          // percent
    int aa = 8;
    int photo1 = PHOTOMETRIC_MINISWHITE;   // for 1-bit
    bool plateInkDark = true;
    bool big = false;
    size_t bandBytes = 64u << 20;
    fz_cookie* cookie = nullptr;
    std::atomic<bool>* cancel = nullptr;
};

static std::vector<uint8_t> loadFile(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

// transform one band's rows of `n` comps in place per options: pick plane/convert + negative + mirrorH
static void packBand(const ExportOpts& o, const Img& band, int plane, std::vector<uint8_t>* out, int* spp, int* bps) {
    int W = band.W, H = band.H, n = band.n;
    auto src = [&](int x, int y, int c) { return band.d[(size_t(y) * W + (o.mirrorH ? W - 1 - x : x)) * n + c]; };
    if (o.mode == "cmyk" || o.mode == "rgb" || o.mode == "gray") {
        int s = o.mode == "cmyk" ? 4 : (o.mode == "rgb" ? 3 : 1);
        *spp = s; *bps = 8;
        out->resize(size_t(W) * H * s);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                for (int c = 0; c < s; ++c) {
                    uint8_t v = src(x, y, c);
                    // negative: for CMYK the ink amount inverts (255-v); for RGB/gray the value inverts too
                    (*out)[(size_t(y) * W + x) * s + c] = o.negative ? uint8_t(255 - v) : v;
                }
    } else if (o.mode.rfind("plate", 0) == 0) {
        *spp = 1; *bps = 8;
        out->resize(size_t(W) * H);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                uint8_t cov = src(x, y, plane);
                if (o.negative) cov = 255 - cov;
                (*out)[size_t(y) * W + x] = o.plateInkDark ? uint8_t(255 - cov) : cov;
            }
    } else {  // bit1: ink when cov >= ceil(t*255/100); WhiteIsZero => ink bit 1 ; BlackIsZero => ink bit 0
        *spp = 1; *bps = 1;
        int rb = (W + 7) / 8; out->assign(size_t(rb) * H, 0);
        int thr = (int)std::ceil(o.threshold * 255.0 / 100.0);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                uint8_t cov = src(x, y, plane);
                if (o.negative) cov = 255 - cov;
                bool ink = cov >= thr;
                bool bit = (o.photo1 == PHOTOMETRIC_MINISWHITE) ? ink : !ink;
                if (bit) (*out)[size_t(y) * rb + (x >> 3)] |= uint8_t(0x80 >> (x & 7));
            }
    }
}

// Streams one page into one TIFF. Returns 0 ok, 1 cancelled, 2 error. Fills `expected` (full image rows in file order) if non-null.
static int exportPage(fz_document* doc, int pg, double dpi, int box, const ExportOpts& o, const std::string& path, std::vector<uint8_t>* expected,
                      double* tRender, double* tCompress, size_t* peakBandBytes, std::string* descOut) {
    PageRender r;
    if (!prepPage(doc, pg, box, dpi, 0, 0, &r)) return 2;
    bool sep = o.mode.rfind("plate", 0) == 0 || o.mode.rfind("bit1", 0) == 0;
    for (int i = 0; i < r.nspots; ++i) r.beh[i] = sep ? FZ_SEPARATION_SPOT : FZ_SEPARATION_COMPOSITE;
    applyBehaviours(&r);
    fz_colorspace* cs = (o.mode == "rgb") ? fz_device_rgb(gctx) : (o.mode == "gray" ? fz_device_gray(gctx) : planeCs(doc));
    bool useSeps = !(o.mode == "rgb" || o.mode == "gray");
    int plane = 0;
    size_t colon = o.mode.find(':');
    if (colon != std::string::npos) plane = std::atoi(o.mode.c_str() + colon + 1);
    int comps = (o.mode == "rgb") ? 3 : (o.mode == "gray" ? 1 : 4 + (sep ? r.nspots : 0));
    int rowsPerBand = (int)std::max<size_t>(1, o.bandBytes / (size_t(r.W) * comps));
    rowsPerBand = std::min(rowsPerBand, r.H);
    if (peakBandBytes) *peakBandBytes = size_t(rowsPerBand) * r.W * comps;
    // strips are bands (one strip per band); mirrorV renders bands bottom-up
    int nb = (r.H + rowsPerBand - 1) / rowsPerBand;
    std::string desc = "mode=" + o.mode + " aa=" + std::to_string(o.aa) + (o.negative ? " negative" : "") + (o.mirrorH ? " mirrorH" : "") +
                       (o.mirrorV ? " mirrorV" : "");
    int spp, bps; std::vector<uint8_t> tmp; Img dummy;
    {
        // determine output format by a 1-row pack of zeros
        dummy.W = 8; dummy.H = 1; dummy.n = comps; dummy.d.assign(8 * comps, 0);
        packBand(o, dummy, plane, &tmp, &spp, &bps);
    }
    int photo = (o.mode == "cmyk") ? PHOTOMETRIC_SEPARATED : (o.mode == "rgb" ? PHOTOMETRIC_RGB : PHOTOMETRIC_MINISBLACK);
    if (o.mode.rfind("bit1", 0) == 0) photo = o.photo1;
    int comp = o.mode.rfind("bit1", 0) == 0 ? (o.comp == COMPRESSION_LZW ? COMPRESSION_CCITTFAX4 : o.comp) : o.comp;
    TiffOut t;
    if (!t.open(path, o.big, r.W, r.H, spp, bps, photo, comp, (comp == COMPRESSION_LZW || comp == COMPRESSION_ADOBE_DEFLATE) && bps == 8 ? 2 : 1, dpi,
                rowsPerBand, desc, nullptr, o.mode == "cmyk")) { freePage(&r); return 2; }
    if (descOut) *descOut = desc;
    if (expected) expected->clear();
    // With mirrorV the strip order in the FILE is bottom band first in render order, i.e. file strip s holds the band
    // that is rendered from the opposite end; each band is flipped vertically before it is written.
    int status = 0;
    double tr = 0;
    std::vector<std::vector<uint8_t>> keep;  // only used when expected requested
    for (int s = 0; s < nb && !status; ++s) {
        if (o.cancel && o.cancel->load(std::memory_order_acquire)) { status = 1; break; }
        int fileY0 = s * rowsPerBand, fileY1 = std::min(r.H, fileY0 + rowsPerBand);
        int rows = fileY1 - fileY0;
        int srcY0, srcY1;
        if (o.mirrorV) { srcY0 = r.H - fileY1; srcY1 = r.H - fileY0; } else { srcY0 = fileY0; srcY1 = fileY1; }
        auto t0 = Clock::now();
        fz_pixmap* p = renderBand(&r, cs, useSeps, srcY0, srcY1, o.aa, o.cookie);
        tr += msSince(t0);
        if (o.cancel && o.cancel->load(std::memory_order_acquire)) { if (p) fz_drop_pixmap(gctx, p); status = 1; break; }
        if (!p) { status = 2; break; }
        Img band; band.W = r.W; band.H = rows; band.n = fz_pixmap_components(gctx, p);
        int st = fz_pixmap_stride(gctx, p);
        band.d.resize(size_t(r.W) * rows * band.n);
        for (int y = 0; y < rows; ++y) std::memcpy(&band.d[size_t(y) * r.W * band.n], fz_pixmap_samples(gctx, p) + size_t(y) * st, size_t(r.W) * band.n);
        fz_drop_pixmap(gctx, p);
        if (o.mirrorV) {  // flip rows within the band
            std::vector<uint8_t> row(size_t(r.W) * band.n);
            for (int y = 0; y < rows / 2; ++y) {
                uint8_t* a = &band.d[size_t(y) * r.W * band.n]; uint8_t* b = &band.d[size_t(rows - 1 - y) * r.W * band.n];
                std::memcpy(row.data(), a, row.size()); std::memcpy(a, b, row.size()); std::memcpy(b, row.data(), row.size());
            }
        }
        std::vector<uint8_t> packed; int sp, bp;
        packBand(o, band, plane, &packed, &sp, &bp);
        if (!t.writeRows(packed.data(), rows)) { status = 2; break; }
        if (expected) expected->insert(expected->end(), packed.begin(), packed.end());
    }
    bool closed = t.close();
    if (tRender) *tRender = tr;
    if (tCompress) *tCompress = t.tWrite;
    freePage(&r);
    if (status == 0 && !closed) status = 2;
    return status;
}

// reference (non-banded, straightforward) implementation to produce expected pixels for tiffout
static bool referenceExpected(fz_document* doc, int pg, double dpi, int box, const ExportOpts& o, std::vector<uint8_t>* exp, int* W, int* H) {
    PageRender r;
    if (!prepPage(doc, pg, box, dpi, 0, 0, &r)) return false;
    bool sep = o.mode.rfind("plate", 0) == 0 || o.mode.rfind("bit1", 0) == 0;
    for (int i = 0; i < r.nspots; ++i) r.beh[i] = sep ? FZ_SEPARATION_SPOT : FZ_SEPARATION_COMPOSITE;
    applyBehaviours(&r);
    fz_colorspace* cs = (o.mode == "rgb") ? fz_device_rgb(gctx) : (o.mode == "gray" ? fz_device_gray(gctx) : planeCs(doc));
    Img full;
    renderImage(&r, cs, !(o.mode == "rgb" || o.mode == "gray"), r.H, o.aa, &full);
    int plane = 0; size_t colon = o.mode.find(':'); if (colon != std::string::npos) plane = std::atoi(o.mode.c_str() + colon + 1);
    // vertical mirror done the obvious way: reverse the row order of the whole image
    Img flipped = full;
    if (o.mirrorV) for (int y = 0; y < full.H; ++y) std::memcpy(&flipped.d[size_t(y) * full.W * full.n], &full.d[size_t(full.H - 1 - y) * full.W * full.n], size_t(full.W) * full.n);
    int sp, bp;
    packBand(o, flipped, plane, exp, &sp, &bp);
    *W = r.W; *H = r.H;
    freePage(&r);
    return true;
}

static int cmdTiffOut(int argc, char** argv) {
    const char* pdf = argv[2]; int pg = std::atoi(argv[3]); double dpi = std::atof(argv[4]); int box = parseBox(argv[5]);
    std::string dir = argv[6], name = argv[7];
    ExportOpts o; o.mode = argv[8];
    o.bandBytes = 256 * 1024;  // tiny bands: many seams
    for (int i = 9; i < argc; ++i) {
        std::string f = argv[i];
        if (f == "mh") o.mirrorH = true; else if (f == "mv") o.mirrorV = true; else if (f == "neg") o.negative = true;
        else if (f == "aa0") o.aa = 0; else if (f == "bw") o.photo1 = PHOTOMETRIC_MINISBLACK; else if (f == "raw") o.plateInkDark = false;
        else if (f == "none") o.comp = COMPRESSION_NONE; else if (f == "deflate") o.comp = COMPRESSION_ADOBE_DEFLATE; else if (f == "packbits") o.comp = COMPRESSION_PACKBITS;
        else if (f == "big") o.big = true; else if (f.rfind("t=", 0) == 0) o.threshold = std::atoi(f.c_str() + 2);
    }
    fz_document* doc = openDoc(pdf);
    if (!doc) return 2;
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string path = dir + "/" + name + ".tif";
    std::vector<uint8_t> banded, ref; int W, H;
    int st = exportPage(doc, pg, dpi, box, o, path, &banded, nullptr, nullptr, nullptr, nullptr);
    if (st) { std::printf("export failed status=%d %s\n", st, gerr); return 2; }
    referenceExpected(doc, pg, dpi, box, o, &ref, &W, &H);
    bool same = banded == ref;
    std::printf("TIFFOUT %-40s %dx%d bytes=%zu banded==reference: %s\n", name.c_str(), W, H, ref.size(), same ? "IDENTICAL" : "DIFFERENT");
    // sidecars for tiff_check.py: expected = REFERENCE path pixels
    std::ofstream(dir + "/" + name + ".raw", std::ios::binary).write((const char*)ref.data(), ref.size());
    bool b1 = o.mode.rfind("bit1", 0) == 0;
    int comp = b1 ? (o.comp == COMPRESSION_LZW ? COMPRESSION_CCITTFAX4 : o.comp) : o.comp;
    int photo = o.mode == "cmyk" ? 5 : (o.mode == "rgb" ? 2 : (b1 ? o.photo1 : 1));
    int spp = o.mode == "cmyk" ? 4 : (o.mode == "rgb" ? 3 : 1);
    std::ofstream meta(dir + "/" + name + ".json");
    meta << "{\"name\":\"" << name << "\",\"path\":\"" << path << "\",\"w\":" << W << ",\"h\":" << H << ",\"spp\":" << spp << ",\"bps\":" << (b1 ? 1 : 8)
         << ",\"photo\":" << photo << ",\"compression\":" << comp << ",\"pages\":1,\"big\":" << (o.big ? 1 : 0) << ",\"icc\":0,\"predictor\":1,\"dpi\":" << dpi << "}\n";
    fz_drop_document(gctx, doc);
    return same ? 0 : 1;
}

static size_t peakWs() { PROCESS_MEMORY_COUNTERS pmc{}; GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc); return pmc.PeakWorkingSetSize; }

static int cmdPerf(int argc, char** argv) {
    const char* pdf = argv[2]; int pg = std::atoi(argv[3]); double dpi = std::atof(argv[4]); std::string cname = argv[5];
    std::string mode = argc > 6 ? argv[6] : "cmyk";
    ExportOpts o; o.mode = mode;
    o.comp = cname == "none" ? COMPRESSION_NONE : (cname == "deflate" ? COMPRESSION_ADOBE_DEFLATE : (cname == "packbits" ? COMPRESSION_PACKBITS : COMPRESSION_LZW));
    fz_document* doc = openDoc(pdf);
    if (!doc) return 2;
    std::string path = std::string("perf_") + std::to_string((int)dpi) + "_" + mode + "_" + cname + ".tif";
    double tr = 0, tc = 0; size_t bandBytes = 0;
    size_t ws0 = peakWs();
    auto t0 = Clock::now();
    PageRender r; prepPage(doc, pg, BoxCrop, dpi, 0, 0, &r);
    int W = r.W, H = r.H; freePage(&r);
    o.big = (double(W) * H * 4 > 3.5e9);
    int st = exportPage(doc, pg, dpi, BoxCrop, o, path, nullptr, &tr, &tc, &bandBytes, nullptr);
    double total = msSince(t0);
    WIN32_FILE_ATTRIBUTE_DATA fa{}; GetFileAttributesExW(widen(path).c_str(), GetFileExInfoStandard, &fa);
    double fsz = double((uint64_t(fa.nFileSizeHigh) << 32) | fa.nFileSizeLow);
    std::printf("PERF dpi=%-5.0f %5dx%-6d mode=%-5s comp=%-8s status=%d total=%8.0f ms render=%8.0f ms tiffwrite(compress+io)=%8.0f ms file=%8.1f MB band=%.1f MB peakWS=%.0f MB (start %.0f) bigtiff=%d\n",
                dpi, W, H, mode.c_str(), cname.c_str(), st, total, tr, tc, fsz / 1e6, bandBytes / 1e6, peakWs() / 1e6, ws0 / 1e6, o.big);
    DeleteFileW(widen(path).c_str());
    fz_drop_document(gctx, doc);
    return st;
}

static int cmdCancel(int argc, char** argv) {
    const char* pdf = argv[2]; int pg = std::atoi(argv[3]); double dpi = std::atof(argv[4]); int delay = std::atoi(argv[5]); bool useCookie = std::atoi(argv[6]) != 0;
    fz_document* doc = openDoc(pdf);
    std::atomic<bool> cancel{false};
    fz_cookie cookie; std::memset(&cookie, 0, sizeof cookie);
    ExportOpts o; o.cancel = &cancel; o.cookie = useCookie ? &cookie : nullptr;
    std::string path = "cancel_test.tif";
    std::atomic<int> status{-1};
    std::atomic<long long> endTick{0};
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    auto now = [&] { LARGE_INTEGER c; QueryPerformanceCounter(&c); return c.QuadPart; };
    std::thread th([&] { status = exportPage(doc, pg, dpi, BoxCrop, o, path, nullptr, nullptr, nullptr, nullptr, nullptr); endTick = now(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    long long req = now();
    cancel.store(true, std::memory_order_release);
    // practical in-band abort: MuPDF reads cookie.abort as a plain int, so a write from another thread is a formal data race.
    if (useCookie) _InterlockedExchange((volatile long*)&cookie.abort, 1);
    th.join();
    double lat = double(endTick - req) * 1000.0 / double(f.QuadPart);
    // cleanup like the production job would: partial output removed
    DeleteFileW(widen(path).c_str());
    bool gone = GetFileAttributesW(widen(path).c_str()) == INVALID_FILE_ATTRIBUTES;
    std::printf("CANCEL dpi=%.0f requested_after=%dms cookie=%d  status=%d (1=cancelled)  stop_latency=%.1f ms  partial_file_removed=%d\n", dpi, delay, useCookie, status.load(), lat, gone);
    fz_drop_document(gctx, doc);
    return 0;
}

// probe: render rows [y0, y0+rows) (y0<0: bottom rows) of a page/box at any dpi; print per-plane ink in the left strip + time
static int cmdProbe(const char* pdf, int pg, double dpi, int box, int y0, int rows) {
    fz_document* doc = openDoc(pdf);
    if (!doc) return 2;
    PageRender r;
    if (!prepPage(doc, pg, box, dpi, 0, 0, &r)) { std::printf("prep: %s\n", gerr); return 2; }
    if (y0 < 0) y0 = r.H - rows;
    for (int i = 0; i < r.nspots; ++i) r.beh[i] = FZ_SEPARATION_SPOT;
    applyBehaviours(&r);
    auto t0 = Clock::now();
    fz_pixmap* p = renderBand(&r, planeCs(doc), true, y0, y0 + rows, 8, nullptr);
    double ms = msSince(t0);
    if (!p) { std::printf("PROBE render failed: %s\n", gerr); return 1; }
    int n = fz_pixmap_components(gctx, p), st = fz_pixmap_stride(gctx, p);
    const uint8_t* sm = fz_pixmap_samples(gctx, p);
    std::printf("PROBE dpi=%.0f page %dx%d px band y=%d..%d comps=%d render=%.0f ms; left 400 cols ink sums:", dpi, r.W, r.H, y0, y0 + rows, n, ms);
    for (int c = 0; c < n; ++c) { unsigned long long sum = 0; for (int y = 0; y < rows; ++y) for (int x = 0; x < std::min(400, r.W); ++x) sum += sm[size_t(y) * st + size_t(x) * n + c]; std::printf(" %llu", sum); }
    std::printf("; pixel(5,5)=");
    for (int c = 0; c < n; ++c) std::printf(" %d", sm[size_t(5) * st + 5 * n + c]);
    std::printf("; col0..2 plane0 at row 5 =");
    for (int x = 0; x < 3; ++x) std::printf(" %d", sm[size_t(5) * st + size_t(x) * n]);
    std::printf("\n");
    fz_drop_pixmap(gctx, p);
    freePage(&r);
    fz_drop_document(gctx, doc);
    return 0;
}

// adjust: write a TEMPORARY PDF whose CropBox of one page equals the selected box (original never modified)
static int cmdAdjust(const char* in, int pg, const char* boxName, const char* out) {
    int rc = 1;
    pdf_document* pdoc = nullptr;
    fz_try(gctx) {
        pdoc = pdf_open_document(gctx, in);
        pdf_obj* pageObj = pdf_lookup_page_obj(gctx, pdoc, pg);
        pdf_obj* key = PDF_NAME(MediaBox);
        std::string b = boxName;
        if (b == "bleed") key = PDF_NAME(BleedBox); else if (b == "trim") key = PDF_NAME(TrimBox); else if (b == "art") key = PDF_NAME(ArtBox);
        pdf_obj* v = pdf_dict_get_inheritable(gctx, pageObj, key);
        if (!v) v = pdf_dict_get_inheritable(gctx, pageObj, PDF_NAME(MediaBox));
        fz_rect rr = pdf_to_rect(gctx, v);
        pdf_dict_put_rect(gctx, pageObj, PDF_NAME(CropBox), rr);
        pdf_write_options opts = pdf_default_write_options;
        pdf_save_document(gctx, pdoc, out, &opts);
        rc = 0;
    }
    fz_always(gctx) { pdf_drop_document(gctx, pdoc); }
    fz_catch(gctx) { std::snprintf(gerr, sizeof gerr, "%s", fz_caught_message(gctx)); rc = 1; }
    if (rc) std::printf("adjust failed: %s\n", gerr);
    return rc;
}

static int cmdLimits() {
    const double dpis[] = {300, 600, 1200, 2400, 2540, 4800, 9600};
    struct Pg { const char* n; double wmm, hmm; } pgs[] = {{"A4", 210, 297}, {"A0", 841, 1189}, {"1m x 1m", 1000, 1000}};
    for (auto& p : pgs)
        for (double d : dpis) {
            double wpx = p.wmm / 25.4 * d, hpx = p.hmm / 25.4 * d;
            long double raw4 = (long double)wpx * hpx * 4, raw1 = (long double)wpx * hpx;
            bool fitsInt32Dim = wpx < 2147483647.0 && hpx < 2147483647.0;
            // size_t overflow check on 32-bit-int stride math: stride = w*n must fit int in MuPDF (fz_pixmap stride is int)
            bool strideOk = wpx * 4 < 2147483647.0;
            double rows64MiB = std::floor(67108864.0 / (wpx * 4));
            std::printf("LIMIT %-8s %5.0f dpi  %8.0f x %8.0f px  CMYK raw %9.2f GB  gray raw %8.2f GB  int-dim ok=%d  mupdf-int-stride(4ch) ok=%d  rows per 64MiB band=%.0f  classicTIFF(4GiB)=%s\n",
                        p.n, d, wpx, hpx, (double)(raw4 / 1e9L), (double)(raw1 / 1e9L), fitsInt32Dim, strideOk, rows64MiB, raw4 < 4294967296.0L * 0.9L ? "ok(uncompressed)" : "needs BigTIFF worst case");
        }
    return 0;
}

static int cmdConcurrent(const char* pdf) {
    // an export render on its own context while a PdfSeparationEngine (the viewer's) renders the same file from another thread
    pdffix::PdfSeparationEngine eng; std::string e;
    if (!eng.loadDocument(pdf, &e)) { std::printf("%s\n", e.c_str()); return 2; }
    pdffix::PageSeparation before; eng.extractPage(0, 800, &before, &e);
    std::atomic<bool> stop{false}; std::atomic<int> viewerRuns{0}; std::atomic<bool> viewerSame{true};
    std::thread viewer([&] {
        while (!stop) {
            pdffix::PageSeparation p; std::string er;
            if (eng.extractPage(0, 800, &p, &er)) { ++viewerRuns; if (p.planes.size() != before.planes.size() || p.planes[0].pixels != before.planes[0].pixels) viewerSame = false; }
        }
    });
    fz_document* doc = openDoc(pdf);
    ExportOpts o; o.mode = "cmyk"; o.bandBytes = 1 << 20;
    int st = 0;
    for (int i = 0; i < 6 && !st; ++i) st = exportPage(doc, 0, 600, BoxCrop, o, "concurrent_test.tif", nullptr, nullptr, nullptr, nullptr, nullptr);
    stop = true; viewer.join();
    DeleteFileW(L"concurrent_test.tif");
    std::printf("CONCURRENT export status=%d viewer runs=%d viewer results unchanged=%d\n", st, viewerRuns.load(), viewerSame.load());
    fz_drop_document(gctx, doc);
    return st || !viewerSame;
}

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("see header comment\n"); return 2; }
    gctx = pdffix::newMupdfContext(256u << 20);
    if (!gctx) { std::printf("no context\n"); return 2; }
    std::string c = argv[1];
    int rc = 2;
    if (c == "equiv" && argc >= 6) rc = cmdEquiv(argv[2], std::atoi(argv[3]), std::atof(argv[4]), parseBox(argv[5]));
    else if (c == "engine" && argc >= 5) rc = cmdEngine(argv[2], std::atoi(argv[3]), std::atoi(argv[4]));
    else if (c == "boxes" && argc >= 3) rc = cmdBoxes(argv[2]);
    else if (c == "fold" && argc >= 5) rc = cmdFold(argv[2], std::atoi(argv[3]), std::atof(argv[4]));
    else if (c == "colour" && argc >= 6) rc = cmdColour(argv[2], argv[3], std::atoi(argv[4]), std::atof(argv[5]));
    else if (c == "tiffout" && argc >= 9) rc = cmdTiffOut(argc, argv);
    else if (c == "perf" && argc >= 6) rc = cmdPerf(argc, argv);
    else if (c == "cancel" && argc >= 7) rc = cmdCancel(argc, argv);
    else if (c == "probe" && argc >= 8) rc = cmdProbe(argv[2], std::atoi(argv[3]), std::atof(argv[4]), parseBox(argv[5]), std::atoi(argv[6]), std::atoi(argv[7]));
    else if (c == "adjust" && argc >= 6) rc = cmdAdjust(argv[2], std::atoi(argv[3]), argv[4], argv[5]);
    else if (c == "limits") rc = cmdLimits();
    else if (c == "concurrent" && argc >= 3) rc = cmdConcurrent(argv[2]);
    else std::printf("bad arguments\n");
    fz_drop_context(gctx);
    return rc;
}
