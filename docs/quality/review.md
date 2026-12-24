# LibreXpress code review

Reviewed: 14 Dec 2026, from `pdffix_objectedit.zip` (unpacked to `librexpress/src/`).
Scope: `core/` (≈22k lines), `core/export/` and `app/` (≈14k lines), read against README, DEVSETUP, ROADMAP and the phase reports in `docs/`.
Method: read-only review. Nothing in your source was changed. **Not built or run** (the build needs MuPDF 1.28.7 static libs, Qt 6.8 MSVC and the pinned libtiff, which aren't available here). Every finding below was re-read against the code; the top ones were checked twice. Line numbers are approximate to ±3 lines.

## Verdict

The newer code is very good. The OE-3/OE-3A colour replacement, the Phase 7 image inspection and the Phase 8 TIFF export are careful, defensive and well matched to their docs: `fz_try` frames hold only plain data, every error path drops what it opened, outputs go through a staged, verified, no-replace `OutputTransaction`, and the SHA-256, TIFF tags and overflow guards are correct.

The risk sits in two places:

1. **Older write paths** (Fixups, Bleed, Text to outlines). They predate `OutputTransaction` and have real output-correctness bugs, including one fix-up that reports success while changing nothing on press.
2. **Hostile-PDF limits and the shared engine.** A single crafted PDF can crash the app (unbounded recursion) or hang it (exponential walks). One stateful `PdfSeparationEngine` shared by the GUI thread and every worker causes most of the app-layer bugs and freezes.

## Fix these first

| # | Finding | Why first |
|---|---|---|
| C1 | Stack-overflow crash on a self-referencing `/BM` array | One hostile file kills the app on open |
| H1 | Black-text overprint fix-up never sets `/OPM 1` | Reports "fixed and verified" but press output is unchanged |
| H2 | Fix-ups insert `q … Q` inside a path object, dropping clips | Silent PDF corruption |
| H5 | Text to outlines can overwrite the source PDF | Data loss |
| H6 | Plates, scanner and TIFF export render with "View" intent | Non-printing annotations end up on plates and in print TIFFs |
| H8 | Destructor never joins the all-pages preflight worker | Use-after-free on close |
| H9 | Hover ink readout reads the wrong raster after an all-pages check | Wrong ink % / TAC in a measurement tool |
| H12 | Blank 1-bit plates ignore Negative polarity | Wrong plates in a default export mode |

---

## Critical

### C1. Unbounded recursion on a self-referencing `/BM` array
`core/PageGeometry.cpp:167-177` (`nonNormalBlend`), reached from every page render (`MainWindow.cpp:~1417`) and every preflight page (`Preflight.cpp:779, 842`).
- **What:** it recurses into every array element. `pdf_array_get` returns an indirect reference and `pdf_is_array` resolves it, so `5 0 obj [5 0 R] endobj` used as an ExtGState `/BM` recurses forever.
- **Why it matters:** a stack overflow can't be caught by `fz_try`; the process dies. Any PDF a customer sends can do this.
- **Fix:** `/BM` is a name or a flat array of names. Loop the array once and test each element with `pdf_is_name`; don't recurse.

## High

### H1. Black-text overprint sets OP/op but never OPM 1, so it does nothing
`core/Fixups.cpp:682-689` (gsOn), used at `564-586`.
- **What:** gsOn writes only `/OP true /op true`. The target is DeviceCMYK 0/0/0/100 text. With OPM 0 (the default), overprinting DeviceCMYK still paints all four components, so the zero C/M/Y still knock out. Your own `docs/prepress/INK_OVERPRINT_DECISION_MATRIX.md:17` says this.
- **Why it matters:** output renders and prints exactly as before, `overprintPlatesIntact` passes (nothing changed), and preflight's finding disappears because it only reads the op flag (`ObjectScanner.cpp:543`). The report says fixed; the RIP output still knocks out.
- **Fix:** add `/OPM 1` to gsOn, track the current OPM and restore it in the gsOff variants (OP × op × OPM = 8 dicts). Make the scanner and preflight require OPM 1 for "black text overprints".

### H2. Fix-ups put `q … w/gs … Q` inside a path object, losing a pending clip
`core/Fixups.cpp:615-639` (paint).
- **What:** MuPDF's buffer processor emits `m/l/c/re` and `W` as they arrive, so output becomes `x y m … W q 0.3 w S Q`. Operators between path construction and the paint operator are illegal (ISO 32000 §8.2, Fig. 9), and the clip requested by `W` is applied inside `q` and thrown away at `Q`. Everything after it loses the clip.
- **Why it matters:** hairline verification only re-measures widths, so the lost clip isn't caught. Dielines hit the same path through gs.
- **Fix:** buffer the path operators in the filter and emit `q <w|gs> <path> [W|W*] <paint> Q` at the paint operator. When a clip is pending, set `w` before the path and restore it after instead of wrapping, or decline the object.

### H3. Overprint state isn't inherited into Form XObjects
`core/Fixups.cpp:437-446, 654-660`.
- **What:** each Form recursion starts a new filter with overprint assumed false. Inside a form that inherits op=true, `afterText` "restores" with `gsOff[0]` (OP false, op false).
- **Why it matters:** every later object in that form now knocks out. If those objects sit under black, `overprintPlatesIntact` (`158-173`) accepts the change.
- **Fix:** never restore to an assumed state. Wrap each show in its own `q/Q`, or mark the state "unknown" at form entry and skip text there.

### H4. Bleed joins `/Contents` array streams with no separator
`core/Bleed.cpp:408-424` (allContents).
- **What:** a stream ending `Q` followed by one starting `q` becomes `Qq`; `ET`+`BT` becomes `ETBT`. Streams may legally end without whitespace (§7.8.2); MuPDF pads when it reads them itself.
- **Why it matters:** unknown operators in the output Form; a balanced `Qq` can even render the same, so the plate check may not catch it. Contents arrays are common after Acrobat edits or stamps.
- **Fix:** append `'\n'` after each piece.

### H5. Text to outlines writes straight to the destination and can overwrite the source
`core/TextOutline.cpp:276-279, 303-313`; `app/MainWindow.cpp:3640-3646`.
- **What:** `pdf_save_document` writes directly to `outPath`. The only guards are `inPath == outPath` (exact string) in core and a case-sensitive `absoluteFilePath` compare in the UI. On Windows `a.pdf` vs `A.PDF`, UNC vs mapped drive, 8.3 names or hard links all pass, and the save dialog's overwrite prompt lets MuPDF truncate the file it is still reading. A failure mid-write destroys an existing file. Pages that fail the plate comparison are still published and the call returns true.
- **Fix:** route through `OutputTransaction` like `saveVerifiedReplacement` (stage, verify, no-replace publish, `FileStat::sameFile` source check). Use `DontConfirmOverwrite` + "must not exist" in the dialog as the other save paths do. Refuse to publish, or ask, when any page failed verification.

### H6. Rendering uses MuPDF's "View" intent, not "Print"
`core/PdfSeparationEngine.cpp:443, 682`; `core/ObjectScanner.cpp:1041`; `core/export/ExportRasterizer.cpp:555, 820`.
- **What:** `fz_run_page` runs PDF pages with usage "View". Annotations without the Print flag (comments, review notes, many widgets) are drawn, and optional content follows the View state rather than Print.
- **Why it matters:** the separations, coverage, TAC, object list and **the exported print TIFFs** can contain content that should never print, and can miss print-only layers. For an export aimed at CTP/RIPs this is a press-output error.
- **Fix:** use `pdf_run_page_with_usage(ctx, page, dev, ctm, "Print", cookie)` in all five places (scanner too, so object ids stay aligned). Consider a View/Print toggle in the viewer, but export should always be Print.

### H7. Hostile-PDF resource limits: exponential walks, unbounded rasters, unbounded point budget
- `core/PageGeometry.cpp:179-213` (scanTransparency): depth limit 8 but no visited set. A form listing itself k times costs ≈k⁸ calls, run while holding the engine mutex, so render, preflight and hover all hang. **Fix:** visited set of form object numbers + a global budget (as `sampleResourcesSafe` in `ObjectScanner.cpp:935` already does).
- `core/PdfSeparationEngine.cpp:428-436` (extractPage): width clamped to 4096 px but height follows aspect ratio. A 50×5000 pt label gives 4096×409,600 px; with 5+ planes that's over 8 GB, copied up to 3×. NaN page sizes pass the `<= 1.f` check; `std::lround` overflows 32-bit `long` on MSVC. Preflight's 600 px reverse-text raster (`Preflight.cpp:856`) has the same gap. **Fix:** reject non-finite bounds, fit to a maximum pixel area (e.g. 64 MP) by lowering zoom.
- `core/ObjectScanner.cpp:59, 349`: the 20,000-point budget is per path; with 250,000 objects per page that's ≈5×10⁹ points from a ~2 MB file repeating one heavy form. **Fix:** a per-page point budget (2–5 M), then bounds only.
- `core/Preflight.cpp:665-722, 250-278, 371-373`: O(n² log n) bleed-edge check and O(n²) de-duplication over up to 250,000 objects, with cancellation only checked between pages. **Fix:** sort spans once per edge and sweep; use sets/maps; pass the cancel token into `runPreflightImpl`.

### H8. Destructor never joins the "Check all pages" worker
`app/MainWindow.cpp:195-213` with `2700-2737`.
- **What:** `~MainWindow` waits on five watchers but not `docWatcher_`, and never sets `docCancel_`. The worker holds raw pointers to `engine_` and `docCancel_`. Pressing Cancel hides the progress dialog and re-enables the window while the worker finishes its page, so the user can close the app mid-job.
- **Why it matters:** use-after-free crash on close.
- **Fix:** `docCancel_ = true; docWatcher_.waitForFinished();` in the destructor before `engine_` is destroyed. Post progress through a GUI-thread QObject rather than reading a `QPointer` from the worker.

### H9. Hover ink readout reads the wrong raster after an all-pages check
`core/Preflight.cpp:856` → `core/PdfSeparationEngine.cpp:804-818`; `app/MainWindow.cpp:1797-1805, 2740`.
- **What:** preflightDocument calls `engine.extractPage(i, 600, …)` on the shared engine, which replaces the cached `baseRaster_` that `sampleInk()` reads. `sampleInk` matches the cache by page index only.
- **Why it matters:** after a document check, hover samples a 600 px raster with display-resolution coordinates: wrong C/M/Y/K % and TAC at the wrong position. Single-page labels always hit this.
- **Fix:** add a "don't cache" flag to extractPage (or run preflight on its own engine), and make `sampleInk` check the raster width matches.

### H10. The GUI thread blocks on the engine mutex
`app/ImageInventoryController.cpp:110, 119`; `app/MainWindow.cpp:872-878, 1379-1380, 3826-3827, 1776-1805`; `core/PdfSeparationEngine.h:90-92`.
- **What:** page change, open and Before/After start a render and then call `startImageScan()`, which calls `engine_->pageCount()` on the GUI thread. That waits for the render worker, which holds the engine mutex for the whole page. Hover (`sampleInk`) also waits behind the image-inventory worker, which `busy_` doesn't cover. `cancelAndWait()` runs on the GUI thread on every page step. No `fz_cookie` is passed, so a slow page can't be aborted.
- **Why it matters:** the async render design is defeated; the UI stutters on every page change and freezes during whole-document scans.
- **Fix:** keep page count as an atomic set at load (or pass `pageCount_`), keep the raster cache behind its own lock or as an immutable `shared_ptr` snapshot, cancel-and-ignore instead of cancel-and-wait (request ids already reject stale results), and pass an `fz_cookie` whose `abort` is set from the cancellation token.

### H11. Unembedded-font check silently misses fonts
`core/PageGeometry.cpp:71, 149, 161` → `core/Preflight.cpp:623-639`.
- **What:** `collectFonts` stops at form depth 3, 64 forms and 96 fonts without saying so, and never walks Pattern resources, annotation appearances or Type 3 glyph resources.
- **Why it matters:** placed/imposed PDFs nest deeper than 3. An unembedded font there gives a clean result on an Error-severity rule, a false pass.
- **Fix:** walk all reachable resources with a visited set; when a cap is hit, set a `fontsIncomplete` flag and emit a Warning.

### H12. Blank 1-bit plates ignore Negative polarity
`core/export/TiffExportBackend.cpp:536` (writeBlankPage).
- **What:** the 1-bit blank path uses `storedBitForInk(false, photo)` and never applies polarity. The 8-bit blank path (533) and the 1-bit rendered path (610) do.
- **Why it matters:** `WriteBlankPlates` is the default missing-ink policy, and Negative + 1-bit is allowed. Multi-page negative plate files get pages with the wrong polarity. `verifyFile` can't catch it because it compares against the rows handed to the writer.
- **Fix:** `const bool ink = outputCoverageIsInk(outputCoverageFor(0, polarity), threshold); byte = storedBitForInk(ink, photo) ? 0xFF : 0x00;` and add a Negative × 1-bit × blank test.

## Medium

| ID | Where | Problem | Fix |
|---|---|---|---|
| M1 | `core/export/TiffExportBackend.cpp:163` (+28-29, `ExportValidation.cpp:78-80`) | Gray + 1-bit is accepted by validation, capability check and planner, but the backend always writes 8-bit: G4 fails in `begin()`, LZW/None fail `verifyFile`. Planner sizing and BigTIFF choice are off 8×. User guide advertises it. | Implement threshold + pack for composite Gray, or reject Gray+Bits1 in validation. |
| M2 | `core/export/TiffWriter.cpp:191` (possible) | G4 strips tagged FillOrder 2 (LSB-first). Not baseline-required; many RIP/CTP front-ends ignore it. The 8.3 report's two explanations contradict each other. | Use FillOrder 1 (libtiff's standard MSB-first T.6). Verify with tiffinfo -D / ImageMagick / a RIP. Consider MinIsWhite as G4 default. |
| M3 | `core/export/ExportRasterizer.cpp:926` | Automatic picks FullPage (single band) under 4 GiB, and the token is only polled between bands, so Cancel can stall for minutes at 2400 dpi; shutdown blocks in `~ExportJob`. Doc promises ≈0.3 s. | Set `fz_cookie.abort` from the token, or cap band height. |
| M4 | `core/export/ExportRasterizer.cpp:~1190-1202, ~1340` | The colorant definition scan only runs for Plates. In composite modes a technical ink declared in a pattern/Type 3/soft mask/annotation is folded into CMYK without warning, breaking decision D8. | Run the scan in composite modes; warn or refuse when a technical ink would fold. |
| M5 | `core/Fixups.cpp:665-670` | Stroke `G`, `RG`, `SC_pattern`, `SC_shade` aren't hooked, so after `/Die CS 1 SC` a later `0 G` stroke is still treated as a dieline and overprinted. | Hook those ops to clear `dieStroke`; same for fill pattern/shade. |
| M6 | `core/Fixups.cpp:476-481, 564-586` | Preview counts black text via the scanner (any DeviceCMYK fill), apply only recognises `k`; gsOn also sets stroke `/OP`, changing modes 2/6 stroke overprint unasked. | Detect DeviceCMYK 4-comp fills in `fillColor`; touch only `/op`. |
| M7 | `core/Bleed.cpp:529-542` | ExtendEdges fills four strips but never the corner squares; no rule checks corners. White notches at trim corners. | Fill corners from the corner colour when edges agree, else skip the page. |
| M8 | `core/Fixups.cpp:696-711` | Spot mapping renames the colorant but keeps the source alternate. If the destination ink exists with another definition, the file has two conflicting definitions for one name; `compareMappedPlates` compares by name, so it passes. | Reuse the existing destination colour space object. |
| M9 | `core/ColorReplace.cpp:50` (possible) | Legacy convert-all-spots matches `/All` and `/None`: registration marks leave the spot plates and `/None` paints become visible. | Exclude `/All`, `/None` and DeviceN containing them. |
| M10 | `core/ObjectScanner.cpp:541, 627`; `core/Fixups.cpp:618-621` | Stroke width uses `fz_matrix_expansion` (geometric mean). With CTM `[0.05 0 0 20]` a 0.5 pt stroke reports 0.5 pt but prints 0.025 pt: hairlines missed by preflight and by the fix-up. | Smallest singular value of the linear part (formula already in `ImageGeometry.cpp:154-155`). |
| M11 | `core/Preflight.cpp:152-159, 263-269` | TAC is only checked on vector object colours; images (the usual offenders), shadings and process-named DeviceN are never measured. A 380% photo passes. | Compute TAC from the composite separation raster with a minimum-area rule. |
| M12 | `app/ImageInventoryController.cpp:73` | A cache hit emits the cached result then cancels without a new request id, so the late cancelled result is accepted and replaces it. | `beginRequest({})` to stale the old job, or `cancelAndWait()`. |
| M13 | `app/MainWindow.cpp:2740-2753` | A cancelled all-pages check is shown (and exported) as a full "all pages" report. | Check `docCancel_`; discard or label "partial (k of N)". |
| M14 | `app/MainWindow.cpp:2830-2853, 1470-1486` | All-pages findings (run on the original) select object ids in the After view's object list; fix-ups change order and count, so wrong objects highlight. | Store document version with `docReports_`; refuse or switch to Before on mismatch. |
| M15 | `app/MainWindow.cpp:1301-1311` | A failed open closes the current document first; unless the old file reloads, the engine is empty while page count, objects and path still describe the old file. | Open into a temporary engine and swap on success. |
| M16 | `app/MainWindow.cpp:3313, 3344, 3191, 3227, 2490` | Preview fix-ups, Save fixed PDF, bleed plan/apply and page-box writing run on the GUI thread with no cancel ("Not responding" on large files). | Use the same QtConcurrent + watcher + cancel pattern as replacement save. |
| M17 | `app/MainWindow.cpp:3829-3857, 3773-3790` | `previewEngine_.closeDocument()` called without checking `busy_`; blocks the GUI until a render finishes. | Defer with the `finishPreviewSwap` busy/timer pattern. |
| M18 | `core/PreflightProfile.cpp:143-148, 161-164, 343-384` | Profile JSON accepts `nan`, `inf`, `1e999`; casting >FLT_MAX to float is UB; NaN `maxTacPercent` silently disables TAC; negative `minBleedPt` disables bleed checks; strtod is locale-dependent. | `std::from_chars`, require `isfinite`, per-field ranges, reject the profile on error. |
| M19 | `core/PageBoxes.cpp:19-24, 135` | Written boxes aren't checked against MediaBox/CropBox. "BleedBox = Trim + 3 mm" on a MediaBox = TrimBox file gives a non-conforming box and possibly a vague "did not re-read identically" error. | Validate against MediaBox; offer to enlarge it first. |
| M20 | `core/ObjectScanner.cpp:1116` (possible) | ICC is toggled off around each scan on the same context that renders plates; MuPDF caches colour spaces per context, so results may depend on call order. | Scan on its own context/document handle, or stop toggling. |

