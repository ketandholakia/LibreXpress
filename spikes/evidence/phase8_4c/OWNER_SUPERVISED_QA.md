# Phase 8.4C supervised owner QA procedure

This is a manual packaged-application procedure, not a completed test result. Record each action,
actual filename, and validation output before marking it passed.

## Candidate and private destination

- QA2 executable:
  `D:\ketan\github\pdffix_export_deps\phase8_4b_qa2_extracted\LibreXpress.exe`
- Preserve the candidate ZIP unchanged:
  `dist\LibreXpress-0.1.0-win64-portable-tiff-qa2.zip`
- Create a new private destination, for example:
  `C:\Users\Ketan\AppData\Local\Temp\opencode\phase8_4c_owner_qa_20261212`
- Do not use Documents, Desktop, a shared production folder, or an existing folder with output files.
- Source fixtures (from the repository worktree):
  - `testdata\phase8\p8_cmyk_steps.pdf`
  - `testdata\phase8\p8_spot.pdf`
  - `testdata\bleed_mixed_2page.pdf`

## Guided exports

1. **Composite CMYK**
   - Open `p8_cmyk_steps.pdf`; File → Export for Print.
   - Original document; Current page; CropBox; Composite CMYK; 8-bit; 300 DPI; LZW; base
     `owner_cmyk_300`; private destination above.
   - Expected: `owner_cmyk_300.tif`; nominal pixel geometry 2480 × 3509 (check the actual TIFF
     tags); 4 samples/pixel, 8 bits/sample, 300 DPI, LZW, top-left orientation.
   - At 300 DPI, the interior of the solid-cyan patch (x=1875, y=466 in top-left TIFF coordinates)
     should decode as `(255,0,0,0)`. The explicit-white patch (x=1916, y=2216) should be
     `(0,0,0,0)`. If the actual dimensions/box differ, stop and record them instead of adjusting
     samples to make the test pass.

2. **Selected spot plates and manifest**
   - Open `p8_spot.pdf`; choose Separation plates, 8-bit, LZW, 72 DPI, one multi-page TIFF per ink.
   - Select only `PANTONE 485 C` and `PANTONE 300 C`; base `owner_spots`.
   - Expected: two TIFFs and `owner_spots_manifest.json`; TIFFs are nominally 595 × 842 pixels
     when the inspected CropBox is the fixture's A4 MediaBox.
   - Repeat as `owner_technical`, selecting `DieCut`, `White`, and `Varnish`. Confirm exact names in
     the manifest; do not infer technical-ink coverage from swatches.

3. **Mixed-page composite**
   - Open `bleed_mixed_2page.pdf`; All pages; Composite RGB; 8-bit; 72 DPI; LZW; one multi-page TIFF;
     base `owner_mixed`.
   - Expected: one TIFF with two directories in document order and independently planned page
     dimensions. Record both actual dimensions and resolution from the verifier.

4. **Group 4 threshold**
   - Open `p8_cmyk_steps.pdf`; Separation plates; 1-bit Threshold — Not Screened; threshold 50%;
     CCITT Group 4; 72 DPI; process inks only; base `owner_g4`.
   - Expected: one-bit plate TIFFs plus a manifest. This is not a screening or RIP-qualification test.

## Independent validation

From the repository root, run the pure-Python TIFF parser/decoder (including its independent T.6
Group 4 decoder) on every TIFF created above:

```powershell
python spikes\phase8\tiff_crosscheck_phase8_2.py `
  C:\Users\Ketan\AppData\Local\Temp\opencode\phase8_4c_owner_qa_20261212\owner_cmyk_300.tif `
  C:\Users\Ketan\AppData\Local\Temp\opencode\phase8_4c_owner_qa_20261212\owner_g4_C.tif
```

Replace the Group 4 filename with the exact app-created name and add every other TIFF path. The
decoder reports geometry, sample depth/count, compression, photometric, orientation, resolution,
decoded sample count and SHA-256. Confirm nonzero decoded samples and expected tags; for CMYK, also
check the two analytical sample coordinates above.

Check every manifest-referenced output hash:

```powershell
$folder = 'C:\Users\Ketan\AppData\Local\Temp\opencode\phase8_4c_owner_qa_20261212'
$m = Get-Content (Join-Path $folder 'owner_spots_manifest.json') -Raw | ConvertFrom-Json
foreach ($f in $m.files) {
  $actual = (Get-FileHash (Join-Path $folder $f.fileName) -Algorithm SHA256).Hash.ToLower()
  if ($actual -ne $f.sha256) { throw "Hash mismatch: $($f.fileName)" }
}
```

Also test a pre-existing owned sentinel collision (record and compare its bytes), cancel a sufficiently
large export at the visible progress screen, and confirm no partial publication. Record the Windows
edition/build, account privilege, runtime/security prompts, DPI scaling, monitor layout, and
Light/Dark screenshots. These manual results do not qualify another PC, a screen reader, CorelDRAW,
or the production RIP.
