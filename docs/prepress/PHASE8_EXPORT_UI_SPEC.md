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

Phase 8.4C adds a development-only Qt integration harness that opens fixtures in `MainWindow`,
triggers its registered `file.exportForPrint` action, drives the real modeless dialog/controller,
and uses the production TIFF backend. This is application-path evidence under Qt's offscreen
platform plugin, not desktop, accessibility, second-PC, or RIP qualification. Exact run output and
remaining qualifications are recorded in
`../../spikes/evidence/phase8_4c/APPLICATION_MATRIX_RERUN_FINAL.log` and
`../../spikes/evidence/phase8_4c/PHASE8_4C_APPLICATION_REPORT.md`.

| # | Scenario | Phase 8.4C application evidence | Status |
|---:|---|---|---|
| 1 | Composite CMYK, 300 DPI, LZW | App export; libtiff and independent Python decode; analytical cyan/white samples | Implemented and verified (offscreen app path) |
| 2 | Composite RGB, 600 DPI | App export; libtiff and independent Python decode | Implemented and verified (offscreen app path) |
| 3 | Composite grayscale | App export; libtiff and independent Python decode | Implemented and verified (offscreen app path) |
| 4 | Four process plates | App exports; all four decoded and ink metadata checked | Implemented and verified (offscreen app path) |
| 5 | Selected spot plates | App exports; selected-ink outputs decoded | Implemented and verified (offscreen app path) |
| 6 | White, varnish, technical plates | App exports; special-ink outputs decoded | Implemented and verified (offscreen app path) |
| 7 | 8-bit positive separation | App exports; TIFF tags and decoded data checked | Implemented and verified (offscreen app path) |
| 8 | 8-bit negative separation | App exports; TIFF tags and polarity samples checked | Implemented and verified (offscreen app path) |
| 9 | 1-bit threshold + CCITT G4 | Four app exports; libtiff plus independent MuPDF Group 4 decoding | Implemented and verified (offscreen app path) |
| 10 | Horizontal mirror | Four per-ink app outputs; analytical samples checked | Implemented and verified (offscreen app path) |
| 11 | Vertical mirror | Four per-ink app outputs; analytical samples checked | Implemented and verified (offscreen app path) |
| 12 | Both mirrors | Four per-ink app outputs; analytical samples checked | Implemented and verified (offscreen app path) |
| 13 | Multi-page composite TIFF | Four directories; dimensions/order/resolution and decoded samples checked | Implemented and verified (offscreen app path) |
| 14 | Multi-page TIFF per ink | Four multi-page files; directories and decoded samples checked | Implemented and verified (offscreen app path) |
| 15 | Mixed page sizes | Four distinct page geometries independently decoded | Implemented and verified (offscreen app path) |
| 16 | Explicit page range | Single expected page independently decoded | Implemented and verified (offscreen app path) |
| 17 | BleedBox | App export; expected geometry and decoded data checked | Implemented and verified (offscreen app path) |
| 18 | Accepted After preview | Actual accepted-preview source selected and exported through dialog | Implemented and verified (offscreen app path) |
| 19 | Existing destination collision | Owned sentinel preserved byte-for-byte; submit refused | Implemented and verified (offscreen app path) |
| 20 | Unsupported high-resolution request | Unsafe request refused; no output published | Implemented and verified (offscreen app path) |
| 21 | Cancellation | Cancellation reached terminal state; no partial TIFF or extra job | Implemented and verified (offscreen app path) |
| 22 | Controlled failure and cleanup | Injected reservation failure; no partial publication and cleanup verified | Implemented and verified (offscreen app path) |

The final run decoded 45 TIFF files with libtiff; 41 also decoded through the independent Python
decoder and four Group 4 files through MuPDF. It checked dimensions, resolution, channels, bit depth,
photometric interpretation, compression, orientation, nonzero data, analytical samples, multipage
structure, and the listed lifecycle/failure cases. This test harness does not independently decode
Group 4 with a second independent implementation: MuPDF is a separate library from libtiff, while
the pure-Python Group 4 decoder remains reserved for the supervised owner procedure.

## Desktop, deployment, and fresh checkout

| Requirement | Result | Status |
|---|---|---|
| Screenshots of settings/selection/threshold/mirror/warning/progress/success/failure, Light and Dark | Not captured on a real desktop; offscreen screenshot is not substituted | Deferred |
| Keyboard, tab order, accessible names/focus, long strings, resize, small display | Partial widget names exist; real interaction review not performed | Implemented but unverified |
| 100/125/150/200% DPI | Not performed | Deferred |
| Package scripts, dependency and licensing audit | Candidate created; file list/dependencies inspected; strict byte scan found build-machine paths in the executable and README, so candidate quarantined | Partially implemented |
| Staged isolated launch/export/preset persistence | Isolated process launched against a PDF with minimal PATH, but offscreen close was not graceful; no TIFF export or preset persistence run | Partially implemented |
| Another Windows PC/clean-PC | Not performed for this candidate; prior clean-PC report is an older artifact | Deferred |
| Fresh checkout from final Phase 8.4 code commit | Detached checkout at `d2bcf1d53f80d46e2467ebe49e0ebaeffd3d7974` with candidate CMake/test changes applied; Release build 225/225 and CTest 32/32 passed | Implemented and verified (candidate source) |
| Full CTest and golden checksum | Fresh-checkout CTest 32/32 passed, including app integration and 23-case render golden test; see Phase 8.4C report | Implemented and verified |
| BigTIFF >4 GiB and external RIP/CorelDRAW | Not qualified | Deferred |
| Phase 8.5 / EPS/PS | Explicitly out of scope | Not applicable |
