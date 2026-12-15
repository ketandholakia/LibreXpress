# QR-3 — Overprint and Clipping Semantics

Date: 2026-12-15  
Branch: `quality/core-print-remediation`

## 1. Fill vs Stroke Overprint & Shared OPM (ISO 32000-1 §8.6.7)
- Fill overprint (`/op`) and stroke overprint (`/OP`) are independent boolean graphics-state flags.
- Overprint Mode (`/OPM`) is a single shared integer (`0` or `1`) in the graphics state:
  - When `OPM = 0` (PDF default), painting `DeviceCMYK` `(0, 0, 0, 1)` with `/op true` still paints `0` onto Cyan, Magenta, and Yellow and **knocks them out**.
  - When `OPM = 1`, zero-valued C/M/Y channels in `DeviceCMYK` do not erase underlying C/M/Y plates.
- `gsFillOn` sets `/op true /OPM 1` without touching `/OP`.
- `gsStrokeOn` sets `/OP true` without touching `/op` or `/OPM`.
- `gsBothOn` sets `/OP true /op true /OPM 1` only when both fill and stroke on a `B/B*/b/b*` path require overprint.
- `gsRestore[8]` restores the exact `(fillOverprint, strokeOverprint, opm)` state after every targeted paint/show.
- Combined fill+stroke text (`Tr 2` or `Tr 6`) with `strokeOverprint == true && opm == 0` is conservatively skipped because switching shared `OPM` to `1` would alter the stroke's overprint mode.

## 2. Path Construction & Clipping Lifetime (ISO 32000-1 §8.2, §8.5.4)
- Path-building operators (`m`, `l`, `c`, `v`, `y`, `h`, `re`) and clipping operators (`W`, `W*`) are buffered until `n` or a paint operator (`S`, `s`, `F`, `f`, `f*`, `B`, `B*`, `b`, `b*`).
- When no clip is pending, state changes are bracketed in `q ... [w] [gs] <path> <paint> Q`.
- When `W` or `W*` is pending, `[w]` / `[gs]` are emitted **before** `<path>`, followed by `<path> W/W* <paint>`, and `[w]` / `[gs]` are restored **after** `<paint>` without `q`/`Q`, preserving the clipping region for all subsequent artwork.
