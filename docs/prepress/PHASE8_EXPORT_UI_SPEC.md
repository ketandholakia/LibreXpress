# Phase 8 TIFF export UI — implemented scope and qualification matrix

This specification describes the implementation in `ExportForPrintDialog` and classifies the
requested Phase 8.4A checks. Status is about evidence, not presumed correctness:

- **Implemented and verified**: implementation present and directly exercised by recorded evidence.
- **Implemented but unverified**: control/behavior is present; this qualification did not exercise it.
- **Partially implemented**: some of the requested behavior exists, but an important requested
  condition or evidence is missing.
- **Deferred**: intentionally unavailable or awaiting later authorized work.
- **Not implemented**: absent from this TIFF UI.
- **Not applicable**: outside the TIFF-only Phase 8.4 scope.

## UI controls and capability boundaries

| Requirement | Implementation / evidence | Status |
|---|---|---|
| Native TIFF-only print export action and modeless dialog | File action plus `ExportForPrintDialog`; smoke test verifies action and modeless behavior | Implemented and verified |
| Original PDF selection | Shown by default; inspected through the controller | Implemented and verified |
| Accepted After preview and revision | Offered only if a valid accepted preview was supplied at dialog creation; preview lifecycle not exercised interactively | Partially implemented |
| Current page, all pages, parsed range | Controls and core planner range parsing exist; dialog uses the current-page index captured on opening; full UI validation matrix not run | Partially implemented |
| Effective Media/Crop/Trim/Bleed/Art box | Choices drive the core plan; fallback/warning display comes from planner/inspection; not all boxes exercised through GUI | Implemented but unverified |
| Physical and raster dimensions | Summary formats planned mm and pixel dimensions; actual GUI geometry review not performed | Implemented but unverified |
| DPI presets and custom DPI | Custom integer field, range 36–9600; no named DPI preset menu; planner refuses unsafe requests without lowering DPI | Partially implemented |
| Composite CMYK, RGB, grayscale | Three choices present; CMYK is preservation policy, RGB is direct render, not soft proof; gray mode present | Implemented but unverified (low-resolution gray export test only) |
| Process/spot/technical ink selection | Inventory table, select-all/none/process/spots and visible-viewer copy controls; code maps spot/technical identities from inspection | Implemented but unverified |
| 8-bit and 1-bit output | 8-bit and “1-bit Threshold — Not Screened”; only separation mode exposes depth | Implemented but unverified |
| Threshold | Percent field (1–100); coverage at/above threshold becomes ink pixel | Implemented but unverified |
| Positive/negative and photometric | Both polarity control and TIFF photometric choices are present; corresponding inverse behavior not tested in this UI qualification | Implemented but unverified |
| Horizontal/vertical mirroring | Both options wired to planner/backend; not exercised through actual GUI in this qualification | Implemented but unverified |
| Compression choices | Capability-filtered LZW/None/Deflate/PackBits for 8-bit; CCITT G4/None/LZW/PackBits for 1-bit. Runtime codec availability checked; codec-by-codec UI export not run | Implemented but unverified |
| Classic TIFF and BigTIFF | Auto, Classic, BigTIFF choices present; >4 GiB offsets and interoperability are explicitly unqualified | Implemented but unverified |
| Destination and naming | Folder chooser and base name; plan lists filenames and rejects existing destinations; actual dialog collision behavior not independently exercised | Implemented but unverified |
| Missing-ink policy | Blank absent pages or skip absent plates/pages; present-zero is not classed as absent | Implemented but unverified |
| Resource estimates/refusal | Planner summary shows memory/disk estimate, dimensions, warnings/errors and disables invalid plan submission; estimate has source-copy caveat | Implemented but unverified |
| Unsupported-content warnings | Inspection/backend warnings and planner issues are appended to the summary | Implemented but unverified |
| EPS/PostScript options | No selectable EPS/PS mode in this dialog | Deferred |
| 16-bit, screening, ICC destination conversion/embedding, RGB soft proof | Not exposed; limitations stated in UI/docs | Deferred |
| Separate DPI preset buttons/menu | No preset DPI list; custom DPI spin box only | Not implemented |

