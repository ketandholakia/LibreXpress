param(
    [string]$BuildDir = (Join-Path $PSScriptRoot "..\build"),
    [string]$StageDir = (Join-Path $PSScriptRoot "..\dist\LibreXpress-win64"),
    [string]$ZipPath  = (Join-Path $PSScriptRoot "..\dist\LibreXpress-0.1.0-win64-portable.zip")
)

$ErrorActionPreference = "Stop"

# 1. Stage via package_windows.bat
& cmd.exe /c "`"$PSScriptRoot\package_windows.bat`" `"$BuildDir`" `"$StageDir`""
if ($LASTEXITCODE -ne 0) { throw "package_windows.bat failed with exit code $LASTEXITCODE" }

# 2. Guard against accidental test/spike/fixture leakage
$forbidden = Get-ChildItem $StageDir -Recurse -Include "*_test.exe","*spike*.exe","*probe*.exe","*.pdf","*.icc","*.icm"
if ($forbidden) {
    throw "Forbidden files found in staged package: $($forbidden.FullName -join ', ')"
}
if (!(Test-Path (Join-Path $StageDir "LibreXpress.exe"))) {
    throw "LibreXpress.exe missing from $StageDir"
}

# 3. Create portable ZIP + SHA-256
$zipParent = Split-Path -Parent $ZipPath
if (!(Test-Path $zipParent)) { New-Item -ItemType Directory -Path $zipParent | Out-Null }
if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal
$hash = (Get-FileHash $ZipPath -Algorithm SHA256).Hash.ToLower()
"$hash  $(Split-Path -Leaf $ZipPath)" | Set-Content -Path "$ZipPath.sha256" -Encoding Ascii
Write-Host "Portable ZIP ready: $ZipPath ($hash)"
