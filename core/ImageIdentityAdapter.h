// ImageIdentityAdapter: production Option A adapter (Phase 7.2). See docs/prepress/PHASE7_PROCESSOR_ADAPTER_DESIGN.md.
//
// Attributes each image paint that reaches the object scanner's device to the content-stream operator that caused
// it (Do on an image XObject, or BI), so an observation can name its resource ("x<xref>" / "i:<container>:<n>") and
// its enclosing Form XObject path. It never changes what is painted:
//
//   * it is the ONLY code that writes pdf_processor function pointers, and only on run processors it created itself;
//   * every wrapper calls the processor's saved original unconditionally, with the same arguments;
//   * state is per scan (AdapterState), found through a processor-keyed registry that holds no identity data;
//     there is no global or thread_local pending-image state; the registry lock is never held across a callback;
//   * hooks are restored before the processor is dropped (and by a drop_processor safety net);
//   * a capability self-test (bounded, in-memory, once per process) gates the whole feature; on failure, an
//     unsupported MuPDF version or any adapter failure during a page, callers fall back to geometry only
//     (Option C) and never report an identity they cannot trust.
//
// This header is MuPDF-free (forward declarations only) and Qt-free.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ImageInspection.h"

struct fz_context;
struct fz_device;
struct fz_page;
struct fz_image;

namespace pdffix::imgid {

// ---------------------------------------------------------------------------------------------
// MuPDF version qualification (compile time) and capability (run time)
// ---------------------------------------------------------------------------------------------

enum class Qualification {
    Verified,                     // exact MuPDF release the adapter was qualified on (1.28.7)
    SourceCompatibleUnqualified,  // same 1.28 series: compiles, self-test decides, results flagged unqualified
    Unsupported,                  // any other series: hooks are not compiled; identity is always Option C
};
const char* qualificationName(Qualification q);

struct VersionInfo {
    std::string compiled;  // FZ_VERSION the adapter was built against
    Qualification qualification = Qualification::Unsupported;
};
VersionInfo versionInfo();

enum class CapabilityState { NotChecked, Available, Disabled };
const char* capabilityStateName(CapabilityState s);

struct Capability {
    CapabilityState state = CapabilityState::NotChecked;
    Qualification qualification = Qualification::Unsupported;
    std::string version;
    std::string reason;     // first failed check when Disabled; empty when Available
    double selfTestMs = 0;  // cost of the one self-test run
};

/**
 * Runs the bounded capability self-test on first use (once per process; concurrent callers wait for the one
 * run) and returns the cached result. `ctx` is the caller's context; the self-test opens a < 2 KB in-memory PDF
 * on it. Never throws.
 */
Capability ensureCapability(fz_context* ctx) noexcept;

/** Cached result without running anything (NotChecked before the first ensureCapability()). */
Capability currentCapability() noexcept;

// ---------------------------------------------------------------------------------------------
// Per-scan state and device-side attribution
// ---------------------------------------------------------------------------------------------

/** Owned by one page scan; never shared between scans or threads. */
class AdapterState {
public:
    explicit AdapterState(int pageIndex);
    ~AdapterState();
    AdapterState(const AdapterState&) = delete;
    AdapterState& operator=(const AdapterState&) = delete;

    const IdentityDiagnostics& diagnostics() const;
    /** True when identity for this page can no longer be trusted (bookkeeping failure, registry miss, imbalance). */
    bool failed() const;
    /** Called by the scanner after the page run: checks balance and registry health; may set failed(). */
    void finish() noexcept;

    struct Impl;
    Impl* impl() const { return impl_.get(); }

private:
    std::unique_ptr<Impl> impl_;
};

/** What the adapter knows about one device image callback. */
struct Attribution {
    bool attributed = false;      // matched the innermost pending image operator by fz_image pointer
    bool maskOfOperator = false;  // the callback image is that operator image's /Mask or /SMask (not a paint)
    ImageOrigin origin = ImageOrigin::Unknown;
    std::optional<std::string> key;
    std::optional<int> xref;
    bool formPathKnown = false;
    std::vector<int> formPath;   // enclosing Form XObjects invoked by Do, outermost first
    /** The operator ran in a container the adapter cannot name: a pattern cell or a soft-mask group. */
    bool inUnscopedContainer = false;
    MetaReason reason = MetaReason::NoOperatorContext;  // None exactly when key is present
};

/** Device side: attribute one image callback against the innermost pending operator. Never throws. */
Attribution attribute(AdapterState* st, fz_image* image, PaintKind kind) noexcept;

/**
 * Runs a PDF page exactly as fz_run_page() does in MuPDF 1.28 (contents, annotations, widgets; same matrices,
 * default colour spaces, page group, CropBox clip, local-xref handling and error policy), but creates every
 * run processor itself and attaches the identity hooks to it. MuPDF-style: may throw a MuPDF error, so call it
 * only inside the caller's fz_try. Uses POD locals only.
 * Returns 0 without running anything when the page is not a PDF page or the adapter is not compiled for this
 * MuPDF version (the caller then runs fz_run_page itself).
 */
int runPageWithIdentity(fz_context* ctx, fz_page* page, fz_device* dev, const float transform[6], AdapterState* st,
                        const char* usage = "View");

// ---------------------------------------------------------------------------------------------
// Test control (used by image_identity_test only; production code never calls these)
// ---------------------------------------------------------------------------------------------
namespace testing {

enum class Fault {
    None,
    BookkeepingFailure,   // std::bad_alloc inside a wrapper's bookkeeping -> page identity Degraded
    ThrowInImageWrapper,  // MuPDF error raised inside an image operator (like a broken stream) -> operator fails
    ThrowInPushResources, // MuPDF error that escapes the page run -> scan fails, hooks and registry cleaned up
    RegistryMiss,         // wrapper cannot find its state -> calls the original, page identity Degraded
    AttachFailure,        // attach cannot register -> processor runs unhooked, page identity Degraded
};
/** Arms one fault; it fires once, on the (skip+1)-th opportunity outside the self-test, then disarms. */
void injectFault(Fault f, int skip = 0);
bool faultPending();
/** Number of self-test runs performed by ensureCapability() in this process. */
int selfTestRunCount();

/** Forces the next self-test run to fail (Option C), until reset. */
void setSelfTestForcedFailure(bool force);
/** Forgets the cached capability so the next ensureCapability() runs the self-test again. */
void resetCapability();

size_t registrySize();

struct SelfTestReport {
    bool passed = false;
    std::string firstFailure;
    std::vector<std::string> paints;  // "<kind> <key|-> [formPath]" per device image callback, in order
    IdentityDiagnostics diagnostics;
    double ms = 0;
};
/** Runs the self-test now (does not change the cached capability). */
SelfTestReport runSelfTest(fz_context* ctx);

struct LifecycleReport {
    bool created = false;
    bool hooksInstalledOnAttach = false;
    bool originalsRestoredOnDetach = false;
    bool detachIdempotent = false;
    bool dropWhileAttachedCleansRegistry = false;
    bool registryBackToStart = false;
    /** The registry-miss fallback equals the originals of a run processor on a scanning device. */
    bool fallbackMatchesOriginals = false;
    std::string error;
};
/** Attach / detach / drop-while-attached on a real run processor, comparing every function pointer. */
LifecycleReport lifecycleProbe(fz_context* ctx);

}  // namespace testing

}  // namespace pdffix::imgid