## Lifecycle, settings, and safety

| Requirement | Evidence / gap | Status |
|---|---|---|
| Immutable source snapshot and production controller/job/backend | Dialog integration test inspects a PDF and exports grayscale TIFF | Implemented and verified |
| Progress and cancellation | Integration test cancels a second production job and checks no final TIFF; direct interactive cancellation timing not measured | Partially implemented |
| Main window usable while dialog open | Smoke test verifies modeless dialog and enabled main window | Implemented and verified |
| Open another PDF/change page/refresh preview/change proof while open | Filename/current-page label states captured scope; generation guard invalidates an old inspection and blocks submit; stale-submit test passed. Other lifecycle permutations not run interactively | Partially implemented |
| Before/After switching | Source combo re-inspects chosen source; accepted preview creation/refresh lifecycle not tested | Partially implemented |
| Close/reopen and second export | Not covered beyond one dialog integration flow | Implemented but unverified |
| Shutdown during planning/render/verify/publication | Main-window destructor joins worker; dialog close requests cancellation; no phase-specific shutdown test | Implemented but unverified |
| Old planning result after newer request / changed generation | Request IDs discard stale request completions; generation guard rejects a changed-document inspection and blocks stale submission; stale-submit test passed. Overlapping requests are disallowed by UI | Implemented and verified (controller test) |
| Exactly one terminal result/rollback failure readability | Core job tests cover transaction paths; UI result rendering exists; no Phase 8.4 GUI error/rollback injection evidence | Partially implemented |
| Preset built-in/user Save/Load/Rename/Delete/Default | User presets can be saved, loaded, deleted, imported/exported; no built-in preset catalog, rename is not an operation (save under another name), and no explicit default-restore control | Partially implemented |
| Preset schema, invalid/unknown/unsupported/obsolete JSON, duplicate names | Import checks schema version and required object; values are applied only when recognized. Invalid import warns. Unknown fields are ignored. Duplicate names overwrite by QSettings key. Not all recovery branches tested | Partially implemented |
| Preset persistence after restart | QSettings path exists; integration test only restores an injected preset in one process | Implemented but unverified |
| Options-only preset data | Preset JSON excludes source, page range, path, generation, preview revision, and ink handles | Implemented and verified by code review |

## Ink identity and presence semantics

| Requirement | Evidence / gap | Status |
|---|---|---|
| Declared inks retained separately by exact identity | Existing `ExportInk` inventory/planner/backend uses exact ink identity; Phase 8.3 tests cover core separations | Implemented and verified at core level |
| Zero preliminary reading is not called confirmed empty | UI says “preview measured 0 (not authoritative)” and tooltip says reduced-resolution inventory is not proof | Implemented and verified by code review |
| Declared-zero versus genuinely absent policy | Planner uses declared per-page ink presence; absent policy applies only to `Absent`; not driven by preview `PresentZeroCoverage` | Implemented and verified at core level |
| Thin technical lines, small spots, white art, varnish | Requested edge-case UI/application matrix not run for 8.4A | Implemented but unverified |
| Manifest evidence semantics | Versioned manifest records source, per-page presence, output hashes and policy; limitation states `PresentZeroCoverage` is preliminary reduced-resolution measurement. Core separation suite passed; no app-generated manifest independently checked | Implemented and verified at core test level |
| No synthetic blank for nonzero export-resolution plates | Backend exports rendered bands and blanking is driven by absent declarations; edge fixture qualification requested by user not performed | Partially implemented |

## Application export and independent verification matrix

The Phase 8.4B replacement build passed CTest and the backend/golden gates, but the 22-case matrix
was **not executed** through the real interactive Qt application. The app was launched with a
representative PDF during staged startup verification, but no export was submitted. Existing core
test coverage is intentionally not represented as application evidence. See
`PHASE8_4B_DEPLOYMENT_REPORT.md` for the package identity, test evidence, and remaining gaps.

