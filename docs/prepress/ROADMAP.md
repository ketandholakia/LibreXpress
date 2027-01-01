# Prepress roadmap (canonical numbering)

Quality remediation pause (2026-12-15): feature development is paused.
Only QR-0 reconciliation and QR-1 reproduced crash/lifetime/sampling fixes
are authorized on `quality/core-print-remediation`; see
`../quality/QUALITY_REMEDIATION_PLAN.md` and `../quality/QR0_ERRATA.md`.
QR-2 onward are planning only and need a new owner decision. Existing
OE-3A/OE-3B visual-acceptance and print-export NO-GO gates remain unchanged.
QR-1 is complete for owner review: qualified checkpoint `f37f6fb` passes
46/46 local and fresh serial CTest, all 23 approved goldens, repeated
lifecycle/cache and JPX gates. See `../quality/QR1_COMPLETION_REPORT.md`.
No QR-2 or feature-track work is authorized by that result.

Updated 2026-12-12 for the Phase 8.4 native TIFF export UI implementation.

OE track update: the owner visually accepted OE-1/OE-1A and OE-2 at the
`0c6450d` baseline (37/37 local and fresh checkout, 23 golden cases) and
authorized OE-3 Replace Matching Colour and its replacement-specific safety
fixes. OE-3 passed local and detached Release and 39/39 serial CTest
gates, and the owner visually accepted it. OE-3A Stage A ruled out general
spot replacement because an excluded Form inherited the rewritten page
tint. The owner accepted Stage A1 and authorized the
[restricted Form-free vector profile](OE3A_RESTRICTED_SPOT_TINT_REPORT.md),
which is implemented for owner visual acceptance. General spot replacement,
OE-4–OE-6 and selected-object rewriting remain deferred.

OE-3B refines that profile to admit verified ordinary fonts and direct text,
without admitting Type 3 glyph programs or Forms. Owner visual acceptance
is still pending; see `OE3B_SPOT_ELIGIBILITY_REPORT.md`.

OE-5B refines CMYK colour and overprint admission to be capability-specific and
object-aware (distinguishing actual `DefaultCMYK`/broken-ICC substitution hazards
from unrelated page resources). OE-5B-R2 resolved integrated overprint `ExtGState`
`/op`/`/OP` tracking, `BT ... ET` text-override coalescing, and `b*` shared-`OPM`
verification (`50934bf`). All 55/55 local and fresh detached-checkout Release CTest
gates pass and the owner confirmed colour replacement and overprinting on the
production PDF; see `OE5B_COLOUR_ELIGIBILITY_REPORT.md`,
`OE5B_R2_OVERPRINT_CORRECTION_REPORT.md`, and `COLOUR_EDITING_ELIGIBILITY_MATRIX.md`.

QR-6 (`118dfb9`) remediated core correctness and resource limits (`H7`, `H11`,
`M10`, `M11`, `M18`, `M19`), passing **56/56** local and fresh detached-checkout
Release CTest, **23/23** goldens, **10,634/10,634** scanner checks, **41/41**
JPX runs, and **12/12** mutations; see `../quality/QR6_COMPLETION_REPORT.md`.
QR-7 and QR-8 remain unauthorized pending owner acceptance.

