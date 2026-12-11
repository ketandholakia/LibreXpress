# BigTIFF and resource planning evidence

`tiff_composite_export_test` forces a real two-page BigTIFF, finishes both directories, decodes it through production libtiff read-back, and parses and decodes it with the test's independent TIFF reader. A paired classic TIFF export checks the container selection. The BigTIFF fixture is small and deliberately avoids a multi-gigabyte artifact in the repository.

The planner checks A4 CMYK at 2400, 4800 and 9600 dpi without allocating raster buffers:

| DPI | Planned pixels | Uncompressed CMYK | Container | Planned bands |
|---:|---:|---:|---|---:|
| 2400 | 19843 x 28063 | 2.07 GiB | classic | 845 |
| 4800 | 39686 x 56126 | 8.30 GiB | BigTIFF | 422 |
| 9600 | 79371 x 112252 | 33.19 GiB | BigTIFF | 211 |

These figures come from `planExport`'s checked arithmetic. The production A4 fixture exported at 2400 and 2540 dpi with 34 and 38 real bands, respectively; its exact physical dimensions differ slightly from the planner fixture's A4 point dimensions. No 4800 or 9600 dpi full output was attempted, and no >4 GiB BigTIFF file was completed. The measured peak working sets are in `performance_a4.log`; they include MuPDF caches and libtiff buffers, and exceed the single pixel band size.

Automatic BigTIFF selection uses a proven format-derived bound where available, accounting for cumulative pages, metadata and strip tables rather than assuming a compression ratio. This is an arithmetic gate, not empirical proof of every file-system failure mode or a complete >4 GiB interoperability result.
