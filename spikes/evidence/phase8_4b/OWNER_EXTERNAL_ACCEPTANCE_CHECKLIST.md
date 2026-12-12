# Phase 8.4B owner / external acceptance checklist

**Disposition until every required row is reviewed: internal QA only; no distribution.**

Internal QA candidate only (not a qualified export candidate):
`dist/LibreXpress-0.1.0-win64-portable-tiff-qa2.zip`, 61,554,705 bytes,
SHA-256 `bd2eabf2b14be3a32e967e744f9a402ca12c6a2023d7b482beccf74a06c83d5a`.
Full disposition and evidence: `docs/prepress/PHASE8_4B_DEPLOYMENT_REPORT.md`.

## Same-host staged-package verification

- [x] Extract a fresh copy outside the repository; verify ZIP SHA-256 before extraction.
- [x] Launch with `PATH` restricted to Windows system directories; open `cmyk_spot_test.pdf`.
- [ ] Export at least one composite and one plate (not completed; no UI export was performed).
- [ ] Confirm output collision refusal preserves existing bytes.
- [ ] Confirm cancel/failure leaves no partial publication or staging artifacts.
- [ ] Save a named options-only preset, close/relaunch, and verify persistence; confirm paths and ink handles are not in the preset.
- [x] Close the visible main window normally; process exit code 0.
- [ ] Record Windows build, account privilege, VC++ runtime presence, and any security prompts.

## Manual desktop review

- [ ] Capture real-desktop screenshots for selection, threshold, polarity, mirror, warnings, progress,
  success, and failure in Light and Dark themes.
- [ ] Review keyboard-only navigation, focus/tab order, accessible names, screen-reader output,
  long names/messages, small-window resizing, and visual clipping.
- [ ] Review at 100%, 125%, 150%, and 200% display scaling; record monitor resolution and screenshots.

## Independent / external qualification

- [ ] On a second Windows 10/11 x64 PC without Qt, Visual Studio, MuPDF SDK, or build tools, verify
  extraction, launch, export, preset persistence, and graceful exit.
- [ ] Import representative files into CorelDRAW and the owner's real RIP; record versions, settings,
  warnings, and any raster/plate differences. No RIP/CorelDRAW compatibility is claimed before this.
- [ ] Qualify mixed-DPI multi-monitor movement and re-open behavior.
- [ ] Qualify >4 GiB BigTIFF behavior in the target readers/RIP, if required.
- [ ] Have a screen-reader user review labels, progress, cancellation, and error/result announcements.

## Known non-claims

The candidate is not a calibrated screening, color-managed destination conversion, soft-proof, or
production plate workflow. CCITT G4 is not evidence of RIP interoperability. EPS/PostScript and
Phase 8.5 remain unauthorized and out of scope.
