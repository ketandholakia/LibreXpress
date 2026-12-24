# QR-4 — View and Print Visibility Semantics

## 1. Terminology Boundaries

- **PDF View usage (`RenderUsage::View`):** Evaluates page contents, annotations, widgets, and optional content according to screen-viewing rules (`"View"`).
- **PDF Print usage (`RenderUsage::Print`):** Evaluates page contents, annotations, widgets, and optional content according to printing rules (`"Print"`).
- **ICC Colour Conversion Rendering Intent:** Perceptual, Relative Colorimetric, Saturation, or Absolute Colorimetric colour-mapping intent; orthogonal to View/Print visibility.
- **Structural Inventory vs Painted Content:** A spot colourant in `/Resources /ColorSpace` or an image in `/Resources /XObject` may exist structurally even when hidden under `Print` usage (producing 0% painted coverage on the plate). Structural inventories (`ImageInventory`) are not erased when `Print` hides a placement.

## 2. Annotation & Widget Visibility Rules (MuPDF 1.28.7)

| Annotation Flags (`/F`) | View (`"View"`) | Print (`"Print"`) | Notes |
|---|---|---|---|
| `0` (screen-only, no `Print` bit) | Visible | **Hidden** | `PDF_ANNOT_IS_PRINT` (`4`) required for Print |
| `4` (`Print`) | Visible | **Visible** | Visible in both View and Print |
| `36` (`Print \| NoView`) | **Hidden** | **Visible** | Print-only watermark/markings; hidden on screen |
| `2` (`Hidden`) or `1` (`Invisible`), even with `Print` (`5`, `6`) | **Hidden** | **Hidden** | `Hidden` and `Invisible` suppress both View and Print |
| `PDF_ANNOT_POPUP` / `PDF_ANNOT_FILE_ATTACHMENT` | Popup hidden | Both hidden | MuPDF never prints Popup or FileAttachment |
| Widget without `/FT` or `/T` | **Hidden** | **Hidden** | MuPDF `pdf_run_annot_with_usage` requires inheritable `/FT` and `/T` |

## 3. Optional Content Group (OCG) Visibility Rules

| OCG Configuration | View (`"View"`) | Print (`"Print"`) | Support Status |
|---|---|---|---|
| Base ON, no `/Usage` | Visible | Visible | Supported |
| Base OFF, no `/Usage` | Hidden | Hidden | Supported |
| Base ON + `/Usage << /Print << /PrintState /OFF >> >>` | Visible | **Hidden** | Supported (View-only layer) |
| Base ON + `/Usage << /View << /ViewState /OFF >> >>` | **Hidden** | Visible | Supported (Print-only layer) |
| Base OFF + `/Usage << /Print << /PrintState /ON >> >>` (or `/AS`) | Hidden | Hidden (MuPDF 1.28.7 limitation) | **Unsupported** — detected & warned by `detectUnsupportedVisibility()` |
| `/OCMD` with `/VE` visibility expression | Treated as visible | Treated as visible (MuPDF 1.28.7 limitation) | **Unsupported** — detected & warned by `detectUnsupportedVisibility()` |
