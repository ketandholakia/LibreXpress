// export_planner_test: Phase 8.1 export planning, resource arithmetic, ink inventory, absent-ink policy and file naming.
// Everything runs on synthetic DocumentFacts: no PDF is opened, no raster is allocated, no file is touched.
#include <algorithm>
#include <limits>

#include "export/ExportInk.h"
#include "export/ExportPlanner.h"
#include "export_test_util.h"

using namespace pdffix::pexport;

namespace {

PageBoxData box(double w, double h) {
    PageBoxData p;
    p.media = {0, 0, w, h};
    p.hasCrop = true;
    p.crop = p.media;
    return p;
}
PageInk process(ProcessChannel c) { PageInk p; p.ink = makeProcessInk(c); return p; }
PageInk spot(const std::string& n, double cov = -1) { PageInk p; p.ink = makeSpotInk(n); p.maxCoverage = cov; return p; }
std::vector<PageInk> cmyk() {
    return {process(ProcessChannel::Cyan), process(ProcessChannel::Magenta), process(ProcessChannel::Yellow), process(ProcessChannel::Black)};
}
PageInkReport rep(int page, std::vector<PageInk> inks) { PageInkReport r; r.pageIndex = page; r.inks = std::move(inks); return r; }

SourceIdentity source() {
    SourceIdentity s;
    s.path = "D:\\snap\\source.pdf";
    s.sizeBytes = 12345;
    s.sha256 = std::string(64, 'a');
    s.generation = 1;
    return s;
}
ExportSettings composite() {
    ExportSettings s;
    s.source.path = "D:\\in\\src.pdf";
    s.source.generation = 1;
    s.destination = {"D:\\out", "job"};
    s.dpi = 72;
    s.compression = TiffCompression::None;
    return s;
}
DocumentFacts facts3() {
    DocumentFacts f;
    f.pageCount = 3;
    for (int i = 0; i < 3; ++i) f.pages.push_back(box(612, 792));
    return f;
}
DocumentFacts inkFacts() {
    DocumentFacts f = facts3();
    auto a = cmyk(); a.push_back(spot("PANTONE 485 C")); a.push_back(spot("Varnish", 40));
    auto b = cmyk(); b.push_back(spot("PANTONE 485 C"));
    auto c = cmyk(); c.push_back(spot("White", 0));
    f.pageInks = {rep(0, a), rep(1, b), rep(2, c)};
    return f;
}
ExportSettings plates() {
    ExportSettings s = composite();
    s.colorMode = TiffColorMode::Plates;
    s.layout = TiffLayout::FilePerInk;
    return s;
}
const PlannedFile* fileNamed(const ExportPlan& p, const std::string& n) {
    for (auto& f : p.files) if (f.fileName == n) return &f;
    return nullptr;
}

void testCompositeArithmetic() {
    ExportPlan p = planExport(composite(), source(), facts3());
    CHECK_MSG(p.ok(), p.describe());
    CHECK(p.files.size() == 1 && p.files[0].fileName == "job.tif" && p.files[0].fullPath == "D:\\out\\job.tif");
    CHECK(p.files[0].planes.size() == 3 && p.pages.size() == 3);
    CHECK(p.pages[0].raster.widthPx == 612 && p.pages[0].raster.heightPx == 792);
    const std::uint64_t pay = 612ULL * 792 * 4;  // 1,938,816
    CHECK(p.files[0].uncompressedPayloadBytes == 3 * pay && p.uncompressedTotalBytes == 3 * pay);
    // rowBytes 2448, 107 rows per 256 KiB strip, 8 strips, classic tables 8*2*4 = 64, IFD allowance 4096, header 8
    CHECK(p.files[0].container == TiffContainer::Classic);
    CHECK(p.files[0].outputBound.proven && p.files[0].outputBound.bytes == 8 + 3 * (pay + 64 + 4096));
    CHECK(p.tempDisk.proven && p.tempDisk.bytes == p.files[0].outputBound.bytes);
    // Automatic selects FullPage when full-page memory fits the 4 GiB budget; VerifiedBanded uses 16-row overlap
    CHECK(p.renderedComponents == 4 && p.selectedStrategy == RenderStrategy::FullPage && p.bandRows == 792 && p.overlapRows == 0 && p.bandBytes == 792 * 2448ULL);
    CHECK(p.estimatedPeakMemoryBytes == p.memory.totalWorkingSetBytes && p.memory.rawRasterBytes == p.bandBytes);
    CHECK(p.memory.mupdfCacheBytes == composite().limits.mupdfStoreBytes && p.memory.totalWorkingSetBytes > p.memory.rawRasterBytes);
    {
        auto sb = composite(); sb.renderStrategy = RenderStrategy::VerifiedBanded;
        ExportPlan pb = planExport(sb, source(), facts3());
        CHECK(pb.ok() && pb.selectedStrategy == RenderStrategy::VerifiedBanded && pb.bandRows == 792 && pb.overlapRows == 16 &&
              pb.bandBytes == (792 + 32) * 2448ULL && pb.estimatedPeakMemoryBytes == pb.memory.totalWorkingSetBytes);
    }
    // forced BigTIFF: 16 byte header, 8-byte strip tables
    auto s = composite(); s.container = TiffContainer::BigTiff;
    p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.files[0].container == TiffContainer::BigTiff && p.files[0].outputBound.bytes == 16 + 3 * (pay + 128 + 4096));
    // RGB, Gray, 1-bit payloads
    s = composite(); s.colorMode = TiffColorMode::CompositeRgb; p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.files[0].uncompressedPayloadBytes == 3 * 612ULL * 792 * 3 && p.renderedComponents == 3);
    s = composite(); s.colorMode = TiffColorMode::Gray; p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.files[0].uncompressedPayloadBytes == 3 * 612ULL * 792 && p.renderedComponents == 1);
    s = composite(); s.colorMode = TiffColorMode::Gray; s.bitDepth = TiffBitDepth::Bits1; s.compression = TiffCompression::CcittG4;
    p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.files[0].uncompressedPayloadBytes == 3 * (612 / 8 + 1) * 792ULL);  // 77 bytes per row (612 bits -> 76.5)
    CHECK(!p.files[0].outputBound.proven && !p.tempDisk.proven && hasIssue(p.issues, "plan.disk_unbounded"));
    // compressed bounds are proven upper bounds, never below the payload for incompressible data
    for (auto c : {TiffCompression::Lzw, TiffCompression::LzwPredictor, TiffCompression::Deflate, TiffCompression::DeflatePredictor, TiffCompression::PackBits}) {
        s = composite(); s.compression = c; p = planExport(s, source(), facts3());
        CHECK_MSG(p.ok() && p.files[0].outputBound.proven && p.files[0].outputBound.bytes >= 3 * pay, toString(c));
    }
    s = composite(); s.compression = TiffCompression::None; p = planExport(s, source(), facts3());
    std::uint64_t none = p.files[0].outputBound.bytes;
    s.compression = TiffCompression::PackBits; p = planExport(s, source(), facts3());
    CHECK(p.files[0].outputBound.bytes > none && p.files[0].outputBound.bytes < none + none / 100 + 4 * 8192);  // ~1/128 growth
    s.compression = TiffCompression::Lzw; p = planExport(s, source(), facts3());
    CHECK(p.files[0].outputBound.bytes > none && p.files[0].outputBound.bytes < none * 3 / 2 + none / 100);   // ~1.5x worst case
}

