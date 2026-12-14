#include "ColourReplacementEditorModel.h"
#include "PlateCompositor.h"
#include "export_tiff_test_support.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
using namespace pdffix;
using namespace pdffix::pexport;
namespace fs = std::filesystem;

void write(const std::string& file, const std::string& bytes) {
    std::ofstream out(fs::u8path(file), std::ios::binary);
    out << bytes;
    CHECK(out.good());
}

std::string ref(int object) { return std::to_string(object) + " 0 R"; }

std::string fixture(bool expected) {
    tt::MiniPdf pdf;
    const auto inner = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 20 20] /Resources << >>",
                                     ".5 0 0 0 k 0 0 15 15 re f"));
    const auto shared = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 20 20] /Resources << /XObject << /Nested " +
                                       inner + " >> >>", "/Nested Do"));
    const auto tile = ref(pdf.stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 5 5] "
                                    "/XStep 5 /YStep 5 /Resources << >>", ".5 0 0 0 k 0 0 3 3 re f"));
    const auto mask = ref(pdf.stream("/Type /XObject /Subtype /Form /BBox [0 0 200 200] /Resources << >> "
                                    "/Group << /S /Transparency /CS /DeviceCMYK >>", ".5 0 0 0 k 0 0 200 200 re f"));
    const auto shade = ref(pdf.add("<< /ShadingType 2 /ColorSpace /DeviceCMYK /Coords [0 0 30 0] "
                                   "/Function << /FunctionType 2 /Domain [0 1] /C0 [.5 0 0 0] "
                                   "/C1 [0 1 0 0] /N 1 >> /Extend [true true] >>"));
    const auto img = ref(pdf.stream("/Type /XObject /Subtype /Image /Width 1 /Height 1 "
                                    "/ColorSpace /DeviceCMYK /BitsPerComponent 8", std::string("\x80\x10\x00\x00", 4)));
    const auto font = ref(pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"));
    const auto annot = ref(pdf.add("<< /Type /Annot /Subtype /Stamp /Rect [153 80 173 100] /AP << /N " + inner + " >> >>"));
    const auto spot = [](const std::string& name, const std::string& c1) {
        return "[/Separation /" + name + " /DeviceCMYK << /FunctionType 2 /Domain [0 1] /C0 [0 0 0 0] /C1 [" +
            c1 + "] /N 1 >>]";
    };
    const std::string resources = "/XObject << /F " + shared + " /Im " + img + " >> /Pattern << /P " + tile +
        " >> /Shading << /Sh " + shade + " >> /Font << /Ft " + font +
        " >> /ExtGState << /OP1 << /OP true /op false /OPM 1 /ca .7 /CA .8 /BM /Multiply >> "
        "/OP0 << /OP true /OPM 0 >> /Mask << /SMask << /S /Luminosity /G " + mask +
        " >> >> >> /ColorSpace << /Spot " + spot("Opaque#20White", "0 0 0 .1") +
        " /Conflict " + spot("Opaque#20White", "0 .6 0 0") + " /Case " + spot("opaque#20White", "1 0 0 0") +
        " /Varnish " + spot("Varnish", "0 0 1 0") + " /Die " + spot("Die#23Line", "0 1 0 0") +
        " /Reg " + spot("All", "1 1 1 1") + " /Skip " + spot("None", "1 1 1 1") + " >>";
    // Expected operands are authored independently of the tested matcher and rule model.
    const std::string solid = expected ? "0 .75 .25 .1" : ".5 0 0 0";
    const std::string inside = expected ? "0 .75 .25 .1" : ".504999 0 0 0";
    std::string page = "0 1 0 0 k 0 0 150 140 re f\n"
        "q /OP1 gs 2 w 5 5 95 125 re W n " + solid + " k 0 0 .3 .2 K 10 110 20 20 re B\n" +
        "0 0 0 .8 k " + solid + " K 40 110 20 20 re B\n" +
        solid + " k " + solid + " K 70 110 20 20 re B\n" +
        "0 .25 .25 .25 k 0 .2 .5 .2 K 100 110 20 20 re B Q\n"
        "q /OP0 gs " + inside + " k 10 78 20 20 re f .505001 0 0 0 k 40 78 20 20 re f Q\n"
        "q /Mask gs " + solid + " k 70 78 20 20 re f Q\n"
        "q /OP1 gs " + solid + " k " + solid + " K BT /Ft 15 Tf 2 Tr 10 55 Td (Ink) Tj ET Q\n"
        "q 1 0 0 1 106 76 cm /F Do Q q 1 0 0 1 126 76 cm /F Do Q\n"
        "q /Pattern cs /P scn 150 122 25 22 re f Q\n"
        "q 150 150 25 25 re W n 1 0 0 1 150 150 cm /Sh sh Q\n"
        "q 22 0 0 22 150 105 cm /Im Do Q\n"
        "q /OP1 gs /Spot cs 0 scn 10 15 10 20 re f .5 scn 20 15 10 20 re f 1 scn 30 15 10 20 re f\n"
        "/Conflict cs .5 scn 40 15 10 20 re f /Case cs .5 scn 50 15 10 20 re f\n"
        "/Varnish cs .5 scn 60 15 10 20 re f /Die cs .5 scn 70 15 10 20 re f\n"
        "/Reg cs .3 scn 80 15 10 20 re f /Skip cs 1 scn 90 15 10 20 re f Q\n";
    pdf.page(page, resources, "/MediaBox [0 0 200 200] /TrimBox [2 2 198 198]", "/Annots [" + annot + "]");
    pdf.page(solid + " k 10 10 20 20 re f q 1 0 0 1 50 50 cm /F Do Q",
             "/XObject << /F " + shared + " >>");
    return pdf.build();
}

