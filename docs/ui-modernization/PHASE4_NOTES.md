# UI modernization — Phase 4 document workspace & usability polish

## 1. Components introduced

| Component | Path | Responsibility |
|---|---|---|
| `EmptyState` | `app/ui/widgets/EmptyState.{h,cpp}` | Centered themed welcome card hosted inside `PageView` over the independent canvas surround: Lucide `file-text` icon, `"Open a PDF document"` heading, primary `"Open PDF..."` button bound to the registered `file.open` action, `Ctrl+O` & drag-drop/double-click hints, and a lightweight optional recent-files list (`QSettings("files/recent")`, max 5, never auto-opened, missing files pruned safely). |
| `ZoomControl` | `app/ui/widgets/ZoomControl.{h,cpp}` | Compact desktop zoom bar: Zoom out (`zoom-out`), logarithmic slider (`1%–6400%`), Zoom in (`zoom-in`), editable percentage combo with presets (`25%`–`800%`) and invalid-input rejection, Fit to window (`maximize-2`), Fit width (`move-horizontal`), and Actual pixels 1:1 (`scan-search`). |
| `StatusInfoBar` | `app/ui/widgets/StatusInfoBar.{h,cpp}` | Compact unified status bar hosting a fast-path layout-stable left readout/message slot (`QSizePolicy::Ignored` horizontal to prevent layout churn during high-frequency mouse moves), existing `QLabel#previewBanner`, page counter, page dimensions (`pt` with `pt` + `mm` tooltip), display-only CMYK soft-proof indicator (`Proof: ...`, never inferring document color space), sharp-zoom detail PPI, and embedded `ZoomControl`. |

## 2. Zoom model & state ownership

- **`PageView` remains the single source of truth** for viewport zoom (`scale_`, clamped to
  `[0.01, 64.0]` = `1%–6400%`; adjusted `kMinScale` from `0.02` to `0.01` to support the full
  1%–6400% range).
- `scale_ == 1.0` (`actualSize()`, `"Actual pixels"`) maps 1 base-raster pixel to 1 screen pixel;
  it is kept strictly distinct from `fitToWindow()`, `fitToWidth()`, and physical print size.
- Display zoom never alters the base rasterization resolution (`resolutionCombo_`); when zoomed in
  past the base raster, the existing sharp-zoom detail renderer runs automatically and reports its
  effective PPI in `StatusInfoBar`.
- Bidirectional synchronization (`PageView::zoomChanged` ↔ `ZoomControl::zoomRequested`) uses
  `syncing_` + `QSignalBlocker` and epsilon comparison in `PageView::setZoom()` to guarantee zero
  recursive signal loops (verified by `workspace_test`).
- Registered `view.zoomIn` (`Ctrl+=`), `view.zoomOut` (`Ctrl+-`), and `view.fitWidth` in
  `ActionRegistry` and the `View` menu with zero shortcut conflicts.

## 3. Additional pinned Lucide icons (v0.469.0)

Four additional verbatim Lucide `0.469.0` SVGs from the same pinned commit
(`ea0ac2f92b073b82ef851e11d6d179a9a419e640`, ISC license) were added to
`app/resources/icons/lucide/` and recorded with SHA-256 checksums in
`app/resources/icons/lucide/README.md`: `file-text`, `zoom-in`, `zoom-out`, `move-horizontal`
(35 embedded Lucide icons total, all verified by `icons_test`).

## 4. Accessibility & responsive checks

- `EmptyState` renders inside a `@surface@` card (`16.7:1` Light / `11.7:1` Dark text contrast),
  guaranteeing readable contrast regardless of user-selected custom canvas background color.
- All interactive controls in `EmptyState` and `ZoomControl` support `Qt::StrongFocus`, tooltips,
  and accessible names; `ui_smoke_test` continues to report `0 unlabelled interactive widget(s)`.
- At `1280 × 800` window width (including with an active After preview banner), all `StatusInfoBar`
  segments fit with zero clipping and zero overlap (`workspace_test` + `width_1280px.png`).
- Live interactive Windows OS Light/Dark theme toggling under `View → Theme → System` remains a
  documented manual QA check (`PHASE1_NOTES.md`).
