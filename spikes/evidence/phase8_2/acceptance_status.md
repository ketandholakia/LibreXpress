# Phase 8.2 acceptance status (2026-12-11)

The `tiff_composite_export_test` focused run reported 6,589 checks and zero assertion failures. This is a **software regression result**, not a production-fidelity pass. Its band comparison currently accepts up to 17/255 for hairline edges and under 10% changed pixels for interpolated/rotated images, while the owner provisionally requires <=2/255 for complex continuous-tone content. The raw comparison in `band_tolerance_measurements.txt` is assessed separately by `spikes/phase8/check_composite_band_fidelity.py`: **10 of 50 comparisons failed** (the five band heights for both interpolated and rotated images).

| Class | 16-row overlap, multiple band heights | Gate |
|---|---:|---|
| Flat process, solid spot, flat overprint | exact | Pass on tested fixtures |
| Hairline edges | max 11/255 | Investigate edge fidelity; no accepted universal tolerance |
| Interpolated image | max 185/255 | **Fail** (2/255 provisional limit) |
| Rotated interpolated image | max 185/255 | **Fail** (2/255 provisional limit) |

Differences are not confined to band-boundary rows. Probe builds with Mitchell prescaling disabled, full-source-image decode, and local band coordinates did not improve the 185/255 result. The probes were reverted; no golden data, expected pixel values or test limits were changed to make the result pass.

MuPDF source review points to a likely numerical cause: `source/fitz/draw-affine.c` computes the initial image texture position from the clipped destination bounding box and rounds it to fixed-point. Each band starts at a different destination row, so a band can choose the neighbouring source texel even after the complete image is decoded. `draw-device.c` also chooses a clip-dependent image source area. These observations explain why increasing the overlap or forcing whole-image decode did not make the image comparisons converge; they are a source-level diagnosis, not a proven patch.

Further evidence gaps: DefaultCMYK, ICCBased CMYK, Lab and ICC-tagged RGB image content have smoke/plausibility checks but no independent analytic reference; broader DeviceN conversions have only a one-color analytic alternate check. There is no >4 GiB completed BigTIFF, genuine full-volume fault test, production RIP or CorelDRAW interoperability. The actual fresh-checkout build and final regression results are recorded separately when complete.

**Recommendation:** Phase 8.2 is not accepted for unrestricted production use; Phase 8.3 remains NO-GO until this fidelity issue is resolved and the final gates pass.

The backend reports `render.band_fidelity_unverified` for every multi-band export. That makes the open fidelity risk visible in `ExportResult::issues`, but does not make a nonconforming file acceptable. The strict checker exits nonzero on the recorded mismatches.
