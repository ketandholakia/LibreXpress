# ICC test fixture

`artifex_cmyk_swop.icc` is the CMYK profile that the golden tests load through the real
`CmykDisplayTransform::fromIccFile` pipeline (MuPDF `fz_new_icc_colorspace` + `fz_convert_color`).

| Item | Value |
|---|---|
| Origin | MuPDF 1.28.7 source tree, `resources/icc/cmyk.icc` (header: "Artifex CMYK SWOP Profile", Copyright Artifex Software 2011) |
| Licence | Distributed inside MuPDF, which is AGPL-3.0-or-later (same licence as LibreXpress). No separate per-file licence text was found; if that ever matters, replace the file and regenerate the hashes. |
| Size | 187484 bytes |
| SHA-256 | `8472fa1493a024b800b67dee9424835ec0c41ab79490200ae8ec4a689fd1b9a9` |

The test verifies this checksum before using the file. Marked `binary` in `.gitattributes`.
Do not substitute another profile without following `testdata/golden/README.md`.
