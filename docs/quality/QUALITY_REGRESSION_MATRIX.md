# Quality regression matrix — QR-1

Final gate: **PASS** at qualified checkpoint `f37f6fb`. Local and clean
fresh Release each pass 46/46 serial CTest, 23/23 approved goldens,
10/10 additional lifecycle runs, 5/5 additional core/cache runs,
10,634 scanner checks and 10/10 isolated JPX scenarios. Both approved
golden-reference hashes match the unchanged SHA-256 in the completion report.

| Finding / boundary | Permanent regression / evidence | Gate |
|---|---|---|
| C1 self/mutual cycles, nested, malformed, huge flat metadata | `quality_c1_blend_test`: 12 child processes, 30 s each; CTest 400 s cap | No crash/hang, conservative classification, explicit incomplete state |
| Failed attempts retained | `spikes/evidence/quality/qr1/C1_ATTEMPT_HISTORY.md`, original `qr0/c1_reproduction.log` | Historical transcripts distinguished from newly captured logs |
| H8 borrowed engine/cancel lifetime | `quality_qr1_ui_test`: held worker waits for destructor cancel then uses engine; actual preflight close/cancel/restart and progress-widget deletion | Join before dependent destruction; no GUI callback needed to finish |
| H9 actual reverse-text preflight raster | `quality_qr1_core_test`, UI shutdown test's before/after samples | Display sampling unchanged after background preflight |
| H9 full cache identity | Same-size rerender, region origin, base/region mismatch, Before/After engine mismatch, reopen, dimensions/channel count | Return unavailable on mismatch |
| H9 user-visible readout | UI asserts C100/K0/TAC100 before/after preflight; actual Before/After switches; injected stale identity | Identical valid readout after completed render; stale measurement explicitly unavailable |
| QR-1D clamp / numeric conversions | `quality_qr1_core_test`, `quality_qr1_ui_test` | Right/bottom edges, reversed, NaN/Inf/huge finite values rejected or safely capped |
| QR-1D bleed indexing | Empty/oversized plan against real reopened PDF in `quality_qr1_core_test` | Failure before indexing or output |
| QR-1D repeated start | `export_job_test`: 20 rounds of eight simultaneous starts plus repeat starts after completion | Exactly one execution/publication/terminal callback |
| QR-1D compositor thread creation | Production `detail::runRowWorkers` helper with injected launch failure at 0/1/3 in `quality_qr1_core_test` | Started workers finish before buffers/job can unwind |
| Scanner / JPX protection | Full existing `scanner_equivalence_test`, inventory/inspection/Phase7 tests | No scanner drift, JPX lock unchanged |
| OE/spot/source/publication/settings compatibility | Full existing core/UI/export/spot/settings suites | Existing restricted gates unchanged |
| Render stability | `render_golden_test`: all 23 approved cases, reference SHA-256 | Never regenerate references |
| Independent clean source | Fresh detached checkout of implementation commit, separate Release build + serial CTest | Same complete suite; local build fully stopped first |
| QR-2 PDF publication & source protection (H5, Fixups, Bleed, PageBoxes) | `quality_qr2_core_test`, `oe3_replacement_test`, `oe3a_restricted_test`, `core_test`, `mutation_verification_gate.log` | All 20 core fault-injection/collision/cancel/cleanup scenarios pass; 47/47 local and fresh CTest |
| QR-3 overprint, clipping, Form inheritance, spot conflicts (H1–H3, M5, M6, M8) | `quality_qr3_core_test`, `core_test`, `mutation_h1_opm.log`, `mutation_h2_clip.log`, `mutation_m8_conflict.log`, `qr3a/mutation_1..6*.log` | Independent expected-PDF plate checks & all 9 mutation tests pass; 48/48 local and fresh CTest |
| QR-3B image placement navigation race | `phase7_7_integration_test` (Section 3h + 10x `repeated_10_runs.log`), `repro_unpatched_regression.log` | Unpatched defect fails deterministically; patched 10/10 repeated + 48/48 local & fresh CTest |
| QR-4 / QR-4A View/Print rendering usage & fail-closed safety (H6) | `quality_qr4_core_test`, `quality_qr4_ui_test`, `qr4/mutation_1..3*.log`, `qr4a/mutation_export_vis_bypass.log`, `qr4a/local_phase7_7_10x.log` | Annotations (`/F 0` excluded, `/F 4` overprint preserved), OCGs, bounded nested-Form/Annot unsupported-visibility detection, fail-closed Print preflight & Print TIFF export, cache isolation, and UI `View \| Print` pass; 50/50 local & fresh CTest |
| QR-5 / QR-5A TIFF export correctness & safety (H12, M1–M4) | `quality_qr5_core_test`, `export_app_integration_test`, `export_dialog_test`, `tiff_composite_export_test`, `tiff_separation_export_test`, `qr5/mutation_*.log`, `qr5a/mutation_*.log` | Blank 1-bit odd-width polarity (core + app Scenario A), Gray 1-bit (core + UI Scenario C), G4 `FillOrder 1`, deterministic mid-draw FullPage cancel, plan-bound `acknowledgedTechnicalFoldKey` (core + UI Scenario B), and 7/7 mutations pass; 51/51 local & fresh CTest |
| OE-5B / OE-5B-R1 / OE-5B-R2 capability-specific CMYK & integrated overprint | `oe5b_eligibility_test`, `oe3_replacement_test`, `oe5a_print_overprint_test` (Scenarios 25–27), `oe3_replacement_ui_test`, `oe5a_integrated_ui_test`, `oe5b_r2_overprint/mutation_verification.log`, `oe5b_r2_overprint/local_jpx_41.log` | Object-aware resource admission, `/op`+`/OP` tracking, `BT..ET` coalescing, `b*` shared-`OPM` non-masking verification, rich-black overprint separation planes, 5/5 mutations detected, 41/41 JPX runs, 55/55 local & fresh CTest |
| QR-6 core correctness & resource limits (H7, H11, M10, M11, M18, M19) | `quality_qr6_core_test`, `quality_qr1_core_test`, `core_test`, `qr6/mutation_verification.log`, `qr6/local_ctest.log`, `qr6/detached_ctest.log`, `qr6/local_gates.log`, `qr6/stage_l_perf.log` | Bounded DAG-aware traversal, `64M` px / `256 MiB` raster caps, complete font classification, singular-value stroke bounds, rendered C+M+Y+K TAC, transactional `1 MiB` JSON & finite validation, raw page-box/UserUnit/Rotate geometry, 12/12 mutations detected, 41/41 JPX, 56/56 local & fresh CTest |

