# UI baseline screenshots

Produced by `ui_smoke_test` (offscreen, 1500x900) with:

    set LX_UI_GRAB_DIR=testdata\ui_baseline\<theme>
    build\ui_smoke_test.exe

`light-default-style/` is the **pre-modernization** look (Phase 0 baseline): empty window,
the four tool tabs (Separations, Objects, Preflight, Fix-ups), the After (live preview) view and the
final state. They are for human before/after review, not an automated pixel gate: text rendering
and the auto-detected CMYK display profile (ISO Coated v2 300 % from CorelDRAW when present) vary
between machines. The rendering itself is guarded by `render_golden_test`, which is exact.

`phase1-light/` and `phase1-dark/` hold the Phase 1 (design system foundation) screenshots in Light
and Dark themes (empty window, Separations/Objects/Preflight/Fix-ups panels, After preview banner,
About, Profile editor, and Page boxes dialogs), generated with:

    set LX_PHASE1_GRAB_DIR=testdata\ui_baseline
    build\theme_test.exe

`phase2-light/` and `phase2-dark/` hold the Phase 2 (Lucide icons, ActionRegistry, grouped toolbar,
Before/After SegmentedControl) screenshots in Light and Dark themes (Icons only, Icons and text,
Compact, 1280 px width, 200% HiDPI toolbar, Before/After, Live Preview on/off, disabled states),
generated with:

    set LX_PHASE2_GRAB_DIR=testdata\ui_baseline
    build\segmented_control_test.exe

`phase3-light/` and `phase3-dark/` hold the Phase 3 (extracted panels & widgets) screenshots in
Light and Dark themes (no document, Separations process/spot, Solo active, Page overlays, Objects
hover and multi-selection, Preflight findings and settings, Fix-ups collapsible sections, pending
Before/After preview, 260 px narrow dock, and 200% HiDPI panel render), generated with:

    set LX_PHASE3_GRAB_DIR=testdata\ui_baseline
    build\panels_test.exe

`phase4-light/` and `phase4-dark/` hold the Phase 4 (workspace polish: EmptyState, ZoomControl,
StatusInfoBar) screenshots in Light and Dark themes (empty workspace, no-document disabled states
with recent list, loaded workspace, zoom 50%/100% actual/200%/fit, live cursor ink readout,
Before/After preview banner, custom canvas background, 1280 px compact width, and 200% HiDPI
status bar), generated with:

    set LX_PHASE4_GRAB_DIR=testdata\ui_baseline
    build\workspace_test.exe

`phase5-light/` holds Phase 5 (docking & workspace management) screenshots — the four workspace
presets (Default, Inspect, Fix-ups, Focus) and a floating panel — captured by:

    set LX_PHASE5_GRAB_DIR=testdata\ui_baseline
    build\workspace_layout_test.exe
