# UI baseline screenshots

Produced by `ui_smoke_test` (offscreen, 1500x900) with:

    set LX_UI_GRAB_DIR=testdata\ui_baseline\<theme>
    build\ui_smoke_test.exe

`light-default-style/` is the **pre-modernization** look (Phase 0 baseline): empty window,
the four tool tabs (Separations, Objects, Preflight, Fix-ups), the After (live preview) view and the
final state. They are for human before/after review, not an automated pixel gate: text rendering
and the auto-detected CMYK display profile (ISO Coated v2 300 % from CorelDRAW when present) vary
between machines. The rendering itself is guarded by `render_golden_test`, which is exact.
