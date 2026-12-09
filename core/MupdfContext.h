// Process-wide MuPDF context creation (Phase 7.4).
//
// WHY THIS EXISTS
//   MuPDF's OpenJPEG (JPX) and HarfBuzz (text shaping) integration keeps the context to use for
//   allocations in a PROCESS-GLOBAL pointer (`fz_opj_secret` in load-jpx.c, `fz_hb_secret` in
//   harfbuzz.c). The guard for that global is `fz_ft_lock(ctx)`, i.e. FZ_LOCK_FREETYPE of the
//   calling context, and both files state the contract explicitly: it is vital that the
//   fz_lock/fz_unlock handlers are SHARED between all contexts in use at one time.
//
//   `fz_new_context(NULL, NULL, ...)` installs `fz_locks_default`, whose lock/unlock are empty
//   no-ops. Two contexts created that way, used on two threads, write the secret unsynchronised:
//   one thread's `fz_opj_unlock` sets it to NULL while another thread is inside OpenJPEG, whose
//   next `opj_*` allocation then dereferences a NULL context (`do_scavenging_malloc`, access
//   violation 0xC0000005). Reproduced 100% of the time with two engines scanning malformed-JPX
//   pages concurrently, with plain `ImageDetail::None` scans, with concurrent render vs scan, and
//   with a valid-JPX render vs malformed scan (spikes/phase7_4_jpx_repro.cpp; evidence in
//   spikes/evidence/phase7_4/jpx_repro.md). The same race exists for harfbuzz text shaping, with a
//   window too narrow to reproduce in the harness.
//
// THE FIX (verified containment; MuPDF is unmodified)
//   Every fz_context LibreXpress creates passes the SAME fz_locks_context, backed by real mutexes.
//   That is exactly MuPDF's documented multi-context threading model (the same arrangement
//   fz_clone_context requires), and it serialises the decoder/shaper sections across all contexts
//   of the process, which is what their global-secret protocol needs. Single-context behaviour is
//   unchanged apart from the (now real) lock cost.
//
// LIFETIME RULE
//   The shared locks are a function-local static: constructed before the first context and
//   destroyed last, after main() has returned. Every fz_context created here must be dropped
//   before main() returns (the engine, fix-up, bleed and text-outline lifetimes all do).
#pragma once

#include <cstddef>

struct fz_context;

namespace pdffix {

/**
 * Creates an fz_context with the process-wide shared locks. Returns nullptr when MuPDF refuses
 * the context (out of memory / version mismatch), exactly like fz_new_context.
 */
fz_context* newMupdfContext(size_t storeBytes);

}  // namespace pdffix
