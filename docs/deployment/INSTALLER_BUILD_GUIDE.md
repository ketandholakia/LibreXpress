# LibreXpress Windows Installer Build Guide

## 1. Installer Script

- **Script**: `scripts/LibreXpress.iss` (Inno Setup 6)
- **Target output**: `dist/LibreXpress-0.1.0-Setup-x64.exe`
- **Source staging**: Stages from `dist/LibreXpress-win64/` (built via `scripts/package_windows.bat`) and `build/vc_redist.x64.exe` (collected by `windeployqt`).

## 2. Configured Installer Behaviour

- **Architecture**: `x64compatible` (64-bit Windows only).
- **Privileges**: `PrivilegesRequired=lowest` with `PrivilegesRequiredOverridesAllowed=dialog` (supports standard-user per-user installation as well as optional elevated all-users installation).
- **Icon**: `app/resources/LibreXpress.ico` for installer and Add/Remove Programs (`UninstallDisplayIcon`).
- **Shortcuts**: Start Menu group entry (`LibreXpress`) and optional unchecked Desktop icon task.
- **File associations**: `ChangesAssociations=no` — does **not** take over the user's default `.pdf` viewer.
- **Settings preservation**: Upgrades install over `{app}` without deleting `HKCU\Software\LibreXpress\LibreXpress` user settings; uninstallation removes `{app}` and Start Menu shortcuts cleanly.
- **VC++ Runtime Prerequisite**: `NeedsVcRedist` checks `HKLM64\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64\Installed`. If absent (`<> 1`), runs `vc_redist.x64.exe /install /passive /norestart` with `waituntilterminated` (handles offline installation and standard Inno Setup /msiexec reboot-exit-code `3010` semantics).

## 3. Build Host Status

- **Inno Setup 6 (`ISCC.exe`)**: **Not installed** on the current build host (`C:\Program Files (x86)\Inno Setup 6\ISCC.exe` and `C:\Program Files\Inno Setup 6\ISCC.exe` are absent).
- Per project policy, system-wide tools are not installed without explicit owner authorization.
- Inno Setup build is not part of Phase 8.4B and has not been run. The existing `.iss` file
  references the repository's `dist\LibreXpress-win64\` staging path; reconcile that fixed path with
  the fail-closed unique-path package workflow before any separately authorized installer build.
- The packaging script fails closed and refuses to replace an existing stage, ZIP, or checksum.
  Use new paths for every candidate. The portable stage intentionally contains
  `TIFF_EXPORT_USER_GUIDE.md`, not the developer README.
