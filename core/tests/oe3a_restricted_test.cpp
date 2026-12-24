#include "ColourReplacementEditorModel.h"
#include "PlateCompositor.h"
#include "SpotTintReplacement.h"
#include "export_tiff_test_support.h"
#include "replacement_publication_test_support.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <map>

#if PDFFIX_HAVE_MUPDF
#include <mupdf/fitz.h>
#endif
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace pdffix;
using namespace pdffix::pexport;
namespace fs = std::filesystem;
const std::string ink = "Opaque White";

std::string ref(int object) { return std::to_string(object) + " 0 R"; }

void write(const std::string& path, const std::string& pdf) {
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out << pdf;
    CHECK(out.good());
}

std::string fixture(bool expected) {
    tt::MiniPdf pdf;
    const auto function = ref(pdf.stream(
        "/FunctionType 0 /Domain [0 1] /Range [0 1 0 1 0 1 0 1] /Size [2] /BitsPerSample 8",
        std::string("\0\0\0\0\0\0\0\0", 8)));
    const auto spaces = "/ColorSpace << /W [/Separation /Opaque#20White /DeviceCMYK " + function +
        "] /Case " + tt::sepCs("opaque White", ".4 0 0 0") +
        " /V " + tt::sepCs("Varnish", "0 0 0 0") +
        " /D [/Separation /Die#23Line /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] "
        "/C1 [0 .8 .4 0] /N 2 >>] >> "
        "/ExtGState << /Over << /OP true /op true /OPM 1 /CA .8 /ca .75 /BM /Multiply >> "
        "/Knock << /OP false /op false /OPM 0 >> >>";
    const std::string exact = expected ? ".65125" : ".5";
    const std::string near = expected ? ".65125" : ".50499";
    const std::string edge = expected ? ".65125" : ".505";
    const std::string raiseZero = expected ? ".375" : "0";
    const std::string toZero = expected ? "0" : ".2";
    const auto part1 = ref(pdf.stream("", "0 .4 0 0 k 0 0 124 100 re f\n"
        "q /Over gs /W cs " + exact + " scn /W CS " + exact + " SCN 4 w 8 8 16 16 re B\n"));
    const auto part2 = ref(pdf.stream("", "q " + near + " scn 34 8 14 14 re f Q " + edge +
        " scn 54 8 14 14 re f .5051 scn 74 8 14 14 re f Q\n"
        "q /Knock gs /W cs " + raiseZero + " scn 8 36 12 12 re f " + toZero +
        " scn 28 36 12 12 re f Q\n"
        "q /Case cs .5 scn 48 36 12 12 re f /V cs " + (expected ? ".725" : ".4") +
        " scn 68 36 12 12 re f /D CS " + (expected ? ".45" : ".7") + " SCN 4 w 88 42 m 114 42 l S Q"));
    // Resources inherited from an intermediate /Pages node through an indirect dictionary.
    const int tree = pdf.add("");
    const auto resources = ref(pdf.add("<< " + spaces + " >>"));
    const std::string page = "<< /Type /Page /Parent " + ref(tree) + " /MediaBox [0 0 128 128] /Contents ";
    const int first = pdf.add(page + "[" + part1 + " " + part2 + "] >>");
    const auto content = ref(pdf.stream("", "q /Over gs /W CS " + exact + " SCN 5 w 8 24 m 56 24 l S Q "
        "q /Knock gs /W cs " + raiseZero + " scn 8 44 20 12 re f Q"));
    const int second = pdf.add(page + content + " >>");
    pdf.objs[tree - 1] = "<< /Type /Pages /Parent 1 0 R /Resources " + resources +
        " /Kids [" + ref(first) + " " + ref(second) + "] /Count 2 >>";
    // MiniPdf sets the root's count from kids.size(). Here the single branch
    // contains two pages; patch the value in-place without shifting xref offsets.
    pdf.kids.push_back(tree);
    auto bytes = pdf.build();
    const auto count = bytes.find("/Count 1");
    CHECK(count != std::string::npos);
    bytes[count + 7] = '2';
    return bytes;
}

