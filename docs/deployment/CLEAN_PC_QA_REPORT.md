# LibreXpress Clean-PC & Package QA Report

## 0. Phase 8.4A internal TIFF QA candidate (2026-12-12)

- Candidate: `dist/LibreXpress-0.1.0-win64-portable-tiff-qa.zip`
- Size: **66,179,392 bytes**; SHA-256:
  `2a7f209b03925478eb1c1ca6d892844092f617a0704e3969afe9606ce73b087f`
- Package audit: staged `LibreXpress.exe`, Qt runtime DLLs and platform/image-format plugins, and
  `LICENSE`, `NOTICE`, `THIRD_PARTY_NOTICES.md`, README and user guide. No test executable, PDF/ICC
  fixture, local dependency archive, Ghostscript binary, or libtiff DLL was found in the package.
- `dumpbin /dependents` found Qt and OS/runtime DLL dependencies; no separate libtiff DLL is
  required. A strict byte-string scan **did find** `D:\ketan\github\pdffix_export_deps\...` and
  `C:\src\mupdf` embedded in `LibreXpress.exe`, plus `C:\src\mupdf` in the copied developer README.
  This fails the requested no-development-path gate; the ZIP is **QUARANTINED / NOT FOR
  DISTRIBUTION**. No shared dependency archive/install was modified to try to remove these strings.
- Isolated staged copy was placed outside the source tree under
  `%LOCALAPPDATA%\Temp\opencode\LibreXpress-0.1.0-win64-portable-tiff-qa`; process launched with a
  minimal `PATH` and `--no-splash` against `cmyk_spot_test.pdf`. In the offscreen environment the
  process remained alive after startup, but `CloseMainWindow()` did not close it; the harness had to
  force-stop it. This is **not** a graceful-exit pass, and no staged TIFF export or preset persistence
  was exercised. Do not call this clean-PC qualification.
- No other Windows PC was used.

### Owner's other-PC TIFF QA checklist

After the development-path issue is remediated and a replacement ZIP passes package audit, use a
non-development Windows 10/11 x64 PC (record OS build, standard-user/admin status, and whether
Qt/Visual Studio/MuPDF SDK/CorelDRAW are installed). Do not give the currently quarantined candidate
to another operator. Extract the replacement to a new folder; do not overwrite another installation.
Open a fixture PDF, then perform and record:

1. Composite CMYK/LZW and RGB exports; decode and record dimensions, DPI, sample order, bit depth,
   photometric, compression, orientation, and SHA-256.
2. A selected spot separation, a white/varnish/technical plate, and 1-bit threshold/CCITT Group 4;
   inspect the manifest and verify declared-zero versus genuinely absent behavior.
3. Verify collision refusal (existing file unchanged), cancellation (no partial publication), and
   a controlled failure/cleanup result.
4. Close/relaunch; verify saved print-export options/presets. Close normally and record exit status.
5. Record any Windows security/runtime dialogs. Do not install development SDKs to make the test pass.

## 1. User-Confirmed Portable Deployment (Completed)

- **Confirmation**: The project owner confirmed that the earlier LibreXpress `0.1.0` portable ZIP (`SHA-256 d1ea509ae957935b0ae64d62f036433d59c9a37acf9ded91074a835d11d3e682`, pre-`703d222`) **successfully launched and is working on another Windows PC**.
- **Scope distinction & refreshed artifact**: This confirms **portable deployment & launch viability** of that earlier package on a second Windows PC. It does **not** constitute full feature-by-feature clean-PC qualification (rows 4–10 below remain pending explicit operator sign-off). The `ObjectScanner::walkCurve` crash fix (`703d222`) is packaged in a **separate refreshed portable ZIP** (`SHA-256 a62006ee8a22dc07329df1cbb8fbb30984b7c7be3e201adb27809627270ffaa3`, `60,352,988` bytes), which remains pending verification on the second PC.

## 2. Isolated Local Package Verification (Completed)

- **Environment**: Copied `dist/LibreXpress-win64/` to an isolated temporary directory (`%TEMP%\lx_pkg_verify_*`) outside the repository with `PATH` restricted to `C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem`.
- **Test PDF**: Copied `testdata/image_icc.pdf` to `sample_test.pdf` inside the isolated temp directory and launched `LibreXpress.exe --no-splash sample_test.pdf`.
- **Observed Result**:
  - Visible main window created: `Title='sample_test.pdf - LibreXpress'`.
  - PDF opened and scanned (`warning: padding truncated image` from `image_icc.pdf`).
  - Sent `WM_CLOSE` (`0x0010`) directly to the visible `MainWindow` HWND.
  - Process exited cleanly: **`WaitForExit=True ExitCode=0`**.
  - Temporary directory removed cleanly (`TempCleanupExists=False`).
- **Diagnosis of prior script exit code 1**: `.NET Process.MainWindowHandle` in PowerShell selected Qt's hidden message/IME window (`Title=''`) or splash window instead of `MainWindow`, so `CloseMainWindow()` did not reach `MainWindow` and cleanup hit locked binaries. Targeting the visible titled `MainWindow` confirms genuine **`ExitCode=0`** shutdown.

## 3. Clean Target-PC Feature-by-Feature Qualification Matrix

| # | Check | Status |
|---|---|---|
| 1 | Extract `dist/LibreXpress-0.1.0-win64-portable.zip` and launch `LibreXpress.exe` on another Windows PC | **User-Confirmed (Pass)** |
| 2 | Confirm target PC has no Qt SDK, Visual Studio, MuPDF SDK, or CorelDRAW (and standard non-admin user) | Pending explicit sign-off |
| 3 | Verify VC++ x64 runtime (`vc_redist.x64.exe` if absent) and refreshed portable ZIP (`a62006ee...`, includes `703d222`) | Pending |
| 4 | Compile & run `LibreXpress-0.1.0-Setup-x64.exe` (once Inno Setup 6 is authorized) and verify Start Menu shortcut | Pending (Inno Setup 6 not installed) |
| 5 | Open multi-page CMYK/spot/image PDF; verify Images dock, image inventory, and Hover Inspector (`Alt`) | Pending |
| 6 | Verify Separations, Ink coverage, TAC overlay, Image highlighting, Preflight, Before/After, and Live Preview | Pending |
| 7 | Verify ICC settings & safe fallback when no external CorelDRAW/ICC profiles exist on the target PC | Pending |
| 8 | Close, relaunch, and confirm window/workspace/settings persistence | Pending |
| 9 | Test installer upgrade over existing install and verify settings preservation | Pending |
| 10 | Test uninstallation via Windows Settings / Control Panel | Pending |
