# QR-3 — Supported Transformation Matrix

Date: 2026-12-15  
Branch: `quality/core-print-remediation`

| Category | Supported & Qualified | Conservatively Refused / Skipped |
|---|---|---|
| **Black-text overprint (H1, M6)** | Explicit `DeviceCMYK` `(0,0,0,1)` fill via `k` or `/DeviceCMYK cs ... sc/scn`, text modes `0`, `4`, and `2`/`6` when `!(OP && OPM==0)` | Near-black (`<0.999 K`), rich black, `DeviceGray`, `DeviceRGB`, spot black, Type 3 fonts, modes `1/3/5/7`, `2`/`6` with `OP && OPM==0` |
| **Path & clipping (H2)** | `S/s/F/f/f*/B/B*/b/b*` with or without `W`/`W*` clipping, `W n` | Tiling patterns, Type 3 glyph strokes (`d0`/`d1`) |
| **Form XObjects (H3)** | Single-invocation or uniform-inherited-state Forms (including nested Forms up to depth 32) | Shared Forms invoked under conflicting inherited states; cyclic or depth > 32 Forms |
| **Technical inks (M5)** | Configured dieline `Separation` spots on paths/text; fill/stroke tracked independently; cleared by `g/G/rg/RG/k/K/cs/CS/pattern/shade` | Normal brand/Pantone spots, `DeviceN` spots, images/shadings |
| **Spot mapping (M8)** | `Separation` spots with consistent alternate color space and tint-transform definitions | Same-name conflicting definitions; `DeviceN`; source/dest definition mismatch |