void testLayoutsScopesAndRotation() {
    auto s = composite(); s.layout = TiffLayout::FilePerPage;
    ExportPlan p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.files.size() == 3 && p.files[0].fileName == "job_p001.tif" && p.files[2].fileName == "job_p003.tif");
    CHECK(p.files[1].planes.size() == 1 && p.files[1].planes[0].pageIndex == 1);

    s = composite(); s.pages.kind = PageScopeKind::CustomRange; s.pages.rangeText = "3,2,2";
    p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.pages.size() == 2 && p.pages[0].pageIndex == 1 && p.pages[1].pageIndex == 2 && hasIssue(p.issues, "scope.range_normalized"));
    s.pages.rangeText = "4";
    p = planExport(s, source(), facts3());
    CHECK(!p.ok() && p.files.empty() && hasIssue(p.issues, "scope.range_out_of_bounds"));
    s.pages.kind = PageScopeKind::CurrentPage; s.pages.currentPageIndex = 1;
    p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.pages.size() == 1 && p.pages[0].pageIndex == 1);

    // page-number width follows the document size, so names sort: 1200-page document uses 4 digits
    DocumentFacts big; big.pageCount = 1200;
    for (int i = 0; i < 1200; ++i) big.pages.push_back(box(72, 72));
    s = composite(); s.layout = TiffLayout::FilePerPage; s.pages.kind = PageScopeKind::SinglePage; s.pages.singlePageIndex = 4;
    p = planExport(s, source(), big);
    CHECK(p.ok() && p.files[0].fileName == "job_p0005.tif");

    // rotation swaps pixel width/height; UserUnit scales
    DocumentFacts r = facts3();
    r.pages[1].media = {0, 0, 400, 600}; r.pages[1].crop = r.pages[1].media; r.pages[1].rotate = 90;
    r.pages[2].userUnit = 2;
    p = planExport(composite(), source(), r);
    CHECK(p.ok() && p.pages[1].raster.widthPx == 600 && p.pages[1].raster.heightPx == 400);
    CHECK(p.pages[2].raster.widthPx == 1224 && p.pages[2].raster.heightPx == 1584);
    CHECK(p.files[0].planes.size() == 3);  // pages of different sizes share one multi-page file

    // missing TrimBox: fallback is a warning, the plan still works
    s = composite(); s.pageBox = PageBoxKind::Trim;
    p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.pages[0].box.fellBack && p.pages[0].box.actual == PageBoxKind::Crop && hasIssue(p.issues, "geometry.box_fallback"));
    // adjusted temporary PDF needed when the selected box exceeds the CropBox
    DocumentFacts a = facts3();
    a.pages[0].media = {0, 0, 400, 500}; a.pages[0].crop = {20, 20, 380, 480}; a.pages[0].hasBleed = true; a.pages[0].bleed = {10, 10, 390, 490};
    s = composite(); s.pageBox = PageBoxKind::Bleed; a.pages[1] = a.pages[0]; a.pages[2] = a.pages[0];
    p = planExport(s, source(), a);
    CHECK(p.ok() && p.needsAdjustedPdf && p.adjustedPdfCopyBytes == 12345 && hasIssue(p.issues, "geometry.adjusted_pdf_required"));
    CHECK(p.tempDisk.bytes == p.files[0].outputBound.bytes + 12345);
    // bleed outside media: refused
    a.pages[1].bleed = {-5, 0, 390, 490};
    p = planExport(s, source(), a);
    CHECK(!p.ok() && hasIssue(p.issues, "geometry.box_outside_media") && p.files.empty());
}

