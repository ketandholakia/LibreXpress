# Phase 8 — Professional Print Export (EPS, PostScript, TIFF): Feasibility and Plan

Status: **Revision 5 - TIFF implementation present; Phase 8.4B deployment remediation completed but acceptance remains open (NO-GO).** Written 2026-12-10, updated 2026-12-12 on branch
`phase8-print-export` (worktree `D:\ketan\github\pdffix_export`), created from verified main
`60862ce5d03df3cbc061fe5349f06e6e8db1b055`.

This plan follows the conventions of `PHASE7_IMAGE_INSPECTION_PLAN.md`: facts checked against the
code or the installed MuPDF source are marked **[V]** (verified); facts from general knowledge that
the Stage 8.0 spikes must confirm are marked **[T]** (to test). Nothing marked [T] may be relied on
in production code until an evidence file under `spikes/evidence/phase8/` confirms it.

> **Phase numbering.** The post-modernization roadmap on main names Phase 8 "barcode inspection"
> (`PHASE7_IMAGE_INSPECTION_PLAN.md` §0, §4). This plan proposes making Phase 8 "Print Export" and
> moving barcode inspection to Phase 9. That is decision **D1** (§19); until it is approved the
> number is provisional. The older untracked `DEVELOPMENT_PLAN.md` in the `pdffix_desktop` worktree
> uses a third numbering ("Phase 8 – v0.16: Compliance, automation, transparency"); it is not
> changed by this plan. The unfinished barcode work on branch `phase5-images-barcodes`
> (worktree `pdffix_desktop`) is untouched.

---

## Revision 2 (2026-12-10): owner decisions and mandatory amendments

The owner reviewed revision 1 and answered D1-D12 (§19). Stage 8.0 feasibility spikes were then authorized;
Phase 8.1 is **not** authorized until `PHASE8_0_FEASIBILITY_REPORT.md` is approved. Where this section and
the original text below disagree, **this section wins**; later sections have been corrected where a conflict was
found, and the numbers in brackets are the 20 mandatory amendments (A1-A20).

### Decisions as answered
D1 approved (Print Export = Phase 8, Barcode Inspection = Phase 9). D2 approved (static libtiff). D3 conditional
(Ghostscript only as an isolated subprocess; bundling needs feasibility, interoperability and licensing checks).
D4: never overwrite existing files in v1. D5: plate TIFF default is ink-is-dark; both photometric interpretations
supported and tested independently. D6: antialiasing ON by default for composites; separations get an explicit
setting; nothing may claim that AA-off equals calibrated RIP output. D7: direct colour-managed RGB by default,
RGB proof is a separate explicit mode. D8: selected spot inks can be folded into composite CMYK; technical inks
are controlled individually; original spot names are preserved. D9: Raster EPS / Raster PostScript approved as
explicitly labelled optional fallbacks, never a silent substitute for vector output. D10: ICC embedding only when
the colour interpretation and redistribution terms are verified. D11: LZW default for 8-bit TIFF, CCITT G4 default
for compatible 1-bit output. D12: test CorelDRAW (if available), Ghostscript read-back and the owner's RIP (if
available); anything not testable is recorded as **pending**.

### Amendments
1. **1-bit TIFF (A1).** Spec: PhotometricInterpretation 0 (WhiteIsZero) or 1 (BlackIsZero) is chosen explicitly and
   written; FillOrder 1 (MSB first, bit 7 = leftmost pixel); each row padded to a whole byte (pad bits zero);
   threshold rule: pixel is ink when `coverage >= t` with t in 0-100 % applied to the 8-bit plane as
   `plane >= ceil(t*255/100)`; the rule and t are stored in `ImageDescription`. CCITT G4 requires WhiteIsZero in
   most readers' expectations; the default 1-bit file is therefore WhiteIsZero, ink = black = bit 1 [T].
2. **Document-wide ink inventory (A2).** The ink list shown in the dialog is the union over the *selected pages*
   (not the current page), computed by a cancellable pre-pass (`fz_page_separations` per page); it records per ink
   the pages it occurs on and its kind.
3. **Absent-ink policy (A3).** Per-ink outputs: `BlankPage` (write an all-zero page so every per-ink multi-page file
   has the same page count - default for multi-page-per-ink), `SkipPage` (single-page files omit the plate), `Error`.
4. **Ink classification is advisory (A4).** Process, spot, white, varnish, foil and technical are *suggested*
   by name patterns (`White`, `Varnish`, `Foil`, `DieCut`, `Cutter`, ...); the user may select any ink independently
   and re-class it. Classification never changes pixel values.
5. **Transform options (A5).** Separate `mirrorHorizontal`, `mirrorVertical`, `negative` flags, applied after
   rendering and thresholding order documented: render -> (spot fold) -> negative -> mirror. Orientation and
   polarity are tagged (Orientation tag 1 always; mirroring is baked into pixels, never expressed via the tag).
6. **Presets (A6).** Reusable named export presets (JSON in QSettings/AppData; import/export), added to the dialog
   roadmap (8.4). A preset stores options only, never paths to inks present in one document.
7. **Colour modes (A7).** Five separate outputs, never mixed: (a) *Document CMYK preservation* (render into
   OutputIntent / built-in CMYK, numbers kept), (b) *Destination CMYK conversion* (explicit profile, re-separation
   warning), (c) *Direct RGB* (default RGB), (d) *RGB proof* (separated planes through a CMYK proof profile), and
   (e) *Raw separation output* (no colour conversion). Each is a distinct enum value in `ExportRequest`.
8. **ICC validation (A8).** A profile is accepted only if it parses (`cmsOpenProfileFromMem`-equivalent through
   MuPDF), its colour space matches the pixel format (GRAY/RGB/CMYK), its class is output/display/colorspace, and it
   is the profile the pixels were actually produced in. Embedded profile = the *render* profile, never a display
   proof profile; raw plates and Separated multi-ink files carry none.
9. **Vector verification (A9).** Beyond "operators exist": render EPS/PS back at 3 resolutions and compare
   with MuPDF; check path/text object counts against the source object scan; verify sharpness at 1200 dpi
   (a vector file stays crisp; an embedded raster does not); extract font names and compare; detect full-page
   image XObjects (fail for vector claims).
10. **Box vs artwork bounds (A10).** Selected page box dimensions and an optional *artwork bounding box* mode
    (union of painted object bounds from `scanObjects`, plus optional margin) are two separate options; EPS
    `%%BoundingBox` follows whichever is selected and the choice is reported.
11. **Artwork outside CropBox (A11).** Investigated in Stage C; if MuPDF clips to CropBox when exporting a larger box,
    export works from a *temporary adjusted PDF* (CropBox := selected box) created in the job's private temp dir.
    The original is never modified.
12. **Band validation (A12).** Band == full-page equivalence is tested on transparency, soft masks, patterns,
    overprint, gradients and interpolated images at band boundaries, not only on simple fixtures.
13. **Cancellation sync (A13).** `fz_cookie::abort` is a plain `int`; setting it from another thread is a data race.
    Cancellation therefore polls a `std::atomic<bool>` only between bands and at device-level checkpoints we control,
    and a cooperative per-band size cap bounds latency; any use of `fz_cookie` writes it from the *rendering thread*
    only (e.g. a watchdog sets the atomic, the render thread copies it into the cookie between display-list commands
    through a thin device wrapper [T]). Measured in Stage C.
14. **Source snapshots (A14).** The job renders from an *immutable snapshot*: a private copy of the source PDF (or the
    After-preview PDF) taken at request time with SHA-256 recorded; fallback: size+mtime+hash verification.
15. **Publishing (A15).** Destination names are reserved with `CreateFileW(CREATE_NEW)`; renames use
    `MoveFileExW` without REPLACE_EXISTING; competing processes lose cleanly; a manifest journal in the temp dir allows
    rollback of already-published files; the temp dir is `.librexpress-export-<guid>` in the destination folder
    (same volume for atomic rename).
16. **BigTIFF planning (A16).** Estimate = sum of strip data (worst case: compressed size may exceed raw by
    ~0.1-1 % for LZW/Deflate/PackBits expansion on noise) + strip offset/bytecount tables (8 bytes x strips x 2 for BigTIFF,
    4 x 2 otherwise) + IFD/tag/ICC/metadata + all pages of a multi-page file + temp copies kept until publish. Classic
    is permitted only if the *worst-case* total < 4 GiB with margin.
