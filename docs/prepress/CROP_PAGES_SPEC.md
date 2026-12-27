# Crop Pages (Stage 1)

Status: **specification only (2026-12-27), awaiting owner approval before coding.** Stage 1 covers Acrobat DC–style `CropBox` margin cropping over a page range with even/odd filtering, live preview, validation, verification, and background execution. Stage 2 (page size and centring) and Stage 3 (Remove White Margins) are out of scope and listed separately in Section 9.

## 1. Purpose

Prepress operators regularly need to trim excess white space, registration slugs, or unwanted borders on one page, a range of pages, or alternating (even/odd) pages without changing the underlying page content stream or other PDF page boxes.

LibreXpress already has a single-page **Edit page boxes...** dialog (`MainWindow::editPageBoxes()`) backed by `pdffix::writePageBoxes()` (`core/PageBoxes.{h,cpp}`), which edits `TrimBox`, `BleedBox`, and `ArtBox` safely through `publishVerifiedPdf()`. This feature extends `writePageBoxes()` to support `CropBox` and adds a dedicated **Crop Pages...** dialog matching the familiar Acrobat DC workflow for `CropBox` margins.

## 2. Scope

| Feature | Stage 1 | Later (out of scope) |
|---|---|---|
| Set `CropBox` via Top, Bottom, Left, Right margins | Yes | — |
| Units: millimetres (`mm`, default) or inches (`in`) | Yes | — |
| Constrain Proportions lock | Yes | — |
| Set To Zero and Revert To Selection buttons | Yes | — |
| Apply to: `CropBox` only | Yes | Other boxes remain in **Edit page boxes...** |
| Page Range: All, or From N To M (1-based, inclusive) | Yes | — |
| Apply to pages: Even and Odd, Even only, Odd only | Yes | — |
| Preview of the first selected page with crop rectangle overlay | Yes | — |
| "Cropped page size: W x H" readout below the preview | Yes | — |
| Menu entry `File > Crop Pages...` and overlay panel button | Yes | — |
| Save in place (`startInPlaceSave`) or to a new PDF (`fixupWatcher_`) with cancellation | Yes | — |
| Keep Trim/Bleed/Art behaviour in **Edit page boxes...** unchanged | Yes | — |
| Change Page Size / centring | No | Stage 2 |
| Remove White Margins (auto-detect content bounds) | No | Stage 3 |

## 3. Core Changes (`core/PageBoxes.{h,cpp}`)

No new PDF writer is introduced; **Crop Pages** reuses `pdffix::writePageBoxes()` and `publishVerifiedPdf()`.

### 3.1 `BoxChange`

Add `CropBox` fields to `pdffix::BoxChange`:

```cpp
struct BoxChange {
    int pageIndex = 0;
    bool setCrop = false;
    bool setTrim = false;
    bool setBleed = false;
    bool setArt = false;
    float crop[4] = {};   // [x0, y0, x1, y1] in page-view pt (rotated CropBox top-left, y down)
    float trim[4] = {};
    float bleed[4] = {};
    float art[4] = {};
};
```

Coordinate convention matches `PageGeometry` (`core/PageGeometry.h`) and existing `BoxChange` boxes: page-view points relative to the page's current rotated `CropBox` top-left, X right, Y down.

When cropping by margins `(left, top, right, bottom)` in points from the current `CropBox` of a page whose `cropWidthPt × cropHeightPt` is `(W, H)`:

- `crop[0] = left`
- `crop[1] = top`
- `crop[2] = W - right`
- `crop[3] = H - bottom`

Negative margins expand the `CropBox` outward (up to the `MediaBox` boundary); positive margins inset it.

### 3.2 `rewrite()`

Extend the existing loop in `rewrite()` (`core/PageBoxes.cpp`) to include `PDF_NAME(CropBox)` alongside `TrimBox`, `BleedBox`, and `ArtBox`, using the exact same inverse-transform path:

- Compute `view = {crop.x0 + v[0], crop.y0 + v[1], crop.x0 + v[2], crop.y0 + v[3]}` from the page's original `crop` box and `fz_invert_matrix(transform)`.
- Transform `view` to PDF user space via `fz_transform_rect(view, inverse)`.
- Write `pdf_dict_put(ctx, page->obj, PDF_NAME(CropBox), rectangle)`.
- Check that the resulting `CropBox` lies inside the page's `MediaBox` (with a small floating-point tolerance, e.g. `0.025 pt`) before accepting it; throw a clear `FZ_ERROR_ARGUMENT` message if it falls outside.

Untargeted pages are never modified.

### 3.3 `writePageBoxes()` input validation

- Require at least one of `setCrop`, `setTrim`, `setBleed`, or `setArt` to be true on every `BoxChange`.
- If `setCrop` is true, require `validPageBox(change.crop)` (finite coordinates, `x1 > x0`, `y1 > y0`).

