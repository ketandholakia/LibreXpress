; LibreXpress Windows x64 Installer Script (Inno Setup 6)
; Stages from dist\LibreXpress-win64 produced by scripts\package_windows.bat.
; Does NOT package test executables, spikes, or restricted ICC test fixtures.

#define MyAppName "LibreXpress"
#define MyAppVersion "0.1.1"
#define MyAppPublisher "LibreXpress Contributors"
#define MyAppExeName "LibreXpress.exe"
#ifndef StageDir
  #define StageDir "..\dist\LibreXpress-win64"
#endif
#ifndef BuildDir
  #define BuildDir "..\build"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

[Setup]
AppId={{8D6B2A1E-5D91-4B3C-9E71-3F8C4D5E2A01}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
LicenseFile=..\LICENSE
SetupIconFile=..\app\resources\LibreXpress.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
ChangesAssociations=no
OutputDir={#OutputDir}
OutputBaseFilename=LibreXpress-{#MyAppVersion}-Setup-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildDir}\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall; Check: NeedsVcRedist

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /passive /norestart"; StatusMsg: "Installing Microsoft Visual C++ Redistributable (x64)..."; Flags: waituntilterminated; Check: NeedsVcRedist
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
function NeedsVcRedist: Boolean;
var
  Installed, Major, Minor: Cardinal;
  Key: String;
begin
  // The app is built with MSVC 14.44; an older installed runtime is not enough.
  Key := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  Result := not (RegQueryDWordValue(HKLM64, Key, 'Installed', Installed) and (Installed = 1) and
                 RegQueryDWordValue(HKLM64, Key, 'Major', Major) and
                 RegQueryDWordValue(HKLM64, Key, 'Minor', Minor) and
                 ((Major > 14) or ((Major = 14) and (Minor >= 44))));
end;