void testLimitsAndOverflow() {
    // 36 in x 36 in at 1200 dpi = 43200 x 43200 px CMYK: 7.46 GB payload -> BigTIFF automatically
    DocumentFacts f; f.pageCount = 1; f.pages.push_back(box(2592, 2592));
    auto s = composite(); s.dpi = 1200; s.compression = TiffCompression::Lzw;
    ExportPlan p = planExport(s, source(), f);
    CHECK_MSG(p.ok(), p.describe());
    CHECK(p.pages[0].raster.widthPx == 43200 && p.pages[0].raster.heightPx == 43200);
    CHECK(p.files[0].container == TiffContainer::BigTiff && p.files[0].outputBound.proven);
    CHECK(p.files[0].uncompressedPayloadBytes == 43200ULL * 43200 * 4);
    CHECK(p.files[0].outputBound.bytes > s.limits.classicTiffLimitBytes);
    CHECK(p.bandRows == static_cast<int>(s.limits.maxBandBytes / (43200 * 4)));
    s.container = TiffContainer::Classic;
    p = planExport(s, source(), f);
    CHECK(!p.ok() && hasIssue(p.issues, "tiff.classic_too_large"));
    // small job stays classic under Auto
    p = planExport(composite(), source(), facts3());
    CHECK(p.files[0].container == TiffContainer::Classic);
    // unbounded compression: heuristic selection and warnings
    auto g = composite(); g.dpi = 2400; g.colorMode = TiffColorMode::Gray; g.bitDepth = TiffBitDepth::Bits1; g.compression = TiffCompression::CcittG4;
    g.limits.maxPixelsPerPage = 1000000000000ULL;
    DocumentFacts huge; huge.pageCount = 1; huge.pages.push_back(box(7200, 7200));  // 240000 x 240000 px
    p = planExport(g, source(), huge);
    // Phase 8.3: 1-bit output refuses banded rendering (binary pixels have no band tolerance) and full-page rendering
    // does not fit this page, so the plan is refused instead of silently producing seam-flipped binary output.
    CHECK_MSG(!p.ok() && hasIssue(p.issues, "plan.banded_one_bit"), p.describe());
    g.container = TiffContainer::Classic;
    p = planExport(g, source(), huge);
    CHECK(!p.ok() && hasIssue(p.issues, "plan.banded_one_bit"));
    // a small 1-bit G4 job still plans: full-page rendering fits, and the G4 size bound stays heuristic
    DocumentFacts small; small.pageCount = 1; small.pages.push_back(box(612, 792));
    g.container = TiffContainer::Auto;
    g.dpi = 600;
    p = planExport(g, source(), small);
    CHECK_MSG(p.ok() && p.selectedStrategy == RenderStrategy::FullPage && !p.files[0].outputBound.proven, p.describe());
    CHECK(p.files[0].uncompressedPayloadBytes == (5100 / 8 + 1) * 6600ULL);
    p = planExport(g, source(), small);
    CHECK(hasIssue(p.issues, "plan.disk_unbounded"));

    // 64-bit arithmetic overflow: (2^32-1)^2 px x 4 samples; detected without allocating anything
    ExportSettings o = composite();
    o.limits.maxPixelsPerSide = ~0ULL; o.limits.maxPixelsPerPage = ~0ULL;
    DocumentFacts of; of.pageCount = 1; of.pages.push_back(box(4294967295.0, 4294967295.0));
    p = planExport(o, source(), of);
    CHECK(!p.ok() && hasIssue(p.issues, "plan.size_overflow") && p.files.empty());
    // dimension beyond the 32-bit TIFF limit
    DocumentFacts tall; tall.pageCount = 1; tall.pages.push_back(box(100, 1.0e9));
    o.dpi = 9600;
    p = planExport(o, source(), tall);
    CHECK(!p.ok() && hasIssue(p.issues, "geometry.raster_overflow"));
    // default limits refuse a 400001-pixel side
    DocumentFacts side; side.pageCount = 1; side.pages.push_back(box(72.0 * 400001, 72));
    p = planExport(composite(), source(), side);
    CHECK(!p.ok() && hasIssue(p.issues, "geometry.raster_side"));

    // resource limits
    auto s2 = composite(); s2.limits.maxTempDiskBytes = 1000;
    p = planExport(s2, source(), facts3());
    CHECK(!p.ok() && hasIssue(p.issues, "plan.temp_disk"));
    s2 = composite(); s2.limits.maxMemoryBytes = 1000;
    p = planExport(s2, source(), facts3());
    CHECK(!p.ok() && hasIssue(p.issues, "plan.memory"));
    s2 = composite(); s2.renderStrategy = RenderStrategy::VerifiedBanded; s2.limits.maxBandBytes = 100;
    p = planExport(s2, source(), facts3());
    CHECK(!p.ok() && hasIssue(p.issues, "band.row_too_large"));
    s2 = composite(); s2.renderStrategy = RenderStrategy::VerifiedBanded; s2.limits.maxBandBytes = 612 * 4 * 10;  // exactly 10 rows
    p = planExport(s2, source(), facts3());
    CHECK(p.ok() && p.selectedStrategy == RenderStrategy::VerifiedBanded && p.bandRows == 10 && p.bandBytes == (10 + 32) * 2448ULL);
    // FullPage refuses when full-page working set exceeds maxMemoryBytes; Automatic falls back to VerifiedBanded
    {
        auto sf = composite(); sf.renderStrategy = RenderStrategy::FullPage; sf.limits.maxMemoryBytes = 120ULL << 20;
        // 612x792x4 = 1.85 MiB raw, + ~115+ MiB cache/overhead > 120 MiB if store=64M; use 60 MiB to guarantee FullPage exceeds
        sf.limits.maxMemoryBytes = 60ULL << 20;
        ExportPlan pf = planExport(sf, source(), facts3());
        CHECK(!pf.ok() && hasIssue(pf.issues, "plan.memory"));
    }
    s2 = composite(); s2.limits.maxOutputFiles = 2; s2.layout = TiffLayout::FilePerPage;
    p = planExport(s2, source(), facts3());
    CHECK(!p.ok() && hasIssue(p.issues, "plan.too_many_files"));
    // ICC embedding adds its bytes to the bound (and is reported as unavailable in 8.1)
    s2 = composite(); s2.color.embedding = IccEmbeddingPolicy::EmbedIfValidated;
    DocumentFacts icc = facts3(); icc.iccProfileBytes = 1000;
    ExportPlan base = planExport(composite(), source(), facts3());
    p = planExport(s2, source(), icc);
    CHECK(p.ok() && p.files[0].outputBound.bytes == base.files[0].outputBound.bytes + 3000 && hasIssue(p.issues, "color.embed_unavailable"));
}

