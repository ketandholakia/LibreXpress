# Quality risk register — QR-1

QR-1 local/fresh gates passed at `f37f6fb`; risks below remain explicit
limitations, not an authorization to begin later work.

See `QR0_ERRATA.md` for corrections to initial reconciliation claims.

| Risk | QR-1 disposition | Remaining limitation / gate |
|---|---|---|
| C1 hostile blend metadata terminates process | Bounded flat, type-validated inspection; isolated timed child regressions | Conservative unknown/incomplete, never a clean Normal result for rejected metadata |
| H8 preflight outlives window/engine/cancel flag | Cancel and join before dependent state; atomic progress with GUI-only widgets | Current page cannot be interrupted; join may wait on a slow page (H7/H10, later approval) |
| H9 wrong hover ink percentages | Background extraction does not cache; full render identity checked | A genuinely superseded cache gives unavailable, not a sample from another render; mutex responsiveness remains H10 |
| QR-1D invalid numeric conversion/clamp | Finite/order/bounds checks before clamp/round/cast | Full hostile-PDF memory/complexity budgets remain QR-6 |
| QR-1D short bleed plan | Reopened document's count validated before indexing | Publication migrated in QR-2; H4/M7/M19 remain open |
| QR-2 unsafe PDF publication (H5, Fixups, Bleed, PageBoxes) | Migrated to `publishVerifiedPdf` / `OutputTransaction` with verification gating and no-replace `MoveFileExW` | H4/M7/M19/H11 remain for later phases; MuPDF `pdf_save_document` subject to Win32 `MAX_PATH` without LongPathsEnabled |
| QR-3 / QR-3A overprint, clipping, Form inheritance, spot conflicts (H1–H3, M5, M6, M8) | Fixed and verified with independent expected-PDF separation plates, ExportRasterizer `/op` CMYK/Plates consistency, and all 9 isolated mutation tests (QR-3: 3, QR-3A: 6) | External RIP validation pending; conflicting/non-page Forms, `pathDirty`, `2 Tr` with `OP && OPM==0`, and malformed/DeviceN spot definitions conservatively skipped/refused; H6 (QR-4), H12/M1–M4 (QR-5) remain open |
| QR-3B `phase7_7_integration_test` Resources-selection race | Fixed `MainWindow::onRenderFinished` preserving `Resources` selection when `selected_.empty()`; synchronized test readiness; 10/10 repeated runs + 48/48 local and fresh CTest | Broader GUI-thread mutex responsiveness (H10) and M12–M17/M20 remain open for QR-7 |
| QR-4 / QR-4A Print rendering intent & visibility (H6) | Fixed and verified with explicit `RenderUsage::View`/`Print`, bounded `detectPrintVisibilityLimitations()`, fail-closed Print TIFF export (`render.unsupported_visibility`) & Print preflight (`unsupported-print-visibility` Error), usage-keyed caches, `View \| Print` UI control, and isolated mutation tests (50/50 local & fresh CTest) | MuPDF 1.28.7 does not evaluate `/D /OFF + /PrintState /ON`, `/D /AS /Event /Print`, or `/OCMD /VE` (detected and refused fail-closed in Print TIFF export & Print preflight); external RIP qualification pending |
| QR-5 / QR-5A TIFF export correctness & safety (H12, M1–M4) | Fixed and verified with odd-width 1-bit blank-plate polarity, Gray 1-bit support, `FILLORDER_MSB2LSB` (1) G4, deterministic `CancelCheckDevice` FullPage cancel, plan-bound `acknowledgedTechnicalFoldKey` across planner/backend/UI, app Scenarios A–C, 7 isolated mutation tests, and 51/51 local & fresh CTest | External RIP/CTP hardware validation and real `>4 GiB` BigTIFF decoding remain outside automated offscreen coverage; QR-6 (`H7`, `H11`, `M10`, `M11`, `M18`, `M19`) and QR-7 (`H10`, `M12–M17`, `M20`) remain open |
| OE-5B / OE-5B-R1 / OE-5B-R2 capability-specific CMYK & integrated overprint | Fixed, verified, and owner-accepted (`50934bf`; `Oe5aProcessor` `/op`+`/OP` tracking, `BT..ET` coalescing, `b*` shared-`OPM` non-masking verification, 5/5 mutations, 41/41 JPX, 55/55 local & fresh CTest) | `OPM: Preserve` preserves `OPM=0` when user does not select `OPM 1`; unsupported spot/DeviceN/Form/Pattern/Type 3/ambiguous restrictions remain; QR-6 requires separate authorization |
| QR-1D repeated async start | Claim before thread creation; serialized lifecycle | Callers must still own the job through callbacks and not destroy/join it from its own worker. OS thread-launch failure is rethrown after resetting the claim; callers must handle it |
| QR-1D partial thread creation | Join all successfully started compositor workers before failure return | Failure injection models resource exhaustion; no OS resource-exhaustion experiment |
| Rendering drift | All 23 approved goldens and immutable SHA gate | No intentional render changes authorized |
| Shared machine RAM / build collision | One Release build at a time, generated pools compile 4/link 1 | Tool wrapper timeout is not proof that Ninja stopped |
| Remaining press correctness | H1–H6/H12 and later findings remain open | NO-GO for public print qualification; QR-2+ requires owner approval |
| Protected state | Dedicated branch/worktree/build; no dependency edits | No QA2 rebuild, merge, push, tag, package or release |
