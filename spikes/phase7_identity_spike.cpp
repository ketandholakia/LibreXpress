// Phase 7.0 SPIKE S1/S2 driver (experimental, not part of the product).
//
//   phase7_identity_spike identity <testdata-dir>              S1/S2: identity, CTM, markers, coverage
//   phase7_identity_spike equiv    <testdata-dir>              scanner equivalence on every fixture
//   phase7_identity_spike perf     <mode> <pdf> <reps>         timing/memory; mode = engine|control|wrapped|wrapped-nometa|open
//   phase7_identity_spike stress   <pdf> <iterations>          repeated wrapped scans + open/close, memory trend
//
// MuPDF discipline as in core/ObjectScanner.cpp: fz_try frames live in small helpers with POD locals.
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "phase7_scanner_exp.h"

#pragma comment(lib, "psapi.lib")

namespace fs = std::filesystem;
using namespace pdffix;
using namespace pdffix::p7exp;

// ---------------------------------------------------------------------------------------------
// MuPDF helpers (POD locals only)
// ---------------------------------------------------------------------------------------------
static fz_context* newContext() {
    fz_context* ctx = fz_new_context(nullptr, nullptr, 64u * 1024u * 1024u);
    if (!ctx) return nullptr;
    fz_disable_icc(ctx);  // same as PdfSeparationEngine::loadDocument
    fz_try(ctx) fz_register_document_handlers(ctx);
    fz_catch(ctx) {
        fz_drop_context(ctx);
        return nullptr;
    }
    return ctx;
}

static fz_document* openDoc(fz_context* ctx, const char* path) {
    fz_document* doc = nullptr;
    fz_try(ctx) doc = fz_open_document(ctx, path);
    fz_catch(ctx) { fz_report_error(ctx); }
    return doc;
}

static int pageCountOf(fz_context* ctx, fz_document* doc) {
    int n = 0;
    fz_try(ctx) n = fz_count_pages(ctx, doc);
    fz_catch(ctx) { n = 0; }
    return n;
}

/** Page transform used by the scanner: translate(-bounds.x0,-bounds.y0) then page ctm. */
static bool pageCtm(fz_context* ctx, fz_document* doc, int index, fz_matrix* total, fz_rect* bounds) {
    fz_page* page = nullptr;
    bool ok = false;
    fz_var(page);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, index);
        *bounds = fz_bound_page(ctx, page);
        pdf_page* pp = pdf_page_from_fz_page(ctx, page);
        fz_rect box;
        fz_matrix pc;
        pdf_page_transform(ctx, pp, &box, &pc);
        *total = fz_concat(pc, fz_translate(-bounds->x0, -bounds->y0));
        ok = true;
    }
    fz_always(ctx) fz_drop_page(ctx, page);
    fz_catch(ctx) { fz_report_error(ctx); }
    return ok;
}

static fz_pixmap* renderPage(fz_context* ctx, fz_document* doc, int index, float scale) {
    fz_page* page = nullptr;
    fz_pixmap* pix = nullptr;
    fz_var(page);
    fz_try(ctx) {
        page = fz_load_page(ctx, doc, index);
        const fz_rect b = fz_bound_page(ctx, page);
        const fz_matrix m = fz_concat(fz_translate(-b.x0, -b.y0), fz_scale(scale, scale));
        pix = fz_new_pixmap_from_page(ctx, page, m, fz_device_rgb(ctx), 0);
    }
    fz_always(ctx) fz_drop_page(ctx, page);
    fz_catch(ctx) { fz_report_error(ctx); }
    return pix;
}

// ---------------------------------------------------------------------------------------------
// Numerics (the selected stable method; see phase7_ppi_spike.cpp for the error study)
// ---------------------------------------------------------------------------------------------
struct Ppi {
    bool valid = false;
    double ppiU = 0, ppiV = 0, ppiMin = 0, ppiMax = 0;
};

static double diffOfProducts(double a, double b, double c, double d) {
    const double w = c * d;
    return std::fma(a, b, -w) + std::fma(-c, d, w);
}

/** m = device CTM (unit square -> page points). */
static Ppi stablePpi(const double m[6], int w, int h) {
    Ppi r;
    const double a = m[0], b = m[1], c = m[2], d = m[3];
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d) || w <= 0 || h <= 0) return r;
    const double ulen = std::hypot(a, b), vlen = std::hypot(c, d);
    const double p = a / w, rr = b / w, q = c / h, s = d / h;
    double s1, s2;
    if (ulen > 0 && vlen > 0 && std::fabs(a * c + b * d) <= 1e-15 * ulen * vlen) {
        s1 = std::max(ulen / w, vlen / h);
        s2 = std::min(ulen / w, vlen / h);
    } else {
        s1 = std::hypot((p + s) / 2, (rr - q) / 2) + std::hypot((p - s) / 2, (rr + q) / 2);
        s2 = std::fabs(diffOfProducts(a, d, b, c)) / (double(w) * double(h)) / s1;
    }
    if (!(s1 > 0)) return r;
    r.valid = true;
    r.ppiU = ulen > 0 ? 72.0 * w / ulen : INFINITY;
    r.ppiV = vlen > 0 ? 72.0 * h / vlen : INFINITY;
    r.ppiMin = 72.0 / s1;
    r.ppiMax = s2 > 0 ? 72.0 / s2 : INFINITY;
    return r;
}

