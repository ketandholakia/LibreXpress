# Phase 8.1 notes — print-export foundation

Branch `phase8-print-export` (worktree `pdffix_export`). Start commit `9efe31d`. Scope: model, geometry, planner, ink inventory, source snapshot, output transaction, job framework with a **fake** backend, and dependency-boundary interfaces. No pixels are rendered and no TIFF/EPS/PS file is written by production code. Design: `PHASE8_EXPORT_ARCHITECTURE.md`. Owner decisions: `PHASE8_PRINT_EXPORT_PLAN.md`, Revision 4.

## Results

| Check | Result |
|---|---|
| New tests | `export_geometry_test` 1191 checks, `export_planner_test` 178 checks, `export_job_test` 280 checks; 0 failures (job test repeated 5 more times: stable) |
| Full CTest | 28/28 passed (25 pre-existing + 3 new); output `spikes/evidence/phase8_1/final_build_and_ctest.txt` |
| Golden | `render_golden_test`: all passed (23 cases); `testdata/golden/render_hashes.txt` SHA-256 `8fb4953f…15d9c`, unchanged |
| Production code | no change to existing `core/*` or `app/*` sources; only `core/export/**`, new tests and CMake additions |
| Fresh-checkout verification (closed in Phase 8.2) | A separate clone of commit `1790d2b` (`D:\ketan\github\pdffix_export_deps\fresh81`) was configured, built in Release with `build.bat` and tested: **28/28 CTest targets passed**; `render_golden_test` all passed (**23 cases**); `testdata/golden/render_hashes.txt` in the clone has SHA-256 `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c` (unchanged). No defect was found, so no 8.1 corrective commit was needed. Output: `spikes/evidence/phase8_2/fresh81_result_summary.txt` |
| Optional spike target | `PDFFIX_PHASE8_LIBTIFF_ROOT` is empty in the gate build, so no libtiff is linked |

## Defects found by the tests and fixed (production code, not the tests)

1. Ink inventory: ink discovery was limited to exported pages; made document-wide.
2. Output-vs-source collision check did not normalise `/` vs `\`; now uses `samePathCaseInsensitive` for both the snapshot and the original path.
3. `ExportResult::cleanupComplete` stayed `true` when published files could not be rolled back; now `false` with the files listed in `leftovers`.
4. `OutputTransaction::abort()` left the temp directory for a failed rollback while the destructor removed it. They are now consistent: the directory only holds our own unpublished staged files and is always removed; files that could not be moved back stay at their final path and are reported.

Test expectations that were wrong and were corrected (production rule unchanged): A4 at 300 dpi is 2481 × 3508 under outward rounding; `COM0` is treated as a reserved device name.

## Not tested / not claimed

* **Genuine full-volume behaviour.** Disk-full is simulated through the `IFileOps` seam and a free-space override; no test filled a real volume.
* **libtiff signature** not verified (public key not available); checksum only. See `spikes/evidence/phase8_1/libtiff_provenance.md`.
* **Ghostscript / ICC redistribution terms**, real RIP and CorelDRAW acceptance: still pending (unchanged from 8.0).
* **Real rasteriser, TIFF writer, raster EPS/PS writer:** not implemented; only interfaces exist.
* **Concurrency beyond the tested cases** (6 processes / 6 threads on one name, 4 parallel jobs, 2 jobs on one name) and other volumes (network shares, removable media, ReFS, OneDrive placeholders) were not exercised.
* The tests run on one Windows machine; behaviour of `MoveFileEx` without replace across network redirectors was not tested.

## Remaining risks

* Publication of several files is not atomic by design; a crash between renames leaves a partial set (reported by the job when it can still run; the next run's stale sweep only removes our temp directories, never published files).
* The size bound for CCITT G4 is heuristic; BigTIFF selection for G4 is conservative but not proven.
* `DocumentFacts` is produced by a backend that does not exist yet; the shape of per-page ink reports was designed against the 8.0 inventory data and may need small adjustments when the real inspector is attached.
* Cancel latency for real rendering depends on the band size (≈0.3–0.4 s at 64 MiB measured in 8.0).

## Recommendation

GO for Phase 8.2 (composite TIFF) **once the project owner approves it**; nothing from 8.2 has been started. The vector EPS/PS track stays on hold behind the Phase 8.5 investigation gate.
