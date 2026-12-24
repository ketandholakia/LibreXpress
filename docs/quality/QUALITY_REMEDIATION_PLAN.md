# QR-0 — Review reconciliation, baseline and implementation plan

**Correction notice:** read `QR0_ERRATA.md` first. Its corrections supersede
unsupported snapshot/baseline assertions and the initial completion claim
below. QR-1 evidence is separate from the original QR-0 intake record.

**Status: complete.** Owner-authorized scope for this document: reconcile the
independent code review against the current repository state, audit the
proposed patch, verify the baseline and plan the authorized QR-1 work.
No production code was changed for QR-0.

Review inputs (supplied 15 Dec 2026, copied under `docs/quality/` verbatim):

- `review.md` — the authoritative finding index (C1, H1–H12, M1–M20, Low,
  doc discrepancies, design notes).
- `librexpress-review-fixes.txt` — an uncompiled proposed patch for six items.
- `FIXES.md` — the patch author's own summary.

The review was performed on an unpacked ZIP snapshot of the source, not a
build; the reviewer states nothing was compiled or run. Line numbers are
±3 lines on that snapshot, which is **not** current HEAD: the snapshot lacks
at least OE-3A/OE-3B work (`SpotTintReplacement.cpp`, `oe3a_*`/`oe3b_*`
tests and the restricted spot tint dialog mode).

## Repository state

| Item | Value |
| --- | --- |
| Worktree | `D:\ketan\github\pdffix_quality` (new, created from `b2bb143`) |
| Branch | `quality/core-print-remediation` |
| Base checkpoint | `b2bb143` — qualified OE-3A + OE-3B: 43/43 local and fresh-checkout serial CTest, 23/23 goldens, 10,634 scanner checks/0 failures |
| Build dir (to create) | `D:\ketan\github\pdffix_quality_deps\release` |
| Toolchain | MSVC 2022, Qt 6.8.3, MuPDF 1.28.7, CMake+Ninja, pools compile 4 / link 1 |
| Golden SHA-256 | `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C` (verified unchanged) |
| AGENTS.md | none exists; README/DEVSETUP/CMakeLists are the operative instructions |
| Feature worktree | `feature/object-ink-editing` left untouched at `b2bb143`; pre-existing untracked `pdffix_objectedit.zip` preserved |

The review's baseline claim "last reported qualified checkpoint de78aae /
7aaeacb" is outdated: the actual qualified checkpoint is `b2bb143`
(OE-3B). The review snapshot predates OE-3A/OE-3B; where a review item
touches code OE-3A/B already reworked, the register says so.

## Reconciliation summary

| Class | Count | Notes |
| --- | --- | --- |
| Confirmed at current HEAD | C1, H1, H2, H3, H5, H6, H8, H9, H12 + most Low items in the audited files | Verified by reading current code; C1 also reproduced in a child process (see below) |
| Already fixed / does not apply | none of C/H | — |
| Partially fixed | H7 (several independent sub-limits, some bounded, some not) | See register |
| Deferred to later QR phases | H4, H7, H10, H11, M1–M20 (QR-2…QR-7 per plan) | Per authorization boundary |
| Documentation discrepancy in FIXES.md | 1 | FIXES.md labels the text-to-outlines source-overwrite fix as "H2"; review.md's authoritative ID is **H5** (H2 is the clip-loss finding). Corrected in the register and PROPOSED_PATCH_AUDIT. |

C1 was reproduced empirically before any fix: a self-referencing `/BM`
array (object `5 0 obj [5 0 R]`) driven through `pageGeometry` in an
isolated child process crashes with stack overflow (0xC00000FD). Evidence:
`spikes/evidence/quality/qr0/c1_reproduction.log`.

## Phase plan (authorization boundary)

- **QR-1 (authorized, next):** C1 bounded blend-mode inspection; H8 worker
  shutdown; H9 sampling-cache corruption; narrowly scoped crash guards
  (region clamp/NaN, bleed plan indexing, ExportJob::start double-start,
  PlateCompositor thread-construction failure). Exit gate: reproduction
  tests, full local + fresh Release CTest, 23/23 goldens, checksum
  unchanged.
- **QR-2 (needs approval):** H5 + H4 + older write paths onto
  `OutputTransaction`. The proposed TextOutline patch is a good skeleton
  but insufficient as-is: it still publishes after failed page
  verification. See PROPOSED_PATCH_AUDIT.
- **QR-3 (needs approval):** H1/H2/H3/M5/M6/M8 as one overprint-correctness
  program with authored expected plates.
- **QR-4 (needs approval):** H6 print intent — cross-cutting; requires
  golden-change approval before any baseline edit.
- **QR-5/QR-6/QR-7 (needs approval):** TIFF export, hostile-PDF limits,
  UI responsiveness, per the review's priorities.
- **QR-8/QR-9:** planning only.

## Baseline verification record

The 43/43 / 23/23 / 10,634-check baseline at `b2bb143` was verified by the
OE-3B evidence set (`spikes/evidence/oe3b_spot_eligibility/`, committed on
this branch's base). QR-0 does not re-run it; QR-1's exit gate re-runs the
full suite in the remediation worktree. The golden checksum was re-verified
against `b2bb143` during worktree creation.