// ---------------------------------------------------------------------------------------------
// Expected-rows CSV
// ---------------------------------------------------------------------------------------------
struct Expect {
    int page = 0, ordinal = -1, w = 0, h = 0, marker = 0;
    std::string cas, sub, key, origin, filters, mask, callbacks, note;
    double m[6] = {0, 0, 0, 0, 0, 0};
    double ppiU = 0, ppiV = 0, ppiMin = 0, ppiMax = 0, userunit = 1;
};

static std::vector<std::string> csvFields(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (q) {
            if (ch == '"' && i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; ++i; }
            else if (ch == '"') q = false;
            else cur += ch;
        } else if (ch == '"') q = true;
        else if (ch == ',') { out.push_back(cur); cur.clear(); }
        else cur += ch;
    }
    out.push_back(cur);
    return out;
}

static std::vector<Expect> loadExpected(const std::string& path) {
    std::vector<Expect> rows;
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        auto f = csvFields(line);
        if (f.size() < 26) continue;
        Expect e;
        e.page = std::atoi(f[0].c_str());
        e.cas = f[1];
        e.sub = f[2];
        e.ordinal = std::atoi(f[3].c_str());
        e.key = f[4];
        e.origin = f[5];
        e.filters = f[6];
        e.mask = f[7];
        e.w = std::atoi(f[8].c_str());
        e.h = std::atoi(f[9].c_str());
        for (int i = 0; i < 6; ++i) e.m[i] = std::atof(f[10 + i].c_str());
        e.ppiU = f[16].empty() ? INFINITY : std::atof(f[16].c_str());
        e.ppiV = f[17].empty() ? INFINITY : std::atof(f[17].c_str());
        e.ppiMin = f[18].empty() ? INFINITY : std::atof(f[18].c_str());
        e.ppiMax = f[19].empty() ? INFINITY : std::atof(f[19].c_str());
        e.userunit = std::atof(f[21].c_str());
        e.callbacks = f[22];
        e.marker = std::atoi(f[23].c_str());
        e.note = f[25];
        rows.push_back(std::move(e));
    }
    return rows;
}

// ---------------------------------------------------------------------------------------------
// Scanner equivalence
// ---------------------------------------------------------------------------------------------
struct EqStats {
    long files = 0, pages = 0, objects = 0, images = 0, mismatchedPages = 0, scanFailures = 0;
    double maxBoundsDelta = 0, maxPpiDelta = 0;
};

static bool nearF(float a, float b, float tol, double* maxd) {
    const double d = std::fabs(double(a) - double(b));
    if (maxd) *maxd = std::max(*maxd, d);
    return d <= tol;
}

static bool sameCol(const ObjColor& a, const ObjColor& b) {
    if (a.present != b.present) return false;
    if (!a.present) return true;
    if (a.kind != b.kind || a.colorants != b.colorants || a.comps != b.comps || a.csName != b.csName) return false;
    return a.hasCmyk == b.hasCmyk && a.hasRgb == b.hasRgb;
}

/** Full PageObject comparison (everything the production scanner records). */
static bool compareObjects(const PageObjects& a, const PageObjects& b, EqStats* st, std::string* why) {
    auto fail = [&](const std::string& s) { if (why && why->empty()) *why = s; return false; };
    if (a.objects.size() != b.objects.size())
        return fail("object count " + std::to_string(a.objects.size()) + " vs " + std::to_string(b.objects.size()));
    if (a.truncated != b.truncated) return fail("truncated flag");
    if (!nearF(a.pageWidthPt, b.pageWidthPt, 0.01f, nullptr) || !nearF(a.pageHeightPt, b.pageHeightPt, 0.01f, nullptr))
        return fail("page size");
    bool ok = true;
    for (size_t i = 0; i < a.objects.size(); ++i) {
        const PageObject& x = a.objects[i];
        const PageObject& y = b.objects[i];
        const std::string at = "object " + std::to_string(i) + ": ";
        if (x.id != y.id || x.kind != y.kind) { ok = fail(at + "id/kind"); continue; }
        if (!nearF(x.x0, y.x0, 0.01f, &st->maxBoundsDelta) || !nearF(x.y0, y.y0, 0.01f, &st->maxBoundsDelta) ||
            !nearF(x.x1, y.x1, 0.01f, &st->maxBoundsDelta) || !nearF(x.y1, y.y1, 0.01f, &st->maxBoundsDelta))
            ok = fail(at + "bounds");
        if (!sameCol(x.fill, y.fill) || !sameCol(x.stroke, y.stroke)) ok = fail(at + "colour");
        if (x.alpha != y.alpha || x.overprint != y.overprint || x.strokeWidthPt != y.strokeWidthPt ||
            x.fontSizePt != y.fontSizePt || x.type3Font != y.type3Font || x.evenOdd != y.evenOdd)
            ok = fail(at + "attributes");
        if (x.polys.size() != y.polys.size()) ok = fail(at + "poly count");
        else
            for (size_t k = 0; k < x.polys.size(); ++k)
                if (x.polys[k].closed != y.polys[k].closed || x.polys[k].pts.size() != y.polys[k].pts.size())
                    ok = fail(at + "poly shape");
        if (x.imageColorspace != y.imageColorspace || x.imageWidthPx != y.imageWidthPx ||
            x.imageHeightPx != y.imageHeightPx || x.imageBitsPerComponent != y.imageBitsPerComponent ||
            x.imageColorSpaceKind != y.imageColorSpaceKind || x.imageIccBased != y.imageIccBased ||
            x.imageIndexed != y.imageIndexed)
            ok = fail(at + "image metadata");
        if (!nearF(x.imagePpiX, y.imagePpiX, 1e-3f, &st->maxPpiDelta) || !nearF(x.imagePpiY, y.imagePpiY, 1e-3f, &st->maxPpiDelta))
            ok = fail(at + "image ppi");
    }
    return ok;
}

