# QR-5: Technical Spot-Ink Composite Conversion Policy (M4)

**Implementation Commit:** `e6adf28`

## 1. Resource Inspection in Composite Modes (`ExportRasterizer::inspectDocument`)

Composite modes (`CompositeCmyk`, `CompositeRgb`, `Gray`) now run `h_scanPageInks()` (covering patterns, Type 3 fonts, soft masks, and annotation appearances) and, whenever spots are present, `h_measurePage()` under `RenderUsage::Print` using `fz_device_cmyk`.

## 2. Planner & Backend Enforcement

- **Default (`SpotFoldPolicy::OmitFromComposite`):** Print-visible technical inks (`White`, `Varnish`, `Foil`, `DieCut`, `Crease`, `OtherTechnical`) are omitted from composite output and an informational warning (`ink.technical_omitted`) names them and recommends Separation TIFF.
- **Folding (`SpotFoldPolicy::FoldIntoComposite`):**
  - If page ink identity is unavailable (`!identityAvailable`), `planExport()` fails closed (`ink.technical_identity_unknown`) with no bypass.
  - If `CompositeInkPolicy::acknowledgeTechnicalInkFold == false` (default), both `planExport()` and `TiffExportBackend::exportComposite()` reject the job with `ink.technical_fold_unacknowledged`, naming the affected technical inks and recommending Separation TIFF.
  - If `acknowledgeTechnicalInkFold == true`, `planExport()` emits warning `ink.technical_fold_acknowledged` and records the folded inks.
  - Ordinary spot inks (`InkCategory::Spot`, e.g., `PANTONE 485 C`) do not trigger technical-ink refusal.
  - `acknowledgeTechnicalInkFold` cannot bypass QR-4A `render.unsupported_visibility` refusal.
- **UI (`ExportForPrintDialog`):** Displays `exportAcknowledgeTechnicalFold` checkbox when technical-ink folding applies and wires it to `settings.compositeInks.acknowledgeTechnicalInkFold`.
