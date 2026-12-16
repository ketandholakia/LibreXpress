# QR-4 — MuPDF 1.28.7 Usage Feasibility Investigation (Stage D)

Verified against pinned MuPDF 1.28.7 source at `C:\src\mupdf` (`include/mupdf/pdf/page.h`, `source/pdf/pdf-run.c`, `source/pdf/pdf-interpret.c`, `source/pdf/pdf-layer.c`).

## 1. Available Usage-Aware APIs

| API | Location | Behavior |
|---|---|---|
| `pdf_run_page_with_usage(ctx, page, dev, ctm, usage, cookie)` | `pdf/page.h:215`, `pdf-run.c:390` | Runs `pdf_run_page_contents_with_usage_imp`, `pdf_run_page_annots_with_usage_imp`, and `pdf_run_page_widgets_with_usage_imp` with `usage` (`"View"` or `"Print"`). Note: `fz_run_page` / `pdf_run_page` simply call `pdf_run_page_with_usage(..., "View", cookie)`. |
| `pdf_new_run_processor(..., usage, ...)` | `pdf-op-run.c:3385` | Stores `proc->super.usage = usage;` so `pdf_process_contents`, `pdf_process_annot`, and XObject/marked-content OCG checks receive `"View"` or `"Print"`. Used by `ImageIdentityAdapter` (`core/ImageIdentityAdapter.cpp`). |
| `pdf_is_ocg_hidden(ctx, doc, rdb, usage, ocg)` | `pdf-layer.c:833` | Evaluates OCG/OCMD visibility for `usage`. |

## 2. Annotation & Widget Visibility (`pdf-interpret.c:1869-1928`)

`pdf_process_annot()` implements:
1. `PDF_ANNOT_IS_INVISIBLE | PDF_ANNOT_IS_HIDDEN` or `annot->hidden_editing`: skipped in **both** `"View"` and `"Print"`.
2. `PDF_ANNOT_POPUP`: skipped in both.
3. When `usage == "Print"`:
   - Requires `PDF_ANNOT_IS_PRINT` (`flags & 4`); otherwise skipped.
   - Calls `pdf_should_print_annot()` (skips `PDF_ANNOT_FILE_ATTACHMENT`).
   - Does **not** skip `PDF_ANNOT_IS_NO_VIEW` (`Print | NoView` annotations print).
4. When `usage == "View"`:
   - Skips `PDF_ANNOT_IS_NO_VIEW` (`flags & 32`).
   - Ignores `PDF_ANNOT_IS_PRINT` (screen-only annotations without `Print` flag are shown).
5. Evaluates `pdf_is_ocg_hidden(..., proc->usage, annot->/OC)`.
6. Renders normal appearance stream (`pdf_annot_ap`) with `pdf_annot_transform` (`q cm Do_form Q`). Widgets additionally require inheritable `/FT` and `/T` (`pdf-run.c:48-58`).

## 3. Optional Content Group (OCG) Visibility (`pdf-layer.c:660-830`)

`pdf_is_ocg_hidden_imp()` implements:
1. Reads `/OCProperties` default configuration (`/BaseState`, `/ON`, `/OFF`, `/Intent`).
2. Checks `/Intent` match when the configuration dictionary specifies non-empty `/Intent`.
3. Checks `/Usage` dictionary on the OCG: looks up `usage` (`"View"` or `"Print"`) and `<usage>State` (`"ViewState"` or `"PrintState"`).
   - If `<usage>State == /OFF`, returns `1` (hidden).
   - Otherwise returns `default_value` (from `/BaseState` / `/ON` / `/OFF`).

### Verified MuPDF 1.28.7 Limitations (No Shared MuPDF Patch)
1. **Base-OFF OCG with `/Usage /Print /PrintState /ON`:** `pdf-layer.c:766-770` checks `if (pdf_name_eq(ctx, es, PDF_NAME(OFF))) return 1; return default_value;`. It does **not** return `0` (visible) when `default_value == 1` (`/OFF` in default config) and `PrintState == /ON`, nor does it evaluate `/AS` (automatic-state application dictionaries).
   - **Supported pattern:** OCGs that are ON in default config with `/Usage /Print /PrintState /OFF` (View-only) or `/Usage /View /ViewState /OFF` (Print-only) work natively in MuPDF 1.28.7.
   - **Unsupported pattern:** OCGs listed in `/D /OFF` (or `/BaseState /OFF`) relying on `/Usage /Print /PrintState /ON` (or `/AS`) remain hidden in MuPDF 1.28.7. LibreXpress must detect and report this unsupported construct as a diagnostic rather than silently misrepresenting it or patching shared MuPDF.
2. **`/OCMD /VE` (Visibility Expressions):** `pdf-layer.c:778-782` contains `/* FIXME: Calculate visibility from array */ return 0;` (always treated as visible). LibreXpress should detect `/OCMD /VE` and report it as unsupported visibility metadata.

## 4. Non-PDF Page Fallback

For non-PDF documents (where `pdf_page_from_fz_page(ctx, page)` is `nullptr`), `fz_run_page(ctx, page, dev, ctm, cookie)` remains the safe fallback. For PDF pages, `pdf_run_page_with_usage(ctx, pdfPage, dev, ctm, usageStr, cookie)` executes the exact same contents/annots/widgets pipeline with explicit `"View"` or `"Print"` usage.
