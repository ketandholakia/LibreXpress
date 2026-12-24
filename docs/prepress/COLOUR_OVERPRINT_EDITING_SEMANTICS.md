# OE-5A: Integrated Colour and Overprint Editing Semantics

## 1. Rule Model (`pdffix::ReplaceRule`)

- `changeColor` (`bool`, default `true`): when `false`, source colour operands and ink identity are preserved (overprint-only rule).
- `fillOverprint` / `strokeOverprint` (`OverprintChange`: `Preserve`, `Enable`, `Disable`): independent fill (`/op`) and stroke (`/OP`) overprint requests. Default is `Preserve`.
- `opm` (`OpmChange`: `Preserve`, `Zero`, `One`): shared PDF overprint mode (`/OPM`). Default is `Preserve`.
- `channelScope` (`ChannelScope`: `FillAndStroke`, `FillOnly`, `StrokeOnly`): restricts which paint channel(s) a rule matches.
- **No-op rule:** `!changeColor && fillOverprint == Preserve && strokeOverprint == Preserve && opm == Preserve` is rejected and never queued.
- **Backward compatibility:** Rules constructed without OE-5A fields default to `changeColor = true`, `Preserve` for all three overprint controls, and `FillAndStroke`.

## 2. PDF Graphics-State & Overprint Isolation

- **PDF 1.7 `/OP` + `/op` interaction:** When an `ExtGState` sets `/OP` without `/op`, PDF semantics (and MuPDF `pdf_run_gs_OP`) set both `strokeOverprint` and `fillOverprint` to `/OP`. `Oe5aProcessor` models this identically and always emits explicit `/op`, `/OP`, and `/OPM` entries in generated `ExtGState` dictionaries (`PdffixOe5aGS0..7`).
- **Channel isolation:** `q ... gs ... paint ... Q` wraps non-clipping path paints; clipping paths (`W`/`W*`) emit `gs` before path construction and restore `gs` (plus original colour if changed) immediately after painting without wrapping `W`/`W*` in `q`/`Q`.
- **Shared OPM safety:** On combined fill+stroke operators (`B`, `b`, `B*`, `b*`, `Tr 2`, `Tr 6`), if one channel matches and requests a different `OPM` while the unmatched channel has active overprint (`true`), the operation fails closed rather than altering the unmatched channel's overprint mode.
- **Verified publication:** Both Live Preview (`replaceColorsInFile`) and Save As (`saveVerifiedReplacement` via `OutputTransaction`) reopen the staged PDF and verify `PageObjects` colours, `fillOverprint`, `strokeOverprint`, and `opm` before publishing.
