# Ink / overprint feasibility decision matrix — investigation checkpoint

**Development-only research, not product support.** MuPDF headers/source are
1.28.7 at `C:\src\mupdf`; compiled/rendered cases remain pending the M1
identity gate. `NOT PROVEN` is not a success. Do not turn on UI ink checkboxes.

| Operation / ink behavior | PDF/MuPDF 1.28.7 observation | Gate status |
|---|---|---|
| DeviceCMYK numeric edit | `/k` (fill) and `/K` (stroke) carry four operands; `pdf-op-run.c` has separate `pdf_run_k/K`. | Plausible M2; **not proven** object-scoped. |
| Existing `/Separation` tint | `/scn`/`/SCN` numeric tint and original colour-space resource; `pdf-colorspace.c` loads the alternate and tint function. | Plausible if resource untouched; **not tested**. |
| Existing multi-spot `/DeviceN` | Ordered components map to colorant names; tint function takes `n` inputs (`pdf-colorspace.c`). | **Not tested**; unsupported until components/resources and planes verified. |
| Combined CMYK + spots | A DeviceN colorant array can name process and spot inks; conversion/overprint depends on supported destination separations. | **Not tested**; do not substitute converted CMYK. |
| Add new ink to existing colour space | Changes resource/colorant list, component count and tint transform inputs; cannot just add a numeric row. | **Unsupported** without a separate resource-construction qualification. |
| White, varnish, die-line | Named spot identities and actual plates, not display RGB; exact RIP behavior depends on plate handling. | **Not tested**; require independent plate/RIP check. |
| Fill OP /op | `pdf-interpret.c` dispatches `/OP` before `/op`; `pdf-op-run.c` applies `/OP` to fill **and** stroke, `/op` to fill only. | To set stroke without disturbing fill, explicitly preserve/restore effective fill `/op` or use isolated `q/gs/Q` and prove it. No successful edit yet. |
| Stroke OP /OP | `/OP` setting also changes fill by inheritance; `/op` can override fill afterward. | **Unsafe** to write `/OP` alone for a stroke-only edit. |
| OPM 0/1 | `/OPM` is dispatched once and stored into **both** fill/stroke color params. Draw device under specific CMYK conditions protects zero components only with OPM=1 (`draw-device.c`). | Shared state; no separate persistent fill/stroke OPM. Actual plates not tested. |
| OP / OPM Preserve | No change to inherited effective value, not a new false/0 entry. | Requires scoped effective-state capture; **not proven**. |
| Zero tint vs absent ink | OPM=1 may protect zero process components; absent source colorants can protect matching destination components on DeviceN path. | Not equivalent; **plate test required**. |
| Independent per-ink OP checkbox | No independent per-colorant Boolean in `/OP`, `/op`, or `/OPM`. MuPDF `draw-device.c::set_op_from_spaces` derives protection by colorant membership and destination. | **NO-GO by default.** Investigate paint-splitting only if it can preserve all resources, overlap and plates; external qualification required. |
| No colour (remove fill/stroke) | Combined `B/b` paint and text rendering modes are not a simple “set tint to zero” operation; clipping/text side effects possible. | **Not proven**; cannot remove paint by zeroing ink. |
| Sample compatible object colour | Scanner captures original components and colorants plus derived CMYK/RGB. | Read-only sample plausible; exact source colour-space resource identity not currently in `ObjColor`; no edit claim. |

### Key inheritance trap

In `source/pdf/pdf-interpret.c` lines 931–941, `/OP` runs before `/op` and
then `/OPM`. In `source/pdf/pdf-op-run.c` lines 2679–2699, `/OP` writes both
fill and stroke OP; `/op` overwrites fill OP only; `/OPM` writes both OPM
copies. An ExtGState containing only `/OP` is **not** a safe stroke-only
edit when the original fill differs. `core/Fixups.cpp` already writes
both `/OP` and `/op` for its own scoped transformations; those production
fix-ups must not be changed for this spike.

### Stop conditions

- A missing/ambiguous operator locator blocks object-scoped M2/M3/M4 for
  that class independently of colour-space support.
- An unexplained process or spot plate change blocks that feature.
- Per-ink checkboxes remain disabled unless independent interpreter/RIP
  qualification proves exact fidelity; no new dependency may be installed.
