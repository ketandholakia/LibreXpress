# LibreXpress user guide (UI modernization)

This guide covers the modernized LibreXpress interface. Everything described here is also
reachable from the in-app Help → Keyboard shortcuts reference (`F1`).

## Getting started

- Launch `LibreXpress.exe`. The workspace shows a welcome card: click **Open PDF...** (`Ctrl+O`),
  drag a PDF onto the window, or double-click the workspace.
- Recent documents (up to five) appear on the welcome card and are never opened automatically;
  missing files are removed from the list safely. `Clear` empties the list.
- The page renders with the separations composited; hover shows ink percentages and TAC in the
  status bar.

## Themes and canvas

- **View → Theme**: Light, Dark, or System (follows Windows). The choice persists.
- **View → Canvas background**: Neutral gray (default), Dark gray, Light gray, White, Custom
  color..., or Follow application theme. The canvas only affects the area *around* the page —
  rendering, soft proofing and overlays never change.
- Overlay indicator colors (page boxes, safe margin, die-line, wireframe) are fixed semantic
  colors and identical in both themes.

## Toolbar display modes

**View → Toolbar**: *Icons only*, *Icons and text* (default), or *Compact*. Also available from
the toolbar context menu. Important controls (Before/After, Live, Page, Raster, Profile) keep
visible labels in every mode.

## Separations panel

- Each ink row shows the profile-derived swatch, the ink name (spot inks carry a `Spot` badge),
  an eye toggle, a distinct `S` Solo button and the exact coverage value with a compact bar.
- Click the eye or press `Space` on a row to toggle visibility; click `S` or press `S` to solo.
  `All` / `None` show or hide every ink.
- **Page overlays**: MediaBox, CropBox, BleedBox, TrimBox, ArtBox, Safe margin, die-line
  highlight and Wireframe, each with its fixed color key. `Edit page boxes...` writes checked
  boxes to a new PDF.

## Objects panel

- **Under cursor** describes the object beneath the pointer.
- **Current selection** shows the count, bounds and reference object; the quick buttons run
  Same fill (`Ctrl+Shift+F`), Same stroke (`Ctrl+Shift+S`) and Clear (`Esc`).
- **Colors on page** lists every color with fill/stroke usage. Double-click selects all objects
  using it; right-click offers color replacement and spot-to-CMYK conversion.

## Preflight panel

- **Limits & TAC** (collapsible) edits the same limits as the active profile: TAC limit, color
  tolerance, minimum line width, image resolution, minimum bleed and the RGB flag.
- **Findings** lists errors, warnings and notes with live counts; the `All` / `Err` / `Warn` /
  `Info` chips filter the list. Double-click a finding to select its objects.
- `Copy report`, `Export...` and `Check all pages...` behave as before.

## Fix-ups panel

Four collapsible sections: **Fix-ups** (hairlines, 100% K text, die-line overprint, spot name
mappings), **Bleed** (mode + Preview all pages / Save fixed PDF as... / Preview bleed in
viewer...), **Report** (with a pending-changes badge), and **Legacy colour-replacement rules**.
Sections remember their expanded/collapsed state.

## Before/After and Live Preview

- `Before` and `After` are a segmented control; `After` enables when edits are pending.
- **Live preview** (`Live`) rebuilds the preview automatically; the status bar shows
  `PREVIEW - changes not saved (Ctrl+B: original)` while the temporary preview is displayed.
- `Ctrl+B` toggles between original and preview.

## Export for Print (TIFF)

Choose **File → Export → Export for Print…** to create verified TIFF output. The dialog inspects
the selected source in the background and previews the core export plan before writing anything.
It exports a private immutable copy of the **Original** PDF by default; **Accepted After preview**
appears only when a current, accepted preview exists and shows its revision. Viewer selection,
hover, page zoom, canvas, proof profile and plate visibility never change exported pixels.

- Select the current page, all pages, or a validated range (`1-3,5,8-`); choose Media, Crop, Trim,
  Bleed or Art box. Mixed page sizes are planned per page.
- TIFF outputs include composite CMYK, direct RGB, grayscale, or separated process/spot/technical
  plates. Plate names remain exact identities; classification is advisory. Ink selection defaults
  to all reported inks. **Copy visible viewer inks** only copies the current visibility as an
  initial selection.
