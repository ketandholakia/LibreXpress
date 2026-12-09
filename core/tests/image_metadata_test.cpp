// image_metadata_test: Phase 7.3 image resource metadata (core/ImageMetadataReader and ImageDetail::Metadata).
//
// Sections
//   pure          filter names / classes / codec of a chain, overflow-safe decoded size
//   fixture       testdata/phase7_metadata.pdf against testdata/phase7_metadata_expected.csv (declared values, all
//                 five metadata states, malformed input, cycles, bounds); describe-only and painted paths agree
//   images        testdata/phase7_images.pdf: filters, masks, sizes, colour spaces of every painted resource against
//                 the analytic CSV of the 7.1 generator; inline images; reuse; distinct resources; cache behaviour
//   lifetime      cache cleared on load/close, no cross-document collision, repeated open/scan/close
//   optionC       forced self-test failure and injected adapter faults: no identity -> no metadata, geometry kept
//   concurrency   threads on separate engines and on one shared engine
//
// Expected values never come from the code under test.
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "ImageIdentityAdapter.h"
#include "ImageInspection.h"
#include "ImageMetadataReader.h"
#include "MetaFormat.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"
#include "ScanSerialize.h"

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

using namespace pdffix;
using testfmt::fmt;
namespace it = pdffix::imgid::testing;

namespace {

int g_checks = 0, g_failures = 0;
std::string g_section;
std::map<std::string, int> g_stateCounts;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        if (g_failures <= 200) std::fprintf(stderr, "FAIL [%s] %s\n", g_section.c_str(), what.c_str());
    }
}
void section(const char* name) {
    g_section = name;
    std::printf("-- %s\n", name);
}
std::string dataPath(const std::string& name) { return std::string(PDFFIX_TESTDATA_DIR) + "/" + name; }

std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> f;
    std::string cur;
    bool q = false;
    for (char c : line) {
        if (c == '"') q = !q;
        else if (c == ',' && !q) {
            f.push_back(cur);
            cur.clear();
        } else if (c != '\r') cur += c;
    }
    f.push_back(cur);
    return f;
}

std::vector<std::vector<std::string>> readCsv(const std::string& name) {
    std::vector<std::vector<std::string>> rows;
    std::ifstream in(dataPath(name), std::ios::binary);
    std::string line;
    std::getline(in, line);  // header
    while (std::getline(in, line))
        if (!line.empty()) rows.push_back(splitCsv(line));
    return rows;
}

const char* const kFields[] = {"gen",  "w",   "h",  "bpc",  "n",    "csd",    "filt", "asw",    "parms", "enc", "len",
                               "dec", "mask", "mw", "mh", "mbpc", "matte", "interp", "dca", "dcv", "intent"};
constexpr int kFieldCount = 21;

/** The compact text of one named field of a resource (the column names of phase7_metadata_expected.csv). */
std::string fieldText(const ImageResource& r, const std::string& f) {
    if (f == "gen") return fmt(r.generation);
    if (f == "w") return fmt(r.widthPx);
    if (f == "h") return fmt(r.heightPx);
    if (f == "bpc") return fmt(r.bitsPerComponent);
    if (f == "n") return fmt(r.components);
    if (f == "csd") return fmt(r.colorSpaceDetail);
    if (f == "filt") return fmt(r.filterChain);
    if (f == "asw") return fmt(r.filterChainAsWritten);
    if (f == "parms") return fmt(r.filterParms);
    if (f == "enc") return fmt(r.encoding);
    if (f == "len") return fmt(r.encodedBytes);
    if (f == "dec") return fmt(r.decodedBytes);
    if (f == "mask") return fmt(r.mask);
    if (f == "mw") return fmt(r.maskWidthPx);
    if (f == "mh") return fmt(r.maskHeightPx);
    if (f == "mbpc") return fmt(r.maskBitsPerComponent);
    if (f == "matte") return fmt(r.matte);
    if (f == "interp") return fmt(r.interpolate);
    if (f == "dca") return fmt(r.decodeArray);
    if (f == "dcv") return fmt(r.decodeValues);
    if (f == "intent") return fmt(r.renderingIntent);
    return "?";
}

/** expected "K:..." is compared exactly; any other state only by its letter (messages are not part of the contract). */
bool matches(const std::string& want, const std::string& got) {
    if (want.empty()) return true;
    if (want[0] == 'K') return want == got;
    return !got.empty() && want[0] == got[0];
}

void countStates(const ImageResource& r) {
    for (const char* f : kFields) ++g_stateCounts[fieldText(r, f).substr(0, 1)];
}

