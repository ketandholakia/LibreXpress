# QR-1 completion report

**Status: qualification in progress — not a completion/GO claim yet.**

## Provenance and boundary

- Starting verified checkpoint: `b2bb143b37f458cc1cc2acfcadb281e64d153226`.
- QR-0 intake commit: `955a1ca`; corrections: `QR0_ERRATA.md`.
- Initial C1 implementation/regression commit: `e75093d`.
- Explicit incomplete-blend state: `dd94141`.
- Bleed/thread ownership guards: `4a55303`.
- H8/H9, numeric guards and integration regressions: `b04f612`.
- Current-error reporting for bleed rejection: `81f86e9`.
- Branch/worktree: `quality/core-print-remediation`,
  `D:\ketan\github\pdffix_quality`.
- Local Release build: `D:\ketan\github\pdffix_quality_deps\release`.
- Fresh source/build: to be recorded after local gates finish.
- Build recipe: `scripts/quality_build_qr1.bat`; established MSVC/Qt
  6.8.3/MuPDF 1.28.7/pinned libtiff, Ninja compile pool 4/link pool 1.
  Dependencies are read-only inputs. No overlapping independent Release
  builds or linkers are authorized.

## Findings and proposed-patch reconciliation

`REVIEW_FINDINGS_REGISTER.md` is the finding ledger, supplemented by
`QR1_REPRODUCTION_NOTES.md`, `PROPOSED_PATCH_AUDIT.md` and the errata.
`review.md` remains authoritative. The third-party proposal was not applied
wholesale. C1/H8/H9 directions were independently corrected and tested;
H1/H5/H6 proposals remain unimplemented. `FIXES.md` now correctly calls
text-to-outlines **H5**, not H2; the original supplied file remains in
`955a1ca` and untouched on Desktop.

## Corrections implemented for qualification

- C1: bounded type-validated flat blend inspection, no recursion; rejected
  metadata is explicitly incomplete/unknown rather than verified Normal.
- H8: cancel/join document preflight before dependent destruction; atomic
  worker progress and GUI-only progress-widget access, no GUI callback
  required to join.
- H9: noncaching background raster extraction preserves both display
  caches; sampling requires exact render identity, dimensions and channels.
  Rejected samples must visibly report unavailable, not retain stale ink text.
- QR-1D: numeric/clamp guards; bleed plan size/page identity checks;
  one-shot async launch claim and serialized thread ownership; join partial
  compositor workers before returning launch failure.

No publication migration, overprint change, global Print-intent switch,
TIFF polarity/FillOrder edit, spot boundary expansion or architectural
rewrite is included.

## Evidence and results

Evidence root: `spikes/evidence/quality/qr1/`.
Original C1 baseline: `../qr0/c1_reproduction.log`; failed-attempt history:
`C1_ATTEMPT_HISTORY.md`. H9 is reproduced against the untouched qualified
baseline library: the same displayed pixel changes from C100/K0 to C0/K100
after actual all-pages preflight. H8 and thread-ownership defects are
confirmed structurally; no baseline UAF or OS-resource-exhaustion crash
is claimed.

The first full Release build exited 0. Its initial complete CTest run was
45/46: the new bleed-plan test rejected stale error text after a prior
height-limit failure. The guard itself rejected the plan correctly.
`81f86e9` fixes the API's current-error reporting; the assertion is not
removed or relaxed. The failed log is retained under `pre_final_review/`.

Final local/fresh build exits, full serial CTest counts, repeated lifecycle
and sampling results, 23-case golden/scanner/JPX results and executable
hashes will be inserted only after the final recorded runs.

Approved golden-reference SHA-256 (must remain unchanged):
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.

## Remaining risks and owner gate

`QUALITY_RISK_REGISTER.md` and `QUALITY_REGRESSION_MATRIX.md` map the
requirements, tests and remaining risks. Cancellation is still between
pages; a slow or hostile page can delay shutdown. GUI engine-mutex
responsiveness, global hostile-input budgets and later press-correctness
findings remain open. No bounded shutdown latency or public print
qualification is claimed.

QR-2 and all later milestones require new owner authorization. No protected
feature worktree/branch, pre-existing ZIP, shared dependency or QA2 build
is to be modified. No merge, push, tag, packaging or release.

Final implementation/final report HEAD, exact executable path/hash,
performance totals and GO/NO-GO will be recorded at the final owner gate.
