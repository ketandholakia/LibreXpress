# UI modernization, Phase 0 verification notes

## Branch relationships
- `ui-modern` is based on `live-preview` (af3de16: live Before/After, ICC soft proof,
  double-click-to-open), which is **not yet merged into `main`**. Merging `ui-modern` first would
  bring those commits along; decide on `live-preview` first.
- The main checkout (`pdffix_desktop`) is on `phase5-images-barcodes` with uncommitted work by
  another agent. `ui-modern` lives in a separate worktree (`pdffix_live`) and was not rebased or
  merged onto anything. Expect a CMake conflict later: Phase 0 turned the app sources into the
  `librexpress_app` OBJECT library plus two tests, and phase 5 also edits `CMakeLists.txt`.

## Qt6::Svg
- Linked: `find_package(Qt6 ... Svg)` and `Qt6::Svg` on `librexpress_app`.
- Deployed: `windeployqt` places `Qt6Svg.dll`, `imageformats/qsvg.dll`, `iconengines/qsvgicon.dll`
  next to the exe (verified in `build/` and `build_dev/`).
- Licence: Qt Svg is LGPL-3.0 like the other Qt modules we use; `THIRD_PARTY_NOTICES.md` and the
  About credits already list Svg. Dynamic linking is kept.

## "argument error: cannot find color converter"
Printed by MuPDF (not an app error) when `stageSpotAppearance` asks for a Lab-based conversion of a
spot alternate. The RGB path works; plate coverage and composited pixels are unaffected (golden
hashes unchanged). Caveat: spot display colours use a naive device-RGB of the alternate, not ICC,
so they can differ from ArtPro. Fixing that touches the engine and needs separate approval.

## Test infrastructure portability backlog (Windows-specific today)
- CMake copies `qoffscreen.dll` into `platforms/` post-build (Windows deploy layout).
- `QT_QPA_FONTDIR=C:/Windows/Fonts` under `Q_OS_WIN` so offscreen screenshots have glyphs.
- `build.bat` / `windeployqt` only; no Linux/macOS build verified (DEVSETUP.md).
- Abstract these (per-platform font dir, `$<TARGET_FILE_DIR>` plugin handling) before claiming
  cross-platform support.

## Golden hashes
See `testdata/golden/README.md`.