const char* kMeta = "phase7_metadata.pdf";
const char* kImages = "phase7_images.pdf";

// ---------------------------------------------------------------------------------------------
void testPure() {
    section("pure");
    using namespace imgmeta;
    const std::pair<const char*, const char*> names[] = {{"AHx", "ASCIIHexDecode"}, {"A85", "ASCII85Decode"}, {"LZW", "LZWDecode"},
                                                         {"Fl", "FlateDecode"},     {"RL", "RunLengthDecode"}, {"CCF", "CCITTFaxDecode"},
                                                         {"DCT", "DCTDecode"}};
    for (const auto& n : names) check(canonicalFilterName(n.first) == n.second, std::string("canonical ") + n.first);
    check(canonicalFilterName("FlateDecode") == "FlateDecode" && canonicalFilterName("JPXDecode") == "JPXDecode" &&
              canonicalFilterName("FooDecode") == "FooDecode" && canonicalFilterName("") == "",
          "full and unknown names pass through unchanged");
    check(filterClass("FlateDecode") == FilterClass::Generic && filterClass("ASCII85Decode") == FilterClass::Generic &&
              filterClass("DCTDecode") == FilterClass::Dct && filterClass("JPXDecode") == FilterClass::Jpx &&
              filterClass("CCITTFaxDecode") == FilterClass::Ccitt && filterClass("JBIG2Decode") == FilterClass::Jbig2 &&
              filterClass("Crypt") == FilterClass::Crypt && filterClass("Fl") == FilterClass::Unknown,
          "filter classes (abbreviations must be canonicalised first)");
    auto enc = [](std::vector<std::string> c) { return encodingOfChain(c); };
    check(enc({}).isKnown() && enc({}).value() == "raw", "empty chain = raw samples");
    check(enc({"ASCIIHexDecode", "FlateDecode"}).value() == "raw", "generic chain = raw");
    check(enc({"ASCII85Decode", "DCTDecode"}).value() == "jpeg", "A85 + DCT = jpeg");
    check(enc({"FlateDecode", "JPXDecode"}).value() == "jpx" && enc({"CCITTFaxDecode"}).value() == "ccitt" &&
              enc({"JBIG2Decode"}).value() == "jbig2",
          "jpx / ccitt / jbig2");
    check(enc({"Crypt"}).state() == MetaState::Unsupported && enc({"FlateDecode", "FooDecode"}).state() == MetaState::Unsupported,
          "Crypt and unknown filters are Unsupported, never 'raw'");

    auto sz = [](long long w, long long h, long long b, long long n) { return decodedImageBytes(w, h, b, n); };
    check(sz(16, 16, 8, 3).isKnown() && sz(16, 16, 8, 3).value() == 768, "16x16 RGB8 = 768");
    check(sz(9, 2, 1, 1).value() == 4, "rows are padded to whole bytes: 9 px x 1 bit = 2 bytes per row, 2 rows = 4");
    check(sz(3, 3, 4, 3).value() == 15, "3 px x 3 comp x 4 bit = 36 bits -> 5 bytes x 3 rows");
    check(sz(4, 4, 16, 4).value() == 128, "16-bit CMYK");
    check(sz(1, 1, 1, 1).value() == 1, "1x1 1-bit");
    check(sz(100000, 100000, 8, 1).value() == 10000000000LL, "10 gigabyte declaration is arithmetic only");
    check(sz(0, 5, 8, 3).state() == MetaState::Malformed && sz(5, -1, 8, 3).state() == MetaState::Malformed, "non-positive size");
    check(sz(5, 5, 7, 3).state() == MetaState::Malformed && sz(5, 5, 0, 3).state() == MetaState::Malformed, "invalid bit depth");
    check(sz(5, 5, 8, 0).state() == MetaState::Unavailable, "unknown component count");
    check(sz(2147483647LL, 2147483647LL, 8, 3).state() == MetaState::Malformed, "int32 max squared overflows 63 bits");
    check(sz(LLONG_MAX, 2, 8, 1).state() == MetaState::Malformed && sz(LLONG_MAX / 8 + 1, 1, 8, 1).state() == MetaState::Malformed,
          "overflow detected in the width * bits step");
    check(sz(1LL << 40, 1LL << 30, 1, 1).state() == MetaState::Malformed, "overflow in the rows step");
    check(!sz(LLONG_MAX / 8, 1, 8, 1).isKnown() || sz(LLONG_MAX / 8, 1, 8, 1).value() > 0, "near the limit: Known and positive, or refused; never wrapped");
    check(sz(1LL << 30, 1LL << 30, 8, 1).isKnown() && sz(1LL << 30, 1LL << 30, 8, 1).value() == (1LL << 60), "large but representable");
}

