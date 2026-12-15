# QR-3 — Graphics-State Architecture and Design

Date: 2026-12-15  
Branch: `quality/core-print-remediation`

## 1. Overview
The Fixups processor in `core/Fixups.cpp` is refactored around an explicit, Qt-free graphics-state model (`State`) and a bounded read-only Form inheritance pre-pass (`scanDocumentForms`) plus a spot-definition conflict pre-pass (`checkSpotMappingConflicts`).

## 2. Graphics-State Representation
`State` tracks:
- **Geometry:** `width` (line width), `ctm` (current transformation matrix).
- **Fill color identity:** `cmykFillSpace` (true only for explicit `DeviceCMYK`), `blackFill` (true only for `DeviceCMYK` `(0, 0, 0, 1)` within `0.001f`), `dieFillSpace`, `dieFill`.
- **Stroke color identity:** `dieStrokeSpace`, `dieStroke`.
- **Overprint & OPM:** `fillOverprint` (`/op`), `strokeOverprint` (`/OP`), `opm` (`/OPM`, shared 0 or 1).
- **Text state:** `textMode` (`Tr`), `type3` (active font is Type 3).
- **Validity:** `stateKnown` (false when inside an unsupported/conflicting inherited Form state).

## 3. Operator Coverage
- **Stack:** `q`, `Q` (depth cap 128).
- **Fill color:** `k`, `g`, `rg`, `cs`, `sc`/`scn` (`op_sc_color`), `op_sc_pattern`, `op_sc_shade`.
- **Stroke color:** `K`, `G`, `RG`, `CS`, `SC`/`SCN` (`op_SC_color`), `op_SC_pattern`, `op_SC_shade`.
- **ExtGState:** `op_gs_op`, `op_gs_OP`, `op_gs_OPM`.
- **Path & Clipping:** `m`, `l`, `c`, `v`, `y`, `h`, `re`, `W`, `W*`, `n`, and all paint operators (`S`, `s`, `F`, `f`, `f*`, `B`, `B*`, `b`, `b*`).
- **Text:** `BT`, `ET`, `Tr`, `Tf`, `Tj`, `TJ`, `'`, `"`, `d0`, `d1`.

## 4. ExtGState Resources
- `gsFillOn`: `/op true /OPM 1` (used for black-text fill overprint; never touches `/OP`).
- `gsStrokeOn`: `/OP true` (used for stroke-only dieline overprint).
- `gsBothOn`: `/OP true /op true /OPM 1` (used only when both fill and stroke on a `B/B*/b/b*` path or fill+stroke dieline require overprint).
- `gsRestore[8]`: exact restoration of `(fillOverprint, strokeOverprint, opm)` across all 8 combinations.

## 5. Path Buffering & Clipping Preservation (H2)
Path construction operators (`m/l/c/v/y/h/re`) and pending clip (`W`/`W*`) are buffered until `n` or a paint operator:
- If no fixup applies: flush path + clip + paint/n unchanged.
- If fixup applies and `pendingClip == None`: emit `q` -> `[w]` -> `[gs]` -> buffered path -> paint -> `Q`.
- If fixup applies and `pendingClip != None`: emit `[w]` / `[gs]` **before** buffered path -> buffered path -> `W`/`W*` -> paint -> restore `[w]` / `[gs]` **after** paint, without `q`/`Q`, preserving the clip for all subsequent artwork.

## 6. Form XObject Inheritance (H3)
`options.recurse` is `0` for `Filter`. A bounded pre-pass (`scanDocumentForms`, depth <= 32, cycle-guarded) records each Form XObject's inherited `State` at every `Do` site:
- Uniform inherited state across all invocations: Form is filtered once initialized with that exact inherited `State`.
- Conflicting inherited states across invocations (or unsupported pattern/Type3 context): Form is left untouched and reported as skipped.

## 7. Spot-Definition Conflict Protection (M8)
Before `spot-mapping` runs (in both `previewFixups` and `applyFixups`), `checkSpotMappingConflicts` compares the alternate color space and tint-transform function (including stream bytes) of every `/Separation` definition matching any source or destination name. Any conflict aborts the mapping with a clear diagnostic.
