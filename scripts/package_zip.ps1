param(
    [string]$BuildDir = (Join-Path $PSScriptRoot "..\build"),
    [string]$StageDir = (Join-Path $PSScriptRoot "..\dist\LibreXpress-win64"),
    [string]$ZipPath  = (Join-Path $PSScriptRoot "..\dist\LibreXpress-0.1.1-win64-portable.zip"),
    [Parameter(Mandatory = $true)][string]$MuPdfRoot,
    [Parameter(Mandatory = $true)][string]$LibTiffRoot,
    [Parameter(Mandatory = $true)][string]$LibTiffSourceRoot,
    [Parameter(Mandatory = $true)][string]$QtRoot
)

$ErrorActionPreference = "Stop"
$sourceRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$StageDir = [IO.Path]::GetFullPath($StageDir)
$ZipPath = [IO.Path]::GetFullPath($ZipPath)
if (Test-Path -LiteralPath $StageDir) { throw "Refusing to replace existing stage directory: $StageDir" }
if (Test-Path -LiteralPath $ZipPath) { throw "Refusing to replace existing archive: $ZipPath" }
if (Test-Path -LiteralPath "$ZipPath.sha256") { throw "Refusing to replace existing checksum file: $ZipPath.sha256" }

# 1. Stage via package_windows.bat
& cmd.exe /c "`"$PSScriptRoot\package_windows.bat`" `"$BuildDir`" `"$StageDir`""
if ($LASTEXITCODE -ne 0) { throw "package_windows.bat failed with exit code $LASTEXITCODE" }

# 2. Full artifact, runtime DLL, icon, notice, and binary path audit.
& "$PSScriptRoot\audit_portable_package.ps1" -StageDir $StageDir -SourceRoot $sourceRoot `
    -BuildRoot $BuildDir -MuPdfRoot $MuPdfRoot -LibTiffRoot $LibTiffRoot `
    -LibTiffSourceRoot $LibTiffSourceRoot -QtRoot $QtRoot

# 3. Create portable ZIP + SHA-256 only after the audit succeeds.
$zipParent = Split-Path -Parent $ZipPath
if (!(Test-Path $zipParent)) { New-Item -ItemType Directory -Path $zipParent | Out-Null }
Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal
$hash = (Get-FileHash $ZipPath -Algorithm SHA256).Hash.ToLower()
"$hash  $(Split-Path -Leaf $ZipPath)" | Set-Content -Path "$ZipPath.sha256" -Encoding Ascii
Write-Host "Portable ZIP ready: $ZipPath ($hash)"
