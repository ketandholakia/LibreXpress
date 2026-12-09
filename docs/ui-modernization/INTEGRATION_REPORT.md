# Integration report — ui-modern + phase5-images-barcodes

Controlled integration executed 2026-12-09 on the dedicated branch
`integration/ui-features` in the dedicated worktree `D:\ketan\github\pdffix_integration`,
followed by final verification and the authorized **main promotion** (see §10–§12):
`main` was fast-forwarded from `a943941` to `2780378`. Nothing was pushed, tagged or
published.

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

## 10. Fresh-checkout verification (final gate before promotion)

A detached worktree `D:\ketan\github\pdffix_cleancheck` was created at the finalized tip
`2780378` and verified **with no fixture copying and no build-artifact reuse**:

- **`.gitattributes` LF rule under `core.autocrlf=true` confirmed on a fresh checkout**:
  `testdata/golden/render_hashes.txt` checked out LF-only with SHA-256 `d4eeab9f…` matching
  the pin in `render_golden_test.cpp`.
- `build.bat` (configure + build + ctest): **exit 0**. One transient infrastructure flake
  occurred on the first attempt — two parallel `windeployqt` post-build steps raced writing
  `Qt6Core.dll` — resolved by re-running `build.bat` (ninja resumes); no branch change.
- **14/14 CTest targets passed**, including `render_golden_test` with all **23 rendering
  golden hashes unchanged** (plus the pinned hash-file SHA-256 check at checkout).
- **`preflight_big.pdf` was generated automatically** by `core_test` at test time (file
  absent at checkout; created in place; identical SHA-256 `12dbad64…` to the integration
  worktree's regeneration — deterministic across worktrees).
- **Generator properties confirmed**: deterministic (delete + rerun → byte-identical file);
  does **not** mask invalid existing fixtures (a deliberately corrupted fixture fails loudly
  at `loadDocument`, exit 1; deleting it lets regeneration self-heal and the test pass).
- **MuPDF cleanup probe** (standalone, temporary): the generator's
  try/always/catch + context-drop pattern was exercised on the success path, on an
  injected mid-generation throw, and on a save-failure path — all unwound cleanly, and the
  context remained usable afterwards (this class of failure had been found and fixed
  earlier: dropping `fz_context` inside `fz_always` freed the still-active exception frame).
- **Application launch**: `build\LibreXpress.exe --no-splash testdata\cmyk_spot_test.pdf`
  opened the document (window title `cmyk_spot_test.pdf - LibreXpress`), closed gracefully,
  exit 0.

## 11. Promotion of `main`

- Pre-promotion checks: `main` at `a943941` verified as an **ancestor** of `2780378`
  (`git merge-base --is-ancestor`); `main` was **not checked out in any worktree** (its
  worktree absence means a ref update cannot conflict with the `pdffix_desktop` worktree,
  which sits on `phase5-images-barcodes` and keeps its uncommitted changes untouched).
- Update performed with **fast-forward-only semantics** via `git fetch . integration/ui-features:main`
  (a non-fast-forward would have been refused; no merge commit, no rebase, no force).
- Result: `main a943941..2780378` — **`main` now points exactly at the verified
  integration commit**.

## 12. Post-promotion verification on `main`

Detached worktree `D:\ketan\github\pdffix_mainverify` at `main` (`2780378`):

- Standard `build.bat` completed with **exit 0**. Two aborted attempts during the first
  full-parallel run were diagnosed as **environmental, not code**: (a) parallel `/LTCG`
  links of the MuPDF-static executables died silently on a memory-constrained machine —
  completed by resuming `cmake --build build -j 2` (ninja resumes; `build.bat` itself is
  unchanged); (b) the full test suite initially reported `core_test` failing with
  `0xc0000409` — root-caused via a debugger stack to `std::filesystem::temp_directory_path()`
  in the Fixups test throwing *Access denied* because the driving shell exported
  `TEMP=C:\Windows\TEMP` (not user-writable). With a user-writable `TEMP` the identical
  binary passes. Both quirks are recorded in `DEVSETUP.md`.
- **Full CTest suite: 14/14 passed** (`settings_migration_test` and the workspace tests
  among them, confirming settings/workspace migration remains operational);
  `render_golden_test` passed with all **23 golden hashes unchanged**.
- **Application launch**: `cmyk_spot_test.pdf` and the multi-page `bleed_mixed_2page.pdf`
  both opened (window titles confirmed), graceful close, exit 0.
- **Windows distribution staged** (`scripts\package_windows.bat`): 27 files, exactly one
  executable (`LibreXpress.exe`), **no test executables or spike probes**, **zero
  `.icc`/`.icm` files** (ICC redistribution question still unresolved, assets stay
  excluded), license notices + README present.
- **Package verified outside the source tree**: copied to `%TEMP%`, launched with a
  minimal `PATH` (`System32;Windows`) opening the multi-page `bleed_mixed_2page.pdf`,
  graceful close, exit 0.

## 13. Final state

| Ref | Commit |
|---|---|
| `main` | `2780378` (promoted; verified production build + full suite) |
| `integration/ui-features` | `2780378` + documentation-only commits (this update) |
| `ui-modern` | `57fea9f` (unchanged) |
| `phase5-images-barcodes` | `c6b3765` (unchanged, its worktree untouched) |
| `live-preview` | `af3de16` (unchanged) |

The promoted `main` commit is the verified code baseline; commits added to
`integration/ui-features` after the promotion are documentation-only (this report,
`DEVSETUP.md` environment notes). Release blockers are unchanged (ICC fixture rights,
Qt source offer, AGPL obligations; real-desktop QA pending) — no push, no tag, no release.