// ---------------------------------------------------------------------------------------------
struct Row {
    std::string name;
    int page = -1;
    int xref = 0;
    std::string painted;
    std::map<std::string, std::string> exp;
};

std::vector<Row> metadataRows() {
    std::vector<Row> rows;
    for (const auto& c : readCsv("phase7_metadata_expected.csv")) {
        if (c.size() < 4 + kFieldCount) continue;
        Row r;
        r.name = c[0];
        r.page = std::atoi(c[1].c_str());
        r.xref = std::atoi(c[2].c_str());
        r.painted = c[3];
        for (int i = 0; i < kFieldCount; ++i) r.exp[kFields[i]] = c[static_cast<size_t>(4 + i)];
        rows.push_back(std::move(r));
    }
    return rows;
}

void testFixture() {
    section("fixture (phase7_metadata.pdf)");
    const std::vector<Row> rows = metadataRows();
    check(rows.size() == 60, "60 expectation rows (got " + std::to_string(rows.size()) + ")");
    PdfSeparationEngine engine;
    std::string err;
    check(engine.loadDocument(dataPath(kMeta), &err), "open " + std::string(kMeta) + ": " + err);
    check(engine.pageCount() == 58, "58 pages");

    int asserted = 0, paintedYes = 0, paintedNo = 0, observed = 0, observedPainted = 0;
    std::vector<std::string> observedNotPainted;
    for (const Row& r : rows) {
        ImageResource d;
        check(engine.describeImageObject(r.xref, &d, &err), r.name + ": describe");
        for (const auto& kv : r.exp) {
            if (kv.second.empty()) continue;
            ++asserted;
            const std::string got = fieldText(d, kv.first);
            check(matches(kv.second, got), r.name + ": " + kv.first + " expected '" + kv.second + "', got '" + got + "'");
        }
        check(d.key == "x" + std::to_string(r.xref) && d.origin == ImageOrigin::XObject && d.xref == r.xref, r.name + ": key/origin/xref");
        countStates(d);
        if (r.page < 0) continue;  // describe-only rows
        PageObjects po;
        PageImageScan im;
        ScanOptions opt;
        opt.imageDetail = ImageDetail::Metadata;
        check(engine.scanObjects(r.page, opt, &po, &im, &err), r.name + ": scan: " + err);
        check(im.identity == IdentityStatus::Verified && im.metadata == MetadataStatus::Read, r.name + ": identity verified, metadata read");
        const ImageResource* got = nullptr;
        for (const ImageResource& x : im.resources)
            if (x.key == "x" + std::to_string(r.xref)) got = &x;
        if (r.painted == "1") {
            ++paintedYes;
            check(got != nullptr, r.name + ": painted by MuPDF -> a resource exists");
        } else if (r.painted == "0") {
            ++paintedNo;
            check(got == nullptr, r.name + ": not painted -> no resource");
        } else {
            ++observed;
            if (got) ++observedPainted;
            else observedNotPainted.push_back(r.name);
        }
        if (got) {
            // The page path and the describe path declare the same dictionary values. (Colour-space name/kind of the
            // painted image come from MuPDF's loaded colour space and are not part of this comparison.)
            for (const char* f : kFields)
                check(fieldText(*got, f) == fieldText(d, f), r.name + ": " + f + " page '" + fieldText(*got, f) + "' vs describe '" + fieldText(d, f) + "'");
        }
    }
    check(engine.imageMetadataCacheEntries() > 0, "painted resources were cached");
    check(engine.imageMetadataCacheEntries() <= 58, "cache bounded by the number of painted resources");
    std::printf("   %d field assertions on %zu rows; painted=1: %d, painted=0: %d, observational: %d (painted %d, not painted %zu)\n",
                asserted, rows.size(), paintedYes, paintedNo, observed, observedPainted, observedNotPainted.size());
    for (const auto& n : observedNotPainted) std::printf("   not painted by MuPDF 1.28.7: %s\n", n.c_str());

    for (const char* s : {"K", "A", "U", "S", "M"}) check(g_stateCounts[s] > 0, std::string("state ") + s + " exercised");
    std::printf("   field states over the fixture: Known %d, ConfirmedAbsent %d, Unavailable %d, Unsupported %d, Malformed %d\n",
                g_stateCounts["K"], g_stateCounts["A"], g_stateCounts["U"], g_stateCounts["S"], g_stateCounts["M"]);

    // objects that cannot be described
    for (int x : {0, -1, 99999999, INT_MAX}) {
        ImageResource d;
        check(engine.describeImageObject(x, &d, &err), "describe xref " + std::to_string(x) + " returns a result");
        check(d.widthPx.state() == MetaState::Unavailable && d.widthPx.reason() == MetaReason::ResourceUnresolved,
              "xref " + std::to_string(x) + ": Unavailable(ResourceUnresolved), no fabricated values");
    }
}