## Low

- `core/Fixups.cpp:1045-1051`, `core/Bleed.cpp:1016-1024`: check-then-rename; `std::filesystem::rename` on MSVC replaces an existing file, contradicting `Bleed.h:45` "never overwrites". Use `OutputTransaction`.
- `core/ColorReplace.cpp:405-407`, `Fixups.cpp:743-745`, `Bleed.cpp:566-568`: rewritten streams saved uncompressed; set `do_compress = 1` as `TextOutline.cpp:278` does.
- `core/TextOutline.cpp:164`: Form scan stops at depth 4 (and skips patterns, Type 3, annotations) but the page is still vectorised; header says forms are checked. Treat hitting the limit as Skipped.
- `core/TextOutline.h:25-26`: verification (diffLevel 96, ~1200 px) can miss a dropped word of 6 pt text.
- `core/Bleed.cpp:454`: `plan.pages[i]` indexed without size/page checks.
- `core/PdfSeparationEngine.cpp:663-666`: `std::clamp` with lo > hi (UB) and NaN region coordinates reaching `fz_run_page`.
- `core/PdfSeparationEngine.cpp:310-312`: all MuPDF document handlers registered; `pdf_open_document` would shrink the attack surface for a PDF-only tool.
- `core/PdfSeparationEngine.h:83` vs `.cpp:830`: header says TAC sums all channels, code sums CMYK; channel count silently capped at 32 (pages can have 4 + 64).
- `core/PageGeometry.cpp:105-106`: Separations named Cyan/Magenta/Yellow/Black listed as spots; spots only in shadings/patterns/images missed (Bleed compares these lists).
- `core/PlateCompositor.cpp:150-156`: a `std::thread` constructor throwing after others started calls `std::terminate`; also up to 8 threads per composite. Use a pool.
- `core/Cancellation.cpp:51-58`: a failed copy ends the job as Complete with zero pages.
- `core/SpotPlateCompare.cpp:45`: max-of-plates expectation gives false mismatches for overlapping overprinted spots.
- `core/CmykDisplay.cpp:48`: 83,521 `fz_convert_color` calls; reuse one `fz_find_color_converter`.
- `core/Preflight.cpp`: "could not be mask-checked" Info shown as Warning (shared code, 532-535); rich-black uses bbox height not text size (286); DeviceGray black text not flagged for overprint (50-54); white overprint checks fill only (410); `/None` listed as a spot (237-246); message ends "deg))" (519-520); non-finite bounds cast to int (91-98).
- `core/PreflightReport.cpp:33-41`: no CSV formula-injection guard (not exploitable yet, but Phase 12 messages may start with PDF names); add a UTF-8 BOM.
- `core/export/ExportManifest.cpp:9-33`: non-UTF-8 ink names (e.g. Latin-1 "Grün") make invalid JSON and go raw into the ASCII ImageDescription tag.
- `core/export/ExportRasterizer.cpp:1453`: MuPDF opens/saves the adjusted copy with plain paths, so deep destinations fail despite the planner saying long paths are supported.
- `core/export/ExportFileOps.cpp:57-72`: no `MOVEFILE_WRITE_THROUGH`; manifest created without `FlushFileBuffers`.
- `core/export/ExportJob.cpp:75-80`: two quick `start()` calls can assign to a joinable `std::thread` (terminate).
- `core/export/ExportOutputTransaction.cpp:121`: stale sweep doesn't recognise `.part.adjusted.pdf`, so crash leftovers stay forever.
- `core/export/TiffExportBackend.cpp:416-419, 455`: plate error path leaves writer close/delete to destructors (correct today, fragile).
- `core/export/*`: single-plate TIFFs carry the ink name only in ImageDescription; consider an option for Separated + InkSet 2 + InkNames.
- `app/MainWindow.cpp:225`: `inFocusMode() ? activePreset() : activePreset()`, both branches identical.
- `app/MainWindow.cpp:3297-3298`: bleed-preview engine and temp dir leak if the app exits with the dialog open.
- `app/MainWindow.cpp:2259-2280`: `requiredImageDetail` duplicates core logic from `preflightDocument`.
- `app/MainWindow.cpp:2905-2970`: PDF report export is UI-layer, single A4 page, truncates findings; default folder is `QDir::current()`.

