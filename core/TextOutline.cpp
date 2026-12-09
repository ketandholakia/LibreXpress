// Text to outlines: MuPDF's own vectorising filter (pdf_vectorize_page) wrapped with a per-page
// safety check and an automatic before/after comparison of every ink plate.
//
// Same longjmp rule as the other MuPDF files: no fz_try in a frame that owns C++ objects. All MuPDF
// work is in POD-only functions; the C++ caller owns every std::vector / std::string.
//
// Written against MuPDF 1.28.7 (include/mupdf/pdf/interpret.h): pdf_new_processor, pdf_process_contents,
// pdf_vectorize_page, pdf_font_desc::is_embedded / wmode, fz_font_t3_procs. If a name differs in your
// headers, fix it here only.

#include "TextOutline.h"

#include "MupdfContext.h"
#include "PageGeometry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/pdf.h>
#endif

namespace pdffix {

PlaneComparison comparePlates(const PageSeparation& a, const PageSeparation& b, int level) {
    PlaneComparison out;
    if (a.widthPx != b.widthPx || a.heightPx != b.heightPx || a.widthPx <= 0 || a.heightPx <= 0) {
        out.note = "The two renders have different sizes.";
        return out;
    }
    if (a.planes.size() != b.planes.size()) {
        out.note = "The two renders have a different number of ink plates.";
        return out;
    }
    const size_t pixels = static_cast<size_t>(a.widthPx) * static_cast<size_t>(a.heightPx);
    for (size_t i = 0; i < a.planes.size(); ++i) {
        const InkPlane& pa = a.planes[i];
        const InkPlane& pb = b.planes[i];
        if (pa.name != pb.name || pa.pixels.size() != pixels || pb.pixels.size() != pixels) {
            out.note = "Ink plate \"" + pa.name + "\" does not match.";
            return out;
        }
    }
    out.comparable = true;
    const int w = a.widthPx, h = a.heightPx;
    // Tolerate a difference above `level` only when each pixel matches a neighbour in the other image.
    // A match in just one direction could hide a thin stroke that moved or disappeared.
    auto nearby = [&](const std::vector<uint8_t>& img, int x, int y, int value) {
        for (int dy = -1; dy <= 1; ++dy) {
            const int yy = y + dy;
            if (yy < 0 || yy >= h) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                const int xx = x + dx;
                if (xx < 0 || xx >= w) continue;
                const int d = static_cast<int>(img[static_cast<size_t>(yy) * w + xx]) - value;
                if (d <= level && -d <= level) return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i < a.planes.size(); ++i) {
        const std::vector<uint8_t>& pa = a.planes[i].pixels;
        const std::vector<uint8_t>& pb = b.planes[i].pixels;
        size_t differing = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t k = static_cast<size_t>(y) * w + x;
                const int d = static_cast<int>(pa[k]) - static_cast<int>(pb[k]);
                if (d <= level && -d <= level) continue;
                if (nearby(pb, x, y, pa[k]) && nearby(pa, x, y, pb[k])) continue;
                ++differing;
            }
        }
        const float percent = 100.f * static_cast<float>(differing) / static_cast<float>(pixels);
        if (percent >= out.worstDiffPercent) {
            out.worstDiffPercent = percent;
            out.worstPlane = a.planes[i].name;
        }
    }
    return out;
}

std::string describeOutlineResult(const TextOutlineStats& s) {
    std::string text = std::to_string(s.pagesConverted) + " page(s) converted, " +
                       std::to_string(s.pagesSkipped) + " left unchanged, " +
                       std::to_string(s.pagesWithoutText) + " without text";
    if (s.pagesFailed > 0) text += ", " + std::to_string(s.pagesFailed) + " failed";
    text += ".";
    if (s.verifyFailures > 0) {
        text += " " + std::to_string(s.verifyFailures) + " converted page(s) differ from the original; check them.";
    }
    return text;
}

#if !PDFFIX_HAVE_MUPDF

bool outlineTextInFile(const std::string&, const std::string&, const TextOutlineOptions&, TextOutlineStats*,
                       std::string* error) {
    if (error) *error = "The LibreXpress native engine was built without libmupdf.";
    return false;
}

#else  // PDFFIX_HAVE_MUPDF