### 3.4 `verifyFn()`

When reopening the original and staged PDFs:

1. Page count must match.
2. For each targeted page:
   - If `change.setCrop`, compare the staged page's resulting `CropBox` dimensions and position against the expected rectangle. Because `PageGeometry::crop` is always normalized to the *new* CropBox's own top-left (`[0, 0, W, H]`), verify against the original page's `media` / `crop` transform (i.e. verify the new `CropBox` width/height match `(x1 - x0, y1 - y0)` and its offset relative to the page's `MediaBox` matches the expected offset within `0.025 pt`).
   - Existing `setTrim`, `setBleed`, `setArt` checks remain unchanged.
   - Note: if a page's `CropBox` changes, its page-view origin moves, so `verifyFn()` only compares `Trim`/`Bleed`/`Art` directly against `change.*` when `setCrop` is false (or against the shifted coordinates if both are set in the same call). In Stage 1, Crop Pages only sets `setCrop = true`.
3. For every untargeted page, preserve the existing check that `crop`, `media`, `trim`, `bleed`, and `art` match the original within `0.025 pt`.

> [!NOTE]
> Verify carefully in `core/PageBoxes.cpp` whether `verify.pageGeometry(idx)` reports `geometry.crop` as `[0, 0, w, h]` or in another origin when `CropBox` differs from `MediaBox`. During implementation, check `PdfSeparationEngine::pageGeometry()` and verify both `cropWidthPt`/`cropHeightPt` and the relative offset to `media` (e.g. `crop_in_media = crop - media`) so shifting a crop box without changing its size cannot falsely pass verification.

## 4. Dialog Layout (`app/ui/dialogs/CropPagesDialog.{h,cpp}`)

Modal dialog titled **Crop Pages** containing:

1. **Units selector**: `Millimetres (mm)` (default, matching `editPageBoxes()`) and `Inches (in)`. Switching units converts displayed margin values and the cropped page size readout without losing precision.
2. **Margin Controls** group:
   - Spin boxes: **Top**, **Bottom**, **Left**, **Right** (3 decimals for mm, 4 for in; allow negative values to expand toward `MediaBox`).
   - **Constrain Proportions** checkbox: when checked, the four margins keep their ratio. Changing one margin scales the other three by the same factor. Turning the lock on changes no values. If the edited margin was 0 there is no ratio to keep, so all four take the new value.
   - **Set To Zero** button: sets Top, Bottom, Left, Right to `0`.
   - **Revert To Selection** button: restores the margins to the values active when the dialog opened (i.e. `0` on initial open, or the initial baseline).
3. **Apply to** selector:
   - Shows **CropBox** (Stage 1 only; other boxes are disabled or noted as available in **Edit page boxes...**).
4. **Page Range** group:
   - Radio buttons: **All** or **From [N] To [M]** (1-based integer spin boxes bounded to `1..pageCount`).
   - **Apply to pages** combo box: **Even and Odd** (default), **Even only**, **Odd only**.
5. **Preview** area:
   - Renders the **first selected page** (lowest 1-based page index matching Range + Even/Odd filter; updated when range or even/odd changes).
   - Draws a clear dashed/colored rectangle on top of the preview showing the proposed `CropBox` (or an error state if invalid).
   - Label beneath the preview: **Cropped page size: W × H mm** (or **in**), updated live as margins or units change.
6. **Inline validation message label**:
   - Displays a clear plain-language reason whenever the current margins or range are invalid, and disables the **OK / Save** button until valid.
7. **Save target choice**:
   - Reuses the same in-place vs. new-file choice pattern as `editPageBoxes()` (`addSaveTargetChoice`), with **Save / Apply** and **Cancel** buttons.

## 5. Entry Points & Execution Flow

- **Action ID**: `actions::kFileCropPages = "file.cropPages"` in `app/ui/actions/ActionRegistry.h`.
- **Menu entry**: **File > Crop Pages...** in `app/MainWindow.cpp`.
- **Overlay panel button**: **Crop Pages...** button next to **Edit page boxes...** in `app/ui/panels/OverlaysSection.{h,cpp}`, emitting `cropPagesRequested()`.
- **Worker execution & cancellation**:
  - Guard against `referenceInTheWay()`, busy flags (`busy_`, `replaceBusy_`, `docBusy_`, `fixupBusy_`), and missing document/geometry.
  - Collect per-page `PageGeometry` for the targeted pages (or read it off the GUI thread if needed for multi-page documents) so each page's `crop[4]` is computed from *that page's* current `cropWidthPt`/`cropHeightPt` and checked against *that page's* `MediaBox`.
  - When saving in place: use `startInPlaceSave(std::move(job))` calling `pdffix::writePageBoxes(..., cancel, nullptr, nullptr, nullptr, &result.error)`.
  - When saving to a new file: run `pdffix::writePageBoxes(...)` off the GUI thread via `fixupWatcher_` / `QtConcurrent::run(...)`, a `QProgressDialog` with Cancel calls `cropCancel_.requestCancel()`; the progress dialog closes when the worker finishes.
  - Do not alter the existing `editPageBoxes()` code path for `TrimBox`, `BleedBox`, and `ArtBox`.

