// OE-3B feasibility probe (development only, not a CTest target).
//
// Proves, on authored PDFs, whether admitting ordinary fonts to the spot
// tint profile is safe BEFORE any production eligibility change. The
// unguarded MuPDF colour filter applies the fill-tint rule (1 -> 0.65) to
// fixtures with unused, Type1, embedded TrueType and Type0/CID font
// resources, process-coloured text, spot-coloured text and all text render
// modes. Type3 glyph programs are negative controls.
//
// For every admitted fixture the staged output must match the independently
// authored expected PDF (every plate, composite, scanner paints, structured
// text) with byte-identical font definitions. Type3 must demonstrate the
// uninspected inherited-paint hazard that keeps it rejected.

#include "spot_tint_probe_support.h"
#include "oe3b_font_fixtures.h"
#include "ObjectModel.h"
#include "ColourReplacementEditorModel.h"
#include "export/Sha256.h"
#include "export_tiff_test_support.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <windows.h>

#include <mupdf/pdf.h>
#include <mupdf/fitz.h>

namespace oe3a {
namespace {
using namespace pdffix;
namespace fs = std::filesystem;

#define CHECK(x) do { \
    if (!(x)) { std::fprintf(stderr, "OE3B FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } \
} while (0)

constexpr int kRaster = 128;

void write(const std::string& path, const std::string& bytes) {
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out << bytes;
    CHECK(out.good());
}

std::string decodedStream(fz_context* ctx, pdf_obj* stream) {
    fz_buffer* buffer = nullptr;
    std::string out;
    fz_var(buffer);
    fz_try(ctx) {
        buffer = pdf_load_stream(ctx, stream);
        unsigned char* data = nullptr;
        const auto count = fz_buffer_storage(ctx, buffer, &data);
        out.assign(reinterpret_cast<const char*>(data), count);
    }
    fz_always(ctx) { fz_drop_buffer(ctx, buffer); }
    fz_catch(ctx) { fz_rethrow(ctx); }
    return out;
}

// Font identity: dictionary keys and scalar values plus the complete decoded
// font program. The production structural fingerprint caps stream bytes;
// here every embedded byte counts.
std::map<std::string, std::string> fontFingerprints(fz_context* ctx, pdf_document* doc) {
    std::map<std::string, std::string> out;
    const int count = pdf_count_pages(ctx, doc);
    for (int i = 0; i < count; ++i) {
        pdf_page* page = pdf_load_page(ctx, doc, i);
        auto* fonts = pdf_dict_get(ctx, pdf_page_resources(ctx, page), PDF_NAME(Font));
        for (int j = 0; j < pdf_dict_len(ctx, fonts); ++j) {
            const auto hash = objectHash(ctx, pdf_dict_get_val(ctx, fonts, j));
            CHECK(hash.size() == 64);
            CHECK(out.emplace(pdf_to_name(ctx, pdf_dict_get_key(ctx, fonts, j)), hash).second);
        }
        fz_drop_page(ctx, &page->super);
    }
    return out;
}

// Structured text (content and glyph positions) as stable JSON.
std::string textLayout(fz_context* ctx, pdf_document* doc, int index, bool geometryOnly = false) {
    fz_stext_options options = {0};
    fz_stext_page* layout = nullptr;
    fz_buffer* buffer = nullptr;
    fz_output* out = nullptr;
    std::string text;
    fz_var(layout);
    fz_var(buffer);
    fz_var(out);
    fz_try(ctx) {
        layout = fz_new_stext_page_from_page_number(ctx, &doc->super, index, &options);
        if (geometryOnly) {
            for (auto* block = layout->first_block; block; block = block->next)
                if (block->type == FZ_STEXT_BLOCK_TEXT)
                    for (auto* line = block->u.t.first_line; line; line = line->next)
                        for (auto* ch = line->first_char; ch; ch = ch->next) {
                            text.append(reinterpret_cast<const char*>(&ch->c), sizeof(ch->c));
                            text.append(reinterpret_cast<const char*>(&ch->origin), sizeof(ch->origin));
                            text.append(reinterpret_cast<const char*>(&ch->quad), sizeof(ch->quad));
                            text.append(reinterpret_cast<const char*>(&ch->size), sizeof(ch->size));
                            text += fz_font_name(ctx, ch->font);
                            text += '\0';
                        }
        }
        buffer = fz_new_buffer(ctx, 1024);
        out = fz_new_output_with_buffer(ctx, buffer);
        fz_print_stext_page_as_json(ctx, out, layout, 1);
        fz_close_output(ctx, out);
        if (!geometryOnly) text = fz_string_from_buffer(ctx, buffer);
    }
    fz_always(ctx) {
        fz_drop_output(ctx, out);
        fz_drop_buffer(ctx, buffer);
        fz_drop_stext_page(ctx, layout);
    }
    fz_catch(ctx) { fz_report_error(ctx); }
    return text;
}

tt::Bytes composite(fz_context* ctx, pdf_document* doc, int index) {
    fz_pixmap* raster = fz_new_pixmap_from_page_number(ctx, &doc->super, index, fz_identity, fz_device_rgb(ctx), 0);
    CHECK(raster->w == kRaster && raster->h == kRaster && raster->stride == kRaster * 3);
    tt::Bytes bytes(raster->samples, raster->samples + raster->stride * raster->h);
    fz_drop_pixmap(ctx, raster);
    return bytes;
}

struct Plates {
    std::map<std::string, tt::Bytes> planes;
    const tt::Bytes& of(const std::string& name) const {
        const auto it = planes.find(name);
        CHECK(it != planes.end());
        return it->second;
    }
    int pixel(const std::string& name, int x, int y) const {
        return static_cast<int>(of(name).at(static_cast<size_t>(y) * kRaster + x));
    }
};

Plates platesOf(PdfSeparationEngine& engine, int index) {
    PageSeparation page;
    std::string error;
    CHECK(engine.extractPage(index, kRaster, &page, &error));
    CHECK(page.widthPx == kRaster && page.heightPx == kRaster);
    Plates out;
    for (const auto& plane : page.planes) CHECK(out.planes.emplace(plane.name, plane.pixels).second);
    return out;
}

void compareScans(PdfSeparationEngine& before, PdfSeparationEngine& actualEngine,
                  PdfSeparationEngine& expectedEngine, int index, oe3b::Case c) {
    PageObjects a, e, b;
    std::string error;
    CHECK(before.scanObjects(index, &b, &error) && actualEngine.scanObjects(index, &a, &error) &&
          expectedEngine.scanObjects(index, &e, &error));
    CHECK(!b.truncated && !a.truncated && !e.truncated);
    CHECK(a.objects.size() == e.objects.size());
    CHECK(b.objects.size() == a.objects.size());
    for (size_t i = 0; i < a.objects.size(); ++i) {
        const auto& actual = a.objects[i];
        const auto& authored = e.objects[i];
        const auto& original = b.objects[i];
        CHECK(actual.kind == authored.kind && actual.kind == original.kind);
        CHECK(actual.x0 == authored.x0 && actual.y0 == authored.y0 &&
              actual.x1 == authored.x1 && actual.y1 == authored.y1);
        CHECK(actual.x0 == original.x0 && actual.y0 == original.y0 &&
              actual.x1 == original.x1 && actual.y1 == original.y1);
        CHECK(actual.fontSizePt == authored.fontSizePt && actual.fontSizePt == original.fontSizePt);
        CHECK(actual.strokeWidthPt == original.strokeWidthPt && actual.alpha == original.alpha &&
              actual.evenOdd == original.evenOdd);
        CHECK(actual.fillOverprintKnown == original.fillOverprintKnown &&
              actual.fillOverprint == original.fillOverprint &&
              actual.strokeOverprintKnown == original.strokeOverprintKnown &&
              actual.strokeOverprint == original.strokeOverprint &&
              actual.opmKnown == original.opmKnown && actual.opm == original.opm);
        const auto checkColour = [&](const ObjColor& got, const ObjColor& want) {
            CHECK(got.present == want.present);
            if (got.present) CHECK(sameColor(got, want, 2e-7f));
        };
        checkColour(actual.fill, authored.fill);
        checkColour(actual.stroke, authored.stroke);
    }
    if (oe3b::paintsText(c)) {
        const bool anyText = std::any_of(a.objects.begin(), a.objects.end(), [](const PageObject& o) {
            return o.kind == ObjKind::Text;
        });
        CHECK(anyText);
    }
}

void runCase(oe3b::Case c, const fs::path& dir, const std::string& ttf, bool production) {
    const auto source = (dir / "source.pdf").u8string();
    const auto output = (dir / "result.pdf").u8string();
    const auto expected = (dir / "expected.pdf").u8string();
    const auto fixture = oe3b::makeFontFixture(c, ttf);
    write(source, fixture.source);
    write(expected, fixture.expected);
    const std::string sha = fileSha(source);

    const Rule rule{"PANTONE 485 C", resourceSeparationHash(source, 0, "W"), 1.f, .65f};
    CHECK(rule.definitionHash.size() == 64);
    int replaced = 0;
    std::string error;
    if (production) {
        const auto eligibility = inspectSpotTintEligibility(source);
        InkComponent sample;
        sample.name = "PANTONE 485 C";
        sample.value = 1;
        const auto draft = makeSpotTintReplacement(sample, .65f, eligibility, &error);
        if (!oe3b::expectAdmitted(c)) {
            CHECK(!eligibility.eligible() && !draft);
            const char* diagnostic = c == oe3b::Case::MissingFont ? "Font /Nope (Tf)" :
                c == oe3b::Case::UnknownSubtype ? "Font /Odd (Unknown)" :
                c == oe3b::Case::MalformedTrueType ? "Font /Broken (TrueType)" : "Font /F4 (Type3)";
            CHECK(eligibility.reason.find("Page 1: ") == 0 && eligibility.reason.find(diagnostic) != std::string::npos);
            ReplaceRule forced;
            forced.mode = ReplaceRule::Mode::SetSpotTint;
            CHECK(!replaceColorsInFile(source, output, {forced}, -1, nullptr, &error));
            CHECK(!fs::exists(fs::u8path(output)));
            CHECK(fileSha(source) == sha);
            std::printf("Production refused %s: %s\n", oe3b::caseName(c), error.c_str());
            fs::remove(fs::u8path(source));
            fs::remove(fs::u8path(expected));
            return;
        }
        if (!draft) std::fprintf(stderr, "Admission failed: %s\n", error.c_str());
        CHECK(draft);
        pexport::FileStat stamp;
        auto ops = pexport::makeWinFileOps();
        CHECK(ops->stat(source, &stamp).ok);
        ReplaceStats stats;
        if (!saveVerifiedReplacement(source, output, stamp, 1, {*draft}, {}, ops, &stats, &error))
            std::fprintf(stderr, "Production save failed: %s\n", error.c_str());
        CHECK(fs::exists(fs::u8path(output)) && error.empty());
        replaced = stats.colorsReplaced;
    } else {
        CHECK(runFilter(source, output, {rule}, &replaced, &error));
    }
    std::printf("%s: %d qualified tint emission(s)\n", oe3b::caseName(c), replaced);
    CHECK(replaced == (c == oe3b::Case::ClipModes ? 5 : oe3b::paintsText(c) &&
          c != oe3b::Case::Type1Process && c != oe3b::Case::TrueTypeProcess &&
          c != oe3b::Case::Type0Process ? 2 : 1));
    CHECK(fileSha(source) == sha);

    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx);
    pdf_document* before = nullptr;
    pdf_document* after = nullptr;
    pdf_document* authored = nullptr;
    fz_var(before);
    fz_var(after);
    fz_var(authored);
    fz_try(ctx) {
        before = pdf_open_document(ctx, source.c_str());
        after = pdf_open_document(ctx, output.c_str());
        authored = pdf_open_document(ctx, expected.c_str());

        if (c == oe3b::Case::Type3Inherited || c == oe3b::Case::Type3Explicit) {
            // Diagnose Type3 loading directly: did the glyph program ever run?
            pdf_page* page = pdf_load_page(ctx, before, 0);
            auto* resources = pdf_page_resources(ctx, page);
            auto* font = pdf_dict_gets(ctx, pdf_dict_get(ctx, resources, PDF_NAME(Font)), "F4");
            pdf_resource_stack rstack = {};
            rstack.resources = resources;
            pdf_font_desc* desc = nullptr;
            fz_var(desc);
            fz_try(ctx) {
                desc = pdf_load_font(ctx, before, &rstack, font);
                std::printf("%s: font loaded=%d kind=%s\n", oe3b::caseName(c), desc != nullptr,
                            desc && desc->font && fz_font_t3_procs(ctx, desc->font) ? "type3" : "other");
            }
            fz_always(ctx) { pdf_drop_font(ctx, desc); }
            fz_catch(ctx) {
                std::printf("%s: font load failed: %s\n", oe3b::caseName(c), fz_convert_error(ctx, nullptr));
                fz_report_error(ctx);
            }
            fz_drop_page(ctx, &page->super);
        }

        const auto fontsBefore = fontFingerprints(ctx, before);
        const auto fontsAfter = fontFingerprints(ctx, after);
        CHECK(fontsBefore == fontsAfter);

        const std::string textBefore = textLayout(ctx, before, 0);
        const std::string textAfter = textLayout(ctx, after, 0);
        const std::string textAuthored = textLayout(ctx, authored, 0);
        // JSON also contains paint colour; expected JSON validates that
        // independently while positions/content are checked by the scans.
        CHECK(textAfter == textAuthored);
        CHECK(textLayout(ctx, before, 0, true) == textLayout(ctx, after, 0, true));

        const auto compositeBefore = composite(ctx, before, 0);
        const auto compositeAfter = composite(ctx, after, 0);
        const auto compositeAuthored = composite(ctx, authored, 0);
        CHECK(compositeAfter == compositeAuthored);
    }
    fz_always(ctx) {
        pdf_drop_document(ctx, after);
        pdf_drop_document(ctx, before);
        pdf_drop_document(ctx, authored);
    }
    fz_catch(ctx) {
        std::fprintf(stderr, "OE3B FAIL: %s\n", fz_convert_error(ctx, nullptr));
        std::exit(1);
    }
    fz_drop_context(ctx);

    PdfSeparationEngine a, b, e;
    CHECK(a.loadDocument(source, &error) && b.loadDocument(output, &error) && e.loadDocument(expected, &error));
    const auto beforePlates = platesOf(a, 0);
    const auto actualPlates = platesOf(b, 0);
    const auto authoredPlates = platesOf(e, 0);
    for (const auto& ink : {"Cyan", "Magenta", "Yellow", "Black"})
        CHECK(beforePlates.of(ink) == actualPlates.of(ink));
    for (const auto& pair : authoredPlates.planes) {
        CHECK(pair.second == actualPlates.of(pair.first));
        const auto& original = beforePlates.of(pair.first);
        size_t changes = 0;
        for (size_t i = 0; i < original.size(); ++i) changes += original[i] != pair.second[i];
        std::printf("  %s: %zu changed pixels; authored raster identical\n", pair.first.c_str(), changes);
    }
    compareScans(a, b, e, 0, c);

    // The spot plate changes only where the authored rule intends it; the
    // ExtGState constant alpha is part of the preserved paint.
    const auto scaled = [](int before) {
        const double after = before * .65;
        return std::make_pair(static_cast<int>(after - 1.5), static_cast<int>(after + 1.5));
    };
    const int rectBefore = beforePlates.pixel("PANTONE 485 C", 20, 128 - 16);
    const auto rectRange = scaled(rectBefore);
    const int rectAfter = actualPlates.pixel("PANTONE 485 C", 20, 128 - 16);
    CHECK(rectAfter >= rectRange.first && rectAfter <= rectRange.second);
    CHECK(rectAfter != rectBefore);

    if (c == oe3b::Case::Type3Inherited) {
        // Stage A hazard signature: the glyph program stream is unchanged
        // while its rendered ink follows the rewritten page tint.
        const int glyphBefore = beforePlates.pixel("PANTONE 485 C", 40, 30);
        const auto glyphRange = scaled(glyphBefore);
        const int glyphAfter = actualPlates.pixel("PANTONE 485 C", 40, 30);
        CHECK(glyphAfter >= glyphRange.first && glyphAfter <= glyphRange.second);
        CHECK(glyphAfter != glyphBefore);
        std::printf("%s: glyph paint %d -> %d through an unchanged CharProc stream\n",
                    oe3b::caseName(c), glyphBefore, glyphAfter);
    }
    if (c == oe3b::Case::Type3Explicit) {
        // d0 path: the glyph program's own process colour is honoured and
        // no spot ink is painted, before or after the page rewrite.
        CHECK(beforePlates.pixel("PANTONE 485 C", 40, 30) == 0);
        CHECK(actualPlates.pixel("PANTONE 485 C", 40, 30) == 0);
        CHECK(beforePlates.pixel("Black", 40, 30) > 0);
        CHECK(actualPlates.pixel("Black", 40, 30) == beforePlates.pixel("Black", 40, 30));
    }

    std::printf("%s: fonts identical, text layout identical, plates/composite match the authored result\n",
                oe3b::caseName(c));
    a.closeDocument();
    b.closeDocument();
    e.closeDocument();
    for (const auto& path : {source, output, expected}) fs::remove(fs::u8path(path));
}

} // namespace

int runOe3bFontFeasibility(bool production) {
    if (!PdfSeparationEngine::isMupdfLinked()) return 0;
    const auto ttfPath = L"C:\\Windows\\Fonts\\arial.ttf";
    std::ifstream ttfFile(ttfPath, std::ios::binary);
    CHECK(ttfFile.good());
    const std::string ttf((std::istreambuf_iterator<char>(ttfFile)), std::istreambuf_iterator<char>());
    CHECK(ttf.size() > 100000);

    const auto dir = fs::temp_directory_path() / ("oe3b-fonts-" + std::to_string(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    std::puts(production ? "OE-3B production font admission and verified Save As" :
                          "OE-3B feasibility: unguarded fill-tint rule over ordinary-font documents");
    runCase(oe3b::Case::UnusedFont, dir, ttf, production);
    runCase(oe3b::Case::Type1Process, dir, ttf, production);
    runCase(oe3b::Case::TrueTypeProcess, dir, ttf, production);
    runCase(oe3b::Case::Type0Process, dir, ttf, production);
    runCase(oe3b::Case::SpotText, dir, ttf, production);
    runCase(oe3b::Case::RenderModes, dir, ttf, production);
    runCase(oe3b::Case::ClipModes, dir, ttf, production);
    runCase(oe3b::Case::TextState, dir, ttf, production);
    runCase(oe3b::Case::Type3Inherited, dir, ttf, production);
    runCase(oe3b::Case::Type3Explicit, dir, ttf, production);
    if (production) {
        runCase(oe3b::Case::MissingFont, dir, ttf, production);
        runCase(oe3b::Case::UnusedType3, dir, ttf, production);
        runCase(oe3b::Case::UnknownSubtype, dir, ttf, production);
        runCase(oe3b::Case::MalformedTrueType, dir, ttf, production);
    }
    CHECK(fs::remove(dir));
    std::puts("OE-3B FEASIBILITY PASS: ordinary fonts preserve definitions, text and geometry; Type3 shows the inherited-paint hazard.");
    return 0;
}

} // namespace oe3a