struct WrapStats {
    long ops = 0, imageObjects = 0, identities = 0, pointerMatched = 0, unattributed = 0, hiddenOps = 0,
         multiCallbackOps = 0, notRecorded = 0, clipUses = 0, xobject = 0, inl = 0, unknown = 0, errors = 0;
};

static int runEquiv(const std::string& dir) {
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".pdf") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    EqStats prodVsCtl, prodVsWrap, ctlVsWrap;
    WrapStats ws;
    fz_context* ctx = newContext();
    int failedFiles = 0;
    std::printf("# Scanner equivalence: production scanObjects vs experimental Control vs experimental Wrapped\n\n");
    std::printf("| fixture | pages | objects | images | prod==control | prod==wrapped | wrapped identities | unattributed | note |\n");
    std::printf("|---|---:|---:|---:|---|---|---:|---:|---|\n");
    for (const fs::path& p : files) {
        const std::string name = p.filename().string();
        if (name == "phase7_perf_images.pdf") continue;  // timing fixture, covered by perf
        PdfSeparationEngine engine;
        std::string err;
        if (!engine.loadDocument(p.string(), &err)) {
            std::printf("| %s | - | - | - | load failed | | | | %s |\n", name.c_str(), err.c_str());
            continue;
        }
        fz_document* doc = openDoc(ctx, p.string().c_str());
        if (!doc) { std::printf("| %s | - | - | - | exp open failed | | | | |\n", name.c_str()); continue; }
        const int n = pageCountOf(ctx, doc);
        long objs = 0, imgs = 0, ident = 0, unat = 0;
        bool okCtl = true, okWrap = true;
        std::string why1, why2, note;
        for (int i = 0; i < n; ++i) {
            PageObjects prod;
            std::string e1;
            const bool pOk = engine.scanObjects(i, &prod, &e1);
            PageScan ctl, wr;
            Options oc; oc.mode = RunMode::Control;
            Options ow; ow.mode = RunMode::Wrapped;
            const bool cOk = scanPage(ctx, doc, i, oc, &ctl);
            const bool wOk = scanPage(ctx, doc, i, ow, &wr);
            ++prodVsCtl.pages; ++prodVsWrap.pages;
            if (pOk != cOk || pOk != wOk) {
                okCtl = okCtl && pOk == cOk;
                okWrap = okWrap && pOk == wOk;
                ++prodVsCtl.scanFailures;
                note += " scan-success-differs(p" + std::to_string(i) + ")";
                continue;
            }
            if (!pOk) continue;
            objs += long(prod.objects.size());
            for (const auto& o : prod.objects)
                if (o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask) ++imgs;
            std::string w1, w2;
            if (!compareObjects(prod, ctl.page, &prodVsCtl, &w1)) { okCtl = false; ++prodVsCtl.mismatchedPages; if (why1.empty()) why1 = "p" + std::to_string(i) + " " + w1; }
            if (!compareObjects(prod, wr.page, &prodVsWrap, &w2)) { okWrap = false; ++prodVsWrap.mismatchedPages; if (why2.empty()) why2 = "p" + std::to_string(i) + " " + w2; }
            // Wrapped-mode identity bookkeeping
            long imageObjs = 0;
            for (const auto& o : wr.page.objects)
                if (o.kind == ObjKind::Image || o.kind == ObjKind::ImageMask) ++imageObjs;
            ws.imageObjects += imageObjs;
            ws.identities += long(wr.identities.size());
            ident += long(wr.identities.size());
            unat += wr.unattributedCallbacks;
            ws.unattributed += wr.unattributedCallbacks;
            ws.hiddenOps += wr.hiddenOps;
            ws.multiCallbackOps += wr.multiCallbackOps;
            ws.notRecorded += long(wr.notRecorded.size());
            ws.clipUses += long(wr.clipUses.size());
            ws.ops += long(wr.ops.size());
            if (!wr.error.empty()) { ++ws.errors; note += " wrapper-error(p" + std::to_string(i) + ")"; }
            for (const auto& id : wr.identities) {
                if (id.pointerMatched) ++ws.pointerMatched;
                if (id.origin == "XObject") ++ws.xobject;
                else if (id.origin == "Inline") ++ws.inl;
                else ++ws.unknown;
                if (id.objectId < 0 || id.objectId >= int(wr.page.objects.size())) { okWrap = false; if (why2.empty()) why2 = "identity->object link"; }
            }
            if (long(wr.identities.size()) != imageObjs) { okWrap = false; if (why2.empty()) why2 = "p" + std::to_string(i) + " identities != image objects"; }
        }
        prodVsCtl.objects += objs; prodVsWrap.objects += objs; prodVsCtl.images += imgs; prodVsWrap.images += imgs;
        ++prodVsCtl.files; ++prodVsWrap.files;
        if (!okCtl || !okWrap) ++failedFiles;
        std::printf("| %s | %d | %ld | %ld | %s | %s | %ld | %ld | %s |\n", name.c_str(), n, objs, imgs,
                    okCtl ? "equal" : ("DIFF " + why1).c_str(), okWrap ? "equal" : ("DIFF " + why2).c_str(), ident, unat, note.c_str());
        fz_drop_document(ctx, doc);
        engine.closeDocument();
    }
    std::printf("\n## Totals\n\n");
    std::printf("- fixtures compared: %ld, pages: %ld, objects: %ld (image objects: %ld)\n", prodVsCtl.files, prodVsCtl.pages, prodVsCtl.objects, prodVsCtl.images);
    std::printf("- production vs experimental Control: mismatched pages %ld, scan-success differences %ld, max bounds delta %.6f pt, max ppi delta %.6f\n",
                prodVsCtl.mismatchedPages, prodVsCtl.scanFailures, prodVsCtl.maxBoundsDelta, prodVsCtl.maxPpiDelta);
    std::printf("- production vs experimental Wrapped (Option A): mismatched pages %ld, max bounds delta %.6f pt, max ppi delta %.6f\n",
                prodVsWrap.mismatchedPages, prodVsWrap.maxBoundsDelta, prodVsWrap.maxPpiDelta);
    std::printf("- Wrapped instrumentation: wrapped operators %ld; recorded image objects %ld = identities %ld; pointer-matched %ld;\n"
                "  origin XObject %ld / Inline %ld / Unknown %ld; unattributed device callbacks %ld; operators without callback %ld;\n"
                "  operators with >1 image callback %ld; callbacks not recorded by the scanner %ld; clip_image_mask uses %ld; wrapper errors %ld\n",
                ws.ops, ws.imageObjects, ws.identities, ws.pointerMatched, ws.xobject, ws.inl, ws.unknown, ws.unattributed,
                ws.hiddenOps, ws.multiCallbackOps, ws.notRecorded, ws.clipUses, ws.errors);
    fz_drop_context(ctx);
    return failedFiles == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------