namespace {

// Raw per-page outcome, filled by POD-only code.
enum RawStatus { kRawNotProcessed = 0, kRawNoText, kRawConverted, kRawSkipped, kRawFailed };

struct PageRaw {
    int status;
    char reason[160];
};

// What a page's text looks like.
struct TextScan {
    int hasText;
    int invisible;     // Tr 3
    int clipping;      // Tr 4-7
    int stroked;       // Tr 1, 2
    int vertical;      // wmode 1
    int nonEmbedded;
};

struct ScanProc {
    pdf_processor super;
    TextScan* scan;
    pdf_document* doc;
    int depth;
};

void scanTr(fz_context*, pdf_processor* proc, int render) {
    TextScan* s = reinterpret_cast<ScanProc*>(proc)->scan;
    if (render == 3) s->invisible = 1;
    else if (render >= 4) s->clipping = 1;
    else if (render == 1 || render == 2) s->stroked = 1;
}

void scanTf(fz_context* ctx, pdf_processor* proc, const char*, pdf_font_desc* font, float) {
    TextScan* s = reinterpret_cast<ScanProc*>(proc)->scan;
    if (!font) return;
    if (font->wmode) s->vertical = 1;
    // Type 3 fonts carry their glyph programs inside the file, so they count as embedded.
    const bool type3 = font->font && fz_font_t3_procs(ctx, font->font) != nullptr;
    if (!font->is_embedded && !type3) s->nonEmbedded = 1;
}

void scanShow(fz_context*, pdf_processor* proc, char*, size_t) {
    reinterpret_cast<ScanProc*>(proc)->scan->hasText = 1;
}

void scanShowArray(fz_context*, pdf_processor* proc, pdf_obj*) {
    reinterpret_cast<ScanProc*>(proc)->scan->hasText = 1;
}

void scanDquote(fz_context*, pdf_processor* proc, float, float, char*, size_t) {
    reinterpret_cast<ScanProc*>(proc)->scan->hasText = 1;
}

void scanDoForm(fz_context* ctx, pdf_processor* proc, const char*, pdf_obj* form) {
    ScanProc* sp = reinterpret_cast<ScanProc*>(proc);
    if (sp->depth >= 4 || !form) return;
    ++sp->depth;
    fz_try(ctx) {
        pdf_process_contents(ctx, proc, sp->doc, pdf_dict_get(ctx, form, PDF_NAME(Resources)), form, nullptr, nullptr);
    }
    fz_always(ctx) {
        --sp->depth;
    }
    fz_catch(ctx) {
        fz_rethrow(ctx);
    }
}

/** Fills `scan` for one page (including the Form XObjects it draws). Returns false on a MuPDF error. */
bool scanPageText(fz_context* ctx, pdf_document* doc, pdf_page* page, TextScan* scan) {
    pdf_processor* proc = nullptr;
    bool ok = false;
    fz_var(proc);
    fz_try(ctx) {
        ScanProc* sp = static_cast<ScanProc*>(pdf_new_processor(ctx, sizeof(ScanProc)));
        proc = &sp->super;
        sp->scan = scan;
        sp->doc = doc;
        sp->depth = 0;
        sp->super.op_Tr = scanTr;
        sp->super.op_Tf = scanTf;
        sp->super.op_Tj = scanShow;
        sp->super.op_squote = scanShow;
        sp->super.op_dquote = scanDquote;
        sp->super.op_TJ = scanShowArray;
        sp->super.op_Do_form = scanDoForm;

        pdf_obj* contents = pdf_dict_get(ctx, page->obj, PDF_NAME(Contents));
        if (contents) {
            pdf_process_contents(ctx, proc, doc, pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Resources)),
                                 contents, nullptr, nullptr);
        }
        pdf_close_processor(ctx, proc);
        ok = true;
    }
    fz_always(ctx) {
        pdf_drop_processor(ctx, proc);
    }
    fz_catch(ctx) {
        ok = false;
    }
    return ok;
}

void setReason(PageRaw* raw, const char* text) {
    std::snprintf(raw->reason, sizeof(raw->reason), "%s", text);
}

/** All MuPDF work. POD locals only. */
bool runOutline(const char* inPath, const char* outPath, int pageIndex, int includeNonEmbedded, PageRaw* raw,
                int rawCap, int* pageCountOut, char* err, size_t errCap) {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (!ctx) {
        std::snprintf(err, errCap, "Cannot create the MuPDF context.");
        return false;
    }

    pdf_document* doc = nullptr;
    pdf_page* page = nullptr;
    bool ok = false;
    fz_var(doc);
    fz_var(page);

    fz_try(ctx) {
        doc = pdf_open_document(ctx, inPath);
        if (pdf_needs_password(ctx, doc)) {
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "Document is encrypted and requires a password.");
        }
        const int count = pdf_count_pages(ctx, doc);
        *pageCountOut = count;
        if (count > rawCap) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Too many pages.");
        if (pageIndex >= count) fz_throw(ctx, FZ_ERROR_ARGUMENT, "Page index out of range.");

        for (int i = 0; i < count; ++i) {
            if (pageIndex >= 0 && i != pageIndex) continue;  // status stays NotProcessed

            page = pdf_load_page(ctx, doc, i);
            TextScan scan;
            std::memset(&scan, 0, sizeof(scan));
            if (!scanPageText(ctx, doc, page, &scan)) {
                raw[i].status = kRawFailed;
                setReason(&raw[i], "The page content could not be read.");
            } else if (!scan.hasText) {
                raw[i].status = kRawNoText;
            } else if (scan.invisible) {
                raw[i].status = kRawSkipped;
                setReason(&raw[i], "Invisible text (e.g. an OCR layer) cannot be converted safely.");
            } else if (scan.clipping) {
                raw[i].status = kRawSkipped;
                setReason(&raw[i], "Text used as a clipping path is not supported.");
            } else if (scan.stroked) {
                raw[i].status = kRawSkipped;
                setReason(&raw[i], "Stroked or outlined text modes are not supported.");
            } else if (scan.vertical) {
                raw[i].status = kRawSkipped;
                setReason(&raw[i], "Vertical writing is not supported.");
            } else if (scan.nonEmbedded && !includeNonEmbedded) {
                raw[i].status = kRawSkipped;
                setReason(&raw[i], "Uses fonts that are not embedded.");
            } else {
                pdf_vectorize_page(ctx, page);
                raw[i].status = kRawConverted;
            }
            fz_drop_page(ctx, &page->super);
            page = nullptr;
        }

        pdf_write_options wopts = pdf_default_write_options;
        wopts.do_garbage = 1;
        wopts.do_compress = 1;  // outlined text is large; deflate the rewritten content streams
        pdf_save_document(ctx, doc, outPath, &wopts);
        ok = true;
    }
    fz_always(ctx) {
        if (page) fz_drop_page(ctx, &page->super);
        if (doc) fz_drop_document(ctx, &doc->super);
    }
    fz_catch(ctx) {
        const char* message = fz_caught_message(ctx);
        std::snprintf(err, errCap, "%s", message ? message : "Text to outlines failed.");
        ok = false;
    }
    fz_drop_context(ctx);
    return ok;
}

