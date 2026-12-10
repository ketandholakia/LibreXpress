# LibreXpress Clean-PC & Package QA Report

## 1. Isolated Local Package Verification (Completed)

- **Environment**: Copied `dist/LibreXpress-win64/` to an isolated temporary directory (`%TEMP%\lx_pkg_verify_*`) outside the repository with `PATH` restricted to `C:\Windows\System32;C:\Windows;C:\Windows\System32\Wbem`.
- **Test PDF**: Copied `testdata/image_icc.pdf` to `sample_test.pdf` inside the isolated temp directory and launched `LibreXpress.exe --no-splash sample_test.pdf`.
- **Observed Result**:
  - Visible main window created: `Title='sample_test.pdf - LibreXpress'`.
  - PDF opened and scanned (`warning: padding truncated image` from `image_icc.pdf`).
  - Sent `WM_CLOSE` (`0x0010`) directly to the visible `MainWindow` HWND.
  - Process exited cleanly: **`WaitForExit=True ExitCode=0`**.
  - Temporary directory removed cleanly (`TempCleanupExists=False`).
- **Diagnosis of prior script exit code 1**: `.NET Process.MainWindowHandle` in PowerShell selected Qt's hidden message/IME window (`Title=''`) or splash window instead of `MainWindow`, so `CloseMainWindow()` did not reach `MainWindow` and cleanup hit locked binaries. Targeting the visible titled `MainWindow` confirms genuine **`ExitCode=0`** shutdown.

## 2. Clean Target-PC / VM Verification (Pending Operator Execution)

No separate clean Windows PC/VM without Qt/VS/MuPDF/CorelDRAW was available in this build environment. Complete the following checklist on a clean target PC before external distribution:

| # | Check | Status |
|---|---|---|
| 1 | Confirm target PC has no Qt SDK, Visual Studio, MuPDF SDK, or CorelDRAW | Pending |
| 2 | Extract `dist/LibreXpress-0.1.0-win64-portable.zip` (verify SHA-256 `d1ea509a...`) as standard non-admin user | Pending |
| 3 | Verify VC++ x64 runtime (`vc_redist.x64.exe` if not already present) and launch `LibreXpress.exe` | Pending |
| 4 | Compile & run `LibreXpress-0.1.0-Setup-x64.exe` (once Inno Setup 6 is authorized) and verify Start Menu shortcut | Pending |
| 5 | Open a multi-page CMYK/spot/image PDF; verify Images dock, image inventory, and Hover Inspector (`Alt`) | Pending |
| 6 | Verify Separations, Ink coverage, TAC overlay, Image highlighting, Preflight, Before/After, and Live Preview | Pending |
| 7 | Verify ICC settings & safe fallback when no external CorelDRAW/ICC profiles exist on the target PC | Pending |
| 8 | Close, relaunch, and confirm window/workspace/settings persistence | Pending |
| 9 | Test installer upgrade over existing install and verify settings preservation | Pending |
| 10 | Test uninstallation via Windows Settings / Control Panel | Pending |
