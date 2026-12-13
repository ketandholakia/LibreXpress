# OE-2 Ink Component Inspector evidence

All PNG captures are **automated Qt offscreen captures**, not real-desktop,
fractional-DPI or assistive-technology qualification.

- `ink_component_inspector_test` produces standalone widget captures when
  `LX_OE2_GRAB_DIR` is set. `scanned_*` captures use real production MuPDF
  callbacks and the existing page-plane inventory for authored fixtures.
  Other widget captures use explicitly synthetic model snapshots.
- `oe1a_properties_panel_test` produces MainWindow/workspace/canvas captures
  when `LX_OE1A_GRAB_DIR` is set. Its canvas pair for inspector updates uses
  the same document, page, selection, window dimensions and zoom. It
  asserts geometry/zoom/visible bounds and dock-tab stability.
- `measure_regression.py` compares accepted OE-1A and current scanner
  equivalence programs serially, five runs each. It measures whole
  regression-program wall time and OS process peak working set, not pure
  scanner CPU, heap allocation peaks or a production throughput SLA.
- `testdata/oe2_inks/expectations.json` contains independently authored
  fixture expectations and source SHA-256. Regeneration was byte-identical
  for all initial 39 PDFs and the manifest. A 40th fixture subsequently
  qualifies an exact reserved-process colourant in a Separation; the
  existing 39 PDFs remained byte-identical.

## Final results

- Production implementation `25ac06a`, final strengthened test HEAD `661c869`.
- `release_build.log`, `ctest.log`: Release passed; **37/37**, 212.36 s.
- `fresh_release_build.log` records the initial full independent build;
  `fresh_final_rebuild.log`, `fresh_ctest.log` record the final committed
  checkout: Release passed; **37/37**, 122.91 s.
- `golden.log`, `golden_sha256.log`: **23/23**, approved manifest unchanged.
- `scanner_equivalence.log`: **10,634 checks, zero failures**; 63 files /
  261 pages / 16,440 legacy objects unchanged, zero generated inputs skipped.
- `scanner.log`, `model.log`, `ui_capture.log`: real callback qualification,
  synthetic aggregation/layout timing and 40 repeatable fixture scans.
  Malformed-resource warnings in the scanner log are intentional.
- `performance_qualified.json` is the final five-run serial comparison;
  `performance.json` is an earlier run retained to show measurement variance.
- `ninja_pools.log`, `fresh_ninja_pools.log`: actual generated compile=4 /
  link=1 pools and target attachments.
- `fixture_integrity.log`: all **40 input PDF SHA-256 checks passed**.
- `canvas_capture.log`, `canvas_hashes.log`: global page placement/pan,
  canvas size/zoom/visible bounds and dock state remained unchanged; the
  inspector-update before/after PNGs are byte-identical.

Golden reference:
`8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.
No golden references were regenerated and no input PDF was rewritten.
Full results, qualification boundaries, known limitations and manual
acceptance procedure are in `docs/prepress/OE2_INK_COMPONENT_INSPECTOR_REPORT.md`.

## Screenshot interpretation

`capture_inventory.json` lists all **51 automated PNGs**, dimensions and
SHA-256 values.

`widgets/scanned_*` are actual production scanner/inventory observations;
the remaining standalone `widgets/` images are synthetic state/layout
tests. `workspace/` captures the real MainWindow using PDF fixtures.
`workspace/properties_floating_dock.png` captures the actual floating dock;
`focus_properties_data.png` is a forced grab of hidden data, **not** a
panel shown in Focus. Empty/narrow/vector/text/image workspace PNGs retained
from the extended OE-1A test are Properties regression captures; use
`widgets/` for detailed OE-2 ink states.

The final standalone captures use `C:/Windows/Fonts` like existing UI tests;
an earlier square-glyph offscreen capture attempt was corrected and
recaptured. Long names/states can elide at narrow widths; full tooltips and
accessible text remain available. Some lists require vertical scrolling.
None of this is real-desktop, fractional-DPI or screen-reader qualification.
