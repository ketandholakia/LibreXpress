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
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include <mupdf/fitz.h>

#include "ImageIdentityAdapter.h"
#include "ImageInspection.h"
#include "ObjectModel.h"
#include "PdfSeparationEngine.h"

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

/** A private context, as each engine has (no locks: one thread per context). */
fz_context* newCtx() {
    fz_context* ctx = fz_new_context(nullptr, nullptr, FZ_STORE_DEFAULT);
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
    testVersion();
    testLifecycle();
    testSelfTest();
    testCapability();
    runScannerIdentityTests();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

void runScannerIdentityTests() {}
