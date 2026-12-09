# Integration report — ui-modern + phase5-images-barcodes

Controlled integration executed 2026-12-09 on the dedicated branch
`integration/ui-features` in the dedicated worktree `D:\ketan\github\pdffix_integration`.
`main`, `live-preview`, `ui-modern` and `phase5-images-barcodes` were not modified; nothing was
pushed, tagged or published.

## 1. Verified starting state

| Branch | Tip at start | Tip after integration |
|---|---|---|
| `ui-modern` | `57fea9f` | unchanged |
| `phase5-images-barcodes` | `c6b3765` | unchanged (its worktree untouched) |
| `integration/ui-features` | — | merge commit `5b92646` + integration commits |
| `main` | `a943941` | unchanged |
| `live-preview` | `af3de16` | unchanged |

Recalculated divergence at merge time: `ui-modern` vs `main` ahead 31 / behind 0; vs
`live-preview` ahead 30 / behind 0; vs `phase5-images-barcodes` ahead 37 / behind 2
(merge base `5d8c9d4`).

The user-supplied `app/resources/LibreXpress.ico` (16–256 px, 32 bpp, SHA-256
`3326651b…`) was already reviewed and committed on `ui-modern` (`d3c3bb9`) — resolved, carried
into the integration branch.

## 2. Integration result

- Merge `phase5-images-barcodes` → `integration/ui-features`: **auto-merged by the `ort`
  strategy with no textual conflict** (commit `5b92646`). The previously predicted
  `CMakeLists.txt` conflict did not materialize: phase5's seven-line addition applies cleanly
  inside ui-modern's expanded test block.
- Post-merge verification of the merged `CMakeLists.txt`: the barcode spike target (with its
  zxing-cpp include path and `ZXING_*` compile definitions) and **all** ui-modern targets
  (`librexpress_app`, LibreXpress, all 14 test targets) coexist intact.

## 3. Parallel-feature audit (image / barcode)

`spikes/phase5_barcode_spike.cpp` is a self-contained feasibility harness (119 lines): MuPDF
barcode-pixmap encoding (`fz_new_barcode_pixmap`) and ZXing decoding (`ZXing::ReadBarcode`) over
rasterized pages. It uses only MuPDF + the bundled ZXing-cpp headers — **no Qt interaction**, so
there is no coupling to `DesignTokens`, `ThemeManager`, `LibreXpressStyle`, QSS, `IconProvider`,
`ActionRegistry`, panels, `WorkspaceManager`, `StatusInfoBar`, `ZoomControl` or accessibility
conventions to reconcile. Preserved as-is per the "do not redesign unnecessarily" constraint.

**Production-feature status:** the spike is registered as a **standalone development executable
only** — it is not a CTest test and no barcode/image UI exists in the Qt application. The
production feature set accessible through the Qt interface is exactly the ui-modern feature set.
Image/barcode UI integration remains future work for the parallel branch (out of scope here).