// Inject a competing writer at the real publication call, after transaction
// prechecks have all passed. The actual OS no-replace move must still fail.
struct RacingOps : IFileOps {
    std::shared_ptr<IFileOps> base = makeWinFileOps();
    bool raced = false;
    FsResult createDirectoryExclusive(const std::string& p) override { return base->createDirectoryExclusive(p); }
    FsResult createFileExclusive(const std::string& p, const std::string& s) override { return base->createFileExclusive(p, s); }
    FsResult moveNoReplace(const std::string& from, const std::string& to) override {
        CHECK(!raced);
        raced = true;
        CHECK(base->createFileExclusive(to, "competing writer").ok);
        return base->moveNoReplace(from, to);
    }
    FsResult removeFile(const std::string& p) override { return base->removeFile(p); }
    FsResult removeDirectory(const std::string& p) override { return base->removeDirectory(p); }
    FsResult stat(const std::string& p, FileStat* out) override { return base->stat(p, out); }
    FsResult listDirectory(const std::string& p, std::vector<std::string>* out) override { return base->listDirectory(p, out); }
    FsResult readSmallFile(const std::string& p, std::string* out) override { return base->readSmallFile(p, out); }
    FsResult freeSpace(const std::string& p, uint64_t* out) override { return base->freeSpace(p, out); }
    FsResult copyNewFileHashed(const std::string& p, const std::string& dst, const CancellationToken& c, CopyResult* out) override {
        return base->copyNewFileHashed(p, dst, c, out);
    }
    FsResult hashFile(const std::string& p, const CancellationToken& c, std::string* hash, uint64_t* bytes) override {
        return base->hashFile(p, c, hash, bytes);
    }
};