| Phase | Scope | Status |
|---|---|---|
| 7 | Image inspection (7.0-7.8), hover inspector, ICC plate rendering | Accepted for integration; on main |
| **8** | **Professional print export: composite and separation TIFF, vector EPS/PostScript, raster fallbacks** (`PHASE8_PRINT_EXPORT_PLAN.md`) | **8.0–8.4 TIFF implementation present; Phase 8.4B deployment remediation and automated gates passed, but acceptance remains NO-GO because the actual-app export matrix, independent app-output decoding, lifecycle/desktop review, and external qualification remain open (`PHASE8_4B_DEPLOYMENT_REPORT.md`). Phase 8.5 is not started.** |
| 8 (TIFF track) | Composite, process/spot/technical plates, 1-bit, classic/Big/multi-page TIFF, polarity, mirror, native UI/controller | Composite and separation TIFF backends verified; Phase 8.4 adds the dialog/controller over those backends. BigTIFF >4 GiB and external RIP/CorelDRAW compatibility remain pending. |
| 8 (vector EPS/PS track) | Vector EPS and PostScript through Ghostscript | **ON HOLD.** Colour loss measured in 8.0 is unacceptable. Phase 8.5 is an investigation gate (other Ghostscript configurations, possibly Poppler `pdftops`); nothing is implemented until the owner authorises it afterwards. Raster EPS/PS is a separate optional mode with its own feasibility tests |
| 9 | Barcode check (`BARCODE_CHECK_SPEC.md`; was Phase 8) | Stage 1 implemented 2026-12-25 (find and read codes, measure EAN and UPC, **Barcodes** panel). Not tried with a real barcode label or a scanner yet. Stages 2 and 3 are not approved |
| 10 | ICC-aware display (was Phase 9) | Largely delivered by the hover/ICC integration; remaining scope to be reviewed |
| 12 | PDF/X conformance rules (`PDFX4_CHECK_SPEC.md`; was Phase 11) | Stage 1 implemented 2026-12-29 as experimental (**Check PDF/X-4...** in Preflight). Its rules are not verified against the text of ISO 15930-7, and it has not been compared with another checker |
| Merge spot inks (`INK_MERGE_SPEC.md`) | Move one spot ink onto another and remove it | Stages 1 and 2 implemented; on main. Stages 3 (gradients) and 4 (images) not approved |
| Compare two PDFs (`PDF_COMPARE_SPEC.md`) | Read-only, plate-by-plate comparison with a reference PDF | Stage 1 implemented 2026-12-24, not yet used on a customer's revision. Stages 2 (moved pages, unsaved changes) and 3 (reports) not approved |
| Step and repeat (`STEP_REPEAT_SPEC.md`) | Place one or several labels many times on a sheet or roll repeat, as a new PDF | Stage 1 implemented 2026-12-24; stage 2a (several labels, up to 24) implemented 2026-12-26. Not yet used in a RIP or on press. Stages 2b (staggered rows) and 2c (saved layouts) not approved; stage 3 is the next row |
| Imposition (`IMPOSITION_SPEC.md`) | Place several pages on sheets, as a new PDF | Stages 1 and 2 (booklets, front and back) implemented 2026-12-26 (`File > Imposition...`). Not yet opened in a RIP or printed. Stage 3 (more marks) not approved |
| Gang labels (`GANG_LAYOUT_SPEC.md`) | Labels of different sizes and quantities on one roll repeat or sheet | Implemented 2026-12-26 (`File > Gang labels...`). Not yet opened in a RIP or printed |
| Marks and distortion (`MARKS_DISTORTION_SPEC.md`) | Register marks, ink names and patches in the margins of a layout; shortening it for flexo plates | Stage 1 implemented 2026-12-25, not yet used in a RIP or on press. Stage 2 (eye mark, saved sets, own marks from a PDF) not approved |
| White plate (`WHITE_PLATE_SPEC.md`) | A white spot ink under the artwork for clear and metallic labels | Stage 1 implemented 2026-12-25 (`File > White plate...`). Not yet opened in a RIP or printed. Stage 2 is not approved |
| Explorer preview (`PREVIEW_HANDLER_SPEC.md`) | First page of a PDF in the File Explorer preview pane | Preview pane and thumbnails implemented 2026-12-27 (installer options, off by default). Not yet checked on a clean PC. The rest of Stage 2 is not approved |
| Trapping (`TRAPPING_SPEC.md`) | Narrow overprint strips where two colours touch, as a new PDF | Stage 1 implemented 2026-12-25 (`File > Trapping...`). Not yet opened in a RIP or printed. Stage 2 is not approved |
| Crop Pages (`CROP_PAGES_SPEC.md`) | Acrobat DC–style `CropBox` margin cropping with page range, even/odd filter, live preview, validation, and verification | Stage 1 implemented 2026-12-27 (`File > Crop Pages...`, overlay panel button); `core_test`, `crop_pages_test`, and `crop_pages_ui_test` pass. Stage 2 (page size/centring) and Stage 3 (Remove White Margins) out of scope |
| Object Properties & Ink Management (OE-1-OE-6, separate gated track) | Read-only properties/ink inspection, existing colour-value replacement UX, separation-aware preview, optional general overprint feasibility | **OE-1/OE-1A/OE-2/OE-3 owner visually accepted. Restricted OE-3A pending visual acceptance; general spot tint replacement with Forms NO-GO.** OE-4–OE-6 not started. Selection/inspector updates preserve canvas geometry, global placement, pan/page rectangle, zoom, visible bounds and active dock tabs. Selected-object PDF rewriting **DEFERRED / NO-GO** after M1/M1A/M1B; exact same-run source operator→scanner identity, `/Contents` state continuity, clipping/unsupported rejection and Form isolation remain unproven (`OBJECT_EDITING_RESEARCH_CLOSURE.md`). No M1C or M2-M6; reopen only on separate owner approval and stated proof gates. |

`PHASE7_IMAGE_INSPECTION_PLAN.md` keeps its original wording (Phase 8 = barcodes, 9 = ICC display, 11 = PDF/X) as a
historical record; this file supersedes it. The untracked `DEVELOPMENT_PLAN.md` in the `pdffix_desktop` worktree uses a
different scheme and was deliberately not edited by this change.