// S1/S2 identity run
// ---------------------------------------------------------------------------------------------
static const char* devKind(int k) { return k == 0 ? "fill_image" : k == 1 ? "fill_image_mask" : "clip_image_mask"; }

static std::string joinForm(const std::vector<int>& v) {
    std::string s;
    for (int x : v) s += (s.empty() ? "" : ">") + std::to_string(x);
    return s.empty() ? "-" : s;
}

static bool relOk(double got, double want, double tol) {
    if (!std::isfinite(want)) return !std::isfinite(got);
    return std::fabs(got - want) <= tol * want;
}

static int runIdentity(const std::string& dir) {
    const std::string pdfPath = dir + "/phase7_images.pdf";
    std::vector<Expect> exp = loadExpected(dir + "/phase7_images_expected.csv");
    fz_context* ctx = newContext();
    fz_document* doc = openDoc(ctx, pdfPath.c_str());
    if (!doc) { std::printf("cannot open %s\n", pdfPath.c_str()); return 2; }
    const int n = pageCountOf(ctx, doc);
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(pdfPath, &err)) { std::printf("engine load failed: %s\n", err.c_str()); return 2; }

    long hard = 0, rowsChecked = 0, rowsOk = 0, obsRows = 0, markerOk = 0, markerTotal = 0, markerOutside = 0;
    long ctmChecked = 0, ctmOk = 0, orderOk = 0, orderTotal = 0, ppiOk = 0, ppiTotal = 0, minOk = 0, minTotal = 0;
    double maxCtmDelta = 0, maxPpiErr = 0, maxMinErr = 0;
    std::string uuNote;

    std::printf("# S1/S2 identity run: %s (%d pages, %zu expectation rows)\n\n", pdfPath.c_str(), n, exp.size());
    for (int pi = 0; pi < n; ++pi) {
        std::vector<const Expect*> rows;
        for (const Expect& e : exp) if (e.page == pi) rows.push_back(&e);
        std::string caseName = rows.empty() ? "(no expectations)" : rows[0]->cas;
        PageScan wr, ctl;
        Options ow; ow.mode = RunMode::Wrapped;
        Options oc; oc.mode = RunMode::Control;
        if (!scanPage(ctx, doc, pi, ow, &wr)) { std::printf("## page %d %s: wrapped scan failed: %s\n\n", pi, caseName.c_str(), wr.error.c_str()); ++hard; continue; }
        scanPage(ctx, doc, pi, oc, &ctl);
        PageObjects prod;
        engine.scanObjects(pi, &prod, &err);
        EqStats eq; std::string why;
        const bool eqCtl = compareObjects(prod, ctl.page, &eq, &why);
        std::string why2;
        const bool eqWrap = compareObjects(prod, wr.page, &eq, &why2);
        if (!eqCtl || !eqWrap) ++hard;

        std::printf("## page %d `%s`\n\n", pi, caseName.c_str());
        std::printf("objects %zu; recorded images %zu; not recorded %zu; clip_image_mask uses %zu; unattributed callbacks %d; "
                    "operators without callback %d; operators with >1 callback %d; scanner equivalence control=%s wrapped=%s%s\n\n",
                    wr.page.objects.size(), wr.identities.size(), wr.notRecorded.size(), wr.clipUses.size(), wr.unattributedCallbacks,
                    wr.hiddenOps, wr.multiCallbackOps, eqCtl ? "equal" : "DIFF", eqWrap ? "equal" : "DIFF",
                    wr.error.empty() ? "" : (" ERROR " + wr.error).c_str());
        std::printf("operators: ");
        for (const OpEvent& o : wr.ops)
            std::printf("[%s %s%s d%d fill=%d mask=%d clip=%d clipOfMask=%d other=%d] ", o.op.c_str(), o.name.c_str(),
                        o.xref ? (" x" + std::to_string(o.xref)).c_str() : "", o.depth, o.fillImage, o.fillMask, o.clipOwn, o.clipOfMask,
                        o.otherImageCallbacks);
        std::printf("\n\n| # | obj | key | origin | name | container | forms | device | ptr | filters | encoding | mask | flags | px | bpc | ppiX | ppiY |\n");
        std::printf("|---:|---:|---|---|---|---|---|---|---|---|---|---|---|---|---:|---:|---:|\n");
        for (size_t i = 0; i < wr.identities.size(); ++i) {
            const ImageIdentity& id = wr.identities[i];
            const PageObject& o = wr.page.objects[size_t(id.objectId)];
            std::printf("| %zu | %d | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %dx%d | %d | %.2f | %.2f |\n", i, id.objectId,
                        id.key.c_str(), id.origin.c_str(), id.name.c_str(), id.container.c_str(), joinForm(id.formPath).c_str(),
                        devKind(id.deviceKind), id.pointerMatched ? "yes" : "NO", id.filters.c_str(), id.encoding.c_str(), id.mask.c_str(),
                        id.flags.c_str(), id.widthPx, id.heightPx, id.bpc, o.imagePpiX, o.imagePpiY);
        }
        for (const ImageIdentity& id : wr.notRecorded)
            std::printf("- not recorded (%s): key %s origin %s device %s ptr %s\n", id.dropReason.c_str(), id.key.c_str(), id.origin.c_str(), devKind(id.deviceKind), id.pointerMatched ? "yes" : "NO");
        for (const ImageIdentity& id : wr.clipUses)
            std::printf("- clip_image_mask use: key %s origin %s (%s)\n", id.key.c_str(), id.origin.c_str(), id.pointerMatched ? "operator image" : "other");

        // ---- expectation matching -------------------------------------------------------
        fz_matrix total = fz_identity;
        fz_rect bounds = fz_empty_rect;
        const bool haveCtm = pageCtm(ctx, doc, pi, &total, &bounds);
        // Every fill callback in paint order (recorded and dropped); rows are matched positionally by key.
        std::vector<const ImageIdentity*> seqv(wr.identities.size() + wr.notRecorded.size(), nullptr);
        for (const auto& x : wr.identities) if (x.seq >= 0 && size_t(x.seq) < seqv.size()) seqv[size_t(x.seq)] = &x;
        for (const auto& x : wr.notRecorded) if (x.seq >= 0 && size_t(x.seq) < seqv.size()) seqv[size_t(x.seq)] = &x;
        std::vector<char> usedSeq(seqv.size(), 0);
        size_t cursor = 0;
        std::map<const Expect*, const ImageIdentity*> matchOf;
        std::printf("\n| expectation | cb | paint# | outcome | key/origin | filters | mask | px | ppiU/V (obs vs exp) | worst-dir ppi (stable from CTM vs exp) | CTM vs generator |\n");
        std::printf("|---|---|---:|---|---|---|---|---|---|---|---|\n");
        for (const Expect* e : rows) {
            ++rowsChecked;
            int found = -1;
            for (size_t k = cursor; k < seqv.size(); ++k)
                if (seqv[k] && !usedSeq[k] && seqv[k]->key == e->key) { found = int(k); break; }
            if (e->callbacks == "0") found = -1;  // hidden content: a callback with the same key belongs to another row
            if (found >= 0) { cursor = size_t(found) + 1; usedSeq[size_t(found)] = 1; }
            const bool strict = e->callbacks == "1" || e->callbacks == "0";
            if (found < 0) {
                const bool ok = e->callbacks != "1";
                if (!strict) ++obsRows;
                else if (ok) ++rowsOk;
                else ++hard;
                std::printf("| %s%s | %s | - | no device callback | | | | | | | |\n", e->sub.c_str(), (strict && !ok) ? " **FAIL**" : "", e->callbacks.c_str());
                continue;
            }
            const ImageIdentity& id = *seqv[size_t(found)];
            matchOf[e] = &id;
            if (e->callbacks == "1") { ++orderTotal; ++orderOk; }
            if (!id.recorded) {
                if (!strict) ++obsRows; else ++hard;
                std::printf("| %s | %s | %d | callback, scanner dropped it (%s) | %s | | | | | | |\n", e->sub.c_str(), e->callbacks.c_str(), id.seq, id.dropReason.c_str(), id.key.c_str());
                continue;
            }
            const PageObject& o = wr.page.objects[size_t(id.objectId)];
            const bool inl = e->origin == "Inline";
            const bool keyOk = id.key == e->key && id.origin == e->origin;
            const bool filtOk = inl ? id.filters.rfind("Unavailable", 0) == 0 : id.filters == e->filters;
            const bool maskOk = id.mask.rfind(e->mask, 0) == 0;
            const bool pxOk = id.widthPx == e->w && id.heightPx == e->h;
            const bool ppiMatch = relOk(o.imagePpiX, e->ppiU, 5e-3) && relOk(o.imagePpiY, e->ppiV, 5e-3);
            double dm[6];
            for (int k = 0; k < 6; ++k) dm[k] = id.ctm[k];
            const Ppi sp = stablePpi(dm, id.widthPx, id.heightPx);
            const bool minGood = sp.valid && relOk(sp.ppiMin, e->ppiMin, 5e-3);
            ++ppiTotal; ++minTotal;
            if (ppiMatch) ++ppiOk;
            if (minGood) ++minOk;
            if (e->userunit != 1.0) uuNote = ppiMatch ? "UserUnit honoured by MuPDF (scanner ppi matches generator incl. UserUnit)" : "UserUnit NOT matching generator convention";
            if (std::isfinite(e->ppiU) && std::isfinite(o.imagePpiX)) maxPpiErr = std::max(maxPpiErr, std::fabs(o.imagePpiX - e->ppiU) / e->ppiU);
            if (sp.valid && std::isfinite(e->ppiMin)) maxMinErr = std::max(maxMinErr, std::fabs(sp.ppiMin - e->ppiMin) / e->ppiMin);
            std::string ctmTxt = "n/a";
            if (haveCtm) {
                fz_matrix g;
                g.a = float(e->m[0]); g.b = float(e->m[1]); g.c = float(e->m[2]); g.d = float(e->m[3]); g.e = float(e->m[4]); g.f = float(e->m[5]);
                const fz_matrix gctm = fz_concat(g, total);
                const fz_matrix dev = fz_pre_scale(fz_pre_translate(gctm, 0, 1), 1, -1);
                const double ex[6] = {dev.a, dev.b, dev.c, dev.d, dev.e, dev.f};
                double md = 0;
                for (int k = 0; k < 6; ++k) md = std::max(md, std::fabs(ex[k] - id.ctm[k]));
                ++ctmChecked;
                maxCtmDelta = std::max(maxCtmDelta, md);
                const bool ok = md < 1e-2;
                if (ok) ++ctmOk;
                char b[64]; std::snprintf(b, sizeof b, "%s (%.1e)", ok ? "match" : "MISMATCH", md);
                ctmTxt = b;
            }
            const bool allOk = keyOk && filtOk && maskOk && pxOk && ppiMatch && minGood && id.pointerMatched;
            if (strict) { if (allOk) ++rowsOk; else ++hard; } else ++obsRows;
            std::printf("| %s%s | %s | %d | recorded obj %d | %s | %s | %s | %s | %.1f/%.1f vs %.1f/%.1f | %.3f vs %.3f | %s |\n", e->sub.c_str(),
                        (strict && !allOk) ? " **FAIL**" : (!strict && !allOk ? " (obs-diff)" : ""), e->callbacks.c_str(), id.seq, id.objectId,
                        keyOk ? "ok" : (id.key + " vs " + e->key).c_str(), filtOk ? "ok" : id.filters.c_str(), maskOk ? "ok" : id.mask.c_str(),
                        pxOk ? "ok" : "bad", o.imagePpiX, o.imagePpiY, e->ppiU, e->ppiV, sp.ppiMin, e->ppiMin, ctmTxt.c_str());
        }

        // ---- marker rendering (orientation / mirroring validated by pixels) --------------
        bool anyMarker = false;
        for (const Expect* e : rows) anyMarker = anyMarker || e->marker;
        if (anyMarker) {
            const float scale = 4.f;
            fz_pixmap* pix = renderPage(ctx, doc, pi, scale);
            if (!pix) { std::printf("\nmarker render failed\n"); ++hard; }
            else {
                std::printf("\n| marker placement | TL(red) | TR(green) | BL(blue) | BR(yellow) | verdict |\n|---|---|---|---|---|---|\n");
                const int pw = fz_pixmap_width(ctx, pix), ph = fz_pixmap_height(ctx, pix), pn = fz_pixmap_components(ctx, pix);
                const unsigned char* px = fz_pixmap_samples(ctx, pix);
                const ptrdiff_t stride = fz_pixmap_stride(ctx, pix);
                struct Q { double u, v; const char* want; int rgb[3]; } qs[4] = {
                    {0.25, 0.25, "red", {255, 0, 0}}, {0.75, 0.25, "green", {0, 255, 0}}, {0.25, 0.75, "blue", {0, 0, 255}}, {0.75, 0.75, "yellow", {255, 255, 0}}};
                size_t mk = 0;
                for (const Expect* e : rows) {
                    if (!e->marker) continue;
                    auto it = matchOf.find(e);
                    const ImageIdentity* id = (it != matchOf.end() && it->second->recorded) ? it->second : nullptr;
                    (void)mk;
                    if (!id) { std::printf("| %s | not found | | | | |\n", e->sub.c_str()); continue; }
                    std::string cells[4];
                    int good = 0, outside = 0;
                    for (int k = 0; k < 4; ++k) {
                        const double X = (id->ctm[0] * qs[k].u + id->ctm[2] * qs[k].v + id->ctm[4]) * scale;
                        const double Y = (id->ctm[1] * qs[k].u + id->ctm[3] * qs[k].v + id->ctm[5]) * scale;
                        const int xi = int(std::floor(X)), yi = int(std::floor(Y));
                        if (xi < 0 || yi < 0 || xi >= pw || yi >= ph) { cells[k] = "outside"; ++outside; continue; }
                        const unsigned char* s = px + yi * stride + xi * pn;
                        int best = -1, bestD = 1 << 30;
                        for (int c = 0; c < 4; ++c) {
                            const int dr = s[0] - qs[c].rgb[0], dg = s[1] - qs[c].rgb[1], db = s[2] - qs[c].rgb[2];
                            const int d = dr * dr + dg * dg + db * db;
                            if (d < bestD) { bestD = d; best = c; }
                        }
                        const bool exact = bestD < 60 * 60;
                        cells[k] = std::string(exact ? qs[best].want : "other") + (best == k && exact ? " ok" : " BAD");
                        if (best == k && exact) ++good;
                    }
                    ++markerTotal;
                    const bool pass = good + outside == 4 && good >= 2;
                    if (outside) ++markerOutside;
                    if (pass) ++markerOk; else ++hard;
                    std::printf("| %s | %s | %s | %s | %s | %s |\n", e->sub.c_str(), cells[0].c_str(), cells[1].c_str(), cells[2].c_str(), cells[3].c_str(),
                                pass ? "PASS" : "FAIL");
                }
                fz_drop_pixmap(ctx, pix);
            }
        }
        std::printf("\n");
    }
    std::printf("# Summary\n\n");
    std::printf("- expectation rows checked: %ld (strict ok: %ld, observational rows: %ld)\n", rowsChecked, rowsOk, obsRows);
    std::printf("- in-order identity match for rows with callbacks=1: %ld/%ld\n", orderOk, orderTotal);
    std::printf("- per-axis PPI (scanner) vs generator reference within 0.5%%: %ld/%ld, max rel err %.3e\n", ppiOk, ppiTotal, maxPpiErr);
    std::printf("- worst-direction PPI (stable method on observed device CTM) vs generator reference within 0.5%%: %ld/%ld, max rel err %.3e\n", minOk, minTotal, maxMinErr);
    std::printf("- device CTM vs generator matrix x MuPDF page transform: %ld/%ld match, max abs delta %.3e\n", ctmOk, ctmChecked, maxCtmDelta);
    std::printf("- marker orientation by rendered pixels: %ld/%ld placements pass (%ld with sample points outside the page)\n", markerOk, markerTotal, markerOutside);
    if (!uuNote.empty()) std::printf("- %s\n", uuNote.c_str());
    std::printf("- hard failures: %ld\n", hard);
    fz_drop_document(ctx, doc);
    fz_drop_context(ctx);
    return hard == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------
