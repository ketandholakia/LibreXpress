#Requires -Version 7
<#
.SYNOPSIS
    Build, test, package and audit a LibreXpress release candidate.

.DESCRIPTION
    A release must link the path-remapped libraries listed in release_libs.sha256. build.bat on its own links the
    developer libraries, whose embedded paths fail the package audit. This script checks the hashes first, then runs
    build.bat in build-release with a fresh CMake cache, package_windows.bat and audit_portable_package.ps1.
    Nothing is downloaded. A pass is not a clean-PC test.

.EXAMPLE
    pwsh -File scripts\build_release.ps1
.EXAMPLE
    pwsh -File scripts\build_release.ps1 -CheckOnly
#>
[CmdletBinding()]
param(
    [string]$DepsRoot = ($env:PDFFIX_DEPS ? $env:PDFFIX_DEPS : 'D:\ketan\github\pdffix_export_deps'),
    [string]$MuPdfRoot = 'C:\src\mupdf',
    [string]$QtRoot = 'C:\Qt\6.8.3\msvc2022_64',
    # Staging folder. Default: dist\LibreXpress-win64-<commit>. It must not exist yet.
    [string]$Dest,
    # Allow uncommitted changes; the default folder name then ends in -dirty.
    [switch]$AllowDirty,
    # Only verify the libraries.
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root 'build-release'
$mupdfLibs = Join-Path $DepsRoot 'phase8_4b_mupdf_final_libs'
$tiffRoot = Join-Path $DepsRoot 'phase8_4b_libtiff\install'
$tiffSource = Join-Path $DepsRoot 'phase8_4b_libtiff\src'

# --- Libraries ----------------------------------------------------------------
$listed = @{}
foreach ($line in Get-Content -LiteralPath (Join-Path $PSScriptRoot 'release_libs.sha256')) {
    if ($line -match '^\s*(#|$)') { continue }
    if ($line -notmatch '^([0-9a-fA-F]{64})\s+(\S+)$') { throw "Bad line in release_libs.sha256: $line" }
    $expected = $Matches[1]
    $path = [IO.Path]::GetFullPath((Join-Path $DepsRoot $Matches[2]))
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Release library missing: $path" }
    Write-Host "Checking $path"
    if ((Get-FileHash -LiteralPath $path).Hash -ne $expected) { throw "Release library hash mismatch: $path" }
    $listed[$path] = $true
}
if ($listed.Count -eq 0) { throw 'release_libs.sha256 lists no libraries.' }
# CMake links by name from this folder, so an unlisted .lib there could be picked up.
foreach ($lib in Get-ChildItem -LiteralPath $mupdfLibs -Filter '*.lib' -File) {
    if (!$listed.ContainsKey($lib.FullName)) { throw "Unlisted library in the release folder: $($lib.FullName)" }
}
if (!(Test-Path -LiteralPath $tiffSource -PathType Container)) { throw "libtiff source folder missing: $tiffSource" }
Write-Host "All $($listed.Count) release libraries match."
if ($CheckOnly) { return }

# --- Fail early, before the long build ----------------------------------------
$commit = git -C $root rev-parse --short HEAD
if ($LASTEXITCODE -ne 0) { throw 'git rev-parse failed.' }
$dirty = [bool](git -C $root status --porcelain)
if ($dirty -and !$AllowDirty) { throw 'Uncommitted changes. Commit them, or pass -AllowDirty.' }
if (!$Dest) { $Dest = Join-Path $root ("dist\LibreXpress-win64-$commit" + ($dirty ? '-dirty' : '')) }
$Dest = [IO.Path]::GetFullPath($Dest, $PWD.ProviderPath)
if (Test-Path -LiteralPath $Dest) { throw "Staging folder already exists: $Dest" }

# --- Build and test -----------------------------------------------------------
$overrides = @{
    PDFFIX_QT_PREFIX           = $QtRoot
    PDFFIX_MUPDF_ROOT          = $MuPdfRoot
    PDFFIX_MUPDF_LIB_DIR       = $mupdfLibs
    PDFFIX_LIBTIFF_ROOT        = $tiffRoot
    PDFFIX_LIBTIFF_SOURCE_ROOT = $tiffSource
    PDFFIX_BUILD_DIR           = $buildDir
    # find_library results are cached, so an old cache would keep old library paths.
    PDFFIX_CMAKE_ARGS          = '--fresh'
}
$saved = @{}
try {
    foreach ($name in $overrides.Keys) {
        $saved[$name] = [Environment]::GetEnvironmentVariable($name)
        [Environment]::SetEnvironmentVariable($name, $overrides[$name])
    }
    & (Join-Path $root 'build.bat')
    if ($LASTEXITCODE -ne 0) { throw "build.bat failed (exit $LASTEXITCODE). Nothing was packaged." }
}
finally {
    foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) }
}

# --- Package and audit --------------------------------------------------------
& (Join-Path $PSScriptRoot 'package_windows.bat') $buildDir $Dest
if ($LASTEXITCODE -ne 0) { throw "package_windows.bat failed (exit $LASTEXITCODE)." }

pwsh -NoProfile -File (Join-Path $PSScriptRoot 'audit_portable_package.ps1') -StageDir $Dest -SourceRoot $root `
    -BuildRoot $buildDir -MuPdfRoot $MuPdfRoot -LibTiffRoot $tiffRoot -LibTiffSourceRoot $tiffSource -QtRoot $QtRoot
if ($LASTEXITCODE -ne 0) { throw "Package audit failed. Do not ship $Dest" }

Write-Host "Release candidate ready: $Dest"