**ZXing dependency provenance:** bundled snapshot under
`PDFFIX_MUPDF_ROOT/thirdparty/zxing-cpp` in MuPDF 1.28.7, **Apache-2.0** (Copyright Nu-book
Inc.; Copyright 2023 Axel Waggershauser), no version number declared in the bundled CMake
project. Already covered by `THIRD_PARTY_NOTICES.md` ("zxing-cpp — Apache-2.0 — bundled in
MuPDF"). Runtime packaging: the spike links the same prebuilt MuPDF statics as the app and adds
no DLL; the staged package therefore needs no additional runtime files for it.

## 4. Defect found and fixed during integration

**Golden-hash tripwire failed in the fresh worktree** (`render_hashes.txt does not match the
pinned checksum`): `core.autocrlf=true` plus no `.gitattributes` rule for
`testdata/golden/render_hashes.txt` checked the file out with CRLF, while the pinned SHA-256
(`d4eeab9f…` in `render_golden_test.cpp`) is computed over the committed LF blob. Every fresh
clone/worktree would have hit this. **Fixed** by adding
`testdata/golden/render_hashes.txt eol=lf` to `.gitattributes` and re-checking out the file —
verified: 1012 bytes, LF-only, SHA `d4eeab9f…` matches the pin. Not a hash regeneration.

**Missing generated fixture (resolved during final verification):**
`testdata/preflight_big.pdf` is gitignored by policy and absent from fresh worktrees, failing
`core_test::testLazyReverseRaster`. The previously referenced regeneration script did not exist
in the repository. **Fixed** by teaching `core_test` to regenerate the fixture on demand with
MuPDF's own PDF writer (`ensurePreflightBigFixture` in `core_test.cpp`): when the file is
missing it creates the 150-page document deterministically (fixed content,
`pdf_write_options::reproducible = 1`) and saves it to the testdata directory. Verified:
delete + run regenerates a byte-identical file (SHA-256 `12dbad64…` both runs) and the full
test passes with no manual copying. The `.gitignore` comment now documents this. The fixture
remains excluded from packages.

## 5. Combined test results (integration build, `build.bat`, exit 0)

| # | Target | Result |
|---|---|---|
| 1 | `core_test` | Passed (fixture auto-generated when missing) |
| 2 | `render_golden_test` | Passed — **23/23 golden hashes unchanged** |
| 3 | `settings_migration_test` | Passed |
| 4 | `about_info_test` | Passed |
| 5 | `splash_test` | Passed |
| 6 | `ui_smoke_test` | Passed — 0 unlabelled widgets |
| 7 | `theme_test` | Passed |
| 8 | `icons_test` | Passed — 37 Lucide SVGs + application ICO |
| 9 | `segmented_control_test` | Passed — no shortcut conflicts |
| 10 | `panels_test` | Passed |
| 11 | `workspace_test` | Passed |
| 12 | `workspace_layout_test` | Passed |
| 13 | `screen_geometry_test` | Passed |
| 14 | `accessibility_test` | Passed |

**14/14 pass; final combined test count is 14 CTest targets** (the parallel branch adds a build
target but no CTest test). No tests were removed; no golden hashes regenerated.

## 6. Barcode fixture verification

`phase5_barcode_spike --decode testdata/phase5_barcodes.pdf <dpi>` at the tested DPI set
300/384/600, compared page-by-page against `testdata/phase5_barcodes_expected.txt`
(`evidence/compare_barcodes.py`; full per-page report:
`evidence/barcode_comparison.md`). The spike is an **experimental feasibility harness** — a
standalone development executable, not a CTest test and not represented anywhere in the
production Qt application.

**Fixture size reconciliation:** the PDF has **20 pages**; the apparent 21 comes from
`phase5_barcodes_placement.csv`, which is 21 lines = 1 header row + 20 data rows
(`phase5_barcodes_expected.txt` has exactly 20 entries).

Results across the tested DPIs:

- **15 pages decode the exact expected text already at 300 dpi** (EAN-13 `5901234123457`,
  Code128 `PHASE5-128`, QRCode `PHASE5-QR`, DataMatrix `PHASE5-DM`), including rotated-page,
  spot-ink, rich-black, short-quiet-zone, low-contrast and low/high-ppi raster variants.
- **Page 15 (tiny)** decodes only at **600 dpi** — the lowest successful tested dpi for it.
- **Pages 9 (rotated bars) and 14 (asymmetric image) do not decode at any tested DPI**
  (300/384/600) — recorded as decode-limit findings of the experiment (its stated purpose),
  not integration defects. No wrong-text mismatches occurred anywhere.
- **Negative controls (17 striped-artwork, 18 blank) never decode** at any tested DPI.

**Decode thresholds are reported as the lowest successful tested DPI** (the tested set is
300/384/600; nothing below 300 was probed, so no true minimum is claimed):

| Classification | Pages |
|---|---|
| decode-ok @300 dpi | 1–8, 10–13, 16, 19, 20 (15 pages) |
| decode-ok, dpi-limited (600 dpi) | 15 |
| decode-limit finding (not decoded at tested DPIs) | 9, 14 |
| negative-control pass | 17, 18 |

## 7. Packaging verification

`scripts\package_windows.bat` run against the integrated Release build staged
`dist\LibreXpress-win64\` (exe with embedded application icon, Qt runtime + all plugin
directories, license notices). Verified: copied to `%TEMP%`, launched with a minimal PATH
(`System32;Windows`) opening the **multi-page** `bleed_mixed_2page.pdf`, exit 0. Confirmed the
package contains **zero `.icc`/`.icm` files** — the redistribution-unclear ICC test fixture is
excluded.

## 8. Remaining risks and outstanding manual QA

- Spike decode limits (pages 9/14 at tested DPIs) are recorded findings of the experiment; the
  spike remains experimental and out of the production build's user-facing feature set.
- Real-desktop QA (Narrator, OS theme switching, scaling, multi-monitor) remains pending, as in
  `RELEASE_QA_CHECKLIST.md`.
- Public-release blockers unchanged (ICC fixture rights, Qt source offer, AGPL obligations).

## 9. Recommendation

**GO for updating `main`**: fast-forward `main` to `integration/ui-features` (or merge —
`main` has no unique commits, so both are equivalent). Then integrate
`phase5-images-barcodes` work into `main` via the same already-merged content. Complete the
pending manual QA and resolve the ICC redistribution question before any public release.