// Performance / stress
// ---------------------------------------------------------------------------------------------
static void memory(double* wsMB, double* peakWsMB, double* peakPfMB) {
    PROCESS_MEMORY_COUNTERS pmc;
    std::memset(&pmc, 0, sizeof pmc);
    pmc.cb = sizeof pmc;
    GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc);
    *wsMB = pmc.WorkingSetSize / 1048576.0;
    *peakWsMB = pmc.PeakWorkingSetSize / 1048576.0;
    *peakPfMB = pmc.PeakPagefileUsage / 1048576.0;
}

static int runPerf(const std::string& mode, const std::string& path, int reps) {
    std::vector<double> ms;
    long pages = 0, objects = 0, images = 0, identities = 0;
    double ws0, pk0, pf0;
    memory(&ws0, &pk0, &pf0);
    if (mode == "engine") {
        PdfSeparationEngine engine;
        std::string err;
        if (!engine.loadDocument(path, &err)) { std::printf("load failed: %s\n", err.c_str()); return 2; }
        pages = engine.pageCount();
        for (int r = 0; r < reps; ++r) {
            const auto t0 = std::chrono::steady_clock::now();
            long o = 0, im = 0;
            for (int i = 0; i < pages; ++i) {
                PageObjects po;
                engine.scanObjects(i, &po, &err);
                o += long(po.objects.size());
                for (const auto& x : po.objects) if (x.kind == ObjKind::Image || x.kind == ObjKind::ImageMask) ++im;
            }
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            objects = o; images = im;
        }
    } else {
        fz_context* ctx = newContext();
        fz_document* doc = openDoc(ctx, path.c_str());
        if (!doc) { std::printf("open failed\n"); return 2; }
        pages = pageCountOf(ctx, doc);
        Options opt;
        opt.mode = mode == "control" ? RunMode::Control : RunMode::Wrapped;
        opt.extractMetadata = mode != "wrapped-nometa";
        for (int r = 0; r < reps; ++r) {
            const auto t0 = std::chrono::steady_clock::now();
            long o = 0, im = 0, idn = 0;
            if (mode != "open") for (int i = 0; i < pages; ++i) {
                PageScan ps;
                scanPage(ctx, doc, i, opt, &ps);
                o += long(ps.page.objects.size());
                for (const auto& x : ps.page.objects) if (x.kind == ObjKind::Image || x.kind == ObjKind::ImageMask) ++im;
                idn += long(ps.identities.size());
            }
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            objects = o; images = im; identities = idn;
        }
        fz_drop_document(ctx, doc);
        fz_drop_context(ctx);
    }
    double ws, pk, pf;
    memory(&ws, &pk, &pf);
    std::vector<double> sorted = ms;
    std::sort(sorted.begin(), sorted.end());
    std::printf("%s | %s | %ld pages | %ld objects | %ld images | %ld identities | first %.1f ms | min %.1f ms | median %.1f ms | WS before %.1f MB, after %.1f MB, peak %.1f MB, peak pagefile %.1f MB\n",
                mode.c_str(), fs::path(path).filename().string().c_str(), pages, objects, images, identities, ms.front(), sorted.front(),
                sorted[sorted.size() / 2], ws0, ws, pk, pf);
    return 0;
}