void testGatesAndIdentity() {
    auto s = composite(); s.format = ExportFormat::VectorEps;
    ExportPlan p = planExport(s, source(), facts3());
    CHECK(!p.ok() && p.files.empty() && hasIssue(p.issues, "format.on_hold"));
    s.format = ExportFormat::VectorPs; p = planExport(s, source(), facts3()); CHECK(!p.ok() && hasIssue(p.issues, "format.on_hold"));
    s.format = ExportFormat::RasterPs; p = planExport(s, source(), facts3()); CHECK(!p.ok() && hasIssue(p.issues, "format.unavailable"));
    s = composite(); s.dpi = 0; p = planExport(s, source(), facts3()); CHECK(!p.ok() && p.files.empty());

    SourceIdentity bad = source(); bad.generation = 2;
    p = planExport(composite(), bad, facts3()); CHECK(hasIssue(p.issues, "source.generation_mismatch"));
    bad = source(); bad.sha256.clear();
    p = planExport(composite(), bad, facts3()); CHECK(hasIssue(p.issues, "source.identity_missing"));
    s = composite(); s.source.kind = SourceKind::AcceptedAfterPreview; s.source.previewRevision = 5;
    bad = source(); bad.kind = SourceKind::AcceptedAfterPreview; bad.previewRevision = 4;
    p = planExport(s, bad, facts3()); CHECK(hasIssue(p.issues, "source.revision_mismatch"));
    bad.previewRevision = 5; p = planExport(s, bad, facts3()); CHECK(p.ok());
    bad = source(); bad.kind = SourceKind::AcceptedAfterPreview;
    p = planExport(composite(), bad, facts3()); CHECK(hasIssue(p.issues, "source.kind_mismatch"));

    // output may never be the source file (original path or snapshot path, case-insensitive)
    s = composite(); s.source.path = "D:\\out\\job.tif";
    p = planExport(s, source(), facts3()); CHECK(hasIssue(p.issues, "dest.overwrites_source"));
    s.source.path = "d:/OUT/JOB.TIF";
    p = planExport(s, source(), facts3()); CHECK(hasIssue(p.issues, "dest.overwrites_source"));
    SourceIdentity snap = source(); snap.path = "D:\\out\\job.tif";
    p = planExport(composite(), snap, facts3()); CHECK(hasIssue(p.issues, "dest.overwrites_source"));

    // determinism
    ExportPlan a = planExport(plates(), source(), inkFacts()), b = planExport(plates(), source(), inkFacts());
    CHECK(a.describe() == b.describe() && !a.describe().empty());
    DocumentFacts bad2 = facts3(); bad2.pages.pop_back();
    p = planExport(composite(), source(), bad2); CHECK(hasIssue(p.issues, "doc.facts"));
}