Final commands, counts, hashes and paths belong in `QR1_COMPLETION_REPORT.md`
only after their recorded verification completes.

## Requirement-to-test traceability

| Requirement | Test / verification command | Recorded result location |
|---|---|---|
| QR-1A / C1 crash prevention and unknown/incomplete metadata | `ctest -R ^quality_c1_blend_test$ -V -j 1` | Initial `c1_focused.log`; final complete suite logs |
| QR-1B / H8 cancellation, engine ownership, no GUI shutdown dependency | `ctest -R ^quality_qr1_ui_test$ -V -j 1 --repeat until-fail:10` | `local_lifecycle_repeat.log`, `fresh_lifecycle_repeat.log` |
| QR-1C / H9 display and detail cache protection, measurement identity | `ctest -R ^quality_qr1_core_test$ -V -j 1 --repeat until-fail:5`; UI all-pages sampling | `local_cache_repeat.log`, `fresh_cache_repeat.log`, complete suite logs |
| QR-1D / numeric, bleed-index and compositor-creation guards | `quality_qr1_core_test`; UI invalid coordinates | Complete suite + repeated core/UI logs |
| QR-1D / one-shot ExportJob ownership | `export_job_test` (20 stress rounds × 8 callers) | Complete suite logs |
| No rendering differences | `render_golden_test` plus before/after golden file hash | `local_goldens.log`, `fresh_goldens.log`, both `*_golden_sha256.log` |
| Scanner unchanged | `scanner_equivalence_test` | `local_scanner.log`, `fresh_scanner.log` |
| JPX protection preserved | Isolated `phase7_4_jpx_repro.py`, all ten scenarios, one round; wrapper rejects abnormal/setup exits despite driver's unconditional zero | `local_jpx.log`, `fresh_jpx.log` |
| Existing features/settings/export/spot safety | Entire CTest suite, serial, no exclusions | `local_ctest.log`, `fresh_ctest.log` |
| Compile 4 / link 1 on 16 GB host | Verify generated Ninja depths AND every compile/link target assignment | `local_pools.log`, `fresh_pools.log` |
| Clean independent build | Fresh detached source at implementation commit, separate empty build; no overlapping Release linker | `fresh_build*.log`, `fresh_source_head.log`, `fresh_source_status.log` |
| Source/binary coherence | `ninja -C BUILD -n` must report no work before tests | Both `*_ninja_dry_run.log`; refuse stale qualification |
| Protected original worktree and ZIP | Compare original status/HEAD and ZIP SHA against initial captures | `protected_feature_status.log`, `protected_zip_sha256.log`, final protection capture |

Log filenames above are destinations, not an assertion of pass before they
exist. Failed attempts retain distinct filenames and are never substituted
for a successful gate.

All final filenames listed above now contain the successful recorded gate
results. Earlier failures, stale-source refusals and wrapper timeouts are
preserved in separate attempt subdirectories; see `QUALIFICATION_ATTEMPTS.md`.