std::optional<ReplaceRule> rule(const SpotTintEligibility& eligibility, float source, float target,
                               const std::string& name = ink) {
    InkComponent sample;
    sample.name = name;
    sample.value = source;
    return makeSpotTintReplacement(sample, target, eligibility, nullptr);
}

#if PDFFIX_HAVE_MUPDF
tt::Bytes rgb(const std::string& path, int index) {
    auto* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    CHECK(ctx);
    fz_document* doc = nullptr;
    fz_pixmap* raster = nullptr;
    tt::Bytes bytes;
    fz_var(doc);
    fz_var(raster);
    fz_try(ctx) {
        fz_register_document_handlers(ctx);
        doc = fz_open_document(ctx, path.c_str());
        raster = fz_new_pixmap_from_page_number(ctx, doc, index, fz_identity, fz_device_rgb(ctx), 0);
        CHECK(raster->w == 128 && raster->h == 128 && raster->stride == 128 * 3);
        bytes.assign(raster->samples, raster->samples + raster->stride * raster->h);
    }
    fz_always(ctx) {
        fz_drop_pixmap(ctx, raster);
        fz_drop_document(ctx, doc);
    }
    fz_catch(ctx) { CHECK(false); }
    fz_drop_context(ctx);
    return bytes;
}
#endif

void compare(const std::string& source, const std::string& authored, const std::string& actual) {
    PdfSeparationEngine a, b, e;
    std::string error;
    CHECK(a.loadDocument(source, &error) && b.loadDocument(actual, &error) && e.loadDocument(authored, &error));
    CHECK(b.pageCount() == 2);
    for (int page = 0; page < b.pageCount(); ++page) {
        PageObjects sourcePaint, expectedPaint, outputPaint;
        CHECK(a.scanObjects(page, &sourcePaint, &error) && e.scanObjects(page, &expectedPaint, &error) &&
              b.scanObjects(page, &outputPaint, &error));
        CHECK(sourcePaint.objects.size() == outputPaint.objects.size() &&
              expectedPaint.objects.size() == outputPaint.objects.size());
        for (size_t i = 0; i < outputPaint.objects.size(); ++i) {
            const auto& before = sourcePaint.objects[i];
            const auto& expected = expectedPaint.objects[i];
            const auto& output = outputPaint.objects[i];
            for (const auto& p : {std::pair{&output.fill, &expected.fill}, std::pair{&output.stroke, &expected.stroke}}) {
                CHECK(p.first->present == p.second->present);
                if (p.first->present) CHECK(sameColor(*p.first, *p.second, 2e-7f));
            }
            CHECK(before.fillOverprint == output.fillOverprint && before.strokeOverprint == output.strokeOverprint &&
                  before.opm == output.opm && before.alpha == output.alpha && before.strokeWidthPt == output.strokeWidthPt);
        }
        PageSeparation before, expected, output;
        CHECK(a.extractPage(page, 128, &before, &error) && e.extractPage(page, 128, &expected, &error) &&
              b.extractPage(page, 128, &output, &error));
        CHECK(before.planes.size() == output.planes.size() && expected.planes.size() == output.planes.size());
        const auto find = [](const PageSeparation& page, const std::string& name) -> const InkPlane& {
            for (const auto& plane : page.planes) if (plane.name == name) return plane;
            CHECK(false);
            std::abort();
        };
        for (const auto& plane : output.planes) {
            CHECK(plane.pixels == find(expected, plane.name).pixels);
            const auto& sourcePixels = find(before, plane.name).pixels;
            size_t changed = 0;
            for (size_t j = 0; j < plane.pixels.size(); ++j) {
                if (plane.pixels[j] == sourcePixels[j]) continue;
                ++changed;
                const int x = static_cast<int>(j % 128);
                const int y = 127 - static_cast<int>(j / 128);
                const bool targetRoi = page == 0
                    ? ((x >= 5 && x < 70 && y >= 5 && y < 27) ||
                        (x >= 8 && x < 40 && y >= 36 && y < 48))
                    : ((x >= 7 && x < 58 && y >= 20 && y < 28) ||
                        (x >= 8 && x < 28 && y >= 44 && y < 56));
                const bool varnishRoi = page == 0 && x >= 68 && x < 80 && y >= 36 && y < 48;
                const bool dieRoi = page == 0 && x >= 88 && x < 114 && y >= 39 && y < 45;
                const bool intended = plane.name == ink ? targetRoi :
                    plane.name == "Varnish" ? varnishRoi : plane.name == "Die#Line" && dieRoi;
                CHECK(intended);
            }
            std::printf("page %d %s: %zu changed pixels\n", page + 1, plane.name.c_str(), changed);
        }
        tt::Bytes expectedRgb(128 * 128 * 4), actualRgb(expectedRgb.size());
        CHECK(compositeRgba(expected, makePlateStyles(expected, {}), {}, expectedRgb.data(), 128 * 4));
        CHECK(compositeRgba(output, makePlateStyles(output, {}), {}, actualRgb.data(), 128 * 4));
        CHECK(expectedRgb == actualRgb);
#if PDFFIX_HAVE_MUPDF
        CHECK(rgb(authored, page) == rgb(actual, page));
        if (page == 0) CHECK(rgb(source, page) != rgb(actual, page));
#endif
    }
}