void testNaming() {
    CHECK(sanitizeFileComponent("plain") == "plain");
    CHECK(sanitizeFileComponent("a<b>c:d\"e/f\\g|h?i*j") == "a_b_c_d_e_f_g_h_i_j");
    CHECK(sanitizeFileComponent("tab\tnl\n") == "tab_nl_");
    CHECK(sanitizeFileComponent("trailing. . ") == "trailing");
    CHECK(sanitizeFileComponent("   ") == "_" && sanitizeFileComponent("") == "_" && sanitizeFileComponent("...") == "_");
    CHECK(sanitizeFileComponent(" lead") == "lead");
    for (auto n : {"CON", "con", "PRN", "AUX", "NUL", "COM1", "com9", "LPT1", "lpt9", "CONIN$", "CONOUT$"}) CHECK_MSG(sanitizeFileComponent(n) == std::string("_") + n, n);
    CHECK(sanitizeFileComponent("con.txt") == "_con.txt" && sanitizeFileComponent("NUL.tar.gz") == "_NUL.tar.gz");
    CHECK(sanitizeFileComponent("COM0") == "_COM0");  // Windows documents COM0/LPT0 as reserved too; we are conservative
    CHECK(sanitizeFileComponent("COM10") == "COM10" && sanitizeFileComponent("CONSOLE") == "CONSOLE");
    CHECK(sanitizeFileComponent("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xAF") == "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xAF");
    CHECK(sanitizeFileComponent("caf\xC3\xA9 \xC3\x9C") == "caf\xC3\xA9 \xC3\x9C");
    CHECK(sanitizeFileComponent("\xFF\xFE") == "__");                  // invalid UTF-8 bytes
    CHECK(sanitizeFileComponent("a\xC0\x80" "b") == "a__b");            // overlong NUL encoding
    CHECK(sanitizeFileComponent("a\xED\xA0\x80" "b") == "a___b");       // encoded surrogate
    CHECK(sanitizeFileComponent("x\xC2\x85y") == "x_y");                // C1 control
    // long names: bounded, deterministic, distinct names stay distinct, cut on a code point boundary
    std::string l1(500, 'a'), l2 = l1;
    l2.back() = 'b';
    std::string s1 = sanitizeFileComponent(l1), s2 = sanitizeFileComponent(l2);
    CHECK(s1.size() <= 80 && s2.size() <= 80 && s1 != s2 && s1 == sanitizeFileComponent(l1));
    std::string emoji;
    for (int i = 0; i < 100; ++i) emoji += "\xF0\x9F\x8E\xA8";  // 4-byte code points
    std::string se = sanitizeFileComponent(emoji);
    CHECK(se.size() <= 80);
    size_t i = 0; bool valid = true;
    while (i < se.size() && se[i] != '-') { unsigned char c = static_cast<unsigned char>(se[i]); size_t n = c >= 0xF0 ? 4 : 1; if (n == 1 && c >= 0x80) valid = false; if (i + n > se.size()) valid = false; i += n; }
    CHECK(valid);
    // case-insensitive uniqueness
    std::vector<std::string> n1 = {"Spot A", "SPOT A", "spot a", "Other"};
    makeUniqueCaseInsensitive(&n1);
    CHECK(n1[0] == "Spot A" && n1[1] == "SPOT A-2" && n1[2] == "spot a-3" && n1[3] == "Other");
    std::vector<std::string> n2 = {"a_b", "a_b", "a_b"};
    makeUniqueCaseInsensitive(&n2);
    CHECK(n2[0] == "a_b" && n2[1] == "a_b-2" && n2[2] == "a_b-3");
    std::vector<std::string> n3 = {"a", "a-2", "a"};
    makeUniqueCaseInsensitive(&n3);
    CHECK(n3[2] == "a-3");
    CHECK(foldCaseKey("\xC3\x9C" "ber") == foldCaseKey("\xC3\xBC" "BER"));  // Ü == ü on Windows file systems

    // base-name handling inside plans
    auto s = composite(); s.destination.baseName = "CON";
    ExportPlan p = planExport(s, source(), facts3());
    CHECK(p.ok() && p.files[0].fileName == "_CON.tif");
    s.destination.baseName = "a<b>:c";
    p = planExport(s, source(), facts3()); CHECK(p.files[0].fileName == "a_b__c.tif");
    s.destination.baseName = "J\xC3\xB6" "b \xE6\x97\xA5\xE6\x9C\xAC";
    p = planExport(s, source(), facts3()); CHECK(p.files[0].fileName == "J\xC3\xB6" "b \xE6\x97\xA5\xE6\x9C\xAC.tif");
    s.destination.baseName = "name. ";
    p = planExport(s, source(), facts3()); CHECK(p.files[0].fileName == "name.tif");

    // path length: >259 UTF-16 units warns, >32000 errors
    s = composite(); s.destination.folder = "D:\\" + std::string(300, 'a');
    p = planExport(s, source(), facts3()); CHECK(p.ok() && hasIssue(p.issues, "dest.path_long"));
    s.destination.folder = "D:\\" + std::string(33000, 'a');
    p = planExport(s, source(), facts3()); CHECK(!p.ok() && hasIssue(p.issues, "dest.path_too_long"));
    s.destination.folder = "D:\\out\\";  // trailing separator does not double
    p = planExport(s, source(), facts3()); CHECK(p.files[0].fullPath == "D:\\out\\job.tif");
}

