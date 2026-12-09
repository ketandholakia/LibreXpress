// image_identity_test: Phase 7.2 production image identity adapter (core/ImageIdentityAdapter).
//
// Sections
//   version     compile-time qualification of the MuPDF release
//   lifecycle   attach / detach / drop-while-attached on real run processors; every hook pointer compared
//   selftest    the bounded capability self-test: expected attributions, cost, repeatability, cleanup
//   capability  once-per-process caching, concurrent first use from several threads/contexts, forced failure
//
// Expected values never come from the code under test.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <mupdf/fitz.h>

#include "ImageIdentityAdapter.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "MupdfContext.h"
#include "PdfSeparationEngine.h"
#include "ScanSerialize.h"

#ifndef PDFFIX_TESTDATA_DIR
#error "PDFFIX_TESTDATA_DIR must be defined"
#endif

using namespace pdffix;
namespace it = pdffix::imgid::testing;

namespace {

int g_checks = 0, g_failures = 0;
std::string g_section;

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

std::string dataPath(const char* name) { return std::string(PDFFIX_TESTDATA_DIR) + "/" + name; }

/** A private context, as each engine has (process-wide shared locks, like every pdffix context). */
fz_context* newCtx() {
    fz_context* ctx = newMupdfContext(FZ_STORE_DEFAULT);
    if (ctx) {
        fz_disable_icc(ctx);
        fz_register_document_handlers(ctx);
    }
    return ctx;
}

void testVersion() {
    section("version");
    const auto v = imgid::versionInfo();
    check(v.compiled == FZ_VERSION, "compiled version reported");
    check(v.qualification == imgid::Qualification::Verified, "MuPDF 1.28.7 is the verified release (got " +
                                                                std::string(imgid::qualificationName(v.qualification)) + ")");
    std::printf("   MuPDF %s: %s\n", v.compiled.c_str(), imgid::qualificationName(v.qualification));
}

void testLifecycle() {
    section("lifecycle");
    fz_context* ctx = newCtx();
    check(ctx != nullptr, "context");
    const size_t before = it::registrySize();
    for (int i = 0; i < 200; ++i) {
        const auto r = it::lifecycleProbe(ctx);
        if (i == 0) {
            check(r.created, "run processor created");
            check(r.hooksInstalledOnAttach, "attach installs exactly the five wrappers and registers once");
            check(r.originalsRestoredOnDetach, "detach restores every original pointer and unregisters");
            check(r.detachIdempotent, "a second detach changes nothing");
            check(r.dropWhileAttachedCleansRegistry, "drop while attached: safety net restores and unregisters");
            check(r.registryBackToStart, "registry back to its starting size");
            if (!r.fallbackMatchesOriginals)
                std::printf("   (fallback not captured yet: no page run before the first probe - %s)\n", r.error.c_str());
        } else if (!(r.hooksInstalledOnAttach && r.originalsRestoredOnDetach && r.detachIdempotent &&
                     r.dropWhileAttachedCleansRegistry && r.registryBackToStart)) {
            check(false, "lifecycle round " + std::to_string(i));
            break;
        }
    }
    check(it::registrySize() == before, "registry unchanged after 200 lifecycle rounds");
    fz_drop_context(ctx);
}

void testSelfTest() {
    section("selftest");
    fz_context* ctx = newCtx();
    const auto r = it::runSelfTest(ctx);
    check(r.passed, "self-test passes: " + r.firstFailure);
    const char* expected[] = {"fill x4 []", "fill x4 []", "fill x9 [5]", "fill x4 [5]", "fill i:p0:0 []", "fill x6 []"};
    check(r.paints.size() == 6, "six paints recorded");
    for (size_t i = 0; i < r.paints.size() && i < 6; ++i)
        check(r.paints[i] == expected[i], "paint " + std::to_string(i) + ": " + r.paints[i]);
    check(r.diagnostics.unattributed == 0 && r.diagnostics.pointerMatched == 6, "all paints pointer-matched");
    check(r.diagnostics.processorsAttached == 1 && r.diagnostics.processorsDetached == 1, "one processor, detached");
    check(it::lifecycleProbe(ctx).fallbackMatchesOriginals, "after a page run, the registry-miss fallback equals the originals");
    std::printf("   self-test: %s, %.3f ms, %d image operators, %d form, %d mask clips\n", r.passed ? "pass" : "FAIL",
                r.ms, r.diagnostics.imageOperators, r.diagnostics.formOperators, r.diagnostics.maskClipCallbacks);
    double worst = 0, total = 0;
    const int rounds = 50;
    for (int i = 0; i < rounds; ++i) {
        const auto again = it::runSelfTest(ctx);
        if (!again.passed || again.paints != r.paints) {
            check(false, "self-test round " + std::to_string(i));
            break;
        }
        worst = std::max(worst, again.ms);
        total += again.ms;
    }
    check(it::registrySize() == 0, "registry empty after repeated self-tests");
    std::printf("   repeated %d times: mean %.3f ms, worst %.3f ms\n", rounds, total / rounds, worst);
    fz_drop_context(ctx);
}

void testCapability() {
    section("capability");
    it::setSelfTestForcedFailure(false);
    it::resetCapability();
    check(imgid::currentCapability().state == imgid::CapabilityState::NotChecked, "NotChecked before first use");
    const int runsBefore = it::selfTestRunCount();
    // Concurrent first use from 8 threads, each with its own context: exactly one self-test run.
    const int n = 8;
    std::vector<imgid::Capability> caps(n);
    std::vector<std::thread> threads;
    std::atomic<int> go{0};
    for (int i = 0; i < n; ++i) {
        threads.emplace_back([&, i] {
            fz_context* ctx = newCtx();
            while (!go.load()) std::this_thread::yield();
            caps[static_cast<size_t>(i)] = imgid::ensureCapability(ctx);
            fz_drop_context(ctx);
        });
    }
    go = 1;
    for (auto& t : threads) t.join();
    bool allAvailable = true;
    for (const auto& c : caps) allAvailable = allAvailable && c.state == imgid::CapabilityState::Available;
    check(allAvailable, "every concurrent caller sees Available");
    check(it::selfTestRunCount() == runsBefore + 1, "self-test ran exactly once for 8 concurrent first uses");
    std::printf("   capability: %s on MuPDF %s (%s), self-test %.3f ms\n", imgid::capabilityStateName(caps[0].state),
                caps[0].version.c_str(), imgid::qualificationName(caps[0].qualification), caps[0].selfTestMs);
    fz_context* ctx = newCtx();
    check(imgid::ensureCapability(ctx).state == imgid::CapabilityState::Available, "cached");
    check(it::selfTestRunCount() == runsBefore + 1, "cached result: no second run");
    // Forced failure -> Disabled with a reason (Option C), cached until reset.
    it::setSelfTestForcedFailure(true);
    it::resetCapability();
    const auto off = imgid::ensureCapability(ctx);
    check(off.state == imgid::CapabilityState::Disabled && !off.reason.empty(), "forced failure disables identity");
    check(imgid::ensureCapability(ctx).state == imgid::CapabilityState::Disabled, "Disabled is cached");
    it::setSelfTestForcedFailure(false);
    it::resetCapability();
    check(imgid::ensureCapability(ctx).state == imgid::CapabilityState::Available, "re-enabled after reset");
    fz_drop_context(ctx);
}

}  // namespace