## Where the docs and the code disagree

- README says fonts are checked "including forms on it"; only 3 levels / 64 forms are (H11).
- README v0.4 says 150 ppi; profiles use 300/300/600. README v0.6 still lists safety margins as unchecked; they are checked now.
- `Bleed.h:45` "never overwrites"; the code can (Low, check-then-rename).
- `TextOutline.h:80` "checked in Form XObjects too"; only to depth 4.
- `Fixups.cpp:560` comment says overprint applies to mode 0 only; code allows all even modes.
- `PdfSeparationEngine.h:83` TAC "all channels" vs CMYK only.
- `MainWindow.h:335` "the UI never calls it while busy"; hover and `pageCount()` do during inventory scans.
- DEVELOPER_UI_ARCHITECTURE says the inventory controller cancels and waits before every close; two close paths do so conditionally.
- PHASE8 export architecture: ≈0.3–0.4 s cancel latency (not true for FullPage, M3); `markWritten` "checks the expected size" but the job always passes 0 (`ExportJob.cpp:162`); D8 "technical inks never folded" holds only for Plates (M4).
- TIFF user guide offers grayscale 1-bit, which can't succeed (M1).
- The 8.3 report's FillOrder explanation contradicts itself (M2).
- `Preflight.cpp:311-312` comment still calls D2 pending/default-off.