void testClassification() {
    struct { const char* n; InkCategory c; } t[] = {
        {"White", InkCategory::White}, {"Opaque White", InkCategory::White}, {"cold white", InkCategory::White},
        {"Varnish", InkCategory::Varnish}, {"Spot UV", InkCategory::Varnish}, {"Gloss Varnish 2", InkCategory::Varnish},
        {"Gold Foil", InkCategory::Foil}, {"Hot-Foil", InkCategory::Foil},
        {"DieCut", InkCategory::DieCut}, {"Die Cut", InkCategory::DieCut}, {"Dieline", InkCategory::DieCut}, {"die-line", InkCategory::DieCut}, {"CutContour", InkCategory::DieCut},
        {"Crease", InkCategory::Crease}, {"Perforation", InkCategory::Crease},
        {"Emboss", InkCategory::OtherTechnical}, {"Braille", InkCategory::OtherTechnical},
        {"PANTONE 485 C", InkCategory::Spot}, {"Cutlery Red", InkCategory::Spot}, {"Whitehorse Blue", InkCategory::Spot},
        {"Brand Green", InkCategory::Spot}, {"", InkCategory::Spot}};
    for (auto& x : t) CHECK_MSG(classifyInk(x.n) == x.c, x.n);
    CHECK(makeProcessInk(ProcessChannel::Black).category == InkCategory::Process && makeProcessInk(ProcessChannel::Black).name == "Black");
}