int pageCountOf(const std::string& path, std::string* error) {
    PdfSeparationEngine engine;
    if (!engine.loadDocument(path, error)) return -1;
    return engine.pageCount();
}

}  // namespace

bool outlineTextInFile(const std::string& inPath, const std::string& outPath, const TextOutlineOptions& options,
                       TextOutlineStats* stats, std::string* error) {
    if (stats) *stats = TextOutlineStats();
    if (inPath.empty() || outPath.empty()) {
        if (error) *error = "Missing file name.";
        return false;
    }
    if (inPath == outPath) {
        if (error) *error = "The output must be a different file; the original is never overwritten.";
        return false;
    }

    std::string countError;
    const int pages = pageCountOf(inPath, &countError);
    if (pages <= 0) {
        if (error) *error = countError.empty() ? "The document has no pages." : countError;
        return false;
    }

    std::vector<PageRaw> raw(static_cast<size_t>(pages));
    std::memset(raw.data(), 0, raw.size() * sizeof(PageRaw));
    int counted = 0;
    char err[256] = {0};
    // No fz_try in this frame: runOutline() contains it.
    if (!runOutline(inPath.c_str(), outPath.c_str(), options.pageIndex, options.includeNonEmbedded ? 1 : 0,
                    raw.data(), pages, &counted, err, sizeof(err))) {
        if (error) *error = err[0] ? err : "Text to outlines failed.";
        return false;
    }

    TextOutlineStats result;
    PdfSeparationEngine before, after;
    std::string loadError;
    const bool canVerify = options.verify && before.loadDocument(inPath, &loadError) &&
                           after.loadDocument(outPath, &loadError);

    int verifiedSoFar = 0;
    for (int i = 0; i < pages; ++i) {
        OutlinePageResult page;
        page.pageIndex = i;
        switch (raw[static_cast<size_t>(i)].status) {
            case kRawNoText: page.status = OutlinePageStatus::NoText; ++result.pagesWithoutText; break;
            case kRawConverted: page.status = OutlinePageStatus::Converted; ++result.pagesConverted; break;
            case kRawSkipped:
                page.status = OutlinePageStatus::Skipped;
                page.reason = raw[static_cast<size_t>(i)].reason;
                ++result.pagesSkipped;
                break;
            case kRawFailed:
                page.status = OutlinePageStatus::Failed;
                page.reason = raw[static_cast<size_t>(i)].reason;
                ++result.pagesFailed;
                break;
            default: page.status = OutlinePageStatus::NotProcessed; break;
        }

        if (page.status == OutlinePageStatus::Converted) {
            PageGeometry geometry;
            std::string ignored;
            if (canVerify && after.pageGeometry(i, &geometry, &ignored)) {
                page.fontsRemaining = static_cast<int>(geometry.fonts.size());
            }
            if (canVerify && verifiedSoFar < options.maxVerifiedPages) {
                ++verifiedSoFar;
                PageSeparation a, b;
                std::string e1, e2;
                if (before.extractPage(i, options.verifyWidthPx, &a, &e1) &&
                    after.extractPage(i, options.verifyWidthPx, &b, &e2)) {
                    const PlaneComparison cmp = comparePlates(a, b, options.diffLevel);
                    page.verified = cmp.comparable;
                    page.worstDiffPercent = cmp.worstDiffPercent;
                    page.worstPlane = cmp.worstPlane;
                    page.verifyPassed = cmp.comparable && cmp.worstDiffPercent <= options.maxDiffPercent;
                    if (!cmp.comparable) page.reason = cmp.note;
                } else {
                    page.reason = "The page could not be rendered for the comparison.";
                }
                if (!page.verifyPassed) ++result.verifyFailures;
            }
        }
        result.pages.push_back(std::move(page));
    }

    if (stats) *stats = std::move(result);
    if (error) error->clear();
    return true;
}

#endif  // PDFFIX_HAVE_MUPDF

}  // namespace pdffix
