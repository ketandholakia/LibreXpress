# LibreXpress portable TIFF export guide

This folder contains the LibreXpress Windows application and its Qt runtime files. Extract the
complete ZIP to a writable folder before running `LibreXpress.exe`; do not run it from inside the
ZIP. A Microsoft Visual C++ 2015–2022 x64 runtime may be required.

## Export a TIFF

1. Open a PDF using **File → Open PDF** or `Ctrl+O`.
2. Choose **File → Export → Export for Print…**.
3. Choose the Original PDF or an available accepted After preview, page scope, and page box.
4. Choose Composite CMYK, direct RGB, grayscale, separations, or thresholded 1-bit output.
5. For separations, select the requested process, spot, white, varnish, or technical inks. Ink
   names and classification are taken from the PDF and classification is advisory.
6. Set resolution, TIFF layout, compression, photometric/polarity, and mirror options. 1-bit is
   **Threshold — Not Screened**; it is not a calibrated plate or RIP result.
7. Select an output folder and base name. Export refuses to replace existing files.
8. Review the output plan and warnings, then start export. The job snapshots its selected PDF,
   reports progress, decodes/validates staged TIFF output, and publishes only after verification.

The main window remains usable while the modeless export dialog is open. A submitted export uses
its private immutable snapshot; later navigation does not alter that job. Cancellation is
cooperative at safe rendering checkpoints. Cancellation after publication has committed may be
too late to undo completed output.

## Presets and settings

Named presets save TIFF options in the current Windows user's application settings. Presets do not
store document paths, output paths/names, or document-specific ink selections. These settings are
per-user and do not travel with the portable folder.

## Limitations

- Existing output files are never overwritten.
- Unsupported or unsafe combinations are refused; requested DPI is not silently lowered.
- Memory and disk figures are planning estimates, not operating-system guarantees.
- RGB is direct rendering, not a CMYK soft proof. Destination-profile conversion and ICC embedding
  are not offered.
- BigTIFF files above 4 GiB, CorelDRAW import, real RIP compatibility, screening, and calibrated
  production plate output have not been qualified.
- The application contains no bundled restricted ICC profiles or Ghostscript distribution.

For issues, preserve the PDF, export settings, result message, and any generated manifest. Do not
send confidential PDFs unless authorized. Redistribution is governed by the included `LICENSE`,
`NOTICE`, and `THIRD_PARTY_NOTICES.md`.