void rejectFixtures(const std::string& source, const std::string& out, const ReplaceRule& qualified) {
    const std::string separation = "/ColorSpace << /S " + tt::sepCs(ink, "0 1 0 0");
    struct Case { std::string resources; std::string content; const char* reason; };
    const Case tests[] = {
        {separation + " /Two " + tt::sepCs(ink, "1 0 0 0") + " >>", "", "Ambiguous Separation"},
        {separation + " >> /Pattern << >>", "", "/Pattern"},
        {separation + " >> /Shading << >>", "", "/Shading"},
        {separation + " >> /XObject << >>", "", "/XObject"},
        {separation + " /Reg " + tt::sepCs("All", "1 1 1 1") + " >>", "", "/Reg"},
        {separation + " /Skip " + tt::sepCs("None", "0 0 0 0") + " >>", "", "/Skip"},
        {separation + " /Multi [/DeviceN [/A /B] /DeviceCMYK << >>] >>", "", "/Multi"},
        {separation + " >> /ExtGState << /Mask << /SMask /None >> >>", "", "/SMask"},
        {separation + " >> /ExtGState << /Text << /Font [<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >> 12] >> >>",
         "", "/Font"},
        {"/ColorSpace 80 0 R", "", "ColorSpace resources"},
        {"/ColorSpace << /S [/Separation /Opaque#20White /DeviceCMYK 70 0 R] >>", "", "tint function"},
        {separation + " >>", "/Missing cs 1 scn 8 8 12 12 re f", "inspection"},
        {separation + " >>", "/S cs 8 8 12 12 re f", "implicit tint"},
        {separation + " >>", "q /S cs 1 scn BI /W 1 /H 1 /IM true /BPC 1 ID \x80\nEI Q", "auxiliary operator"}
    };
    for (const auto& test : tests) {
        tt::MiniPdf pdf;
        pdf.page(test.content, test.resources);
        write(source, pdf.build());
        const auto context = inspectSpotTintEligibility(source);
        if (context.reason.find(test.reason) == std::string::npos)
            std::fprintf(stderr, "Expected rejection %s, got %s\n", test.reason, context.reason.c_str());
        CHECK(!context.eligible() && context.reason.find(test.reason) != std::string::npos);
        std::string reason;
        CHECK(!replaceColorsInFile(source, out, {qualified}, -1, nullptr, &reason) && reason == context.reason);
        CHECK(!fs::exists(fs::u8path(out)));
        std::printf("Rejected: %s\n", reason.c_str());
    }
}
} // namespace