void compareOutput(const std::string& src, const std::string& expected, const std::string& result) {
    PdfSeparationEngine before, authored, actual;
    std::string error;
    CHECK(before.loadDocument(src, &error) && authored.loadDocument(expected, &error) && actual.loadDocument(result, &error));
    CHECK(actual.pageCount() == 2);
    for (int p = 0; p < 2; ++p) {
        PageObjects originalPaint, expectedPaint, actualPaint;
        CHECK(before.scanObjects(p, &originalPaint, &error) && authored.scanObjects(p, &expectedPaint, &error) &&
              actual.scanObjects(p, &actualPaint, &error));
        CHECK(actualPaint.objects.size() == expectedPaint.objects.size());
        CHECK(actualPaint.objects.size() == originalPaint.objects.size());
        for (size_t i = 0; i < actualPaint.objects.size(); ++i) {
            const auto& a = actualPaint.objects[i];
            const auto& e = expectedPaint.objects[i];
            const auto& b = originalPaint.objects[i];
            CHECK(a.kind == e.kind && a.kind == b.kind);
            if (e.fill.present) CHECK(sameColor(e.fill, a.fill, .0000002f));
            else CHECK(!a.fill.present);
            if (e.stroke.present) CHECK(sameColor(e.stroke, a.stroke, .0000002f));
            else CHECK(!a.stroke.present);
            CHECK(a.strokeWidthPt == b.strokeWidthPt && a.alpha == b.alpha &&
                  a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1);
            CHECK(a.opmKnown == b.opmKnown && a.opm == b.opm &&
                  a.fillOverprintKnown == b.fillOverprintKnown && a.fillOverprint == b.fillOverprint &&
                  a.strokeOverprintKnown == b.strokeOverprintKnown && a.strokeOverprint == b.strokeOverprint);
        }
        PageSeparation b, e, a;
        CHECK(before.extractPage(p, 200, &b, &error) && authored.extractPage(p, 200, &e, &error) &&
              actual.extractPage(p, 200, &a, &error));
        if (a.planes.size() != e.planes.size()) {
            std::fprintf(stderr, "Page %d plane inventory:", p + 1);
            for (const auto& plate : a.planes) std::fprintf(stderr, " actual [%s]", plate.name.c_str());
            for (const auto& plate : e.planes) std::fprintf(stderr, " expected [%s]", plate.name.c_str());
            std::fputc('\n', stderr);
        }
        CHECK(a.widthPx == 200 && a.heightPx == 200 && a.planes.size() == e.planes.size());
        bool changed = false;
        for (size_t i = 0; i < a.planes.size(); ++i) {
            CHECK(a.planes[i].name == e.planes[i].name && a.planes[i].pixels == e.planes[i].pixels);
            changed |= a.planes[i].pixels != b.planes[i].pixels;
            // Shared Form lives here on both pages; its own explicit operands are untouched.
            const int x = p == 0 ? 110 : 55;
            const int y = p == 0 ? 115 : 145;
            CHECK(a.planes[i].pixels[y * 200 + x] == b.planes[i].pixels[y * 200 + x]);
            for (int py = 0; py < 200; ++py) for (int px = 0; px < 200; ++px) {
                if (a.planes[i].pixels[py * 200 + px] == b.planes[i].pixels[py * 200 + px]) continue;
                const bool affected = p == 0
                    ? (px >= 8 && px <= 92 && py >= 68 && py <= 92) ||
                      (px >= 10 && px < 90 && py >= 102 && py < 122) ||
                      (px >= 8 && px <= 40 && py >= 127 && py <= 147)
                    : px >= 10 && px < 30 && py >= 170 && py < 190;
                CHECK(affected);
            }
        }
        CHECK(changed);
        std::vector<uint8_t> expectedRgba(200 * 200 * 4), actualRgba(expectedRgba.size());
        CHECK(compositeRgba(e, makePlateStyles(e, {}), {}, expectedRgba.data(), 800));
        CHECK(compositeRgba(a, makePlateStyles(a, {}), {}, actualRgba.data(), 800));
        CHECK(expectedRgba == actualRgba);
    }
}
}