void testInventoryAndPolicies() {
    DocumentFacts f = inkFacts();
    ExportPlan p = planExport(plates(), source(), f);
    CHECK_MSG(p.ok(), p.describe());
    // order: C M Y K then first appearance
    std::vector<std::string> order;
    for (auto& e : p.inventory.inks) order.push_back(e.ink.name);
    CHECK((order == std::vector<std::string>{"Cyan", "Magenta", "Yellow", "Black", "PANTONE 485 C", "Varnish", "White"}));
    CHECK(p.files.size() == 7 && p.renderedComponents == 4 + 2);  // rendered pixmap: 4 + the widest page's 2 declared spots
    const PlannedFile* var = fileNamed(p, "job_Varnish.tif");
    CHECK(var && var->planes.size() == 3 && !var->planes[0].blank && var->planes[1].blank && var->planes[2].blank);  // page correspondence kept
    const PlannedFile* wh = fileNamed(p, "job_White.tif");
    CHECK(wh && wh->planes[0].blank && wh->planes[1].blank && !wh->planes[2].blank);  // zero coverage counts as PRESENT, not blank/absent
    CHECK(fileNamed(p, "job_PANTONE 485 C.tif") != nullptr && fileNamed(p, "job_C.tif") != nullptr);  // process inks use C/M/Y/K stems
    // presence states recorded
    for (auto& e : p.inventory.inks)
        if (e.ink.name == "White") CHECK(e.presence[0] == InkPresence::Absent && e.presence[2] == InkPresence::PresentZeroCoverage);
        else if (e.ink.name == "Varnish") CHECK(e.presence[0] == InkPresence::Present);
    // the original (unsanitised) name is preserved separately from the file name
    CHECK(p.outputInks[4].name == "PANTONE 485 C" && p.outputInks[4].category == InkCategory::Spot);

    // absent-ink policy on a single page where Varnish and White do not occur
    auto s = plates(); s.pages.kind = PageScopeKind::SinglePage; s.pages.singlePageIndex = 1;
    s.missingInk = MissingInkPolicy::SkipAbsentPlates;
    p = planExport(s, source(), f);
    CHECK(p.ok() && p.files.size() == 5 && fileNamed(p, "job_Varnish.tif") == nullptr && fileNamed(p, "job_White.tif") == nullptr);
    s.missingInk = MissingInkPolicy::WriteBlankPlates;
    p = planExport(s, source(), f);
    CHECK(p.ok() && p.files.size() == 7 && fileNamed(p, "job_Varnish.tif")->planes[0].blank);
    // Skip with multiple pages keeps a file that is present somewhere, with blank pages inside it
    s = plates(); s.missingInk = MissingInkPolicy::SkipAbsentPlates;
    p = planExport(s, source(), f);
    CHECK(p.files.size() == 7 && fileNamed(p, "job_Varnish.tif")->planes[1].blank);

    // per-ink-per-page
    s = plates(); s.layout = TiffLayout::FilePerInkPerPage; s.missingInk = MissingInkPolicy::SkipAbsentPlates;
    p = planExport(s, source(), f);
    CHECK(p.ok() && p.files.size() == 12 + 2 + 1 + 1);
    CHECK(fileNamed(p, "job_p001_C.tif") && fileNamed(p, "job_p003_White.tif") && !fileNamed(p, "job_p002_White.tif"));
    s.missingInk = MissingInkPolicy::WriteBlankPlates;
    p = planExport(s, source(), f);
    CHECK(p.files.size() == 21 && fileNamed(p, "job_p002_White.tif")->planes[0].blank);

    // unavailable inventory: never silently skipped
    DocumentFacts u = inkFacts();
    u.pageCount = 4; u.pages.push_back(box(612, 792));  // page 3 has no report
    s = plates(); s.layout = TiffLayout::FilePerInkPerPage; s.missingInk = MissingInkPolicy::SkipAbsentPlates;
    p = planExport(s, source(), u);
    CHECK(p.ok() && hasIssue(p.issues, "ink.unavailable") && fileNamed(p, "job_p004_C.tif") && fileNamed(p, "job_p004_White.tif"));
    CHECK(!fileNamed(p, "job_p004_White.tif")->planes[0].blank);
    DocumentFacts u2 = inkFacts();
    u2.pageInks[1].identityAvailable = false; u2.pageInks[1].inks.clear();
    p = planExport(plates(), source(), u2);
    CHECK(hasIssue(p.issues, "ink.unavailable"));
    for (auto& e : p.inventory.inks) CHECK(e.presence[1] == InkPresence::Unavailable);

    // selections
    s = plates(); s.inks.mode = InkSelectionMode::ProcessOnly;
    p = planExport(s, source(), f);
    CHECK(p.files.size() == 4 && p.renderedComponents == 4 + 2);  // all declared spots still render; selection extracts channels
    s.inks.mode = InkSelectionMode::SpotsOnly;
    p = planExport(s, source(), f);
    CHECK(p.files.size() == 3 && fileNamed(p, "job_Varnish.tif") && !fileNamed(p, "job_C.tif"));
    s.inks.mode = InkSelectionMode::Explicit;
    s.inks.explicitInks = {makeProcessInk(ProcessChannel::Cyan), makeSpotInk("Gold")};
    p = planExport(s, source(), f);
    CHECK(p.ok() && p.files.size() == 2 && hasIssue(p.issues, "ink.explicit_not_found") && fileNamed(p, "job_Gold.tif")->planes[0].blank);
    s.missingInk = MissingInkPolicy::SkipAbsentPlates;
    p = planExport(s, source(), f);
    CHECK(p.ok() && p.files.size() == 1 && fileNamed(p, "job_C.tif"));
    s.inks.explicitInks = {makeSpotInk("Gold")};
    p = planExport(s, source(), f);
    CHECK(!p.ok() && hasIssue(p.issues, "plan.no_output"));
    s.inks.mode = InkSelectionMode::Explicit; s.inks.explicitInks.clear();
    p = planExport(s, source(), f); CHECK(!p.ok());
    // technical inks are advisory only: AllInks still outputs them
    p = planExport(plates(), source(), f);
    CHECK(fileNamed(p, "job_Varnish.tif") && fileNamed(p, "job_White.tif"));

    // identity: a spot named "Cyan" is not process cyan; names colliding case-insensitively get unique files, originals preserved
    DocumentFacts c = facts3();
    auto a = cmyk(); a.push_back(spot("Cyan")); a.push_back(spot("cyan")); a.push_back(spot("CYAN")); a.push_back(spot("Spot/1")); a.push_back(spot("Spot:1"));
    c.pageInks = {rep(0, a), rep(1, a), rep(2, a)};
    p = planExport(plates(), source(), c);
    CHECK(p.ok() && p.files.size() == 4 + 5);
    // process Cyan gets the C stem; the three case variants are distinct spot inks (exact identity) and now also
    // distinct case-insensitively, so no "-2" suffixes are needed
    // process Cyan gets the C stem; the three case variants are distinct spot inks (exact identity) but their file names
    // collide on a case-insensitive file system and get "-2"/"-3" suffixes; originals stay in outputInks
    CHECK_MSG(fileNamed(p, "job_C.tif") && fileNamed(p, "job_Cyan.tif") && fileNamed(p, "job_cyan-2.tif") && fileNamed(p, "job_CYAN-3.tif"), p.describe());
    CHECK(fileNamed(p, "job_Spot_1.tif") && fileNamed(p, "job_Spot_1-2.tif"));
    CHECK(p.outputInks[4].name == "Cyan" && !p.outputInks[4].isProcess() && p.outputInks[0].isProcess());
    CHECK(p.outputInks[7].name == "Spot/1" && p.outputInks[8].name == "Spot:1");
    // long ink names stay distinct and bounded
    std::string ln1(300, 'x'), ln2 = ln1; ln2.back() = 'y';
    c.pageInks = {rep(0, {process(ProcessChannel::Black), spot(ln1), spot(ln2)}), rep(1, {}), rep(2, {})};
    p = planExport(plates(), source(), c);
    CHECK(p.ok() && p.files.size() == 3);
    CHECK(p.files[1].fileName != p.files[2].fileName && p.files[1].fileName.size() < 150 && p.outputInks[1].name == ln1);

    // composite fold/omit
    p = planExport(composite(), source(), f);
    auto has = [](const std::vector<std::string>& v, const char* n) { return std::find(v.begin(), v.end(), n) != v.end(); };
    CHECK(has(p.compositeFolded, "PANTONE 485 C") && has(p.compositeOmitted, "Varnish") && has(p.compositeOmitted, "White") && has(p.compositeFolded, "Cyan"));
    s = composite(); s.compositeInks.technicalInks = SpotFoldPolicy::FoldIntoComposite; s.compositeInks.ordinarySpots = SpotFoldPolicy::OmitFromComposite;
    p = planExport(s, source(), f);
    CHECK(!p.ok() && hasIssue(p.issues, "ink.technical_fold_unacknowledged") && !p.technicalFoldKey.empty());
    s.compositeInks.acknowledgeTechnicalInkFold = true;
    s.compositeInks.acknowledgedTechnicalFoldKey = p.technicalFoldKey;
    p = planExport(s, source(), f);
    CHECK(p.ok() && hasIssue(p.issues, "ink.technical_fold_acknowledged"));
    CHECK(has(p.compositeFolded, "Varnish") && has(p.compositeOmitted, "PANTONE 485 C"));

    // plates need an inventory
    DocumentFacts none = facts3();
    p = planExport(plates(), source(), none);
    CHECK(!p.ok() && hasIssue(p.issues, "ink.inventory_unavailable"));

    // 1-bit + antialiasing warning is explicit; AA off silences it
    s = plates(); s.bitDepth = TiffBitDepth::Bits1; s.compression = TiffCompression::CcittG4;
    p = planExport(s, source(), f);
    CHECK(p.ok() && hasIssue(p.issues, "threshold.antialias"));
    s.compositeAntialias = Antialias::Off; s.separationAntialias = Antialias::Off;
    p = planExport(s, source(), f);
    CHECK(!hasIssue(p.issues, "threshold.antialias"));
    // multiple inks in one plan: planned planes use indexes into outputInks
    p = planExport(plates(), source(), f);
    CHECK(p.files[0].planes[0].inkIndex == 0 && p.files[6].planes[2].inkIndex == 6);
}

}  // namespace

int main(int argc, char** argv) {
    // TEMPORARY Phase 8.3 debugging aid: "export_planner_test <name>" runs one test (e.g. "naming").
    const std::string only = argc > 1 ? argv[1] : "";
    auto run = [&](const char* n) { return only.empty() || only == n; };
    if (run("composite")) testCompositeArithmetic();
    if (run("layouts")) testLayoutsScopesAndRotation();
    if (run("limits")) testLimitsAndOverflow();
    if (run("gates")) testGatesAndIdentity();
    if (run("naming")) testNaming();
    if (run("classification")) testClassification();
    if (run("inventory")) testInventoryAndPolicies();
    return finishTest("export_planner_test");
}
