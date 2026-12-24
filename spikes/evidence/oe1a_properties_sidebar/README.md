# OE-1A automated sidebar evidence

These PNGs are **Qt offscreen automated captures**, not photographs of a
real desktop and not DPI/assistive-technology qualification.
Produced by `app/tests/oe1a_properties_panel_test.cpp` using
`LX_OE1A_GRAB_DIR`. See
`docs/prepress/OE1A_PROPERTIES_SIDEBAR_REPORT.md` for scope and gates.

## Inventory

| Captures | Provenance |
|---|---|
| `light_vector.png`, `light_text.png`, `light_image.png`, `light_mixed.png`, `light_empty.png` | Standalone panel, synthetic summary/empty state |
| `dark_vector.png`, `dark_text.png`, `dark_image.png`, `dark_mixed.png` | Same standalone panel after live Dark change |
| `light_narrow.png` | Standalone panel at requested 260 px width |
| `light_floating.png` | Synthetic image panel in a floating Qt dock |
| `workspace_default_hidden.png` | MainWindow Default with Properties hidden |
| `properties_visible.png` | User-opened Properties in MainWindow |
| `inspect_tabified.png` | Inspect; Objects active with Properties available as a tab |
| `focus_all_docks_hidden.png` | MainWindow Focus with all docks hidden |
| `focus_properties_data.png` | Explicit grab of hidden panel data, **not** a visible panel in Focus |
| `canvas_before_selection.png`, `canvas_after_selection.png` | Same PageView before/after empty → vector selection |
| `preview_before_selection.png`, `preview_after.png` | Existing Before/After preview lifecycle |
| `properties_floating.png` | MainWindow with Properties floated |

Standalone summaries are synthetic test inputs, not scanner measurements.
They intentionally pass no ICC display transform, so swatches show an
unavailable marker. MainWindow uses the normal existing display transform.
Real fixtures include the rotated CropBox/UserUnit OE-1 fixture,
`phase7_images.pdf`, `phase3_black_overlap.pdf` and `cmyk_spot_test.pdf`.

The canvas pair differs by selection overlay only. The regression compares
geometry/zoom/visible page bounds, not screenshot identity. Offscreen Qt
may negotiate a taller window after presets; screenshots are not evidence
of physical desktop dimensions.

The image panel has more rows than fit in the captured height: image
metadata is below the fold and accessed by vertical scrolling. Its values
are asserted by the panel test, rather than all appearing in a single PNG.
The empty and narrow standalone PNGs are Light captures; Dark data states
and live Light/Dark/System changes are tested, but there is no separate
Dark empty-state PNG in this inventory.

## Final automated gates (`f03e972`)

- `release_build.log`: local Release build passed.
- `ctest.log`: serial CTest, **34/34 passed**, 231.62 s.
- `fresh_release_build.log`: separate committed-checkout Release build passed.
- `fresh_ctest.log`: serial fresh-checkout CTest, **34/34 passed**, 197.50 s.
- `panel_test.log`: extra standalone panel/matrix run passed; the missing
  file warning is intentional failed-open coverage.
- `golden.log`: **23/23 golden cases passed**. Manifest SHA-256 remains
  `8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C`.

No golden hashes were regenerated. Local and fresh tests ran serially,
one suite after the other, to avoid shared settings/temp-file interference.
Live desktop/docking/DPI and screen-reader review remains an owner
acceptance task. Earlier timed-out build attempts were rerun; only the
completed final logs are supplied here.