// ---------------------------------------------------------------------------------------------
std::vector<std::string> splitPipe(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : s) {
        if (c == '|') {
            v.push_back(cur);
            cur.clear();
        } else cur += c;
    }
    if (!s.empty()) v.push_back(cur);
    return v;
}

void testImages() {
    section("images (phase7_images.pdf)");
    const auto rows = readCsv("phase7_images_expected.csv");
    PdfSeparationEngine engine;
    std::string err;
    check(engine.loadDocument(dataPath(kImages), &err), "open: " + err);
    std::vector<PageImageScan> pages;
    int hits = 0, misses = 0, inlineRes = 0;
    for (int p = 0; p < engine.pageCount(); ++p) {
        PageObjects po;
        PageImageScan im;
        ScanOptions opt;
        opt.imageDetail = ImageDetail::Metadata;
        check(engine.scanObjects(p, opt, &po, &im, &err), "scan page " + std::to_string(p));
        check(im.metadata == MetadataStatus::Read && im.identity == IdentityStatus::Verified, "page " + std::to_string(p) + ": read");
        const auto& d = im.metadataDiagnostics;
        check(d.resources == static_cast<int>(im.resources.size()), "page " + std::to_string(p) + ": diagnostics count the resources");
        check(d.cacheHits + d.cacheMisses + d.inlineResources == d.resources, "page " + std::to_string(p) + ": hit + miss + inline = resources");
        hits += d.cacheHits;
        misses += d.cacheMisses;
        inlineRes += d.inlineResources;
        for (const ImageResource& r : im.resources) countStates(r);
        pages.push_back(std::move(im));
    }
    std::set<std::string> distinct;
    for (const auto& p : pages)
        for (const auto& r : p.resources)
            if (r.origin == ImageOrigin::XObject) distinct.insert(r.key);
    check(static_cast<int>(distinct.size()) == misses, "each distinct XObject was read exactly once (" + std::to_string(distinct.size()) + " keys, " +
                                                          std::to_string(misses) + " dictionary reads)");
    check(engine.imageMetadataCacheEntries() == distinct.size(), "cache holds one entry per distinct XObject");
    check(hits > 0, "reused XObjects were served from the cache");
    std::printf("   %zu distinct XObjects, %d dictionary reads, %d cache hits, %d inline resources\n", distinct.size(), misses, hits, inlineRes);

    int checked = 0;
    for (const auto& c : rows) {
        if (c.size() < 26) continue;
        const int page = std::atoi(c[0].c_str());
        const int ordinal = std::atoi(c[3].c_str());
        if (ordinal < 0 || page < 0 || page >= static_cast<int>(pages.size())) continue;
        const std::string at = "page " + c[0] + " " + c[1] + "/" + c[2];
        const PageImageScan& im = pages[static_cast<size_t>(page)];
        const ImageResource* r = nullptr;
        for (const ImageResource& x : im.resources)
            if (x.key == c[4]) r = &x;
        check(r != nullptr, at + ": resource " + c[4]);
        if (!r) continue;
        ++checked;
        check(r->widthPx.isKnown() && r->widthPx.value() == std::atoi(c[8].c_str()) && r->heightPx.isKnown() &&
                  r->heightPx.value() == std::atoi(c[9].c_str()),
              at + ": size " + c[8] + "x" + c[9] + " (got " + fmt(r->widthPx) + "x" + fmt(r->heightPx) + ")");
        const std::string maskWant = c[7];
        if (r->origin == ImageOrigin::XObject) {
            const std::vector<std::string> want = splitPipe(c[6]);
            if (want.empty()) check(r->filterChain.isConfirmedAbsent(), at + ": no /Filter is ConfirmedAbsent (got " + fmt(r->filterChain) + ")");
            else check(r->filterChain.isKnown() && r->filterChain.value() == want, at + ": filter chain " + c[6] + " (got " + fmt(r->filterChain) + ")");
            if (maskWant == "None") check(r->mask.isConfirmedAbsent(), at + ": no mask is ConfirmedAbsent (got " + fmt(r->mask) + ")");
            else check(r->mask.isKnown() && std::string(maskKindName(r->mask.value())) == maskWant, at + ": mask " + maskWant + " (got " + fmt(r->mask) + ")");
            check(r->generation.isKnown() && r->generation.value() == 0, at + ": generation 0");
        } else {
            check(r->filterChain.state() == MetaState::Unavailable && r->filterChain.reason() == MetaReason::InlineDictionaryDiscarded,
                  at + ": inline filter chain is Unavailable(InlineDictionaryDiscarded), never guessed");
            check(r->encoding.state() == MetaState::Unavailable && r->encodedBytes.state() == MetaState::Unavailable &&
                      r->filterParms.state() == MetaState::Unavailable && r->decodeValues.state() == MetaState::Unavailable,
                  at + ": other dictionary-only inline fields Unavailable");
            check(r->generation.state() == MetaState::Unavailable && r->generation.reason() == MetaReason::NotApplicable,
                  at + ": no fabricated object number for an inline image");
            check(!r->xref.has_value(), at + ": inline resources have no xref");
        }
    }
    check(checked == 57, "57 recorded CSV placements checked (got " + std::to_string(checked) + ")");
    std::printf("   %d CSV rows checked field by field\n", checked);

    auto res = [&](int page, const std::string& key) -> const ImageResource* {
        for (const ImageResource& x : pages[static_cast<size_t>(page)].resources)
            if (x.key == key) return &x;
        return nullptr;
    };
    const ImageResource* a = res(5, "x19");
    const ImageResource* b = res(5, "x20");
    check(a && b && a->key != b->key && a->xref != b->xref, "identical pixels in two XObjects: two resources");
    check(a && b && fmt(a->encodedBytes) == fmt(b->encodedBytes) && fmt(a->widthPx) == fmt(b->widthPx), "...with the same declared values");
    const ImageResource* p4a = res(4, "x14");
    const ImageResource* p4b = res(4, "x15");
    check(p4a && p4b && p4a->key != p4b->key, "same resource name in different dictionaries: different resources");
    const ImageResource* r0 = res(0, "x3");
    const ImageResource* r17 = res(17, "x3");
    const ImageResource* r18 = res(18, "x3");
    check(r0 && r17 && r18 && testfmt::describe(*r0) == testfmt::describe(*r17) && testfmt::describe(*r17) == testfmt::describe(*r18),
          "a resource reused on three pages has one metadata record");
    check(pages[17].metadataDiagnostics.cacheHits == 1 && pages[17].metadataDiagnostics.cacheMisses == 0, "page 17: served from the cache");
    const ImageResource* inl = res(3, "i:f12:0");
    check(inl && inl->origin == ImageOrigin::Inline, "inline image in a reused form is a single inline resource");
    int inlineKeys = 0;
    for (const ImageResource& x : pages[3].resources) inlineKeys += x.origin == ImageOrigin::Inline;
    check(inlineKeys == 3, "page 3: three inline resources (p3:0, p3:1, f12:0)");
    check(pages[9].resources.size() == 1 && pages[9].resources[0].key == "x49", "pattern page: only the keyed XObject has a resource");
    const ImageResource* b16 = res(7, "x38");
    check(b16 && fmt(b16->bitsPerComponent) == "K:16" && fmt(b16->decodedBytes) == "K:96", "16 bpc RGB 4x4 = 96 bytes");
    const ImageResource* idx = res(7, "x40");
    check(idx && fmt(idx->colorSpaceDetail) == "K:Indexed(base=DeviceRGB, hival=3)" && fmt(idx->components) == "K:1", "indexed colour space detail");
    const ImageResource* sep = res(7, "x42");
    check(sep && fmt(sep->colorSpaceDetail) == "K:Separation(name=SpotX, alt=DeviceCMYK)", "separation colour space detail");
    const ImageResource* lab = res(7, "x41");
    check(lab && fmt(lab->colorSpaceDetail) == "K:Lab" && fmt(lab->components) == "K:3", "Lab colour space detail");
    const ImageResource* st = res(7, "x36");
    check(st && fmt(st->interpolate) == "K:true" && fmt(st->decodeValues) == "K:[1 0]" && fmt(st->mask) == "K:Stencil", "stencil: interpolate and decode");
    const ImageResource* ik = res(7, "x37");
    check(ik && fmt(ik->renderingIntent) == "K:Perceptual" && fmt(ik->decodeValues) == "K:[1 0 1 0 1 0]", "rendering intent and RGB decode");
    const ImageResource* sm = res(7, "x31");
    check(sm && fmt(sm->mask) == "K:SoftMask" && fmt(sm->maskWidthPx) == "K:8" && fmt(sm->maskHeightPx) == "K:8" && sm->widthPx.value() == 16,
          "soft mask: mask size kept apart from the base image size");
    const ImageResource* ck = res(7, "x34");
    check(ck && fmt(ck->mask) == "K:ColorKey" && ck->maskWidthPx.state() == MetaState::Unavailable &&
              ck->maskWidthPx.reason() == MetaReason::NotApplicable,
          "colour key: no mask image, so no mask size (NotApplicable, not zero)");
    const ImageResource* bad = res(19, "x81");
    check(bad && bad->bitsPerComponent.state() == MetaState::Malformed && bad->decodedBytes.state() == MetaState::Unavailable,
          "bpc 7: Malformed, and no decoded size is derived from it");
}