17. **TIFF verification (A17).** Every exported TIFF is fully decoded (independent decoder, not only libtiff) and pixel
    compared with the in-memory source bands during tests; in production a lighter check (tags, strip table,
    decodability of all strips) runs before publish.
18. **Ghostscript hardening (A18).** Launch with an absolute, discovered path (app dir `ghostscript\` first, never CWD
    or PATH), `CreateProcessW` with an argument vector built by us (no shell), `-dSAFER -dBATCH -dNOPAUSE -dQUIET`
    `-sstdout=%stderr` capture, Job Object (kill-on-close), timeout, cancel = terminate job object, Unicode paths via
    `@argfile`/UTF-8 conversion or a short ASCII temp copy [T], stderr kept, temp files owned by the job's temp dir.
19. **Licensing exactness (A19).** Exact versions, checksums, bundled-font licences, corresponding-source terms and ICC
    redistribution conditions recorded in `spikes/evidence/phase8/licensing_report.md`.
20. **Stage references (A20).** All stage references below were rechecked against D1-D12.

## Revision 3 (2026-12-10): Phase 8.0 spike findings that amend this plan

Evidence: `spikes/evidence/phase8/` and `docs/prepress/PHASE8_0_FEASIBILITY_REPORT.md` (authoritative). Where this section conflicts with later sections, this section wins.

- **F1 Banding contract.** Band output is byte-identical to a full-page render only for flat CMYK/spot/overprint content and single-band renders. Transparency (+-1), shadings and interpolated images (+-2) and text at seams (+-5) differ. Acceptance becomes tolerance based: <=2/255 for shading/image/transparency, text exact with a 16 px overlap margin (margin renders then crop). Applies to section 5, 13 and 16.
- **F2 Boxes outside the CropBox** are exported through a temporary PDF whose CropBox is set to the selected box (validated; source SHA unchanged). Boxes outside MediaBox stay unsupported and are refused with a message (replaces A11 uncertainty).
- **F3 Memory.** Spike peak working set was ~3.2x the band size; production streams one plane at a time with a single band buffer and a default band of 32-64 MiB.
- **F4 Cancellation** is cooperative at band boundaries (latency ~0.3-0.4 s at 64 MiB bands; smaller bands lower it). Do not rely on writing `fz_cookie.abort` from another thread (formal data race); use band-level checks plus per-page cookie only if the owner accepts the race. Ghostscript is cancelled by terminating its process (~300 ms) and deleting partial output.
- **F5 TIFF.** libtiff 4.7.2 static is GO (48/48 matrix, independent decoder, BigTIFF, Unicode and 426-char paths, new-file-only publishing, ENOSPC detected). No 16-bit output (MuPDF is 8-bit). Section 5 compression list unchanged.
- **F6 Ghostscript.** ps2write/eps2write give valid, DSC-conformant files, spot inks preserved by name, text embedded as fonts. They emit `%%LanguageLevel: 2` regardless of `-dLanguageLevel`, flatten transparency, do not preserve overprint/knockout faithfully, can reproduce K via CMY in shadings/patterns, crop the EPS BoundingBox to the artwork, and report some failures with exit code 0. Therefore vector EPS/PS is offered as "Ghostscript vector conversion (limited)" with automatic pre-checks and warnings (transparency, overprint, shadings, patterns), never silently, and the Raster EPS/PS fallback (D9) is the recommended choice for those jobs. Verification of vector output must use the read-back and ink-total checks in the report; RIP/CorelDRAW acceptance stays pending.
- **F7 Publishing.** New-file-only: temp dir inside the destination folder (same volume), `CREATE_NEW` reservation or `MoveFileEx` without replace, rollback by moving published files back, stale-temp sweeper using an owner marker with pid + process start time. All validated incl. 8-process races.
- **F8 Packaging.** Bundled Ghostscript subset is ~40 MB (bin, lib, Resource, iccprofiles, COPYING; no docs); AGPL notices + source offer required; the MuPDF/Ghostscript ICC profiles are NOT embedded in output until D10 is confirmed.

## Revision 4 (2026-12-10): owner decisions after Phase 8.0 and Phase 8.1 findings

Where this section conflicts with Revision 3 (notably F1 and F6) or with sections 6, 7 and 18, **this section wins**.

### Owner decisions recorded

- **TIFF track: GO**, using the verified static libtiff 4.7.2, subject to dependency provenance (see `spikes/evidence/phase8_1/libtiff_provenance.md`; the upstream signature has NOT been verified). Scope: composite CMYK/RGB/gray; process, spot and technical plates; thresholded 1-bit; classic TIFF, BigTIFF and multi-page; positive/negative output; horizontal/vertical mirror.
- **Vector EPS/PS: ON HOLD.** The 8–37 % process-ink loss, the overprint loss and the black-plate collapse measured in 8.0 are unacceptable, and warnings alone are not sufficient. Revision 3 F6 ("offered as limited, with warnings") is **withdrawn**. Nothing in Phase 8.1–8.4 implements it, and `validateSettings` refuses it (`format.on_hold`). Vector export is never silently converted to raster.
- **Phase 8.5 is an investigation gate, not an implementation phase.** Before any implementation is authorised, 8.5 must investigate alternative Ghostscript configurations and approaches (colour-management and overprint switches, `-dUseCIEColor`/DeviceN handling, `pdfwrite` → `ps2write` chains, and so on) and possibly Poppler `pdftops`, against the same fixtures and the same acceptance metrics (ink totals per plate, spot-name preservation, overprint, black-plate integrity). Only a configuration that preserves colour acceptably can unblock vector EPS/PS; the owner then decides again.
- **Raster EPS/PS** remains a separate optional mode with its own feasibility tests; it is never a silent fallback for vector export.
- **Banding tolerance.**
  - Conditional investigation of differences up to 2/255 for complex continuous-tone content (shadings, interpolated images, transparency, text at seams).
  - **Exact** values are required for flat process colours, solid spots and tested flat overprint patches.
  - **1-bit thresholded** output is evaluated separately, as binary pixel differences (count and location of flipped pixels at band seams); the 8-bit tolerance is not assumed to suffice.

### Roadmap consequence

| Stage | Status after Revision 4 |
|---|---|
| 8.1 Model, geometry, job framework | Implemented and tested (this revision); see `PHASE8_1_NOTES.md`, `PHASE8_EXPORT_ARCHITECTURE.md` |
| 8.2 Composite TIFF | Next; **requires owner approval** (not started) |
| 8.3 Separation TIFF, 8.4 Dialog + controller | Unchanged |
| **8.5 Colour-preservation investigation (was "Ghostscript backend + PostScript")** | Investigation only. Gate for any vector EPS/PS work |
| 8.6 Vector EPS / 8.7 optional raster modes | Blocked behind the 8.5 gate (raster modes have their own feasibility tests) |
| 8.8 Acceptance and packaging | Unchanged; the Ghostscript bundle is only packaged if 8.5 unblocks it |

### Phase 8.1 design decisions that refine this plan

Details and rationale are in `PHASE8_EXPORT_ARCHITECTURE.md`.

- Page-pixel size uses outward rounding, `ceil(pt * dpi / 72 - 1e-6)` (A4 at 300 dpi = 2481 x 3508); the later rasteriser must use the same function.
- Coverage, TIFF photometric, polarity, mirror and production colour policies are independent settings; there is no overwrite option anywhere.
- Ink inventory is document-wide with presence states Present / PresentZeroCoverage / Absent / Unavailable; unavailable data is never silently skipped.
- Publication is **not atomic for multiple files**. The commit point is the success of the last rename; before it everything is rolled back, after it nothing published is ever deleted.
- Cancellation is token based; no `fz_cookie` is written from another thread. A cancel after the commit point yields `Completed` with `cancelTooLate`.
- The planner reports exact payload bytes and a size bound that is marked *proven* (None, PackBits, Deflate, LZW) or *heuristic* (CCITT G4); BigTIFF is chosen from the proven bound.

## Revision 5 (2026-12-11): Phase 8.2 implementation and fidelity gate

Revision 5 supersedes the historical status lines and the libtiff signature status above. Phase 8.2 now has a Qt-free MuPDF rasterizer, a statically linked libtiff 4.7.2 writer, an ICC validator, and a composite TIFF backend connected to the Phase 8.1 job and output transaction. Classic TIFF, BigTIFF, multi-page files, CMYK, direct RGB, gray, None/LZW/Deflate/PackBits, selected page boxes and output-axis mirroring are implemented. Process/spot plates, thresholded 1-bit TIFF, the Qt dialog and EPS/PS remain outside this stage.

The libtiff archive checksum and detached signature have been verified against the pinned signer fingerprint. The key is attributed to the libtiff maintainer by independent public services; there is no out-of-band project fingerprint or web-of-trust path. The exact status and reproducible build are in `PHASE8_2_DEPENDENCIES.md`. The built-in Artifex ICC redistribution decision and production RIP interoperability remain open.

**Composite banding is not yet accepted.** The current Phase 8.2 comparison shows exact flat process, spot and overprint samples, but hairline edges differ by up to 11/255 and banded interpolated/rotated images by up to 185/255 against a full-page render. The provisional 2/255 continuous-tone limit is not met for those image cases. Three isolated MuPDF tuning probes (disable prescaling, decode full source image, use local band coordinates) did not improve the result and were reverted. No result may be described as a Phase 8.2 fidelity pass on the strength of the CTest count alone; the band measurements are a separate acceptance gate. The next action is to establish a bounded rendering path that meets the tolerance or refuse affected exports with a clear error. Until then, **Phase 8.3 is NO-GO**.

The implementation notes and test evidence are in `PHASE8_2_NOTES.md` and `spikes/evidence/phase8_2/`. This revision does not change the Phase 8.5 colour-preservation gate for vector EPS/PS.

## 0. Baseline

| Item | Verified value |
|---|---|
| Main commit | `60862ce5d03df3cbc061fe5349f06e6e8db1b055` [V] |
| Application | LibreXpress 0.1.0 (`project(LibreXpress VERSION 0.1.0)`) [V] |
| Toolchain | C++17, Qt 6.8.3 Widgets, MSVC 14.44, CMake + Ninja, Windows x64 (DEVSETUP.md) [V] |
| MuPDF | tag `1.28.7` at `C:\src\mupdf` [V] |
| CTest targets | 25 `add_test(` entries in `CMakeLists.txt` [V] |
| Golden hashes | `testdata/golden/render_hashes.txt`, SHA-256 `8fb4953f837a141b173645c30b33c2f2345e8f1f9ca63cf331c0be28a5f15d9c` [V] |
| License | AGPL-3.0-or-later, because MuPDF is AGPL (README, THIRD_PARTY_NOTICES.md) [V] |

Other worktrees found and left as they are: `pdffix_desktop` (phase5-images-barcodes, uncommitted
barcode work), `pdffix_combined_integration`, `pdffix_cleancheck`, `pdffix_hover`, `pdffix_iccfix`,
`pdffix_integration`, `pdffix_live`, `pdffix_mainverify`, `pdffix_phase7`, `pdffix_splash`.

---

## 1. Existing architecture audit

### 1.1 Rendering and separations

| Component | What it does today | Relevance to export |
|---|---|---|
| `PdfSeparationEngine` (`core/PdfSeparationEngine.*`) | One `fz_context` + `fz_document`, one `std::mutex` around every call. `extractPage` renders the CropBox into a subtractive pixmap in `plateColorspace()` (the document's CMYK OutputIntent, else MuPDF's built-in CMYK) with one extra plane per spot (`FZ_SEPARATION_SPOT`). Pages that use overprint but have no spots still get an empty `fz_separations` so overprint is simulated. [V] | The colour pipeline (which plate a value lands on) is exactly what export must reproduce. |
| `InkPlane` | 8-bit, `0 = no ink, 255 = solid`, row-major, no padding. Process inks are always planes 0–3, spots follow in separation order. [V] | Defines the polarity of the source data. MuPDF pixmaps are 8 bits per component, so **no genuine 16-bit output exists** in this pipeline. [V] |
| Raster size | `extractPage` and `extractRegion` clamp to `kMaxRasterWidth = 4096` px per side. The engine caches the last base and region raster (`baseRaster_`, `regionRaster_`) for hover sampling. [V] | A4 at 600 dpi is 4961 px wide, so export **cannot** call these functions. Calling them would also overwrite the viewer's hover cache and hold the UI engine's mutex for the whole export. |
| ICC | ICC stays enabled. DeviceCMYK keeps exact plate values because pages are rendered straight into the OutputIntent; RGB, Lab and ICC-based content are colour-managed into that CMYK. [V] | Export inherits this policy by default ("preserve DeviceCMYK numbers"). |
| `PlateCompositor` / `CmykDisplayTransform` | Display only. Absorption model, or CMYK→sRGB through a 17⁴ LUT built from a user-chosen proof profile; TAC highlight; visibility/solo. [V] | Export must not take colours from here unless the user explicitly asks for an "RGB proof" (§9). The highlight and checkerboard are never part of exported data. |
| `MupdfContext` (`newMupdfContext`) | Every context shares one process-wide `fz_locks_context` backed by real mutexes. This fixed the JPX/HarfBuzz global-secret race (Phase 7.4). [V] | Export must create its context **only** through `newMupdfContext`. |
| `Cancellation` | `CancellationSource`/`Token`, `GenerationCounter`, `runPagedJob` with per-page checkpoints and cleanup that runs exactly once. [V] | Reused for export jobs. MuPDF's `fz_cookie` has an `int abort` field (`device.h:495`) [V] for cancelling inside one band. |
| Page boxes | `PageGeometry` (via `pageGeometry()`), `PageBoxes.*` (box edits written to a NEW PDF). MuPDF has `fz_bound_page_box(ctx, page, fz_box_type)` with `FZ_TRIM_BOX` etc. (`document.h:847`) [V]; `pdf-page.c` applies `UserUnit` to the page transform [V]. | Export geometry can come from MuPDF directly; UserUnit must not be applied twice (the Phase 7 acceptance criterion). |

### 1.2 Application side

| Component | Finding |
|---|---|
| File menu | Only Open and Quit (`MainWindow.cpp:485`). There is no Export submenu yet. [V] |
| Saving | Every writer follows one rule: the output must be a NEW file, it is written to a temporary file, re-opened and verified, then renamed (`Fixups.cpp:1045`, `Bleed.cpp:1016`, `PageBoxes.cpp:167`). Existing files are refused, not overwritten. [V] |
| Before/After | `MainWindow` keeps `previewEngine_` and a temporary `previewPath_` in `previewDir_`; `previewRevision_` and `previewGeneration_` identify the version. The original file is never touched. [V] |
| Background jobs | `QtConcurrent::run` + `QFutureWatcher`; `ImageInventoryController` is the model (request, cancel, `cancelAndWait()` before the engine closes, generation stamp). [V] |
| UI system | `ActionRegistry` (ids such as `file.open`), `DesignTokens`, `ThemeManager`, `LibreXpressStyle`, `IconProvider` (Lucide), widgets `SegmentedControl`, `CollapsibleSection`, `SectionHeader`, `EmptyState`; dialogs live in `app/ui/dialogs/`. [V] |
| Report export | `exportReport()` writes HTML/CSV through the same new-file rule. [V] |

### 1.3 Consequences for the design

1. Export gets its **own** engine-like object with its own context and document, opened from a
   file path. It never borrows `engine_` or `previewEngine_`.
2. Export renders in **bands** (strips) from a display list, with no 4096 px clamp, and streams
   each band to the encoder.
3. Export reuses the plate colour-space rule (`plateColorspace()` logic) without changing
   `PdfSeparationEngine`. If the helper is shared, it is moved into an internal header in a
   refactor whose only gate is "23/23 golden hashes unchanged".
4. Export follows the existing new-file / temporary / verify / rename publishing rule.

---

## 2. Export backend comparison

### 2.1 What MuPDF 1.28.7 can do (checked in `C:\src\mupdf`)

| Capability | Finding |
|---|---|
| TIFF output | **None.** `source/fitz` has `load-tiff.c` but no TIFF writer; no libtiff in `thirdparty/`. [V] |
| PostScript output | `output-ps.c` is a **raster** band writer: Flate-compressed `image` operator, `%%LanguageLevel: 2`, gray/RGB/CMYK only. It throws `"Postscript writer cannot cope with spot colors"` and rejects alpha. The header's `%%BoundingBox` lines are commented out and `%%CreationDate` is a fixed 2016 string. [V] |
| EPS output | **None.** [V] |
| Vector PostScript | **None.** The vector writers are PDF, SVG, text/HTML, DOCX/ODT. [V] |
| PSD output | `output-psd.c` writes spot channels and the ICC profile. [V] (A useful multi-channel alternative, not requested.) |
| Encoders | zlib (Deflate) and CCITT G3/G4 (`fz_compress_ccitt_fax_g4`, `encode-fax.c`). No LZW or PackBits encoder. [V] |
| Banding | Generic `fz_band_writer` API (`band-writer.h`); `fz_new_display_list_from_page` + `fz_run_display_list` with a scissor rect. [V] |
| Separations / overprint | Already used by the engine. [V] |
| Transparency | Rendered (flattened into the raster) by the draw device. There is no vector transparency flattener. [V] |
| Bit depth | 8 bits per component. [V] |
| Built-in profiles | `resources/icc/{rgb,cmyk,gray,lab}.icc`. [V] Their redistribution terms inside exported files must be checked. [T] |

**Conclusion:** MuPDF covers the rasterization for TIFF (the existing separation pipeline),
G4 for 1-bit output, Deflate, and a raster-only composite PS without spots. It cannot produce
TIFF files by itself, and it cannot produce vector EPS or PS.

### 2.2 Candidates

| Candidate | Supports | Vector? | Colour / separations | License | Windows deployment | Cancellation / errors | Verdict |
|---|---|---|---|---|---|---|---|
| **libtiff** (4.7.x) linked statically | TIFF/BigTIFF writing, strips/tiles, None/LZW/Deflate/PackBits/CCITT G4, ICC tag (34675), `InkSet`/`InkNames`, resolution tags [T: exact version features] | n/a (raster container) | Anything we put in it | libtiff license (BSD-style, notice required) | Static lib, no DLL. zlib must come from one copy only: MuPDF's bundled zlib is already linked, so libtiff should be built against those headers and resolve symbols from `libthirdparty.lib` [T: spike] | In-process; per-strip write errors are reported; cancellation between strips | **Recommended for TIFF** |
| In-house TIFF writer | Baseline TIFF, PackBits/LZW written by us, Deflate via MuPDF zlib, G4 via MuPDF | n/a | Same | Ours (AGPL) | No new dependency | Full control | Fallback if D2 rejects libtiff. More code to verify; BigTIFF and reader compatibility become our job. |
| **Ghostscript** (current 10.x) as a **subprocess** (`gswin64c.exe`) | `ps2write` (multi-page PS), `eps2write` (single-page EPS), `tiffsep`, `tiff32nc`, `tiffgray`, `tiffg4` [T: all, on pinned version] | **Yes**: paths, text with embedded fonts, images stay as objects [T] | Separation/DeviceN kept as PostScript colour spaces; overprint written as `setoverprint` [T]; transparency must be flattened, by rasterizing the affected areas [T] | AGPL-3.0-or-later or Artifex commercial; same obligations LibreXpress already has [V for license family; T for current version] | Ships `gswin64c.exe` + `gsdll64.dll` (resources compiled in on Windows builds [T]); about tens of MB [T] | Separate process: a crash cannot take the app down; cancel = terminate process and delete the partial file; errors on stderr and exit code | **Recommended for EPS/PS**, subject to D3 |
| Ghostscript as a linked library (gsapi) | Same | Yes | Same | Same | DLL in-process | gsapi is not re-entrant per instance and shares the process with MuPDF; a crash kills the app | Rejected: subprocess gives isolation for no loss of features |
| Poppler `pdftops` (subprocess) | PS/EPS, LL2/LL3, `-level3sep` [T] | Mostly; pages with transparency are rasterized [T] | Limited separation control [T] | GPL-2.0-or-later / GPL-3 (combinable with AGPL-3 [T]) | Heavy Windows build (many dependencies) | Subprocess | Second choice only; no advantage over Ghostscript and a different renderer from MuPDF/GS |
| Custom vector PostScript `fz_device` on MuPDF | Whatever we write | Yes | Full control | Ours | None | In-process | **Not now.** Needs font embedding (Type 1/42/3 conversion), shadings, image encoding, clipping, DSC, plus a transparency flattener MuPDF does not have. Months of work and a large verification surface. Revisit only if D3 is refused and vector output is still required. |
| MuPDF raster PS band writer + our own DSC header | Composite raster PS / raster EPS, CMYK/RGB/gray, no spots | **No** (raster) | Process only | AGPL (already linked) | None | In-process, per band | Acceptable as an **explicitly labelled "Raster PostScript / Raster EPS"** mode (D9). Must never be presented as vector output. |

### 2.3 Independent verification tools (development only, never shipped)

- **Ghostscript** is also the most practical way to *read back* exported EPS/PS: MuPDF cannot
  interpret PostScript. Even if D3 rejects shipping Ghostscript, a pinned dev-machine copy is
  needed to test the raster PS fallback. [V that MuPDF has no PS interpreter; T for GS commands]
- **Pillow** is installed in the project Python (`MacroVix\tools\python-3.13.16-x64`); `tifffile`,
  `numpy`, `pymupdf` are not installed. [V] Pillow decodes through its own bundled libtiff, so a
  Pillow check is not independent of a libtiff-based writer. Independence comes from a small
  test-only TIFF tag reader in the test code (§15) plus Ghostscript `tiffsep` as an oracle.
- No Ghostscript, vcpkg or libtiff is installed on this machine. [V] Nothing was installed during
  planning.

---

## 3. Recommended dependencies

| Dependency | Use | Ship? | Pinning | Approval |
|---|---|---|---|---|
| libtiff 4.7.x, static, codecs: None, LZW, PackBits, CCITT, Deflate (zlib from MuPDF); JPEG/WebP/ZSTD/LZMA/JBIG/LERC **off** | All TIFF output | Yes (inside the exe) | Release tarball + SHA-256 recorded in DEVSETUP.md | D2 |
| Ghostscript 10.x, Windows x64 release binaries, run as subprocess with `-dSAFER -dBATCH -dNOPAUSE` | EPS/PS (vector), dev-only oracle for tests | Yes, next to the exe in `ghostscript\` (if D3 = ship) | Exact version + installer SHA-256 | D3 |
| No new compression libraries | Deflate from MuPDF's zlib, G4 from MuPDF | — | — | — |
| No ICC profiles | — | — | — | Existing policy (THIRD_PARTY_NOTICES.md) |

---

## 4. Licensing assessment

Practical summary, not legal advice.

| Component | License | What it requires when distributing a build | Fit with AGPL-3.0-or-later |
|---|---|---|---|
| MuPDF (already used) | AGPL-3.0-or-later | Complete corresponding source of the whole program | — |
| libtiff | libtiff license (permissive, BSD-style) | Keep the copyright and permission notice in the documentation/About; no source obligation | Compatible |
| Ghostscript | AGPL-3.0-or-later (or Artifex commercial) | Offer the Ghostscript source for the exact version shipped (a link to the tagged source or a copy), include its license text; LibreXpress source offer already exists | Compatible. Note: if the project ever buys an Artifex commercial MuPDF license to escape the AGPL, Ghostscript needs its **own** commercial license too. |
| Fonts inside Ghostscript (URW base 35) | AGPL as part of Ghostscript distribution [T: check current `COPYING` / font notices] | Included with the GS source offer | Check in 8.0 |
| zlib (MuPDF copy) | zlib license | Notice | Already listed |
| ICC profiles | Per profile | The app ships none. Exported files may embed (a) the PDF's own OutputIntent profile, which comes from the user's document, or (b) MuPDF's built-in `rgb/cmyk/gray.icc` [T: their terms]. Restricted profiles (e.g. FOGRA/GRACoL files from vendors) are never bundled. | — |
| Non-commercial use | — | Not an exemption. AGPL obligations apply to any distribution, paid or free. | — |

Required documentation changes when code lands: `THIRD_PARTY_NOTICES.md` (libtiff, Ghostscript),
`AboutInfo.cpp` credits, `docs/deployment/WINDOWS_DEPLOYMENT_GUIDE.md`, `scripts/package_zip.ps1`
include list, and a Ghostscript source link in `NOTICE`.

---

## 5. TIFF export specification

### 5.1 Modes

| # | Mode | Samples | Photometric | Values | Source of pixels |
|---|---|---|---|---|---|
| T1 | Composite CMYK | 4 × 8-bit | Separated (5), `InkSet = 1` (CMYK) | 0 = no ink, 255 = 100 % (same as `InkPlane`) | Separation render with spots folded into CMYK via MuPDF `FZ_SEPARATION_COMPOSITE` (D8), overprint simulated |
| T2 | Composite RGB | 3 × 8-bit | RGB (2) | sRGB or chosen RGB profile | D7: direct MuPDF RGB render, or proof of the separated planes through a CMYK profile |
| T3 | Composite grayscale | 1 × 8-bit | BlackIsZero (1) | 0 = black | Direct MuPDF gray render (colour-managed) |
| T4 | Process plate | 1 × 8-bit per file | BlackIsZero (1) by default (D5) | Stored as `255 − coverage`, so ink reads as dark in every viewer | Plane 0–3 of the separation render |
| T5 | Spot / technical plate | as T4 | as T4 | as T4 | Spot plane of the separation render |
| T6 | Monochrome (threshold) | 1-bit | WhiteIsZero (0) or BlackIsZero, declared | 1 = ink | Threshold of T4/T5 coverage at a stated value; **labelled "Threshold — not screened"** (§10) |
| T7 (later) | Multi-ink composite | 4 + n × 8-bit | Separated, `InkSet = 2`, `NumberOfInks`, `InkNames` | as T1 | Whole separation render. Reader support is poor [T]; offer only after compatibility testing, or use PSD instead (MuPDF writer exists). |

Bit depth: **8-bit only.** 16-bit is not offered, because MuPDF renders 8 bits per component;
widening 8-bit values to 16 would only pretend to more precision. The option stays hidden.

### 5.2 Polarity (explicit, tested)

- Engine planes: 0 = paper, 255 = solid ink. [V]
- T1 Separated CMYK: TIFF convention is the same (0 = no ink). Values are written unchanged.
- T4/T5 grayscale plates: default **BlackIsZero with inverted values** (film-positive look,
  understood by every reader). Option: **WhiteIsZero with raw coverage values** (same image,
  different storage). Both are verified by decoding a 0/10/50/100 % patch fixture (§15).
- T6 1-bit: the meaning of bit 1 is stated in the Photometric tag and tested.

### 5.3 File layouts

| Layout | Example names |
|---|---|
| One file per page | `Job_p001.tif`, `Job_p002.tif` |
| Multi-page TIFF (one IFD per page) | `Job.tif` |
| One file per ink per page | `Job_p001_C.tif`, `Job_p001_PANTONE 485 C.tif`, `Job_p001_DieCut.tif` |
| One multi-page file per ink | `Job_C.tif` (pages as IFDs) |

Ink names are sanitized for Windows (`<>:"/\|?*`, control characters, trailing dots/spaces, reserved
device names `CON`, `PRN`, `AUX`, `NUL`, `COM1`…, length). Two inks that sanitize to the same name get
`_2`, `_3` suffixes; the original ink name is always kept in the TIFF `PageName`/`ImageDescription`
tag and in the export report. Single-page exports drop the `_p001` part.

### 5.4 Compression

| Option | Applies to | Default |
|---|---|---|
| None | all | — |
| **LZW** | all 8-bit modes | **default (D11)** (widest RIP compatibility, lossless) [T: confirm with target RIPs] |
| Deflate (Adobe) | all 8-bit | — |
| PackBits | all | — |
| CCITT Group 4 | 1-bit only | default for T6 (D11) |

Horizontal differencing predictor (Predictor = 2) on for LZW/Deflate 8-bit [T: size gain on fixtures].
No lossy compression is offered.

### 5.5 Tags written

`ImageWidth/Length`, `BitsPerSample`, `SamplesPerPixel`, `Photometric`, `Compression`, `Predictor`,
`PlanarConfiguration = 1` (contig), `RowsPerStrip` (band height), `XResolution/YResolution` (exact
requested dpi), `ResolutionUnit = 2` (inch), `InkSet`/`InkNames` (CMYK), `ICCProfile` (34675, per §9),
`Software = "LibreXpress 0.x"`, `DateTime`, `PageName` (ink name for plates), `PageNumber` for
multi-page files.

### 5.6 Standard TIFF vs BigTIFF

Classic TIFF is limited to 4 GiB of file offsets. Option **Auto** (default): BigTIFF when the
*uncompressed* estimate exceeds 3.5 GiB (compression ratio cannot be known in advance); **Always**;
**Never** (export refused when the estimate exceeds the limit). The dialog warns that BigTIFF is not
read by older RIPs.

### 5.7 Resolution presets

150, 300, 600 (default), 1200, 2400, 2540 (100 px/mm), 4800 dpi, plus a custom value
(72–9600 dpi, integer). 2540 dpi is written as 2540 px/inch exactly.

---

## 6. EPS export specification

Backend: Ghostscript `eps2write`, one EPS per selected page (EPS is single-page by definition).

| Topic | Plan |
|---|---|
| Header | `%!PS-Adobe-3.0 EPSF-3.0`, `%%BoundingBox` (integer, rounded outward), `%%HiResBoundingBox`, `%%LanguageLevel`, `%%Creator`, `%%Title`, `%%CreationDate` [T: what eps2write writes] |
| Bounding box | The selected page box (§8). Achieved by giving Ghostscript a clipped/cropped input or with `-dEPSCrop`/`-dUseTrimBox` [T: which flags exist and behave correctly with non-zero box origins and rotation]. Verified by parsing the output and comparing with the box in points. |
| Language level | 2 or 3 (default 3) [T: `-dLanguageLevel` support in eps2write] |
| Vectors / text / fonts | Kept as vectors; fonts embedded (Type 1/Type 42/Type 3 depending on source) [T] |
| Images | Embedded; compression as Ghostscript chooses (Flate/DCT pass-through) [T] |
| CMYK and spots | Separation/DeviceN colour spaces kept [T]; verified by separating the EPS back with Ghostscript `tiffsep` |
| Overprint | `setoverprint` kept [T]; verified with the overprint fixture |
| Transparency | PostScript has none. Ghostscript flattens; affected regions may become images [T]. The export report lists "transparency flattened on page N" (the preflight already detects transparency). |
| Preview | No TIFF/WMF preview header in v1 (pure EPSF). Optional later [T: eps2write support]. |
| Raster EPS | Only through mode D9, named **"Raster EPS"**, CMYK/gray/RGB image at chosen dpi, our own EPSF header + MuPDF PS band writer. Never called "EPS" alone. |

PDF features that cannot be represented faithfully in EPS/PS (listed in the dialog help and the
report): live transparency and blend modes, soft masks, knockout groups, optional content
(layers are flattened to their current visibility), annotations (not exported by default), PDF/X
OutputIntent (no PostScript equivalent; becomes a comment at most), 16-bit images, JPX/JBIG2
pass-through (re-encoded), ICC-based colour beyond what LL3 CIE spaces can carry [T].

---

## 7. PostScript export specification

Backend: Ghostscript `ps2write`.

| Topic | Plan |
|---|---|
| Pages | Single or multi-page; page range as §8 |
| DSC | `%%Pages`, `%%Page`, `%%PageBoundingBox`, `%%BoundingBox`, `%%DocumentMedia` / `setpagedevice /PageSize` matching the selected box [T] |
| Language level | 2 or 3 (default 3) [T] |
| Composite | Default: composite PostScript, colour spaces kept as in the PDF (CMYK, Separation, DeviceN) |
| Separated PS | **Not in v1.** In-RIP separation is the RIP's job; host-based separated PS needs per-plate `setcolorspace` rewriting that Ghostscript's ps2write does not provide [T]. Per-ink output is covered by separation TIFF. |
| Fonts | Embedded [T]; no reliance on printer-resident fonts |
| Images | Kept; compression chosen by Ghostscript [T] |
| Media size | Media = selected box size (UserUnit applied once) |
| Compatibility | Tested with Ghostscript read-back only. Compatibility with specific RIPs (Esko, Harlequin, Prinergy, …) is **not** claimed until tested on those RIPs by the project owner. |
| Raster PS | Mode D9, "Raster PostScript": MuPDF band writer, CMYK/gray/RGB, no spots, our own DSC header with correct `%%BoundingBox` and real creation date. |

---

## 8. Export geometry

### 8.1 Rules

- Box choices: MediaBox, CropBox (default for composite), TrimBox, BleedBox (default when bleed
  exists and the format is TIFF separations), ArtBox. A missing box falls back as the PDF spec says
  (Bleed/Trim/Art → CropBox; CropBox → MediaBox) and the fallback is reported.
- Export rectangle = selected box ∩ MediaBox, read through `fz_bound_page_box` (so `/Rotate` and
  `UserUnit` are applied once by MuPDF [V for API, T for UserUnit + rotation results on fixtures]).
- Content outside the CropBox: whether MuPDF clips page content to the CropBox when the export
  rectangle is a larger BleedBox must be measured in 8.0 [T]. If it does not clip, bleed beyond the
  CropBox is exported (the prepress expectation); if it does, the dialog says so.
- Orientation: output as the page is displayed (after `/Rotate`). Rotation is never applied twice.
- Pixel size: `widthPx = round(widthPt × dpi / 72)`, computed in `int64` / `double` with explicit
  overflow checks; the dpi tag is the requested dpi; the scale error is below half a pixel over the
  whole width and is documented.
- Page range: current page, all pages, or a range string (`1-3,5,8-`), validated against the page count.

### 8.2 Limits and memory

| Limit | Default | Configurable |
|---|---|---|
| Max pixels per side | 200 000 | Settings |
| Max uncompressed size per output | 64 GiB (forces BigTIFF above 3.5 GiB) | Settings |
| Band memory budget | 64 MiB per band buffer | Settings (advanced) |
| Free disk space check | estimate × 1.1 before start | — |

Example: A4 at 2400 dpi is 19 843 × 28 063 px; with CMYK + 2 spots that is about 3.3 GB uncompressed
per page. With a 64 MiB budget the band height is about 560 rows, so about 50 bands per page.

---

## 9. Colour-management policy

Separation data and display proofs stay strictly apart.

| Output | Colour rule | ICC embedded |
|---|---|---|
| T1 Composite CMYK, "Preserve document CMYK" (**default**) | Same as the viewer's plates: render into the OutputIntent (else MuPDF CMYK). DeviceCMYK numbers unchanged. | The OutputIntent profile if present; otherwise MuPDF's CMYK profile only if D10 allows, else none and the report says "untagged CMYK" |
| T1 with "Convert to destination CMYK profile" | Render into a user-selected CMYK ICC. **Warning shown:** DeviceCMYK content is re-separated, plate values change. Rendering intent and black-point compensation set through MuPDF colour params [T: per-render control in 1.28]. | The chosen profile |
| T2 RGB | D7. Direct: MuPDF renders to sRGB (colour-managed). Proof: separated planes → RGB through the chosen CMYK proof profile (same LUT path as the viewer's "CMYK profile" view, but taken from the export request, not from the view). | sRGB (MuPDF built-in) or chosen RGB profile |
| T3 Gray | MuPDF renders to gray. | Gray profile per D10 |
| T4/T5 Plates | Raw ink coverage. No colour conversion, no ICC. | None (ink coverage is not colorimetric) |
| EPS/PS | Colour spaces as in the PDF; no conversion in v1. | n/a |

Hard rules:
- The export request carries every colour setting. The job never reads the viewer's
  `CmykDisplayTransform`, "Simple CMYK" toggle, theme or canvas background.
- Plate visibility/solo in the Separations panel only pre-selects inks in the dialog
  ("Visible plates" option); it never changes values.
- Anti-aliasing is part of the request (D6: ON by default for composites; separations have an explicit setting) and set on the export context with `fz_set_aa_level`
  [V for API]; the viewer's context is never touched.

---

## 10. Monochrome output and screening

| Term | What it is | In scope? |
|---|---|---|
| Threshold | Pixel = ink if coverage ≥ t (default 50 %) | Yes, mode T6, labelled "Threshold — not screened" |
| Dither (error diffusion) | Floyd–Steinberg or similar | No (no production value for plates) |
| AM/FM halftone screening | Frequency (lpi), angle, dot shape, per-ink screens | **Separate future feature** |
| Production plate screening | Screening + calibration curves (bump/DGC), minimum dot, surface screening | Not planned; RIP territory |

Thresholded 1-bit output is useful for line art, die lines, white/varnish plates and solid spot
plates only. The dialog and the report state that it is not a calibrated flexo RIP result.

---

## 11. Export data model (core, Qt-free)

```cpp
namespace pdffix::exportjob {

enum class Format { Tiff, Eps, PostScript, RasterEps, RasterPostScript };
enum class PageBox { Media, Crop, Trim, Bleed, Art };
enum class SourceVersion { Original, AcceptedAfterPreview };
enum class TiffColor { CompositeCmyk, CompositeRgb, CompositeGray, Separations, Threshold1Bit };
enum class TiffCompression { None, Lzw, Deflate, PackBits, CcittG4 };
enum class TiffLayout { FilePerPage, MultiPage, FilePerInkPerPage, MultiPagePerInk };
enum class BigTiff { Auto, Always, Never };
enum class PlatePolarity { InkIsDark_BlackIsZero, CoverageValues_WhiteIsZero };
enum class SpotInComposite { FoldIntoProcess, Omit };          // D8
enum class CmykPolicy { PreserveDocument, ConvertToProfile };
enum class RgbMethod { DirectRender, ProofThroughCmykProfile };  // D7

struct InkSelection {
    bool allInks = true;
    std::vector<std::string> inks;  // exact names from fz_separation_name; "Cyan".."Black" for process
};

struct ExportRequest {                // immutable once submitted
    std::string sourcePath;           // original file, or the job's own copy of the After PDF
    SourceVersion source = SourceVersion::Original;
    DocumentGeneration generation = 0;
    std::uint64_t previewRevision = 0;   // 0 for Original
    std::vector<int> pages;              // resolved, 0-based
    PageBox box = PageBox::Crop;
    Format format = Format::Tiff;
    int dpi = 600;
    bool antiAlias = true;               // D6
    // TIFF
    TiffColor tiffColor = TiffColor::CompositeCmyk;
    TiffCompression compression = TiffCompression::Lzw;
    TiffLayout layout = TiffLayout::FilePerPage;
    BigTiff bigTiff = BigTiff::Auto;
    PlatePolarity polarity = PlatePolarity::InkIsDark_BlackIsZero;
    InkSelection inks;
    SpotInComposite spots = SpotInComposite::FoldIntoProcess;
    float thresholdPercent = 50.f;
    // colour
    CmykPolicy cmykPolicy = CmykPolicy::PreserveDocument;
    std::string destinationProfilePath;   // empty unless ConvertToProfile / Proof
    int renderingIntent = 1;               // relative colorimetric
    bool blackPointCompensation = true;
    bool embedProfile = true;
    // PS / EPS
    int languageLevel = 3;
    // destination
    std::string outputDirectory;
    std::string baseName;
    ExportLimits limits;
};

struct ExportPlan {                    // pure function of request + document facts; shown in the dialog
    std::vector<PlannedFile> files;    // final name, pages, inks, pixel size, estimated bytes
    std::uint64_t peakMemoryBytes;
    std::uint64_t estimatedDiskBytes;
    std::vector<std::string> warnings; // fallback boxes, transparency, untagged CMYK, BigTIFF...
};

struct ExportResult {                  // never "Complete" unless every file was verified
    ExportStatus status;               // Complete, Cancelled, Failed
    std::vector<std::string> publishedFiles;
    std::vector<std::string> errors;
    std::string reportText;
};
}
```

Proposed files:

| File | Purpose |
|---|---|
| `core/export/ExportTypes.h` | Request, plan, result, limits |
| `core/export/ExportGeometry.{h,cpp}` | Box selection, dpi → pixels, overflow checks, page-range parsing, file naming and sanitizing (no MuPDF; unit-tested in `core_test`-style target) |
| `core/export/ExportRasterizer.{h,cpp}` | Own context via `newMupdfContext`, display list per page, banded render into separation / CMYK / RGB / gray pixmaps, `fz_cookie` abort |
| `core/export/TiffWriter.{h,cpp}` | libtiff wrapper; strip-at-a-time writing; tags of §5.5 |
| `core/export/GhostscriptRunner.{h,cpp}` | Locate pinned `gswin64c.exe`, build argument list, run with timeout and cancellation, capture stderr (Qt-free, Win32 `CreateProcess`, or `QProcess` in the app layer) |
| `core/export/ExportJob.{h,cpp}` | Orchestration, `runPagedJob`, temporary files, verification, publish, cleanup |
| `app/ExportController.{h,cpp}` | Same pattern as `ImageInventoryController` |
| `app/ui/dialogs/ExportForPrintDialog.{h,cpp}` | The dialog |

---

## 12. Proposed Qt6 dialog

> **Implementation status (2026-12-12):** Phase 8.4 currently implements a TIFF-only native Qt
> dialog/controller over the shared snapshot/planner/job/backend path. EPS/PostScript remain
> unavailable. The actual option set and 8.4A evidence classifications are in
> `PHASE8_EXPORT_UI_SPEC.md`; automated implementation results and remaining qualification are in
> `PHASE8_4_NOTES.md`. The proposal below is the original design record and includes options that
> are not implemented.

Menu: **File › Export › Export for Print…** (action id `file.exportForPrint`, registered in
`ActionRegistry`; shortcut chosen against the existing list in `KeyboardShortcutsDialog`).
Built with native Qt Widgets, `DesignTokens`, `ThemeManager`, `SegmentedControl`, `CollapsibleSection`.
No new UI framework.

```
┌ Export for Print ───────────────────────────────────────────────┐
│ Format      [ TIFF | EPS | PostScript ]       (Raster EPS/PS in ▾ More) │
│ Source      ( ) Original   ( ) After preview (rev 7)                │
│ Pages       ( ) Current  ( ) All  ( ) Range [ 1-3,5     ]           │
│ Page box    [ TrimBox ▾ ]   210.0 × 297.0 mm                        │
│ ▸ Colour                                                          │
│   Output    [ Composite CMYK ▾ ]  (Composite RGB, Gray, Separations, 1-bit threshold) │
│   CMYK      ( ) Preserve document CMYK  ( ) Convert to profile […] │
│   Profile   [ Embed output profile ☑ ]                              │
│ ▸ Inks (Separations only)                                          │
│   ☑ Cyan ☑ Magenta ☑ Yellow ☑ Black ☑ PANTONE 485 C ☐ DieCut         │
│   [All] [None] [Visible plates]   Polarity [Ink is dark ▾]           │
│ ▸ Raster                                                          │
│   Resolution [ 600 ▾ ] dpi   Anti-aliasing ☑   Compression [ LZW ▾ ]  │
│   Layout [ One file per page ▾ ]   BigTIFF [ Auto ▾ ]                │
│ ▸ PostScript (EPS/PS only)   Language level [ 3 ▾ ]                  │
│ Destination [ D:\jobs\                    ] [Browse…]  Name [ Job ]  │
│ ─────────────────────────────────────────────────────────────────  │
│ Will create 6 files · 4961 × 7016 px · ~209 MB uncompressed          │
│ Peak memory ~70 MB · Transparency on page 1 will be flattened        │
│                                                [Cancel]  [Export]  │
└───────────────────────────────────────────────────────────────────┘
```

Behaviour:
- Options that do not apply to the chosen format are hidden or disabled with a tooltip giving the
  reason (e.g. inks for EPS, language level for TIFF). Options that are not implemented are **not
  shown** (16-bit, screening, separated PS).
- EPS and PostScript entries are disabled with "Requires Ghostscript (not found)" when the backend
  is missing.
- The summary line is the `ExportPlan` computed in the core; it updates as options change.
- "After preview" is enabled only when an accepted preview exists; its revision is shown.
- Export runs in the background with a progress dialog (page, band, file) and Cancel. The main
  window stays usable; closing or replacing the document asks to cancel the export first.
- Settings remembered per user (QSettings), except the destination file names.

---

## 13. Memory and performance strategy

- One display list per page (`fz_new_display_list_from_page`), run once per band with a scissor
  rect. The page is interpreted once; each band costs only rasterization. [V for API]
- Band pixmap: `fz_new_pixmap_with_bbox` with the band's `fz_irect`, separations attached;
  `fz_clear_pixmap` (subtractive: no ink). [V for API]
- Each band is written immediately as one or more TIFF strips (`RowsPerStrip = band height`), then
  freed. For separation layouts with one file per ink, all ink files of a page are open at once
  and each band is split across them, so the page is rendered only once.
- Peak memory ≈ display list + one band × channels + libtiff strip buffer + MuPDF store (64 MiB, as
  the engine). The plan shows this before export.
- Equivalence: band seams must be invisible. 8.0 proves that banded output equals a single
  full-page render byte for byte at a size both can do (with AA on and off) [T]. If AA causes seam
  differences, bands overlap by a few rows and the overlap is discarded.
- Multi-page work is sequential in v1 (one export context). Parallel pages are a later optimization.
- Targets to measure in 8.2 (not promises): A4 600 dpi CMYK+2 spots in under 10 s; A4 2400 dpi
  without exceeding 300 MB working set.

---

## 14. Error and cancellation semantics

| Situation | Behaviour |
|---|---|
| Cancel requested | Token checked before every page and every band; `fz_cookie.abort` set so a long band stops inside MuPDF; Ghostscript process terminated. All temporary files removed. Result `Cancelled`; nothing published. |
| Document closed/replaced during export | Controller cancels and waits (`cancelAndWait()` pattern) before the document changes. The export job has its own document handle, so the viewer is never blocked by it. |
| Source changed on disk | Size + modification time recorded at request time; checked at job start; mismatch = `Failed`, nothing written. |
| After preview refreshed during export | The job exports from its **own copy** of the preview PDF taken at request time, stamped with `previewRevision`; later refreshes do not affect it. |
| Existing destination file | D4. Default proposal (matches project policy): refuse and ask for a new name. Alternative: confirm, then replace only after the new file is fully verified. |
| Invalid destination / no permission | Checked before start (create + delete a probe file). |
| Disk full / write error | libtiff / file write error → `Failed`, temporary files removed, message names the file and the OS error. Free space is checked against the estimate before start. |
| Ghostscript error | Exit code ≠ 0, or stderr contains `Error:` → `Failed`; stderr is kept in the report. Timeout per page (configurable). |
| Partial multi-file output | Everything is written to a temporary folder in the destination directory (`.librexpress-export-<id>`), verified, then renamed file by file. If a rename fails, files already renamed in this export are removed again and the result is `Failed`. A failed or cancelled export never leaves a file that looks complete. |
| Verification before publish | Each TIFF is re-opened and its tags, dimensions and strip count checked; each EPS/PS is checked for DSC header/trailer and bounding box and (if Ghostscript is present) parsed once with `-sDEVICE=bbox` [T]. |
| Source PDF | Opened read-only. Never written, never locked for writing. Test: SHA-256 before = after. |

---

## 15. Fixture strategy

New generator `testdata/generate_phase8_export.py` (ReportLab 5.1.3 + Pillow, both already in the
project Python [V]), plus small post-processing where ReportLab cannot express a feature. Fixtures
already in `testdata/` are reused where they fit (`cmyk_spot_test.pdf`, Phase 4 bleed fixtures,
Phase 7 rotation/CropBox/UserUnit image fixtures, `image_icc.pdf`).

| Fixture | Content | Proves |
|---|---|---|
| `export_cmyk_steps.pdf` | C, M, Y, K patches at 0/10/25/50/75/100 %, 400 % black | Exact plate values, polarity, channel order |
| `export_spot_die.pdf` | Two spots (`PANTONE 485 C`, `PANTONE 300 C`), a `DieCut` technical spot, spot over cyan | Spot plates, technical ink selection, fold-into-process |
| `export_overprint.pdf` | Spot over cyan with and without OP, K text overprint, white overprint | Overprint in plates and in EPS/PS |
| `export_transparency.pdf` | 50 % opacity group, multiply blend, soft mask | Flattening in TIFF; flattening report in EPS/PS |
| `export_rgb_icc.pdf` | DeviceRGB, ICC-based RGB image, Lab patch, gray | Colour management paths |
| `export_text_fonts.pdf` | Embedded TrueType and Type 1 text, small text | Vector text survives in EPS/PS |
| `export_multipage.pdf` | 3 pages, different sizes, `/Rotate 90` on page 2 | Page range, multi-page TIFF/PS, rotation |
| `export_boxes.pdf` | Non-zero MediaBox origin, CropBox offset, Trim/Bleed/Art, art beyond CropBox | Box geometry, bleed clipping question |
| `export_userunit.pdf` | `UserUnit 2.0` | UserUnit applied once |
| `export_large.pdf` | Large page (e.g. 1 m × 1 m) | Band / BigTIFF / limits (generated at runtime, not committed if large) |

Rules (from earlier phases): generators are deterministic, fixtures are committed with their
generator, and SHA-256 of the source fixture is checked unchanged after every export test.

---

## 16. Automated regression strategy

New CTest targets (the existing 25 stay unchanged; `render_golden_test` must report 23/23 and the
golden file hash must stay `8fb4953f…5c9d`):

| Target | Needs | Checks |
|---|---|---|
| `export_geometry_test` | nothing | Box choice, dpi → pixels, overflow, range parsing, file-name sanitizing and collisions, plan estimates |
| `tiff_export_test` | MuPDF + libtiff | All TIFF modes on the fixtures. Decoded independently by a **test-only TIFF reader** (tag parsing + None/PackBits/LZW decoding written in the test, not libtiff) for tags: width/height, dpi, bits, samples, photometric, `InkSet`, `InkNames`, compression, ICC presence. Pixel checks: (a) patch centres equal expected values exactly; (b) for separations, every decoded plate equals the corresponding `PdfSeparationEngine::extractRegion` plane rendered at the same dpi with the same AA setting, byte for byte; (c) banded = unbanded; (d) polarity both ways. |
| `export_job_test` | MuPDF + libtiff | Cancellation at page/band, failure injection (unwritable folder, simulated write error, disk-full stub), no partial files left, source SHA-256 unchanged, existing-file policy, stale generation |
| `ps_export_test` | Ghostscript (skips with CTest `SKIP_RETURN_CODE` when absent) | EPS: DSC header, `%%BoundingBox`/`%%HiResBoundingBox` equal the chosen box. Read-back with Ghostscript `tiffsep` at 300 dpi compared with our own separation render (documented tolerance: identical plate set; per-plate mean difference ≤ 1 %, max ≤ N at edges, because GS and MuPDF rasterize differently). Vector check: output contains path operators and font resources and no full-page image for the vector fixtures; text fixture contains the embedded font name. |
| `export_dialog_test` | Qt offscreen | Option enable/disable per format, plan summary text, unsupported options absent, action registered, theme tokens used |

A Python script `spikes/phase8_tiff_check.py` (Pillow) gives a second, manual read-back for humans;
it is not a CTest gate because Pillow decodes through libtiff too.

---

## 17. Windows packaging strategy

- libtiff: static library, linked into `LibreXpress.exe`; no extra DLL. Build recipe in DEVSETUP.md
  (pinned tarball, CMake options, `/MD`, zlib from MuPDF). Clean-checkout build re-verified.
- Ghostscript (if D3 = ship): copy the pinned `gswin64c.exe` + `gsdll64.dll` (+ `lib`/`Resource`
  only if the Windows build needs them [T]) into `ghostscript\` beside the exe; the app finds it
  there first, then a user-configured path; never `PATH` by default. `scripts/package_zip.ps1` and
  `LibreXpress.iss` include the folder, its license, and the source link. Package size impact
  measured in 8.8 [T].
- If D3 = "do not ship": EPS/PS menu entries show "Requires Ghostscript" with a link to set the
  path; the portable ZIP stays as it is.
- No SDK on the target machine: everything needed is in the ZIP (VC++ runtime rule unchanged).
- Clean-PC QA (`docs/deployment/CLEAN_PC_QA_REPORT.md`) gains export checks.

---

## 18. Implementation milestones

Reordered from the proposal: the dialog comes right after TIFF so that TIFF is usable end to end
before the Ghostscript work starts; PostScript precedes EPS because EPS reuses the same backend
with single-page and bounding-box rules.

| Stage | Scope | Exit gate |
|---|---|---|
| **8.0** Feasibility spikes | (a) libtiff build + zlib-from-MuPDF link test; (b) banded separation render = full render (AA on/off); (c) CropBox clipping with BleedBox export; (d) UserUnit/rotation via `fz_bound_page_box`; (e) Ghostscript ps2write/eps2write on all fixtures: vector kept, spots, overprint, transparency, bounding boxes, language level flags; (f) MuPDF built-in ICC profile terms. Evidence in `spikes/evidence/phase8/`. | Every [T] item above is confirmed or the plan is amended; owner decisions D1–D10 answered |
| **8.1** Model, geometry, job framework | `ExportTypes`, `ExportGeometry`, `ExportJob` skeleton with temporary/verify/publish/cleanup, `export_geometry_test` | 25 + 1 CTest, 23/23 goldens |
| **8.2** Composite TIFF | `ExportRasterizer` (adaptive `FullPage` / `VerifiedBanded` in 8.2A), `TiffWriter`; CMYK, then gray, then RGB; LZW/Deflate/PackBits/None; ICC embedding | `tiff_composite_export_test` strict fidelity + 29/29 CTest |
| **8.3** Separation TIFF | Process, spot, technical plates; ink selection; layouts; polarity; optional 1-bit threshold + G4 | `tiff_export_test` separations; `export_job_test` |
| **8.4** Dialog + controller (TIFF) | `ExportForPrintDialog`, `ExportController`, File › Export menu, Original / After source, progress, cancel | `export_dialog_test`; manual desktop check |
| **8.5** *(Revision 4: colour-preservation investigation; implementation ON HOLD)* Ghostscript backend + PostScript | Investigate alternative Ghostscript configurations and Poppler `pdftops` against the 8.0 fixtures; only then, if the owner authorises, `GhostscriptRunner`, multi-page PS, DSC, LL2/3 | Investigation report; `ps_export_test` PS part only after authorisation |
| **8.6** EPS *(blocked behind the 8.5 gate)* | Per-page EPS, bounding boxes, report of flattened transparency | `ps_export_test` EPS part |
| **8.7** Optional modes | Raster PS / Raster EPS (D9), multi-ink TIFF or PSD (T7), page-box presets | Only those approved |
| **8.8** Acceptance and packaging | Acceptance matrix like Phase 7, performance figures, clean-PC package, notices, user guide | Full CTest, goldens, fresh checkout, package QA |

Advanced 1-bit screening is **not** part of Phase 8.

---

## 19. Owner decisions (answered 2026-12-10)

| # | Decision | Answer |
|---|---|---|
| D1 | Print Export = Phase 8, Barcode Inspection = Phase 9 | **Approved** (canonical roadmap updated in `docs/prepress/ROADMAP.md`; unrelated uncommitted plans untouched) |
| D2 | libtiff vs own encoder | **Approved: static libtiff** |
| D3 | Ghostscript | **Conditional**: evaluate as isolated subprocess; bundling needs feasibility + interoperability + licensing checks |
| D4 | Existing files | **Never overwritten in v1** |
| D5 | Plate TIFF presentation | **Ink-is-dark default; both photometric interpretations supported and tested independently** |
| D6 | Antialiasing | **ON by default for composites; explicit setting for separations; no claim that AA-off is calibrated RIP output** (this replaces revision 1's "off for separations" default) |
| D7 | RGB | **Direct colour-managed default; RGB proof a separate explicit mode** |
| D8 | Spots in composite CMYK | **Selected spots can be folded; technical inks controlled individually; original names preserved** |
| D9 | Raster EPS/PS | **Approved as explicitly labelled fallback; never silent** |
| D10 | ICC embedding | **Conditional**: only when colour interpretation and redistribution terms are verified |
| D11 | Compression | **LZW default for 8-bit; CCITT G4 default for compatible 1-bit** |
| D12 | Interoperability testing | **CorelDRAW where available, Ghostscript read-back, owner's RIP when available; unavailable = pending** |

## 20. GO / NO-GO recommendation

| Track | Recommendation | Why |
|---|---|---|
| TIFF composite and separations (8.0–8.4) | **GO** after D2 | Reuses the verified separation pipeline; only a permissive, static dependency; strong exact-value tests are possible |
| PostScript and EPS, vector (8.5–8.6) | **Conditional GO** — depends on D3 and the 8.0 Ghostscript spike | MuPDF cannot write vector PS/EPS [V]; Ghostscript can [T], at the cost of a large bundled dependency |
| Raster PS / EPS fallback | **GO if wanted** (D9) | Small; must be labelled raster |
| 16-bit TIFF | **NO-GO** | MuPDF renders 8-bit; any 16-bit file would be fake precision |
| Separated (host-based) PostScript | **NO-GO for v1** | Not supported by the chosen backend [T]; per-ink TIFF covers the need |
| Halftone / plate screening, calibration | **NO-GO in Phase 8** | Separate future feature with its own requirements |
| Custom vector PS device on MuPDF | **NO-GO for now** | Very large effort; revisit only if Ghostscript is rejected |

Next step after review: run Stage 8.0 spikes on this branch. No production export code is written
before the decisions above are answered.