The ROADMAP itself is honest: it already says Phase 8.4 acceptance is NO-GO pending real-app export, independent decoding and RIP qualification. Findings H6, H12, M1, M2 and M4 are exactly the kind of thing that qualification would surface, so they're worth fixing before that round.

## Design notes for the next phases

1. **Split the engine.** `PdfSeparationEngine` owns the document, the render cache, scanning and metadata behind one mutex, and raw engine pointers go into QtConcurrent lambdas. Before Phase 9/12 or any per-object editing, split it into a `DocumentSession` held by `shared_ptr` with a generation id, render/scan services that take a snapshot, and a separate raster cache readable without the document lock. This fixes H9, H10, M15, M17 at the root.
2. **One job runner in the app.** Replace `busy_`, `objectScanBusy_`, `detailBusy_`, `docBusy_`, `replaceBusy_`, `previewRunning_` and six `QFutureWatcher`s with one job abstraction carrying a generation token, a cancel token and progress, all joined in one place (fixes H8 by design).
3. **Carve up MainWindow (4,300 lines):** DocumentSession, PageRenderController, PreviewPipeline (generalised to an ordered list of edit operations with `QUndoStack`, so barcodes and per-object edits are just new operation types), SelectionModel. Move CMYK profile discovery (hard-coded Corel paths), rule compatibility, page-box mm maths and report PDF layout into `core/`.
4. **Move Fixups, Bleed and TextOutline onto `OutputTransaction`** and give them `CancellationToken`s. That one change closes H5 and two Low items, and makes them as safe as the OE-3 code.
5. **Strengthen verification with an independent oracle.** Several bugs (H1, H3, H12, M8) pass verification because it checks "unchanged" or "decoded == what we wrote", not "what we wrote is correct". Per-mode expected-value checks would catch them.
6. **Preflight for Phase 12 (PDF/X).** The rule set is closed: unknown rule keys are dropped (`PreflightProfile.cpp:364-365`), per-rule parameters are hard-coded in two if-chains, `version` is written but never read, `runPreflightImpl` is one ≈560-line function, and everything is per page. PDF/X needs a rule registry, a document-level context (OutputIntent/GTS_PDFX, Trapped, XMP, encryption, version, cross-page box consistency) and structured findings (measured value, threshold, colorant/font name, bbox) instead of message strings.
7. **Per-object editing.** `ReplaceRule` matches by colour value through MuPDF's colour-filter callback with no operator identity, which matches your own NO-GO in `OBJECT_EDITING_RESEARCH_CLOSURE.md`. Per-object edits will need an operator-addressed filter, not more rule flags.

## Checked and found sound

- MuPDF exception discipline across core: POD-only `fz_try` frames, `fz_var`, `fz_always` drops, correct nesting; shared lock functions across cloned contexts.
- ColorReplace / SpotTintReplacement (OE-3, OE-3A): bounded gs depth (64), resource depth (12 + budget), sample sizes; shared Forms not edited; staged, verified, no-replace publish with source identity check.
- ImageIdentityAdapter, ImageMetadataReader, ImageGeometry, ImageInventory: bounded parsing, overflow-safe sizes, correct SVD, sound cancellation and generation checks.
- Export: SHA-256 matches FIPS 180-4 (64-bit length, >4 GiB fine); CMYK TIFF tags (Photometric 5, InkSet 1), resolution, ICC tag 34675, PageNumber/SubFileType; every libtiff write checked; `CREATE_NEW` via `\\?\` wide paths with flush; 64-bit overflow guards and a sound classic/BigTIFF switch; pixel size `ceil(pt·dpi/72 − 1e-6)`.
- HTML report escaping is correct.