int main() {
    if (!PdfSeparationEngine::isMupdfLinked()) return 0;
    const auto folder = fs::temp_directory_path() / ("librexpress-oe3a-" + std::to_string(currentProcessId()));
    CHECK(fs::create_directory(folder));
    const auto path = [&](const char* leaf) { return (folder / leaf).u8string(); };
    const auto source = path("source.pdf"), expected = path("expected.pdf"), output = path("output.pdf");
    write(source, fixture(false));
    write(expected, fixture(true));
    const auto start = std::chrono::steady_clock::now();
    const auto context = inspectSpotTintEligibility(source);
    if (!context.eligible()) std::fprintf(stderr, "%s\n", context.reason.c_str());
    CHECK(context.eligible() && context.inks.size() == 4);
    CHECK(context.inks.at(ink).definition != context.inks.at("opaque White").definition);
    std::printf("Qualification: %.2f ms\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    const auto fraction = rule(context, .5f, .65125f);
    const auto zero = rule(context, .2f, 0.f);
    const auto nonzero = rule(context, 0.f, .375f);
    const auto varnish = rule(context, .4f, .725f, "Varnish");
    const auto dieLine = rule(context, .7f, .45f, "Die#Line");
    CHECK(fraction && zero && nonzero && varnish && dieLine);
    CHECK(!rule(context, .5f, .5f) && !rule(context, .5f, -1.f) && !rule(context, .5f, 1.001f) &&
          !rule(context, .5f, std::numeric_limits<float>::quiet_NaN()));
    const std::vector<ReplaceRule> rules{*fraction, *zero, *nonzero, *varnish, *dieLine};
    auto ops = makeWinFileOps();
    FileStat stamp;
    CHECK(ops->stat(source, &stamp).ok);
    std::string error;
    ReplaceStats stats;
    const auto occupied = path("occupied.pdf");
    write(occupied, "unrelated bytes");
    CHECK(!saveVerifiedReplacement(source, occupied, stamp, 2, rules, {}, ops, &stats, &error));
    CHECK(tt::readFile(occupied) == tt::Bytes({'u','n','r','e','l','a','t','e','d',' ','b','y','t','e','s'}));
    CHECK(!replaceColorsInFile(source, output, rules, 0, &stats, &error));
    CancellationSource stop;
    stop.requestCancel();
    CHECK(!replaceColorsInFile(source, output, rules, -1, &stats, &error, stop.token()));
    CHECK(!fs::exists(fs::u8path(output)));
    const auto save = std::chrono::steady_clock::now();
    if (!saveVerifiedReplacement(source, output, stamp, 2, rules, {}, ops, &stats, &error)) {
        std::fprintf(stderr, "Save: %s\n", error.c_str());
        return 1;
    }
    CHECK(stats.colorsReplaced == 10);
    std::printf("Verified Save As: %.2f ms\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - save).count());
    const auto result = inspectSpotTintEligibility(output);
    CHECK(result.eligible() && result.inks.size() == context.inks.size());
    for (const auto& [name, definition] : context.inks)
        CHECK(result.inks.at(name).definition == definition.definition);
    CHECK(inspectSpotTintEligibility(source).sourceSha256 == context.sourceSha256);
    compare(source, expected, output);
    CHECK(!verifySpotTintOutput(source, source, context, rules, {}, &error));
    CHECK(error.find("tint setting") != std::string::npos);
    const auto mixed = path("mixed.pdf");
    auto mixedRules = rules;
    const auto cmyk = makeCmykReplacement({0, .4f, 0, 0}, {0, .2f, 0, 0}, .005f);
    CHECK(cmyk);
    mixedRules.push_back(*cmyk);
    CHECK(replaceColorsInFile(source, mixed, mixedRules, -1, &stats, &error));
    CHECK(stats.colorsReplaced == 11);
    CHECK(fs::remove(fs::u8path(mixed)));
    const auto collision = path("collision.pdf");
    const auto racer = std::make_shared<testing::RacingReplacementOps>();
    CHECK(!saveVerifiedReplacement(source, collision, stamp, 2, rules, {}, racer, &stats, &error));
    CHECK(racer->raced);
    const auto competing = tt::readFile(collision);
    CHECK(std::string(competing.begin(), competing.end()) == "competing writer");
    const auto refused = path("refused.pdf");
    CHECK(!replaceColorsInFile(expected, refused, rules, -1, &stats, &error));
    CHECK(error.find("stale") != std::string::npos && !fs::exists(fs::u8path(refused)));
    const auto rejected = path("unsupported.pdf");
    rejectFixtures(rejected, refused, *fraction);
    for (const auto& file : {source, expected, output, occupied, rejected, collision}) CHECK(fs::remove(fs::u8path(file)));
    CHECK(fs::remove(folder));
    std::puts("OE-3A: independently authored plates/composite, scoped qualification and publication passed.");
}
