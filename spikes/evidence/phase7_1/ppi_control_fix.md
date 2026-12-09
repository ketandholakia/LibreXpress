# Phase 7.1 — PPI-control defect: evidence

## Defect (before)

`app/MainWindow.cpp` (`limitsChanged` handler) rewrote, on **any** Preflight-panel edit (TAC, line width, bleed, RGB
or resolution):

```cpp
activeProfile_.limits.minColorImagePpi = lim.minImagePpi;
activeProfile_.limits.minGrayImagePpi  = lim.minImagePpi;
activeProfile_.limits.minImagePpi      = lim.minImagePpi;
```

with `lim.minImagePpi` = the single panel spinner, itself loaded from `minColorImagePpi` in `applyProfileToControls`.
Profile with colour 300 / gray 200 / 1-bit 1200 → change TAC to 260 → gray silently became 300. (1-bit was never
written by the panel; it was only editable in the Limits dialog, which was already correct.)

## Fix (after)

* `core/PreflightLimitEdit.{h,cpp}` (Qt-free): `applyLimitEdit(limits, field, value)` changes exactly one field;
  the only coupling is the pre-existing legacy `minImagePpi` following colour, as the Limits dialog already does.
* `PreflightPanel`: three spinners (Color / Gray / 1-bit images, accessible names "Minimum color|grayscale|1-bit image
  resolution", range 10–2400 = the Limits dialog), `LimitsData` carries all three, new signal
  `limitEdited(PreflightLimitField)` emitted for the one edited control (never by `setLimits`); `limitsChanged` kept.
* `MainWindow`: the handler applies only the edited field; `applyProfileToControls` loads all three values.
* Profile JSON format unchanged (it already stored the three keys plus legacy `minImagePpi`).
* No rule, finding or message changed.

## Regression tests

| Test | Initial thresholds | Checks |
|---|---|---|
| `core_test::testPreflightLimitEditIndependence` | colour 300 / gray 200 / 1-bit 1200 | TAC, line width, bleed, RGB edits leave all three PPI limits (and legacy) bit-identical and change only their own field (`sameLimits`); each PPI limit editable alone; non-finite and null rejected; JSON save → load round-trip of all three before and after an unrelated edit |
| `panels_test` (PreflightPanel) | colour 300 / gray 200 / 1-bit 1200 | `setLimits` emits nothing; real spin-box edits of TAC, line width, bleed emit exactly their field and leave the PPI values; gray, 1-bit, colour each emit only their own field; coarse `limitsChanged` still once per edit; bleed mm → pt conversion |

Both pass in the full CTest run (`ctest_stage4.log`).
