# Phase 8.4B — Deployment remediation and acceptance report

Date: 2026-12-12
Worktree: `D:\ketan\github\pdffix_export`
Branch: `phase8-print-export`
Starting HEAD: `b47ba22f1657ffcf88ecf65e8f78d42595dd0c4d`
Remediation code commit: `1200d7257107d5203e13f881b9f6f4296939b108`
Stable `main` reference: `60862ce5d03df3cbc061fe5349f06e6e8db1b055`

## Disposition

**NO-GO for Phase 8.4B acceptance and production use.** A replacement ZIP passed the strict
package-content/path audit and its extracted app opened a representative PDF and exited with code 0
under a restricted `PATH`. It is an **internal QA candidate only**, not a qualified export candidate:
the 22-case actual-application matrix, independently decoded app exports, lifecycle/export safety
checks, visual/accessibility review, and fresh-checkout gate were not completed. Do not distribute
the ZIP or treat successful startup as clean-PC qualification. Phase 8.5 remains unauthorized and
untouched.

## Repository and protection record

- Source changes were committed in the first logical stage as
  `1200d7257107d5203e13f881b9f6f4296939b108`; the verification/documentation stage is committed
  separately. The working tree is intended to be clean after that second commit.
- `main` remained at `60862ce5d03df3cbc061fe5349f06e6e8db1b055`.
- `pdffix_desktop` remained at `c6b37652296eb22c0964e687fcb4df4f957574ef` on
  `phase5-images-barcodes`; its pre-existing modified barcode spike/generator/PDF/CSV files and
  untracked barcode notes/evidence were present at final inspection and left untouched.
- No CMake, Ninja, MSVC compiler/linker, or build process was active at final inspection. The
  remaining `LibreXpress.exe` process was the earlier UI automation instance from this work; it
  exited during cleanup. Other worktree HEADs were listed and not changed.
- The quarantined Phase 8.4A ZIP was preserved: 66,179,392 bytes,
  SHA-256 `2a7f209b03925478eb1c1ca6d892844092f617a0704e3969afe9606ce73b087f`.
- No merge, rebase, push, tag, publication, main modification, or executable-byte patch occurred.

## Remediation and path evidence

The Phase 8.4A findings and runtime/non-runtime distinction are recorded in
`spikes/evidence/phase8_4b/STAGE_A_PATH_AUDIT_AND_REBUILD_PLAN.md`. MSVC 19.44 path mapping was
verified with `/experimental:deterministic`; CMake applies source/build/dependency mappings and
`/PDBALTPATH:%_PDB%`. The package substitutes a TIFF-specific user guide for developer instructions.
Pinned libtiff 4.7.2 and the same ten pinned MuPDF static libraries were rebuilt in isolated
locations; shared MuPDF and prior installs were preserved.

Exact source identities, build/runtime settings, archive hashes, static zlib linkage, comparison
with the pre-existing shared outputs, and dependency provenance are in
`spikes/evidence/phase8_4b/DEPENDENCY_REBUILD_VERIFICATION.md`. The isolated MuPDF rebuild used
1.28.7 commit `7f219ad862f17bb33eb1f4f716a8c03c1b588d9e`; libtiff was 4.7.2 from its pinned,
signature-verified archive. No dependency version or rendering option changed.

