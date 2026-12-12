# Phase 8.4B package audit and staged launch

Date: 2026-12-12. Full disposition: `docs/prepress/PHASE8_4B_DEPLOYMENT_REPORT.md`.

## Prior quarantined candidate

- Preserved artifact: `dist/LibreXpress-0.1.0-win64-portable-tiff-qa.zip`
- Size: 66,179,392 bytes
- SHA-256 before and after the audit:
  `2a7f209b03925478eb1c1ca6d892844092f617a0704e3969afe9606ce73b087f`
- The archive was extracted to a new isolated audit directory; the audit failed as required with
  11 findings. Findings include repository/source and MuPDF paths in `LibreXpress.exe`, development
  paths in the developer README, missing `TIFF_EXPORT_USER_GUIDE.md`, and unexpected README,
  user-guide, and QA-checklist files.
- Raw output: `OLD_CANDIDATE_EXPECTED_AUDIT_FAILURE.log`.

## Replacement QA2 candidate

- ZIP: `D:\ketan\github\pdffix_export\dist\LibreXpress-0.1.0-win64-portable-tiff-qa2.zip`
- Size: 61,554,705 bytes
- SHA-256: `bd2eabf2b14be3a32e967e744f9a402ca12c6a2023d7b482beccf74a06c83d5a`
- Staged executable SHA-256:
  `7f7f57a642025492f8dcba4841e7d1635b614df03c201b4730c4d47b1771ae17`
- The fail-closed audit passed all 26 files, including exact DLL allowlisting, Qt platform/image
  plugins, required legal notices and user guide, icon resources, forbidden file types, and
  development-path scans. Raw output: `REPLACEMENT_CANDIDATE_AUDIT.log`.
- The executable has Qt, Windows, and VC runtime imports; no separate libtiff or zlib DLL. No test
  executable, PDB, local archive, PDF fixture, ICC profile, or Ghostscript binary is staged.

## Staged application result and limits

The ZIP SHA-256 was verified before extraction to
`D:\ketan\github\pdffix_export_deps\phase8_4b_qa2_extracted`, outside the source tree. With
`PATH=C:\Windows\System32;C:\Windows`, the staged app opened `testdata/cmyk_spot_test.pdf`.
Closing the visible main window produced exit code 0.

This verifies staged startup, PDF open, and normal close on the development PC only. UI automation
did not reach the export dialog; no composite/plate export, collision, cancellation, preset, or
app-output independent-decoder result is claimed. No second-PC qualification was performed. QA2 is
not a release and remains internal pending qualification.