static int runStress(const std::string& path, int iterations) {
    fz_context* ctx = newContext();
    fz_document* doc = openDoc(ctx, path.c_str());
    if (!doc) return 2;
    const int pages = pageCountOf(ctx, doc);
    double ws, pk, pf;
    Options opt; opt.mode = RunMode::Wrapped;
    long failures = 0, errors = 0;
    memory(&ws, &pk, &pf);
    std::printf("stress %s: %d pages, %d iterations\n", fs::path(path).filename().string().c_str(), pages, iterations);
    std::printf("start WS %.1f MB\n", ws);
    for (int it = 1; it <= iterations; ++it) {
        for (int i = 0; i < pages; ++i) {
            PageScan ps;
            if (!scanPage(ctx, doc, i, opt, &ps)) ++failures;
            if (!ps.error.empty()) ++errors;
        }
        if (it == 1 || it % std::max(1, iterations / 5) == 0) { memory(&ws, &pk, &pf); std::printf("after %d: WS %.1f MB\n", it, ws); }
    }
    fz_drop_document(ctx, doc);
    // open/close cycles on the same context
    for (int i = 0; i < 50; ++i) {
        fz_document* d = openDoc(ctx, path.c_str());
        if (!d) { ++failures; continue; }
        PageScan ps;
        scanPage(ctx, d, 0, opt, &ps);
        fz_drop_document(ctx, d);
    }
    memory(&ws, &pk, &pf);
    std::printf("after 50 open/scan/close cycles: WS %.1f MB (peak %.1f MB)\n", ws, pk);
    fz_drop_context(ctx);
    std::printf("scan failures %ld, wrapper errors %ld\n", failures, errors);
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[1]) == "identity") return runIdentity(argv[2]);
    if (argc >= 3 && std::string(argv[1]) == "equiv") return runEquiv(argv[2]);
    if (argc >= 5 && std::string(argv[1]) == "perf") return runPerf(argv[2], argv[3], std::atoi(argv[4]));
    if (argc >= 4 && std::string(argv[1]) == "stress") return runStress(argv[2], std::atoi(argv[3]));
    std::fprintf(stderr, "usage: phase7_identity_spike identity|equiv <testdata> | perf <mode> <pdf> <reps> | stress <pdf> <n>\n");
    return 2;
}