The new executable and 21 runtime PE files were byte-scanned for the reported developer roots
(`D:\ketan\`, `C:\src\`, `C:\Users\Ketan`, `C:\Qt\`, and isolated build/dependency roots): no
matches. `dumpbin /headers` showed no RSDS/PDB debug record in the Release EXE;
`dumpbin /dependents` showed Qt and OS/VC runtime DLLs and no separate libtiff DLL.
No binary modification was used.

## Build and regression evidence

Build directory: `D:\ketan\github\pdffix_export_deps\phase8_4b_app_final` (fresh out-of-tree
Release x64 build against isolated dependency outputs).

- Fresh out-of-tree Release build: **221/221 steps**. After the dialog test was made independent of
  an existing user Documents file, that test target alone was rebuilt; it passed three repeats and
  the subsequent full CTest pass was green. No production application source changed after the
  221-step build.
- CTest: final run **31/31 passed**, including golden test #7 and composite/separation suites
  (`ctest_phase8_4b_final.log`). An earlier rerun failed the export-dialog assertion because a
  pre-existing `cmyk_spot_test.tif` in the user's Documents directory correctly triggered
  destination-collision protection. The file was preserved; the test was corrected to use its own
  temporary output folder, then repeated three times successfully before the final full CTest pass.
- Separation TIFF suite: **1,002,074 checks, 0 failures** (`tiff_separation.log`).
- Composite TIFF suite: **6,541 checks, 0 failures**, including writer-matrix independent decoding,
  libtiff read-back and strict automatic/adaptive fidelity checks. Exact classes matched; accepted
  continuous-tone cases remained within 2/255. Fresh measurement evidence is under the isolated
  build's `strict_fidelity_evidence` folder.
- Golden rendering: **23/23 passed** (`render_golden.log` and final CTest).
- `testdata/golden/render_hashes.txt` SHA-256:
  `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c` (matches the supplied
  expected hash).
- JPX concurrency matrix: **10 isolated child-process scenarios, 0 crashes/abnormal terminations**;
  the scenarios executed hundreds of threaded scan/render/preflight operations
  (`jpx_repro_rerun.log`).
- Fresh checkout of the committed tree: **not run**; the fresh out-of-tree build used the source
  worktree, and only the test target was incrementally rebuilt after the test-isolation change.

## Package and staged startup

- ZIP: `D:\ketan\github\pdffix_export\dist\LibreXpress-0.1.0-win64-portable-tiff-qa2.zip`
- Size: **61,554,705 bytes**
- SHA-256: `bd2eabf2b14be3a32e967e744f9a402ca12c6a2023d7b482beccf74a06c83d5a`
- EXE SHA-256: `7f7f57a642025492f8dcba4841e7d1635b614df03c201b4730c4d47b1771ae17`
- Staged executable was linked from the Phase 8.4B remediation tree later committed as
  `1200d7257107d5203e13f881b9f6f4296939b108`; the only post-link source change was the
  `export_dialog_test` isolation fix (not part of the executable). Static libtiff provenance records
  LZW, PackBits, Deflate, and CCITT codecs.
- Strict audit passed on **26 files**: required notices/guide, executable, Qt plugins, exact DLL
  allowlist, icon resources, forbidden artifact checks, and development-path scan.
- Re-auditing the extracted prior quarantined ZIP failed as required with 11 actionable findings,
  including executable/source and MuPDF paths, developer README, missing TIFF user guide, and
  unexpected package files. Its original ZIP size and SHA-256 remained unchanged.
- The ZIP hash was checked before extraction to
  `D:\ketan\github\pdffix_export_deps\phase8_4b_qa2_extracted`. With `PATH` restricted to
  `C:\Windows\System32;C:\Windows`, the app opened `cmyk_spot_test.pdf` and the visible main window
  received `WM_CLOSE`; process exit code was **0**.
- This is same-host staged launch/open/close only. No staged export, output-safety, preset persistence,
  or independent TIFF decode was completed. No second PC was used.
- Menu-level UI automation did not successfully open the export dialog in the staged executable;
  no staged workflow is claimed. The 22-case matrix remains not run.

## 22-case actual-application matrix

**No row below is claimed passed through the actual application.** The application was launched with
a representative PDF, but reliable UI automation did not reach the export dialog. Core/backend
tests are not substituted for app integration evidence. Independent decoding counts for app-generated
TIFFs are therefore zero.

| # | Required application scenario | Result |
|---:|---|---|
| 1 | Composite CMYK, 300 DPI, LZW | Not run |
| 2 | Composite RGB, 600 DPI | Not run |
| 3 | Composite grayscale | Not run |
| 4 | Four individual process plates | Not run |
| 5 | Selected spot plates | Not run |
| 6 | White, varnish, and technical plates | Not run |
| 7 | 8-bit positive separation | Not run |
| 8 | 8-bit negative separation | Not run |
| 9 | 1-bit threshold / Group 4 | Not run |
| 10 | Horizontal mirror | Not run |
| 11 | Vertical mirror | Not run |
| 12 | Both mirror axes | Not run |
| 13 | Multi-page composite TIFF | Not run |
| 14 | Multi-page TIFF per ink | Not run |
| 15 | Mixed page sizes | Not run |
| 16 | Explicit page range | Not run |
| 17 | BleedBox | Not run |
| 18 | Accepted After preview | Not run |
| 19 | Existing destination collision | Not run |
| 20 | Unsupported high-resolution request | Not run |
| 21 | Cancellation | Not run |
| 22 | Controlled failure and cleanup | Not run |

## Lifecycle, manual, and external qualification matrix

| Area | Status |
|---|---|
| Modeless source replacement, accepted After/original selection, stale-result rejection | Not interactively verified |
| Preset save/relaunch, page navigation, viewer changes, dialog reopen | Not verified |
| Cancellation during planning/render, shutdown during export, exactly one terminal result | Not verified |
| Real-desktop screenshots, Light/Dark themes, keyboard-only, focus, long names, resizing | Not performed |
| Screen reader (Narrator/NVDA) | Not performed |
| 100/125/150/200% and mixed-DPI multi-monitor | Not performed |
| Second Windows PC / clean-PC feature qualification | Pending owner/external operator |
| CorelDRAW and target RIP import | Pending |
| Actual BigTIFF offsets exceeding 4 GiB | Pending |
| Public redistribution and corresponding-source obligations | Requires separate review/authorization |

Continue with `spikes/evidence/phase8_4b/OWNER_EXTERNAL_ACCEPTANCE_CHECKLIST.md`. No calibrated
screening, destination-profile conversion, soft-proof, RIP interoperability, CorelDRAW compatibility,
or unrestricted production readiness is claimed.

## Requirement-to-evidence index

| Requirement | Evidence / disposition |
|---|---|
| Baseline, protected worktrees, quarantined artifact | This report; `STAGE_A_PATH_AUDIT_AND_REBUILD_PLAN.md` |
| Root-cause and path-remap | `STAGE_A_PATH_AUDIT_AND_REBUILD_PLAN.md`; executable scan above |
| Fail-closed package audit | `scripts/audit_portable_package.ps1`; QA2 package audit pass |
| Release/regression/golden gates | Build logs under isolated build directory; counts and hash above |
| Actual application export and independent decode | Incomplete; all 22 rows not run |
| Lifecycle and desktop/accessibility review | Incomplete; checklist remains open |
| Staged app | Startup/open/normal close pass only; export verification pending |
| Dependency source/build/runtime provenance | `spikes/evidence/phase8_4b/DEPENDENCY_REBUILD_VERIFICATION.md` |
| Old/new package audit | Old candidate failed as documented; QA2 passed |
| Strict adaptive fidelity / independent core TIFF decode | Composite suite 6,541/0; not an app-output decode |
| JPX concurrency matrix | 10/10 child runs, 0 abnormal terminations |
| Second-PC/RIP/CorelDRAW/BigTIFF | External qualification pending |

**Final recommendation: NO-GO.** Keep QA2 internal and unshared until the missing application export,
independent decode, lifecycle, desktop, and owner/external acceptance evidence is completed. Stop at
Phase 8.4B.