int main() {
    using Clock = std::chrono::steady_clock;
    CHECK(replacementNativeValue(0) == 0 && replacementNativeValue(100) == 1);
    CHECK(replacementNativeValue(17.123456) == static_cast<float>(.17123456));
    CHECK(!replacementNativeValue(-.1) && !replacementNativeValue(100.1));
    CHECK(!replacementNativeValue(std::numeric_limits<double>::infinity()));
    CHECK(!replacementNativeValue(std::numeric_limits<double>::quiet_NaN()));
    const CmykComponents source{.5f, 0.f, 0.f, 0.f}, target{0.f, .75f, .25f, .1f};
    CHECK(std::abs(replacementProcessSum(target) - 110.) < .00001);
    CHECK(!makeCmykReplacement(source, source, .005f));
    const auto start = Clock::now();
    for (int i = 0; i < 10000; ++i) CHECK(makeCmykReplacement(source, target, .005f));
    std::printf("10,000 rule constructions: %.2f ms\n",
                std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    const auto rule = makeCmykReplacement(source, target, ReplaceRule{}.tolerance);
    CHECK(rule && rule->deviceCmykOnly && rule->tolerance == .005f);
    const CmykComponents zero{};
    const std::vector<ReplaceRule> boundary{*makeCmykReplacement(zero, target, rule->tolerance)};
    auto paint = boundary[0].source;
    paint.comps[0] = std::nextafter(rule->tolerance, 0.f);
    CHECK(firstMatchingRule(boundary, paint) == &boundary[0]);
    paint.comps[0] = rule->tolerance;
    CHECK(firstMatchingRule(boundary, paint) == &boundary[0]);
    paint.comps[0] = std::nextafter(rule->tolerance, 1.f);
    CHECK(!firstMatchingRule(boundary, paint));
    ReplacementDraftContext context{{1, 2, 3, 0, 4}, 5};
    auto stale = context;
    ++stale.ruleRevision;
    CHECK(!(context == stale));
    stale = context;
    ++stale.paint.previewRevision;
    CHECK(!(context == stale));
    InkChannelInspection ink;
    ink.space = ObservedSpaceClass::DeviceN;
    CHECK(!replacementSample(ink));
    ink.space = ObservedSpaceClass::Separation;
    CHECK(!replacementSample(ink));
    if (!PdfSeparationEngine::isMupdfLinked()) return 0;

    const auto folder = fs::temp_directory_path() / ("librexpress-oe3-" + std::to_string(currentProcessId()));
    CHECK(fs::create_directory(folder));
    const auto path = [&folder](const std::string& leaf) { return (folder / leaf).u8string(); };
    const auto src = path("source.pdf"), expected = path("expected.pdf"), result = path("actual.pdf");
    write(src, fixture(false));
    write(expected, fixture(true));
    auto ops = makeWinFileOps();
    FileStat stamp;
    std::string error, originalSha, finalSha;
    uint64_t bytes = 0;
    CHECK(ops->hashFile(src, {}, &originalSha, &bytes).ok && ops->stat(src, &stamp).ok);
    ReplaceStats stats;
    // This shared Form used to be rewritten on both pages even with pageIndex = 0.
    CHECK(!replaceColorsInFile(src, result, {*rule}, 0, &stats, &error));
    CHECK(error.find("shared") != std::string::npos && !fs::exists(fs::u8path(result)));

    CHECK(!saveVerifiedReplacement(src, src, stamp, 2, {*rule}, {}, ops, &stats, &error));
    const auto alias = path("alias.pdf");
    fs::create_hard_link(fs::u8path(src), fs::u8path(alias));
    CHECK(!saveVerifiedReplacement(src, alias, stamp, 2, {*rule}, {}, ops, &stats, &error));
    CHECK(fs::equivalent(fs::u8path(alias), fs::u8path(src)));
    const auto occupied = path("occupied.pdf");
    write(occupied, "existing PDF");
    CHECK(!saveVerifiedReplacement(src, occupied, stamp, 2, {*rule}, {}, ops, &stats, &error));
    std::string sentinel;
    CHECK(ops->readSmallFile(occupied, &sentinel).ok && sentinel == "existing PDF");
    CHECK(!saveVerifiedReplacement(src, result, stamp, 3, {*rule}, {}, ops, &stats, &error));
    CHECK(error.find("staged PDF") != std::string::npos && !fs::exists(fs::u8path(result)));
    auto race = std::make_shared<RacingOps>();
    const auto raced = path("appeared.pdf");
    CHECK(!saveVerifiedReplacement(src, raced, stamp, 2, {*rule}, {}, race, &stats, &error));
    CHECK(race->raced && ops->readSmallFile(raced, &sentinel).ok && sentinel == "competing writer");
    CancellationSource cancel;
    cancel.requestCancel();
    CHECK(!saveVerifiedReplacement(src, result, stamp, 2, {*rule}, cancel.token(), ops, &stats, &error));
    auto oldStamp = stamp;
    --oldStamp.mtime100ns;
    CHECK(!saveVerifiedReplacement(src, result, oldStamp, 2, {*rule}, {}, ops, &stats, &error));

    const auto unsupported = [&](const char* leaf, const std::string& resources,
                                 const std::string& program, const char* reason) {
        tt::MiniPdf pdf;
        pdf.page(".5 0 0 0 k 0 0 30 30 re f\n" + program, resources);
        const auto in = path(leaf);
        write(in, pdf.build());
        FileStat sourceStat;
        CHECK(ops->stat(in, &sourceStat).ok);
        CHECK(!saveVerifiedReplacement(in, result, sourceStat, 1, {*rule}, {}, ops, &stats, &error));
        CHECK(error.find(reason) != std::string::npos && !fs::exists(fs::u8path(result)));
    };
    unsupported("defaults.pdf", "/ColorSpace << /DefaultCMYK /DeviceCMYK >>", "", "Default");
    unsupported("stencil.pdf", "", "q 20 0 0 20 40 40 cm BI /W 1 /H 1 /IM true /BPC 1 ID \x80\nEI Q", "stencil");
    unsupported("broken-resource.pdf", "", "/Missing cs .5 scn 15 15 30 30 re f", "safely");

    const auto writing = Clock::now();
    CHECK(saveVerifiedReplacement(src, result, stamp, 2, {*rule}, {}, ops, &stats, &error));
    std::printf("Verified save: %.2f ms\n", std::chrono::duration<double, std::milli>(Clock::now() - writing).count());
    CHECK(stats.pagesProcessed == 2 && stats.colorsReplaced == 9 && stats.unreadableColors == 0);
    compareOutput(src, expected, result);
    CHECK(ops->hashFile(src, {}, &finalSha, &bytes).ok && originalSha == finalSha);
    for (const auto& entry : fs::directory_iterator(folder)) {
        CHECK(entry.is_regular_file());
        CHECK(fs::remove(entry.path()));
    }
    CHECK(fs::remove(folder));
    puts("OE-3: authored composite/plate, observed graphics state, shared resources, source SHA and publication checks passed.");
}