// ---------------------------------------------------------------------------------------------
std::string pageSignature(const PageImageScan& im) {
    std::string s = std::string(identityStatusName(im.identity)) + "/" + metadataStatusName(im.metadata) + "|";
    for (const ImageResource& r : im.resources) s += testfmt::describe(r) + ";";
    return s;
}

// Pages 7 and 8 of phase7_metadata.pdf carry a placeholder JPX stream. MuPDF 1.28.7 crashed when two threads
// failed a JPX header at the same time (ImageDetail::None reproduced it; root cause: process-global allocator
// shims in load-jpx.c/harfbuzz.c guarded by locks that fz_new_context(NULL, NULL, ...) never actually shares —
// see docs/prepress/PHASE7_4_NOTES.md and spikes/evidence/phase7_4/). Since Phase 7.4 every context is created
// through pdffix::newMupdfContext (process-wide shared locks), so concurrent scans no longer exclude those
// pages: this test is now the standing regression gate for that containment.
std::vector<std::string> scanDoc(const char* file, ImageDetail d, bool concurrent = false) {
    std::vector<std::string> sigs;
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(dataPath(file), &err)) return sigs;
    for (int p = 0; p < engine.pageCount(); ++p) {
        (void)concurrent;  // kept for call-site compatibility: every page is scanned in every mode now
        PageObjects po;
        PageImageScan im;
        ScanOptions opt;
        opt.imageDetail = d;
        engine.scanObjects(p, opt, &po, &im, &err);
        sigs.push_back(pageSignature(im));
    }
    return sigs;
}

