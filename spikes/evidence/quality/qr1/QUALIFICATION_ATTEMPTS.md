# QR-1 qualification attempts (append-only history)

- Earlier C1 development failures/retry: `C1_ATTEMPT_HISTORY.md`; original
  hostile-input baseline is preserved under `../qr0/`.
- `focused_build_attempt1.log`: new test lacked `<windows.h>`, so its
  process-ID expression failed compilation. Header corrected; no test
  assertion removed.
- `focused_build_attempt2.log`: tool wrapper timed out at 120 seconds,
  but CMake/Ninja and its LTCG linker continued. The process was joined
  rather than launching another build. `focused_tests_attempt1.log` then
  passed 4/4 focused tests. This wrapper timeout is not represented as a
  failed underlying build.
- `local_build_attempt1.log`: full Release build exited 0.
  `pre_final_review/local_ctest.log`: 45/46. The new bleed-plan test
  rejected stale error text (the plan was correctly refused). Corrected
  current-error reporting in `81f86e9`; original assertion preserved.
- `local_build_attempt2.log`: incremental full Release build exited 0
  after the UI readout refinement. The coherence gate then refused to
  qualify binaries stale against the later bleed/large-coordinate guard
  changes. This refusal is intentional; its dry-run evidence is retained
  under `pre_bleed_error_rebuild/`.
- The next pipeline first checks the refined UI directly, then rebuilds
  all affected targets, then runs all local gates. No independent Release
  builds are overlapped. Final success/failure is recorded in the final
  completion report, not inferred from any earlier checkpoint.
- `local_build_attempt3.log`: full incremental Release build exited 0.
  The one-hour outer wrapper expired later, while its serial CTest child
  was still active. No build was restarted on that timeout. The CTest
  child was allowed to finish; its logs are retained under
  `wrapper_timeout_attempt3/`. Qualification is rerun with a four-hour
  wrapper, and fresh qualification is gated on all local result markers
  and absence of active build/test processes.
- The first complete extended qualification passed 46/46 tests, all
  repeats, 23 goldens, scanner and ten native JPX children. Its wrapper
  then falsely rejected “0 crashed” because PowerShell `-match` is
  case-insensitive. Those logs are retained in `jpx_parser_false_rejection/`.
  `f37f6fb` fixes the parser and strengthens per-scenario/native-failure
  checks; real success and six negative parser controls are recorded.
- Final local qualification reran the whole suite: 46/46, 10/10 additional
  lifecycle runs, 5/5 additional core/cache runs, 23/23 goldens, 10,634
  scanner checks/0 failures and 10/10 JPX children. All wrapper gates pass.
- Fresh detached checkout at `f37f6fb`: new full Release build exit 0,
  clean source, all the same gates pass. No approved reference was changed.
  Final protection checks preserve the feature checkout/ZIP and all
  21 other original worktree HEAD/branch entries. No active jobs remain.
- Final status audit caught an owned QR-0 compiler object in the feature
  checkout. Its omission from the first protection log's description was
  corrected explicitly; the intake status itself had recorded the file.
  Unique probe strings/symbols and timestamps identified it. It was
  preserved byte-for-byte in approved temp, not deleted. The final feature
  status is tracked-clean with only the original ZIP untracked. See
  `owned_probe_artifact_quarantine.log` and `final_feature_status.log`.
