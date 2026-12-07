# Phase 1 follow-up evidence

Release build (`build.bat`) and CTest: 1/1 passed. No Phase 2 changes.

## Performance

The earlier "about 8 seconds" was a GUI probe with an unconditional 8-second
sleep, not a measurement of **Check all pages**. Timed wall-clock from clicking
the button until the report dialog appeared: **0.936 s** on `preflight_big.pdf`
with Label flexo. Three Release core runs, 150 pages:

| Phase | Run 1 | Run 2 | Run 3 |
| --- | ---: | ---: | ---: |
| Object scan | 783.37 ms | 785.12 ms | 785.18 ms |
| Geometry | 0.98 ms | 0.91 ms | 1.02 ms |
| Page raster | 0 calls | 0 calls | 0 calls |
| All rule evaluation | 7.54 ms | 7.21 ms | 7.73 ms |
| Complete preflight | 810.97 ms | 811.93 ms | 812.92 ms |

An initial instrumented run, before the follow-up changes, measured 819.48 ms:
791.13 ms scan, 0.97 ms geometry, 7.97 ms rules, **no raster**.
The reverse-text candidate gate already existed at `fc02f3e`; this follow-up
avoids executing disabled reverse-text and hairline checks in the per-object
loop. CTest verifies zero raster calls for all 150 big pages, exactly one
for `reverse_small.pdf`, and zero when its rule is disabled. Changing the
single-page TAC spin box updated its finding in 0.295 s (UI automation
including input and inspection). Individual rule timings *before* and *after*
were not captured: the instrumentation reports their combined cost. The
claimed eight-second regression was not reproducible.

## Label flexo Copy report, page 1

`preflight_test.pdf`:

```text
Preflight report - preflight_test.pdf, page 1
[ERROR] 1 white object is set to overprint and will not print
[ERROR] 1 object uses registration color
[ERROR] 2 fonts are not embedded: Helvetica, Helvetica-Bold
[WARN] 1 object exceeds 300% total ink (highest 400%)
[WARN] 1 object uses RGB color
[WARN] 1 RGB image
[WARN] 1 color image is below 300 ppi (lowest 200 ppi)
[WARN] 2 black text objects are 100% K only and not set to overprint
[WARN] 1 image uses Indexed or ICCBased RGB/Lab color space
[WARN] The page has no TrimBox, so its trim size cannot be verified
[INFO] Spot color "PANTONE 300 C" on 1 object
[INFO] Spot color "PANTONE 485 C" on 2 objects
[INFO] 1 object has overprint set
```

`cmyk_spot_test.pdf`:

```text
Preflight report - cmyk_spot_test.pdf, page 1
[ERROR] 1 object uses registration color
[ERROR] 2 fonts are not embedded: Helvetica, Helvetica-Bold
[WARN] 1 object exceeds 300% total ink (highest 400%)
[WARN] 28 black text objects are 100% K only and not set to overprint
[WARN] The page has no TrimBox, so its trim size cannot be verified
[INFO] Spot color "PANTONE 300 C" on 1 object
[INFO] Spot color "PANTONE 485 C" on 3 objects
```

`bleed_short.pdf`:

```text
Preflight report - bleed_short.pdf, page 1
[WARN] 1 black text object is 100% K only and not set to overprint
[WARN] BleedBox extends only 1.0 mm beyond the trim (minimum 3.0 mm)
[WARN] 1 object reaches the trim edge but does not extend 3.0 mm into the bleed
```

`no_boxes.pdf`:

```text
Preflight report - no_boxes.pdf, page 1
[ERROR] 1 font is not embedded: Helvetica
[WARN] 1 black text object is 100% K only and not set to overprint
[WARN] The page has no TrimBox, so its trim size cannot be verified
```

`bleed_ok.pdf`:

```text
Preflight report - bleed_ok.pdf, page 1
[WARN] 1 black text object is 100% K only and not set to overprint
```

`rotated.pdf`:

```text
Preflight report - rotated.pdf, page 1
[WARN] 1 black text object is 100% K only and not set to overprint
```

`text_embedded.pdf`:

```text
Preflight report - text_embedded.pdf, page 1
[WARN] 3 black text objects are 100% K only and not set to overprint
[WARN] The page has no TrimBox, so its trim size cannot be verified
```

Compared with supplied v0.6 baseline: the existing messages and both spot
counts on `preflight_test.pdf` match. Registration-color and black-text findings
are intended new rules. The low-resolution image threshold changed from the
older generic threshold to Label flexo's 300 ppi; Indexed/ICC image and
missing-TrimBox warnings are new. On `cmyk_spot_test.pdf`, registration and
black-text warnings are new; on `bleed_short.pdf`, `bleed_ok.pdf`, and
`rotated.pdf`, black-text warnings are new. `no_boxes.pdf` and
`text_embedded.pdf` have no supplied v0.6 comparison, so their differences
cannot be classified against that baseline.

## New fixture checks

`image_icc.pdf` scanner IDs: 0 ICCBased RGB (300 ppi), 1 ICCBased CMYK
(300 ppi), 2 Indexed DeviceRGB (300 ppi), 3 DeviceGray 8-bit (300 ppi),
4 DeviceGray 1-bit (300 ppi). `image-colorspace` IDs **0, 2** only;
`rgb-image` IDs **0, 2**; `low-res-image-bitmap` ID **4** (Label flexo's
600 ppi threshold). ICCBased CMYK and DeviceGray are not color-space warnings.

`dieline_no_overprint.pdf`: one technical-spot warning for its one object.
`diecut_overprint.pdf`: no technical-spot warning, one overprint info.
`safe_margin.pdf`: one warning for its one text object.
`bleed_ok.pdf`: no safe-margin warning for background artwork. A core
unit test also covers a full-bleed background and an overprinting DieCut
alongside the offending objects.

## Exports and profiles

The checked-in HTML and CSV samples include current-page and all-pages exports
for `preflight_test.pdf` and `preflight_big.pdf`. The browser screenshot is
`html_browser.png`. The special-spot samples show escaping:

```html
Spot color &quot;Test &amp; &quot;A&quot; &lt;B&gt;&quot; on 1 object
```

```csv
1,"INFO","spot-color","Spot color ""Test & ""A"" <B>"" on 1 object",1
```

The profile screenshot shows a hand-edited JSON loaded with TAC 250, hairline
disabled, and registration severity Info. An unknown key and absent rule
fell back safely. The corrupt JSON dialog says `Expected string at byte 30`;
the active profile stayed unchanged. **Save profile as** in the app produced
JSON which parsed back as the edited name, TAC 250, disabled hairline and Info
registration. Original 15 PDFs in the SHA-256 baseline were unchanged.

Limitations: the one-page PDF export was not exercised in this follow-up;
no standalone per-rule before/after timing is available.