void testLifetime() {
    section("lifetime");
    PdfSeparationEngine engine;
    std::string err;
    check(engine.loadDocument(dataPath(kImages), &err), "open images");
    PageObjects po;
    PageImageScan im;
    ScanOptions opt;
    opt.imageDetail = ImageDetail::Metadata;
    engine.scanObjects(0, opt, &po, &im, &err);
    check(engine.imageMetadataCacheEntries() == 4, "page 0 cached its four XObjects");
    const std::string x4a = testfmt::describe(im.resources[0]);
    const int xref0 = im.resources[0].xref.value();
    check(engine.loadDocument(dataPath(kMeta), &err), "load a second document");
    check(engine.imageMetadataCacheEntries() == 0, "loading a document clears the cache");
    PageImageScan im2;
    engine.scanObjects(0, opt, &po, &im2, &err);
    check(im2.metadataDiagnostics.cacheHits == 0, "no cache hit across documents");
    ImageResource other;
    engine.describeImageObject(xref0, &other, &err);
    check(testfmt::describe(other) != x4a, "the same object number describes another image in another document");
    engine.closeDocument();
    check(engine.imageMetadataCacheEntries() == 0, "closing clears the cache");
    PageObjects po3;
    PageImageScan im3;
    check(!engine.scanObjects(0, opt, &po3, &im3, &err), "scanning after close fails cleanly");
    ImageResource r3;
    check(!engine.describeImageObject(4, &r3, &err), "describing after close fails cleanly");
    check(engine.loadDocument(dataPath(kImages), &err), "reopen");
    PageImageScan im4;
    engine.scanObjects(0, opt, &po, &im4, &err);
    check(im4.metadataDiagnostics.cacheHits == 0 && im4.metadataDiagnostics.cacheMisses == 4, "reopened document starts with a cold cache");
    check(testfmt::describe(im4.resources[0]) == x4a, "...and reproduces the same metadata");

    const std::vector<std::string> ref = scanDoc(kMeta, ImageDetail::Metadata);
    bool same = !ref.empty();
    for (int i = 0; i < 40 && same; ++i) same = scanDoc(kMeta, ImageDetail::Metadata) == ref;
    check(same, "40 open/scan/close rounds of the 58-page malformed fixture reproduce the same metadata");
    check(it::registrySize() == 0, "adapter registry empty afterwards");
}