void runScannerIdentityTests();  // stage E sections (below)

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    testVersion();
    testLifecycle();
    testSelfTest();
    testCapability();
    runScannerIdentityTests();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

namespace {

std::string fmtPath(const Meta<std::vector<int>>& m) {
    if (!m.isKnown()) return std::string("?") + metaReasonName(m.reason());
    std::string s = "[";
    for (size_t i = 0; i < m.value().size(); ++i) s += (i ? "," : "") + std::to_string(m.value()[i]);
    return s + "]";
}

void dumpFixture(const char* file, ImageDetail detail) {
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(dataPath(file), &err)) {
        std::printf("cannot open %s\n", file);
        return;
    }
    for (int p = 0; p < engine.pageCount(); ++p) {
        PageObjects po;
        PageImageScan im;
        ScanOptions opt;
        opt.imageDetail = detail;
        engine.scanObjects(p, opt, &po, &im, &err);
        std::printf("page %d %s %s ops=%d forms=%d cb=%d unattr=%d none=%d several=%d unscoped=%d unres=%d\n", p,
                    identityStatusName(im.identity), im.identityNote.c_str(), im.diagnostics.imageOperators,
                    im.diagnostics.formOperators, im.diagnostics.callbacks, im.diagnostics.unattributed,
                    im.diagnostics.operatorsWithoutCallback, im.diagnostics.operatorsWithSeveralCallbacks,
                    im.diagnostics.unscopedInline, im.diagnostics.unresolvedXObjects);
        for (const ImageObservation& o : im.observations)
            std::printf("  #%d %-17s obj=%-3s key=%-8s %s path=%s %s\n", o.paintOrdinal, dispositionName(o.disposition),
                        o.objectId ? std::to_string(*o.objectId).c_str() : "-", o.resourceKey ? o.resourceKey->c_str() : "-",
                        imageOriginName(o.origin), fmtPath(o.formPath).c_str(), metaReasonName(o.identityReason));
    }
}

}  // namespace

