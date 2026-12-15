# QR-1 completion report

**Status: QR-1 complete — GO for owner review only. QR-2+ and public release remain NO-GO without new authorization.**

## Provenance and boundary

- Starting verified checkpoint: `b2bb143b37f458cc1cc2acfcadb281e64d153226`.
- QR-0 intake commit: `955a1ca`; corrections: `QR0_ERRATA.md`.
- Initial C1 implementation/regression commit: `e75093d`.
- Explicit incomplete-blend state: `dd94141`.
- Bleed/thread ownership guards: `4a55303`.
- H8/H9, numeric guards and integration regressions: `b04f612`.
- Current-error reporting for bleed rejection: `81f86e9`.
- Large-coordinate degenerate-region guard/regression: `82f0ce2`.
- Branch/worktree: `quality/core-print-remediation`,
  `D:\ketan\github\pdffix_quality`.
- Local Release build: `D:\ketan\github\pdffix_quality_deps\release`.
- Qualified executable: `D:\ketan\github\pdffix_quality_deps\release\LibreXpress.exe`.
- Qualified source checkpoint: `f37f6fbdf974a6efc153173ba9883eccd558f2ae`
  (production code last changed in `82f0ce2`; later changes are verification).
- Fresh detached source: `D:\ketan\github\pdffix_quality_deps\qr1_fresh_source`.
- Fresh Release build: `D:\ketan\github\pdffix_quality_deps\qr1_fresh_build`.
- Build recipe: `scripts/quality_build_qr1.bat`; established MSVC/Qt
  6.8.3/MuPDF 1.28.7/pinned libtiff, Ninja compile pool 4/link pool 1.
  Dependencies are read-only inputs. No overlapping independent Release
  builds or linkers are authorized.
- Final production implementation commit: `82f0ce23e1c58103eb6c978d012005cd358ef225`.
  Final qualified source HEAD: `f37f6fbdf974a6efc153173ba9883eccd558f2ae`.
  Retained qualification evidence commit: `338edddd68bd2a37bff24fdc1d6cda26d2b037f5`.
  The final report/evidence commits change no production or test code; the
  exact final repository HEAD is supplied in the owner handoff.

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
The second successful build was refused qualification by the new
source/binary coherence gate after later guard edits; its dry-run record
is retained under `pre_bleed_error_rebuild/`. See
`QUALIFICATION_ATTEMPTS.md` in the evidence root for the complete history.
The third build also exited 0; its one-hour outer wrapper expired during
the subsequent serial CTest, not during compilation/linking. That child
was allowed to finish before requalification under a longer wrapper.

The first JPX wrapper run falsely rejected a successful result: PowerShell's
case-insensitive `CRASH` expression matched the words “0 crashed” in the
summary. `f37f6fb` corrects case handling, requires all ten successful
scenario records and rejects nonzero native failure counts. Positive and
six negative parser controls are recorded in `jpx_parser_regression.log`.
The full native tests were rerun rather than treating the old wrapper
failure as success; earlier logs remain in `jpx_parser_false_rejection/`.

| Gate | Final local result | Fresh result |
|---|---|---|
| Full Release build | Exit 0 (`local_build_attempt3.log`) | Exit 0, clean build (`fresh_build_attempt1.log`) |
| Source/binary coherence | Ninja dry-run: no work | Ninja dry-run: no work |
| Complete serial CTest | **46/46**, 384.75 s | **46/46**, 331.47 s |
| Additional repeated lifecycle/UI | **10/10** runs, 120 shutdown/cancel cycles, 36.51 s | **10/10** runs, 120 cycles, 32.58 s |
| Additional repeated core/cache guards | **5/5** runs, 4.05 s | **5/5** runs, 0.85 s |
| Approved render goldens | **23/23**, no new rendering differences in approved cases | **23/23**, unchanged |
| Scanner equivalence | **10,634 checks / 0 failures** | **10,634 checks / 0 failures** |
| JPX isolated processes | **10/10** native exits 0; no crashes/timeouts/setup failures | **10/10**, all native exits 0 |
| Generated pools and target assignments | Compile **4**, 177 C++/RC assignments; link **1**, 64 assignments | Same depths and all 177/64 assignments verified |