void testOptionC() {
    section("optionC and adapter faults");
    const std::vector<std::string> ref = scanDoc(kMeta, ImageDetail::Metadata);
    PdfSeparationEngine none;
    std::string err;
    none.loadDocument(dataPath(kMeta), &err);

    it::setSelfTestForcedFailure(true);
    it::resetCapability();
    {
        PdfSeparationEngine engine;
        engine.loadDocument(dataPath(kMeta), &err);
        int pages = 0, good = 0, keys = 0;
        for (int p = 0; p < engine.pageCount(); ++p) {
            PageObjects po, base;
            PageImageScan im;
            ScanOptions opt;
            opt.imageDetail = ImageDetail::Metadata;
            engine.scanObjects(p, opt, &po, &im, &err);
            none.scanObjects(p, &base, &err);
            ++pages;
            good += im.identity == IdentityStatus::Disabled && im.metadata == MetadataStatus::Unavailable && im.resources.empty() &&
                    testser::serializePage(po) == testser::serializePage(base);
            for (const ImageObservation& o : im.observations) keys += o.resourceKey.has_value();
        }
        check(good == pages, "Option C: identity Disabled, metadata Unavailable, no resources, PageObjects identical (" + std::to_string(good) + "/" + std::to_string(pages) + ")");
        check(keys == 0, "Option C: no fabricated resource key");
        check(engine.imageMetadataCacheEntries() == 0, "Option C reads no dictionary and caches nothing");
        PageObjects po;
        PageImageScan im, geo;
        ScanOptions o1, o2;
        o1.imageDetail = ImageDetail::Metadata;
        o2.imageDetail = ImageDetail::Geometry;
        engine.scanObjects(0, o1, &po, &im, &err);
        engine.scanObjects(0, o2, &po, &geo, &err);
        check(im.observations.size() == geo.observations.size() && !im.observations.empty(), "Option C keeps every geometry observation");
        check(!im.observations.empty() && im.observations[0].formPath.state() == MetaState::Unavailable &&
                  im.observations[0].formPath.reason() == MetaReason::IdentityDisabled,
              "Option C: formPath is Unavailable(IdentityDisabled), not an empty path");
    }
    it::setSelfTestForcedFailure(false);
    it::resetCapability();

    for (auto fault : {it::Fault::BookkeepingFailure, it::Fault::AttachFailure, it::Fault::RegistryMiss}) {
        PdfSeparationEngine engine;
        engine.loadDocument(dataPath(kMeta), &err);
        PageObjects po, base;
        PageImageScan im;
        ScanOptions opt;
        opt.imageDetail = ImageDetail::Metadata;
        it::injectFault(fault, 0);
        engine.scanObjects(0, opt, &po, &im, &err);
        it::injectFault(it::Fault::None);
        none.scanObjects(0, &base, &err);
        check(im.identity == IdentityStatus::Degraded && im.metadata == MetadataStatus::Unavailable && im.resources.empty(), "fault: degraded, no metadata");
        check(testser::serializePage(po) == testser::serializePage(base), "fault: PageObjects unchanged");
        check(engine.imageMetadataCacheEntries() == 0, "fault: nothing cached");
        PageImageScan again;
        engine.scanObjects(0, opt, &po, &again, &err);
        check(pageSignature(again) == ref[0], "after the fault the same engine reproduces the reference metadata");
    }
    check(it::registrySize() == 0, "registry empty");
}

