; LibreXpress Windows x64 Installer Script (Inno Setup 6)
; Stages from dist\LibreXpress-win64 produced by scripts\package_windows.bat.
; Does NOT package test executables, spikes, or restricted ICC test fixtures.

#define MyAppName "LibreXpress"
#define MyAppVersion "0.1.1"
#define MyAppPublisher "LibreXpress Contributors"
#define MyAppExeName "LibreXpress.exe"
; Explorer preview and thumbnails; the class IDs are also in shell\PreviewHandler.h.
#define PreviewDll "librexpress_preview.dll"
#define PreviewClsid "{{7D109BEA-2B41-4F8F-A771-FF045083B822}"
#define ThumbClsid "{{C1994656-9FE8-4D40-8B21-E1D9FA6EA488}"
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
; Tells Explorer to read the preview and thumbnail handlers again.
ChangesAssociations=yes
OutputDir={#OutputDir}
OutputBaseFilename=LibreXpress-{#MyAppVersion}-Setup-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "previewpane"; Description: "Use LibreXpress for the PDF preview pane in File Explorer (replaces the current previewer)"; GroupDescription: "File Explorer:"; Flags: unchecked
Name: "thumbnails"; Description: "Show the first page of PDFs as their thumbnail in File Explorer"; GroupDescription: "File Explorer:"; Flags: unchecked

[Registry]
; The handler's class, hosted by the 64-bit prevhost.exe. HKA is HKCU for a per-user install, HKLM for all users.
Root: HKA; Subkey: "Software\Classes\CLSID\{#PreviewClsid}"; ValueType: string; ValueData: "LibreXpress PDF Preview Handler"; Flags: uninsdeletekey; Tasks: previewpane
Root: HKA; Subkey: "Software\Classes\CLSID\{#PreviewClsid}"; ValueType: string; ValueName: "DisplayName"; ValueData: "LibreXpress PDF Preview Handler"; Tasks: previewpane
Root: HKA; Subkey: "Software\Classes\CLSID\{#PreviewClsid}"; ValueType: string; ValueName: "AppID"; ValueData: "{{6d2b5079-2f0b-48dd-ab7f-97cec514d30b}"; Tasks: previewpane
Root: HKA; Subkey: "Software\Classes\CLSID\{#PreviewClsid}\InprocServer32"; ValueType: string; ValueData: "{app}\{#PreviewDll}"; Tasks: previewpane
Root: HKA; Subkey: "Software\Classes\CLSID\{#PreviewClsid}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"; Tasks: previewpane
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\PreviewHandlers"; ValueType: string; ValueName: "{#PreviewClsid}"; ValueData: "LibreXpress PDF Preview Handler"; Flags: uninsdeletevalue; Tasks: previewpane
Root: HKA; Subkey: "Software\Classes\CLSID\{#ThumbClsid}"; ValueType: string; ValueData: "LibreXpress PDF Thumbnails"; Flags: uninsdeletekey; Tasks: thumbnails
Root: HKA; Subkey: "Software\Classes\CLSID\{#ThumbClsid}\InprocServer32"; ValueType: string; ValueData: "{app}\{#PreviewDll}"; Tasks: thumbnails
Root: HKA; Subkey: "Software\Classes\CLSID\{#ThumbClsid}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"; Tasks: thumbnails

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
// The .pdf preview and thumbnail handlers are each one value shared with other
// programs, so the previous one is remembered and put back.
const
  PreviewClsid = '{7D109BEA-2B41-4F8F-A771-FF045083B822}';
  PreviewKey = 'Software\Classes\.pdf\shellex\{8895b1c6-b41f-4c1c-a562-0d564250836f}';
  PreviewBackupKey = 'Software\LibreXpress\PreviewPane';
  ThumbClsid = '{C1994656-9FE8-4D40-8B21-E1D9FA6EA488}';
  ThumbKey = 'Software\Classes\.pdf\shellex\{e357fccd-a995-4576-b01f-234630154e96}';
  ThumbBackupKey = 'Software\LibreXpress\Thumbnails';

function HandlerIsOurs(Key, Clsid: String): Boolean;
var
  Current: String;
begin
  Result := RegQueryStringValue(HKA, Key, '', Current) and (CompareText(Current, Clsid) = 0);
end;

procedure TakeHandler(Key, Clsid, BackupKey: String);
var
  Previous: String;
begin
  if not HandlerIsOurs(Key, Clsid) then
  begin
    RegDeleteKeyIncludingSubkeys(HKA, BackupKey);
    if RegQueryStringValue(HKA, Key, '', Previous) then
      RegWriteStringValue(HKA, BackupKey, 'PreviousHandler', Previous);
  end;
  RegWriteStringValue(HKA, Key, '', Clsid);
end;

// Leaves the value alone when another program has taken it since.
procedure ReleaseHandler(Key, Clsid, BackupKey: String);
var
  Previous: String;
begin
  if HandlerIsOurs(Key, Clsid) then
  begin
    if RegQueryStringValue(HKA, BackupKey, 'PreviousHandler', Previous) then
      RegWriteStringValue(HKA, Key, '', Previous)
    else
    begin
      RegDeleteValue(HKA, Key, '');
      RegDeleteKeyIfEmpty(HKA, Key);
    end;
  end;
  RegDeleteKeyIncludingSubkeys(HKA, BackupKey);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep <> ssPostInstall then
    exit;
  // A task cleared on an upgrade gives the handler back.
  if WizardIsTaskSelected('previewpane') then
    TakeHandler(PreviewKey, PreviewClsid, PreviewBackupKey)
  else if HandlerIsOurs(PreviewKey, PreviewClsid) then
  begin
    ReleaseHandler(PreviewKey, PreviewClsid, PreviewBackupKey);
    RegDeleteKeyIncludingSubkeys(HKA, 'Software\Classes\CLSID\' + PreviewClsid);
    RegDeleteValue(HKA, 'Software\Microsoft\Windows\CurrentVersion\PreviewHandlers', PreviewClsid);
  end;
  if WizardIsTaskSelected('thumbnails') then
    TakeHandler(ThumbKey, ThumbClsid, ThumbBackupKey)
  else if HandlerIsOurs(ThumbKey, ThumbClsid) then
  begin
    ReleaseHandler(ThumbKey, ThumbClsid, ThumbBackupKey);
    RegDeleteKeyIncludingSubkeys(HKA, 'Software\Classes\CLSID\' + ThumbClsid);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    ReleaseHandler(PreviewKey, PreviewClsid, PreviewBackupKey);
    ReleaseHandler(ThumbKey, ThumbClsid, ThumbBackupKey);
  end;
end;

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