namespace {

struct PageScan {
    bool ok = false;
    std::string error;
    PageObjects objects;
    PageImageScan images;
};

std::vector<PageScan> scanFile(const char* file, ImageDetail detail) {
    std::vector<PageScan> out;
    PdfSeparationEngine engine;
    std::string err;
    if (!engine.loadDocument(dataPath(file), &err)) return out;
    for (int p = 0; p < engine.pageCount(); ++p) {
        PageScan s;
        ScanOptions opt;
        opt.imageDetail = detail;
        s.ok = detail == ImageDetail::None ? engine.scanObjects(p, &s.objects, &s.error)
                                           : engine.scanObjects(p, opt, &s.objects, &s.images, &s.error);
        out.push_back(std::move(s));
    }
    return out;
}

std::string objectsText(const PageScan& s) { return s.ok ? testser::serializePage(s.objects) : "fail:" + s.error; }

/** Identity fields only: what concurrency / repetition must reproduce exactly. */
std::string identityText(const PageScan& s) {
    std::string t = std::string(identityStatusName(s.images.identity)) + "|";
    for (const ImageObservation& o : s.images.observations) {
        t += std::to_string(o.paintOrdinal) + ":" + dispositionName(o.disposition) + ":" +
             (o.objectId ? std::to_string(*o.objectId) : "-") + ":" + (o.resourceKey ? *o.resourceKey : "-") + ":" +
             fmtPath(o.formPath) + ":" + metaReasonName(o.identityReason) + ";";
    }
    for (const ImageResource& r : s.images.resources) t += "R" + r.key + ";";
    return t;
}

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

/** The generator computes in double from the matrix written to the PDF; MuPDF holds that matrix as float32.
    Equal within float32 precision of the operands, or at the precision the CSV prints. */
bool sameAtPrecision(double got, const std::string& want) {
    const double w = std::strtod(want.c_str(), nullptr);
    if (std::fabs(got - w) <= 1e-5 * std::fabs(w)) return true;
    const size_t e = want.find_first_of("eE");
    int digits = 0;
    for (char c : want.substr(0, e))
        if (c >= '0' && c <= '9') ++digits;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*e", std::max(0, digits - 1), got);
    return std::strtod(buf, nullptr) == w;
}

const char* kFixture = "phase7_images.pdf";

void testFixtureIdentity(const std::vector<PageScan>& id, const std::vector<PageScan>& geo,
                         const std::vector<PageScan>& none) {
    section("fixture identity (phase7_images.pdf vs phase7_images_expected.csv)");
    check(id.size() == 20 && geo.size() == 20 && none.size() == 20, "20 pages in every mode");
    if (id.size() != 20 || geo.size() != 20 || none.size() != 20) return;
    for (size_t p = 0; p < id.size(); ++p) {
        const std::string at = "page " + std::to_string(p);
        check(id[p].ok && geo[p].ok && none[p].ok, at + ": scanned");
        check(objectsText(id[p]) == objectsText(none[p]) && objectsText(geo[p]) == objectsText(none[p]),
              at + ": PageObjects identical in all modes");
        check(id[p].images.identity == IdentityStatus::Verified, at + ": identity verified");
        check(id[p].images.diagnostics.unattributed == 0, at + ": no unattributed callbacks");
        check(id[p].images.diagnostics.processorsAttached == id[p].images.diagnostics.processorsDetached,
              at + ": every processor detached");
        // Geometry mode = Identity mode without identity fields (stencil clips are only visible with the adapter).
        std::vector<const ImageObservation*> fills;
        for (const ImageObservation& o : id[p].images.observations)
            if (o.disposition != ObservationDisposition::StencilClipOnly) fills.push_back(&o);
        const auto& g = geo[p].images.observations;
        check(fills.size() == g.size(), at + ": geometry and identity observe the same paints");
        for (size_t k = 0; k < std::min(fills.size(), g.size()); ++k) {
            const ImageObservation& a = *fills[k];
            const ImageObservation& b = g[k];
            const bool same = a.disposition == b.disposition && a.objectId == b.objectId &&
                              a.placement.paint == b.placement.paint &&
                              std::memcmp(a.placement.geometry.ctm, b.placement.geometry.ctm, sizeof a.placement.geometry.ctm) == 0 &&
                              a.placement.geometry.ppiMin == b.placement.geometry.ppiMin &&
                              a.placement.geometry.ppiU == b.placement.geometry.ppiU &&
                              a.placement.geometry.ppiV == b.placement.geometry.ppiV;
            check(same, at + " paint " + std::to_string(k) + ": geometry fields equal in both modes");
            check(!b.resourceKey && b.identityReason == MetaReason::NotReadYet && !b.formPath.isKnown(),
                  at + ": geometry mode carries no identity");
        }
        // Resources: one record per distinct key, nothing for unkeyed paints.
        std::map<std::string, int> keys;
        for (const ImageObservation& o : id[p].images.observations)
            if (o.resourceKey) ++keys[*o.resourceKey];
        check(keys.size() == id[p].images.resources.size(), at + ": one resource per distinct key");
        for (const ImageResource& r : id[p].images.resources) check(keys.count(r.key) == 1, at + ": resource " + r.key + " observed");
    }

    // Row-by-row: ordinal >= 0 rows are the k-th recorded image object of the page.
    std::ifstream csv(std::string(PDFFIX_TESTDATA_DIR) + "/phase7_images_expected.csv");
    std::string line;
    std::getline(csv, line);
    int rows = 0, ppiRows = 0;
    while (std::getline(csv, line)) {
        const auto f = splitCsv(line);
        if (f.size() < 25) continue;
        const int page = std::atoi(f[0].c_str());
        const int ordinal = std::atoi(f[3].c_str());
        if (ordinal < 0 || page < 0 || page >= 20) continue;
        const std::string at = "page " + f[0] + " " + f[1] + "/" + f[2];
        const ImageObservation* hit = nullptr;
        int k = 0;
        for (const ImageObservation& o : id[static_cast<size_t>(page)].images.observations)
            if (o.disposition == ObservationDisposition::Selectable && k++ == ordinal) hit = &o;
        check(hit != nullptr, at + ": recorded observation exists");
        if (!hit) continue;
        ++rows;
        check(hit->resourceKey && *hit->resourceKey == f[4], at + ": key " + f[4] + " (got " + (hit->resourceKey ? *hit->resourceKey : "-") + ")");
        check(std::string(imageOriginName(hit->origin)) == f[5], at + ": origin " + f[5]);
        for (const ImageResource& r : id[static_cast<size_t>(page)].images.resources) {
            if (r.key != f[4]) continue;
            check(r.widthPx.isKnown() && r.widthPx.value() == std::atoi(f[8].c_str()) && r.heightPx.isKnown() &&
                      r.heightPx.value() == std::atoi(f[9].c_str()),
                  at + ": resource pixel size");
        }
        if (f[21] == "1" && !f[16].empty() && hit->placement.geometry.ppiU) {
            ++ppiRows;
            const PlacementGeometry& pg = hit->placement.geometry;
            check(sameAtPrecision(*pg.ppiU, f[16]) && sameAtPrecision(*pg.ppiV, f[17]) && sameAtPrecision(*pg.ppiMin, f[18]) &&
                      sameAtPrecision(*pg.ppiMax, f[19]),
                  at + ": PPI U/V/min/max match the generator");
        }
    }
    check(rows == 57, "all 57 recorded CSV placements checked (got " + std::to_string(rows) + ")");
    std::printf("   %d recorded placements matched by key and origin, %d by PPI\n", rows, ppiRows);

    auto obs = [&](int page) -> const std::vector<ImageObservation>& { return id[static_cast<size_t>(page)].images.observations; };
    auto path = [](const ImageObservation& o) { return fmtPath(o.formPath); };
    // Specific identity semantics (expected values from the generator's case table).
    check(obs(0)[0].resourceKey == obs(0)[1].resourceKey, "reused XObject keeps its identity (x4 twice)");
    check(*obs(5)[0].resourceKey == *obs(5)[1].resourceKey && *obs(5)[2].resourceKey != *obs(5)[0].resourceKey,
          "identical pixels in distinct XObjects stay distinct; same XObject under two names is one resource");
    check(*obs(4)[0].resourceKey != *obs(4)[1].resourceKey && *obs(4)[2].resourceKey == *obs(4)[0].resourceKey,
          "same name /Im1 in different resource dictionaries resolves to different resources; inherited name to the page's");
    check(path(obs(4)[0]) == "[]" && path(obs(4)[1]) == "[16]" && path(obs(4)[2]) == "[17]", "form paths of scoped names");
    check(*obs(3)[0].resourceKey != *obs(3)[1].resourceKey, "two inline images on the page are distinct resources");
    check(*obs(3)[2].resourceKey == "i:f12:0" && *obs(3)[3].resourceKey == "i:f12:0" && *obs(3)[4].resourceKey == "i:f12:0",
          "inline image in a reused form: one resource, three placements");
    check(path(obs(3)[2]) == "[12]", "inline-in-form path");
    bool nested = obs(8).size() == 4;
    for (const auto& o : obs(8)) nested = nested && path(o) == "[47,46]";
    check(nested, "nested forms: path outermost first, for every placement");
    check(obs(10).size() == 2 && *obs(10)[0].resourceKey == "x52" && *obs(10)[1].resourceKey == "x52" &&
              path(obs(10)[0]) == "[53]" && path(obs(10)[1]) == "[54]",
          "annotation and widget appearances: same image, appearance form as container");
    bool hiddenAbsent = true;
    int x62 = 0;
    for (const auto& o : obs(11)) {
        hiddenAbsent = hiddenAbsent && !(o.resourceKey && *o.resourceKey == "x61");
        if (o.resourceKey && *o.resourceKey == "x62") ++x62;
    }
    check(hiddenAbsent, "/OC-hidden XObject: no observation");
    check(x62 == 1 && id[11].images.diagnostics.operatorsWithoutCallback == 1,
          "marked-content-hidden image: operator counted without a callback, no observation");
    check(obs(9).size() == 2 && obs(9)[0].disposition == ObservationDisposition::InsidePatternTile &&
              obs(9)[1].disposition == ObservationDisposition::InsidePatternTile && *obs(9)[0].resourceKey == "x49" &&
              !obs(9)[1].resourceKey && obs(9)[1].identityReason == MetaReason::ResourceUnresolved &&
              obs(9)[1].origin == ImageOrigin::Inline,
          "pattern tile: XObject keyed, inline image explicitly unkeyed (no container to name)");
    bool type3Honest = true;
    for (const auto& o : obs(12)) type3Honest = type3Honest && !o.resourceKey;
    check(type3Honest, "Type 3 glyph images never receive a key");
    std::printf("   Type 3 page: %zu observations, %d callbacks (glyph procedures run on their own processor)\n", obs(12).size(),
                id[12].images.diagnostics.callbacks);
    check(obs(7).size() == 12 && obs(7)[11].disposition == ObservationDisposition::StencilClipOnly &&
              *obs(7)[11].resourceKey == "x35",
          "stencil with pattern fill: StencilClipOnly, keyed to its own resource");
    check(obs(16).size() == 4 && obs(16)[0].disposition == ObservationDisposition::ClippedAway &&
              obs(16)[1].disposition == ObservationDisposition::Selectable &&
              obs(16)[2].disposition == ObservationDisposition::InsideSoftMask &&
              obs(16)[3].disposition == ObservationDisposition::Selectable,
          "clip / soft-mask dispositions");
    check(obs(14).size() == 3 && obs(14)[2].disposition == ObservationDisposition::ClippedAway, "outside the CropBox: ClippedAway");
    int degenerate = 0;
    for (const auto& o : obs(2)) degenerate += o.disposition == ObservationDisposition::Degenerate;
    check(degenerate == 4, "singular placements: 4 degenerate paints, 2 recorded");
    check(*obs(17)[0].resourceKey == *obs(18)[0].resourceKey && *obs(0)[4].resourceKey == *obs(17)[0].resourceKey,
          "resource shared across pages keeps one key");
}

void testOptionC(const std::vector<PageScan>& none) {
    section("option C (forced self-test failure)");
    it::setSelfTestForcedFailure(true);
    it::resetCapability();
    const auto off = scanFile(kFixture, ImageDetail::Identity);
    const auto geo = scanFile(kFixture, ImageDetail::Geometry);
    bool allDisabled = true, noKeys = true, objectsSame = off.size() == none.size(), sameObs = off.size() == geo.size();
    for (size_t p = 0; p < off.size() && p < none.size() && p < geo.size(); ++p) {
        allDisabled = allDisabled && off[p].images.identity == IdentityStatus::Disabled && !off[p].images.identityNote.empty();
        objectsSame = objectsSame && objectsText(off[p]) == objectsText(none[p]);
        sameObs = sameObs && off[p].images.observations.size() == geo[p].images.observations.size();
        noKeys = noKeys && off[p].images.resources.empty();
        for (const auto& o : off[p].images.observations)
            noKeys = noKeys && !o.resourceKey && o.identityReason == MetaReason::IdentityDisabled &&
                     o.formPath.reason() == MetaReason::IdentityDisabled;
    }
    check(allDisabled, "every page reports Disabled with a reason");
    check(noKeys, "no key, no resource, no form path: identity is not partially trusted");
    check(objectsSame, "PageObjects unchanged");
    check(sameObs, "geometry observations kept");
    check(it::selfTestRunCount() > 0 && imgid::currentCapability().state == imgid::CapabilityState::Disabled,
          "disabled state cached (self-test not repeated per page)");
    std::printf("   note: %s\n", off.empty() ? "-" : off[0].images.identityNote.c_str());
    it::setSelfTestForcedFailure(false);
    it::resetCapability();
}

void testFaults(const std::vector<PageScan>& id, const std::vector<PageScan>& none) {
    section("failure injection");
    struct Case {
        it::Fault fault;
        int skip;
        const char* name;
        bool expectDegraded;
    };
    const Case cases[] = {
        {it::Fault::BookkeepingFailure, 1, "bookkeeping failure on the 2nd image operator", true},
        {it::Fault::RegistryMiss, 3, "registry miss on the 4th callback", true},
        {it::Fault::AttachFailure, 0, "processor cannot be registered", true},
        {it::Fault::ThrowInImageWrapper, 0, "MuPDF error raised inside the image-operator wrapper", false},
        // Page-level push only. An error escaping a FORM's resource push leaves MuPDF 1.28.7's run processor with
        // gbot raised (pdf_run_xobject does not restore it on error) and pdf_close_run_processor then loops
        // forever - with or without the adapter. The adapter's push wrapper never raises an error itself.
        {it::Fault::ThrowInPushResources, 0, "MuPDF error raised inside push_resources (page contents)", false},
    };
    for (const Case& c : cases) {
        for (int page : {0, 3, 8, 10}) {
            if (c.fault == it::Fault::ThrowInImageWrapper && page == 3) continue;  // page 3 has inline images only
            const std::string at = std::string(c.name) + ", page " + std::to_string(page);
            PdfSeparationEngine engine;
            std::string err;
            check(engine.loadDocument(dataPath(kFixture), &err), at + ": open");
            PageObjects po;
            PageImageScan im;
            ScanOptions opt;
            opt.imageDetail = ImageDetail::Identity;
            if (std::getenv("LX_IMGID_TRACE")) std::printf("   >> %s\n", at.c_str());
            it::injectFault(c.fault, c.skip);
            const bool ok = engine.scanObjects(page, opt, &po, &im, &err);
            const bool fired = !it::faultPending();
            it::injectFault(it::Fault::None);
            check(fired, at + ": fault fired");
            check(it::registrySize() == 0, at + ": registry empty afterwards");
            if (c.expectDegraded) {
                check(ok, at + ": scan succeeds");
                check(im.identity == IdentityStatus::Degraded, at + ": page identity Degraded");
                bool stripped = im.resources.empty();
                for (const auto& o : im.observations) stripped = stripped && !o.resourceKey;
                check(stripped, at + ": every key withdrawn");
                PageScan s;
                s.ok = ok;
                s.objects = po;
                check(objectsText(s) == objectsText(none[static_cast<size_t>(page)]), at + ": PageObjects unchanged");
                if (std::getenv("LX_IMGID_TRACE") && objectsText(s) != objectsText(none[static_cast<size_t>(page)]))
                    std::fprintf(stderr, "GOT:\n%s\nWANT:\n%s\n", objectsText(s).c_str(),
                                 objectsText(none[static_cast<size_t>(page)]).c_str());
            } else {
                // MuPDF errors keep MuPDF's own policy: the interpreter may swallow an operator error, a
                // resource error aborts the page run exactly as fz_run_page would. Either way nothing leaks.
                if (ok) check(im.identity != IdentityStatus::Disabled, at + ": identity still reported");
                std::printf("   %s: scan %s, identity %s\n", at.c_str(), ok ? "completed" : ("failed (" + err + ")").c_str(),
                            ok ? identityStatusName(im.identity) : "-");
            }
            // The same engine scans the page normally right afterwards.
            PageObjects again;
            PageImageScan im2;
            check(engine.scanObjects(page, opt, &again, &im2, &err), at + ": next scan succeeds");
            PageScan s2;
            s2.ok = true;
            s2.objects = again;
            s2.images = im2;
            check(identityText(s2) == identityText(id[static_cast<size_t>(page)]) &&
                      objectsText(s2) == objectsText(none[static_cast<size_t>(page)]),
                  at + ": next scan identical to the reference");
        }
    }
}

void testStress(const std::vector<PageScan>& id) {
    section("stress (repeated open / scan / close)");
    const auto t0 = std::chrono::steady_clock::now();
    bool same = true;
    const int rounds = 100;
    for (int r = 0; r < rounds && same; ++r) {
        const auto again = scanFile(kFixture, ImageDetail::Identity);
        same = again.size() == id.size();
        for (size_t p = 0; same && p < again.size(); ++p) same = identityText(again[p]) == identityText(id[p]);
    }
    check(same, "100 open/scan/close rounds reproduce the identity output");
    check(it::registrySize() == 0, "registry empty after stress");
    std::printf("   %d rounds x 20 pages in %.0f ms\n", rounds,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

void testConcurrency(const std::vector<PageScan>& id) {
    section("concurrency (separate engines / contexts)");
    const int threads = 6, rounds = 8;
    std::vector<int> mismatches(threads, 0);
    std::vector<std::thread> ts;
    for (int t = 0; t < threads; ++t) {
        ts.emplace_back([&, t] {
            for (int r = 0; r < rounds; ++r) {
                // Mix modes so hooked and unhooked runs overlap in time.
                const ImageDetail d = (t + r) % 3 == 0 ? ImageDetail::Geometry : ImageDetail::Identity;
                const auto got = scanFile(kFixture, d);
                if (got.size() != id.size()) {
                    ++mismatches[static_cast<size_t>(t)];
                    continue;
                }
                if (d != ImageDetail::Identity) continue;
                for (size_t p = 0; p < got.size(); ++p)
                    if (identityText(got[p]) != identityText(id[p])) ++mismatches[static_cast<size_t>(t)];
            }
        });
    }
    for (auto& t : ts) t.join();
    int total = 0;
    for (int m : mismatches) total += m;
    check(total == 0, "concurrent identity scans equal the single-thread reference (" + std::to_string(total) + " mismatches)");
    check(it::registrySize() == 0, "registry empty after concurrent scans");
    std::printf("   %d threads x %d full-document scans\n", threads, rounds);
}

}  // namespace

void runScannerIdentityTests() {
    if (const char* dump = std::getenv("LX_IMGID_DUMP")) {
        dumpFixture(dump, ImageDetail::Identity);
        return;
    }
    const auto none = scanFile(kFixture, ImageDetail::None);
    const auto geo = scanFile(kFixture, ImageDetail::Geometry);
    const auto id = scanFile(kFixture, ImageDetail::Identity);
    if (std::getenv("LX_IMGID_ONLY_FAULTS")) {
        testFaults(id, none);
        return;
    }
    testFixtureIdentity(id, geo, none);
    testOptionC(none);
    testFaults(id, none);
    testStress(id);
    testConcurrency(id);
}