void testConcurrency() {
    section("concurrency");
    const std::vector<std::string> ref = scanDoc(kMeta, ImageDetail::Metadata, true);
    const std::vector<std::string> refImg = scanDoc(kImages, ImageDetail::Metadata, true);
    it::resetCapability();  // the first threads race the one-time self-test
    const int threads = 8;
    std::vector<int> bad(threads, 0);
    std::atomic<int> go{0};
    std::vector<std::thread> ts;
    for (int t = 0; t < threads; ++t) {
        ts.emplace_back([&, t] {
            while (!go.load()) std::this_thread::yield();
            for (int r = 0; r < 4; ++r) {
                const bool meta = (t + r) % 2 != 0;
                if (scanDoc(meta ? kMeta : kImages, ImageDetail::Metadata, true) != (meta ? ref : refImg)) ++bad[static_cast<size_t>(t)];
            }
        });
    }
    go = 1;
    for (auto& t : ts) t.join();
    int total = 0;
    for (int b : bad) total += b;
    check(total == 0, "8 threads x 4 document scans on separate engines equal the single-thread reference (" + std::to_string(total) + " mismatches)");
    check(it::registrySize() == 0, "registry empty afterwards");

    PdfSeparationEngine shared;
    std::string err;
    shared.loadDocument(dataPath(kImages), &err);
    std::vector<int> bad2(4, 0);
    std::vector<std::thread> ts2;
    for (int t = 0; t < 4; ++t) {
        ts2.emplace_back([&, t] {
            for (int round = 0; round < 3; ++round)
                for (int p = 0; p < shared.pageCount(); ++p) {
                    const int page = (p + t * 5) % shared.pageCount();
                    PageObjects po;
                    PageImageScan im;
                    ScanOptions opt;
                    opt.imageDetail = ImageDetail::Metadata;
                    std::string e;
                    shared.scanObjects(page, opt, &po, &im, &e);
                    if (pageSignature(im) != refImg[static_cast<size_t>(page)]) ++bad2[static_cast<size_t>(t)];
                }
        });
    }
    for (auto& t : ts2) t.join();
    total = 0;
    for (int b : bad2) total += b;
    check(total == 0, "4 threads on one shared engine: every page equals the reference (" + std::to_string(total) + " mismatches)");
}

// UserUnit (Phase 7.3 risk C). Page 13 of phase7_images.pdf has /UserUnit 2 and a 200x200 px image drawn with the
// content-stream matrix [100 0 0 100 10 10]. One user unit is UserUnit/72 inch, so the image is 200 pt = 2.7778 in wide
// and its true resolution is 200 px / 2.7778 in = 72 ppi. The expectation below is derived from that arithmetic, not
// from the scanner; the matrix MuPDF hands to the device is checked separately, because the PPI is only right when
// that matrix already carries the UserUnit factor.
void testUserUnit() {
    section("userunit");
    PdfSeparationEngine engine;
    std::string err;
    check(engine.loadDocument(dataPath(kImages), &err), "open");
    PageObjects po;
    PageImageScan im;
    ScanOptions opt;
    opt.imageDetail = ImageDetail::Geometry;
    check(engine.scanObjects(13, opt, &po, &im, &err) && im.observations.size() == 1, "page 13: one image observation");
    if (im.observations.size() != 1) return;
    const PlacementGeometry& g = im.observations[0].placement.geometry;
    std::printf("   MuPDF ctm [%g %g %g %g %g %g], ppiU %s, page %.1f x %.1f pt\n", g.ctm[0], g.ctm[1], g.ctm[2], g.ctm[3], g.ctm[4], g.ctm[5],
                g.ppiU ? std::to_string(*g.ppiU).c_str() : "none", po.pageWidthPt, po.pageHeightPt);
    check(g.ctm[0] == 200 && g.ctm[3] == 200, "device matrix carries the UserUnit factor: 100 user units * 2 = 200 pt");
    check(g.ppiU && std::fabs(*g.ppiU - 72.0) < 1e-9 && g.ppiV && std::fabs(*g.ppiV - 72.0) < 1e-9, "physical resolution is 72 ppi (200 px over 200 pt)");
    check(g.ppiMin && std::fabs(*g.ppiMin - 72.0) < 1e-9, "worst-direction ppi is 72");
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (const char* f = std::getenv("LX_IMGMETA_DUMP")) {
        PdfSeparationEngine engine;
        std::string err;
        if (!engine.loadDocument(dataPath(f), &err)) return 2;
        for (int p = 0; p < engine.pageCount(); ++p) {
            PageObjects po;
            PageImageScan im;
            ScanOptions opt;
            opt.imageDetail = ImageDetail::Metadata;
            engine.scanObjects(p, opt, &po, &im, &err);
            std::printf("page %d id=%s meta=%s\n", p, identityStatusName(im.identity), metadataStatusName(im.metadata));
            for (const ImageResource& r : im.resources) std::printf("  %s\n", testfmt::describe(r).c_str());
        }
        return 0;
    }
    testPure();
    testFixture();
    testImages();
    testLifetime();
    testOptionC();
    testConcurrency();
    testUserUnit();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