The complete suite preserves all original 43 tests and adds three QR-1
targets. The UI checks actual C100/K0/TAC100 text before/after all-pages
preflight, visible unavailability on stale identity, and actual Before/After
routing. Core checks include base/detail preservation and mismatch refusal
across reloads, engine identity, same-size rerenders and region origins.

Local executable SHA-256:
`6EBF6C162B4121CBAAED1FF1D626F560624511B7E93C483F91662885F07D494B`.
Fresh executable:
`D:\ketan\github\pdffix_quality_deps\qr1_fresh_build\LibreXpress.exe`.
Fresh executable SHA-256:
`DE8F9016347098C146442D3BB1BA93980314C0A6BD411F25E96381CC15534AF4`.
The fresh source remained clean and detached at the qualified checkpoint.

Approved golden-reference SHA-256 (must remain unchanged):
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
Both final local and fresh checks match this approved value; no references
were regenerated.

## Changed files and performance

The exact 19-file production/test/CMake list is retained in
`implementation_changed_files.log`. Production changes are confined to:
`app/MainWindow.{cpp,h}`, `core/PageGeometry.{cpp,h}`,
`core/PdfSeparationEngine.{cpp,h}`, `core/Preflight.cpp`, `core/Bleed.cpp`,
`core/PlateCompositor.cpp`, its internal `core/detail/RowWorkers.h`, and
`core/export/ExportJob.{cpp,h}`. Other source changes register/add the
regressions or update test sampling calls to require display identity.
Documentation, scripts and evidence are listed by their commits.

No performance benchmark or bounded cancellation-latency claim is made.
Recorded local test timings are above; elapsed wall times vary with host
load. Blend inspection is bounded, sampling adds one opaque-ID check, and
background preflight no longer copies a replacement sampling cache.

## Remaining risks and owner gate

`QUALITY_RISK_REGISTER.md` and `QUALITY_REGRESSION_MATRIX.md` map the
requirements, tests and remaining risks. Cancellation is still between
pages; a slow or hostile page can delay shutdown. GUI engine-mutex
responsiveness, global hostile-input budgets and later press-correctness
findings remain open. No bounded shutdown latency or public print
qualification is claimed.

Final protection checks (`final_protection_checks.log`) confirm the feature
checkout remains at `b2bb143` with only its pre-existing untracked ZIP;
that ZIP's SHA-256 is unchanged. All **21 other original worktree HEAD and
branch entries** match intake. Shared dependencies and QA2 were not edited
or rebuilt. There are no active build/test jobs.

Final status follow-up: the earlier QR-0 compiler command omitted `/Fo`
and left its own `qr0_c1_repro.obj` in the feature checkout. Intake status
already contained it; the first protection log's hardcoded “only ZIP”
description was therefore inaccurate. Embedded probe strings, symbols and
timestamps identified the owned artifact. It was moved, not deleted, to
`C:\Users\Ketan\AppData\Local\Temp\opencode\quality-qr0-probe-artifact\qr0_c1_repro.obj`,
with unchanged SHA-256. `owned_probe_artifact_quarantine.log` records the
identity and move; `final_feature_status.log` confirms the restored
pre-remediation ZIP-only state. No source or user artifact was moved.

**GO:** the authorized C1/H8/H9/QR-1D implementation and local/fresh
regression gates are complete and ready for owner review.
**NO-GO:** QR-2 or any later milestone, public print qualification,
packaging/distribution or release. Older write-path, overprint, print-intent,
TIFF and general hostile-input risks remain in the finding/risk registers.
No merge, push, tag or packaging was performed. Work stops here for the owner.