## 6. Validation Rules

Validation runs live in the dialog **and** is enforced again in `core/PageBoxes.cpp` before committing:

| Condition | Result | Message shown |
|---|---|---|
| Resulting crop width ≤ 0 or height ≤ 0 | Reject | "Crop margins leave no printable page area (width and height must be positive)." |
| Any margin is non-finite | Reject | "Margins must be finite numbers." |
| Resulting `CropBox` extends outside the page's `MediaBox` (beyond `0.025 pt` tolerance) | Reject | "CropBox falls outside the page's MediaBox (page N)." |
| Page range `From < 1`, `To > pageCount`, or `From > To` | Reject | "Page range must be between 1 and M with From ≤ To." |
| Range + Even/Odd filter selects 0 pages (e.g. From 2 To 2 with Odd only) | Reject | "The selected page range and even/odd filter match no pages." |
| Password-protected PDF | Reject | "Password-protected PDF cannot be edited." |
| Source page has invalid `MediaBox` or non-finite `CropBox` | Reject | Existing `PageBoxes` error message. |

For multi-page crops, if *any* targeted page fails `MediaBox` or positive-area validation (e.g. mixed page sizes in one document), the entire crop operation is rejected before writing and reports the first offending page number.

## 7. Verification Rules

1. `writePageBoxes()` stages the rewritten PDF to a temporary path via `publishVerifiedPdf()`.
2. Reopens original and staged PDFs with `PdfSeparationEngine`.
3. Verifies page count is unchanged.
4. Verifies every targeted page's resulting `CropBox` (both dimensions and position relative to `MediaBox`) matches the requested rectangle within `0.025 pt`.
5. Verifies every untargeted page's `media`, `crop`, `trim`, `bleed`, and `art` boxes are unchanged within `0.025 pt`.
6. If any verification check fails, `publishVerifiedPdf()` aborts without replacing the target file and returns the failure message.

## 8. Test Cases

### Core tests (`core/tests/crop_pages_test.cpp`)
1. **Margins on all pages**: apply uniform and asymmetric margins to a multi-page PDF; verify each page's new `CropBox` size and offset relative to `MediaBox`.
2. **Even / Odd filtering**: apply crop to even pages only, and separately to odd pages only; verify targeted pages changed and untargeted pages are unchanged.
3. **Page range**: crop a subset (e.g. pages 2–3 of a 4-page PDF); verify pages 1 and 4 are untouched.
4. **CropBox outside MediaBox rejected**: request negative margins pushing `CropBox` past `MediaBox`; verify `writePageBoxes()` returns `false` with an error and leaves the output/source untouched.
5. **No-area crop rejected**: margins that collapse width or height to ≤ 0 return `false` with `PdfPublishStatus::InvalidInput`.
6. **Untargeted pages unchanged**: confirm `media`, `crop`, `trim`, `bleed`, `art` match the original on every untargeted page.
7. **Verification failure path**: confirm a simulated or mismatched verification failure fails cleanly and does not publish/overwrite the target file.

### UI test (`app/tests/crop_pages_ui_test.cpp`)
1. Open `CropPagesDialog` offscreen with a fixture page/geometry and page count; verify default unit is `mm`, all controls exist (Top/Bottom/Left/Right, Constrain Proportions, Set To Zero, Revert To Selection, CropBox target, All / From–To range, Even/Odd combo, preview widget, "Cropped page size:" readout).
2. Switch units `mm` ↔ `in`, change margins, verify readout updates and invalid margins (zero/negative area or outside `MediaBox`) disable confirmation and display a validation message.
3. Verify `Set To Zero` and `Revert To Selection` behave as specified.

## 9. Out-of-Scope Ideas (Future Stages)

Do **not** implement in Stage 1:

- **Stage 2 — Change Page Size & Centring**: preset/custom paper sizes (A4, Letter, custom W×H), XOffset/YOffset, center artwork on page, optional scaling.
- **Stage 3 — Remove White Margins**: render/analyze page content bounds to auto-calculate tight margins around non-white ink/artwork across a single page or union of selected pages.

## 10. Open Questions / Decisions for Owner Approval

1. **Constrain Proportions behavior**: resolved. The ratio between margins is kept (see the behaviour above).
2. **Existing `editPageBoxes()` dialog**: keep it completely unchanged and add a separate **Crop Pages...** button in `OverlaysSection` (recommended, matching the request), rather than merging both dialogs.
3. **Cancel button during `fixupWatcher_` new-file save**: resolved. Cancel is shown in a progress dialog, as in `startInPlaceSave()`.