| # | Scenario | Current 8.4A evidence | Status |
|---:|---|---|---|
| 1 | Composite CMYK, 300 DPI, LZW | Core composite tests exist; not interactively exported here | Implemented but unverified |
| 2 | Composite RGB, 600 DPI | Not run through app | Implemented but unverified |
| 3 | Composite grayscale | `export_dialog_test` runs production grayscale TIFF at low resolution; requested settings not exact | Partially implemented |
| 4 | Four process plates | Core separation tests exist; not app UI route | Implemented but unverified |
| 5 | Selected spot plates | Core separation tests exist; not app UI route | Implemented but unverified |
| 6 | White, varnish, technical plates | No full app matrix; special edge content unverified | Partially implemented |
| 7 | 8-bit positive separation | Backend supports it; app-generated output not independently decoded | Implemented but unverified |
| 8 | 8-bit negative separation | Not app verified | Implemented but unverified |
| 9 | 1-bit threshold + CCITT G4 | Runtime availability queried; not app verified in this qualification | Implemented but unverified |
| 10 | Horizontal mirror | Not app verified | Implemented but unverified |
| 11 | Vertical mirror | Not app verified | Implemented but unverified |
| 12 | Both mirrors | Not app verified | Implemented but unverified |
| 13 | Multi-page composite TIFF | Not app verified | Implemented but unverified |
| 14 | Multi-page TIFF per ink | Not app verified | Implemented but unverified |
| 15 | Mixed page sizes | Planner handles page geometry; not app verified | Implemented but unverified |
| 16 | Explicit page range | Planner parses ranges; not UI app matrix | Implemented but unverified |
| 17 | BleedBox | UI/planner support; not app verified | Implemented but unverified |
| 18 | Accepted After preview | UI accepts supplied source; not end-to-end verified | Partially implemented |
| 19 | Existing destination collision | UI checks and transaction reserves names; not app-injected | Implemented but unverified |
| 20 | Unsupported high-resolution request | Planner refuses unsafe/over-budget request; not UI refusal screenshot verified | Implemented but unverified |
| 21 | Cancellation | Production integration test cancels and checks no final TIFF | Implemented and verified (test route) |
| 22 | Controlled failure and cleanup | Core job test exists; no UI-controlled backend failure run | Partially implemented |

No new application-generated file was independently read back for pixel dimensions, resolution,
channel order, bit depth, photometric interpretation, compression, orientation, transforms, threshold
samples, registration, page order, manifest, or hashes. Existing Phase 8.3 independent decoder
evidence remains useful core-level evidence only.

## Desktop, deployment, and fresh checkout

| Requirement | Result | Status |
|---|---|---|
| Screenshots of settings/selection/threshold/mirror/warning/progress/success/failure, Light and Dark | Not captured on a real desktop; offscreen screenshot is not substituted | Deferred |
| Keyboard, tab order, accessible names/focus, long strings, resize, small display | Partial widget names exist; real interaction review not performed | Implemented but unverified |
| 100/125/150/200% DPI | Not performed | Deferred |
| Package scripts, dependency and licensing audit | Candidate created; file list/dependencies inspected; strict byte scan found build-machine paths in the executable and README, so candidate quarantined | Partially implemented |
| Staged isolated launch/export/preset persistence | Isolated process launched against a PDF with minimal PATH, but offscreen close was not graceful; no TIFF export or preset persistence run | Partially implemented |
| Another Windows PC/clean-PC | Not performed for this candidate; prior clean-PC report is an older artifact | Deferred |
| Fresh checkout from final Phase 8.4 code commit | Detached clean worktree at `0dde4347cee3def5c1ec9b7854bfdf06f05a96a5` configured and built all 221 steps; CTest 31/31 and golden 23/23 passed. Later changes are documentation-only | Implemented and verified |
| Full CTest and golden checksum | 31/31 pass; direct golden test 23/23; checksum unchanged | Implemented and verified |
| BigTIFF >4 GiB and external RIP/CorelDRAW | Not qualified | Deferred |
| Phase 8.5 / EPS/PS | Explicitly out of scope | Not applicable |