- Choose DPI, layout, TIFF compression/container, rendering strategy, antialiasing, polarity,
  photometric interpretation and mirroring. The planner refuses unsupported/unsafe combinations;
  requested DPI is never silently reduced. Memory and temporary-disk values are estimates, not OS
  resource guarantees; the displayed temporary-disk total includes both immutable source snapshots,
  while the planner's output-staging limit covers staged outputs/adjusted copies only.
- 1-bit plates use a fixed threshold and are explicitly labelled **Threshold — Not Screened**.
  They are not halftone screening, calibrated film, minimum-dot control or RIP output. If a page
  requires full-page rendering, the selected strategy and memory limits are validated before export.
- Existing files are never overwritten. Files are staged, decoded/verified and transactionally
  published. Progress reports job state and file/band work; cancellation waits for a safe render
  checkpoint. A late cancellation does not remove already committed files.
- Named presets store TIFF options in user settings. Import/export use versioned JSON and omit source
  paths, output folders/names, and document-specific ink selections.

Pending qualification: ICC profile embedding and destination-profile CMYK conversion are not
available; RGB is not a CMYK soft proof. BigTIFF completed outputs above 4 GiB and compatibility
with third-party RIPs/CorelDRAW are not qualified. These limitations are repeated in the export
plan/result and the Phase 8.3/8.4 reports.

## Zoom controls

Status-bar zoom control: zoom out, a logarithmic slider (1%–6400%), zoom in, an editable
percentage with presets, Fit to window (`Ctrl+0`), Fit width, and Actual pixels (`Ctrl+1`).
Zoom changes display scale only — the rasterization width is separate. Mouse wheel and
`Ctrl+=` / `Ctrl+-` work as before; the sharp-zoom detail ppi appears next to the proof
indicator.

## Workspaces, docking and floating

- **View → Workspace**: *Default*, *Inspect*, *Fix-ups*, *Focus*, *Restore previous workspace*,
  *Save current layout*, *Restore saved layout*, *Reset layout*.
- **View → Workspace → Panels** (or `Ctrl+Shift+1…4`) shows and hides each panel.
- Every panel docks left or right, floats, tab-stacks and resizes; the layout persists across
  restarts. `Reset layout` returns to the Default arrangement; legacy stateV2 settings are
  preserved but superseded by stateV3.
- `F11` (Focus canvas) returns keyboard focus to the document.

## Keyboard shortcuts

Press `F1` (Help → Keyboard shortcuts) for the complete, always-current list generated from the
action registry: `Ctrl+O` open, `Ctrl+Q` quit, `Ctrl+0` fit, `Ctrl+1` actual pixels, `Ctrl+=` /
`Ctrl+-` zoom, `Ctrl+R` replace color, `Ctrl+Shift+A` save with replacements, `Ctrl+B` toggle
Before/After, `Esc` clear selection, `Ctrl+Shift+F/S` same fill/stroke.

## Images Inspection Panel (`Ctrl+Shift+5`)

- **Placements / Resources**: Switch between per-placement observations and deduplicated image resources.
- **Select & Navigate**: Double-click (or press `Enter`) on a row to select and reveal the image on the page, navigating across pages when needed. Use **Reveal** to pan to the image at your current zoom, or **Zoom** to fit it in the viewport.
- **Resource Reuse (`<` / `>`)**: Step through all verified placements of a reused resource across the current scope.
- **Before / After & Live Preview**: In Before mode, the Images panel inspects the original PDF; in After / Live Preview mode, it inspects the active preview revision.

## Mouse Hover Inspector & ICC Plate Rendering

- **Hover Inspector (`View > Hover inspector`)**: Resting the pointer over an object displays a theme-aware floating card with object kind, declared fill/stroke colours, overprint status, position (mm), and sampled C/M/Y/K/TAC values.
- **ICC Plate Rendering**: Plate separations render with ICC enabled into the document's CMYK output intent (or built-in CMYK fallback), keeping `DeviceCMYK` plates intact while colour-managing RGB/Lab/ICC content.
