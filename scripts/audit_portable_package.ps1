param(
    [Parameter(Mandatory = $true)][string]$StageDir,
    [Parameter(Mandatory = $true)][string]$SourceRoot,
    [Parameter(Mandatory = $true)][string]$BuildRoot,
    [Parameter(Mandatory = $true)][string]$MuPdfRoot,
    [Parameter(Mandatory = $true)][string]$LibTiffRoot,
    [Parameter(Mandatory = $true)][string]$LibTiffSourceRoot,
    [Parameter(Mandatory = $true)][string]$QtRoot
)

$ErrorActionPreference = 'Stop'
$stage = (Resolve-Path -LiteralPath $StageDir).Path
$failures = [System.Collections.Generic.List[string]]::new()

function Fail([string]$message) {
    $script:failures.Add($message)
    Write-Warning $message
}

function Get-PeResourceTypes([string]$Path) {
    $b = [IO.File]::ReadAllBytes($Path)
    $u16 = { param([int]$o) [BitConverter]::ToUInt16($b, $o) }
    $u32 = { param([int]$o) [BitConverter]::ToUInt32($b, $o) }
    if ([Text.Encoding]::ASCII.GetString($b, 0, 2) -ne 'MZ') { return @() }
    $pe = & $u32 0x3c
    if ([Text.Encoding]::ASCII.GetString($b, $pe, 4) -ne "PE`0`0") { return @() }
    $sections = & $u16 ($pe + 6)
    $optionalSize = & $u16 ($pe + 20)
    $optional = $pe + 24
    $magic = & $u16 $optional
    $directoryBase = if ($magic -eq 0x20b) { $optional + 112 } else { $optional + 96 }
    $resourceRva = & $u32 ($directoryBase + 16)
    if ($resourceRva -eq 0) { return @() }
    $sectionBase = $optional + $optionalSize
    $resourceOffset = -1
    for ($i = 0; $i -lt $sections; $i++) {
        $s = $sectionBase + 40 * $i
        $virtualSize = & $u32 ($s + 8)
        $virtualAddress = & $u32 ($s + 12)
        $rawSize = & $u32 ($s + 16)
        $rawPointer = & $u32 ($s + 20)
        if ($resourceRva -ge $virtualAddress -and $resourceRva -lt ($virtualAddress + [Math]::Max($virtualSize, $rawSize))) {
            $resourceOffset = [int]($rawPointer + $resourceRva - $virtualAddress)
            break
        }
    }
    if ($resourceOffset -lt 0) { return @() }
    $named = & $u16 ($resourceOffset + 12)
    $ids = & $u16 ($resourceOffset + 14)
    $types = [System.Collections.Generic.HashSet[int]]::new()
    for ($i = 0; $i -lt ($named + $ids); $i++) {
        $entry = $resourceOffset + 16 + 8 * $i
        $name = & $u32 $entry
        if (($name -band 0x80000000) -eq 0) { [void]$types.Add([int]($name -band 0xffff)) }
    }
    return @($types)
}

$requiredRootFiles = @(
    'LibreXpress.exe', 'librexpress_preview.dll', 'LICENSE', 'NOTICE', 'THIRD_PARTY_NOTICES.md',
    'TIFF_EXPORT_USER_GUIDE.md', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Network.dll',
    'Qt6PrintSupport.dll', 'Qt6Svg.dll', 'Qt6Widgets.dll', 'opengl32sw.dll', 'd3dcompiler_47.dll',
    'dxcompiler.dll', 'dxil.dll'
)
foreach ($name in $requiredRootFiles) {
    if (!(Test-Path -LiteralPath (Join-Path $stage $name) -PathType Leaf)) { Fail "Required package file missing: $name" }
}
foreach ($name in @('LICENSE', 'NOTICE', 'THIRD_PARTY_NOTICES.md', 'TIFF_EXPORT_USER_GUIDE.md')) {
    $file = Join-Path $stage $name
    if ((Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).Length -eq 0) { Fail "Required notice/guide is empty: $name" }
}

# Licence texts must match the repository's licenses/ folder exactly: none missing, extra or altered.
$licenseSource = Join-Path (Split-Path -Parent $PSScriptRoot) 'licenses'
$licenseNames = @(Get-ChildItem -LiteralPath $licenseSource -Filter '*.txt' -File | ForEach-Object { $_.Name })
foreach ($name in @('Qt-LGPL-3.0.txt', 'Qt-GPL-3.0.txt', 'MuPDF-AGPL-3.0.txt')) {
    if ($name -notin $licenseNames) { Fail "Required licence text missing from the repository: $name" }
}
foreach ($name in $licenseNames) {
    $staged = Join-Path $stage "licenses/$name"
    if (!(Test-Path -LiteralPath $staged -PathType Leaf)) { Fail "Licence text missing: licenses/$name"; continue }
    if ((Get-FileHash -LiteralPath $staged).Hash -ne (Get-FileHash -LiteralPath (Join-Path $licenseSource $name)).Hash) {
        Fail "Licence text differs from the repository: licenses/$name"
    }
}
$allowedLicenses = @($licenseNames | ForEach-Object { "licenses/$_".ToLowerInvariant() })

# Qt 6.8.3 deploys qsvg as the SVG image-format plugin; qpng is optional on this pinned build.
$requiredPlugins = @('platforms/qwindows.dll', 'imageformats/qjpeg.dll', 'iconengines/qsvgicon.dll')
foreach ($plugin in $requiredPlugins) {
    if (!(Test-Path -LiteralPath (Join-Path $stage $plugin) -PathType Leaf)) { Fail "Required Qt plugin missing: $plugin" }
}
$pluginDirs = @('platforms', 'styles', 'imageformats', 'iconengines', 'tls', 'networkinformation', 'generic')
foreach ($dir in $pluginDirs) {
    if (!(Test-Path -LiteralPath (Join-Path $stage $dir) -PathType Container)) { Fail "Qt plugin directory missing: $dir" }
}

$allowedDlls = @(
    'librexpress_preview.dll', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Network.dll', 'Qt6PrintSupport.dll',
    'Qt6Svg.dll', 'Qt6Widgets.dll',
    'opengl32sw.dll', 'd3dcompiler_47.dll', 'dxcompiler.dll', 'dxil.dll',
    'generic/qtuiotouchplugin.dll', 'iconengines/qsvgicon.dll',
    'imageformats/qgif.dll', 'imageformats/qico.dll', 'imageformats/qjpeg.dll', 'imageformats/qsvg.dll',
    'networkinformation/qnetworklistmanager.dll', 'platforms/qwindows.dll',
    'platforms/qoffscreen.dll', 'styles/qmodernwindowsstyle.dll',
    'tls/qcertonlybackend.dll', 'tls/qschannelbackend.dll'
)
$allFiles = @(Get-ChildItem -LiteralPath $stage -Recurse -File)
$forbiddenExtensions = @(
    '.pdb', '.ilk', '.map', '.obj', '.lib', '.exp', '.idb', '.pch', '.ipch',
    '.zip', '.7z', '.rar', '.tar', '.gz', '.tgz', '.pdf', '.icc', '.icm'
)
foreach ($file in $allFiles) {
    $relative = $file.FullName.Substring($stage.Length).TrimStart('\', '/').Replace('\', '/')
    $lower = $relative.ToLowerInvariant()
    $ext = $file.Extension.ToLowerInvariant()
    if ($ext -in $forbiddenExtensions) { Fail "Forbidden package artifact ($ext): $relative" }
    if ($ext -eq '.exe' -and $relative -cne 'LibreXpress.exe') { Fail "Unexpected executable: $relative" }
    if ($ext -eq '.dll' -and $lower -notin $allowedDlls) { Fail "Unexpected runtime DLL (review exact path and license): $relative" }
    if ($file.Name -match '(?i)^(gswin|gsdll|ghostscript)') { Fail "Unapproved Ghostscript file: $relative" }
    if ($relative -match '(?i)(^|/)(build|cmakefiles|testdata|spikes?)(/|$)|(^|/)(cmakecache\.txt|build\.ninja)$') {
        Fail "Build/test content in portable package: $relative"
    }

    if ($ext -in @('.exe', '.dll', '.md', '.txt', '.ini', '.json', '.conf', '.xml')) {
        $bytes = [IO.File]::ReadAllBytes($file.FullName)
        $latin = [Text.Encoding]::Latin1.GetString($bytes)
        $unicode = [Text.Encoding]::Unicode.GetString($bytes)
        $paths = @(
            @{ Value = $SourceRoot; Label = 'repository/source root' },
            @{ Value = $BuildRoot; Label = 'absolute build directory' },
            @{ Value = $MuPdfRoot; Label = 'MuPDF source/dependency root' },
            @{ Value = $LibTiffRoot; Label = 'libtiff source/dependency root' },
            @{ Value = $LibTiffSourceRoot; Label = 'libtiff source root' },
            @{ Value = $QtRoot; Label = 'Qt SDK root' },
            @{ Value = 'C:\Users\Ketan'; Label = 'developer profile path' },
            @{ Value = 'C:\src\'; Label = 'local source tree path' },
            @{ Value = 'D:\ketan\'; Label = 'local developer workspace path' }
        )
        foreach ($item in $paths) {
            $variants = @($item.Value, $item.Value.Replace('\', '/'))
            foreach ($variant in $variants) {
                if ($latin.IndexOf($variant, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
                    $unicode.IndexOf($variant, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
                    Fail "Forbidden $($item.Label) string in $relative (matched '$variant')"
                }
            }
        }
    }
}

$rootAllowed = @(
    'LibreXpress.exe', 'LICENSE', 'NOTICE', 'THIRD_PARTY_NOTICES.md', 'TIFF_EXPORT_USER_GUIDE.md'
) + @($allFiles | Where-Object { $_.DirectoryName -eq $stage -and $_.Extension -ieq '.dll' } |
        ForEach-Object { $_.Name })
foreach ($file in $allFiles) {
    $relative = $file.FullName.Substring($stage.Length).TrimStart('\', '/').Replace('\', '/')
    $lower = $relative.ToLowerInvariant()
    if ($relative -notmatch '/') {
        if ($relative -notin $rootAllowed) { Fail "Unexpected root package file: $relative" }
    } elseif ($lower -notin $allowedDlls -and $lower -notin $allowedLicenses) {
        Fail "Unexpected non-approved plugin/package file: $relative"
    }
}

$iconTypes = @(Get-PeResourceTypes (Join-Path $stage 'LibreXpress.exe'))
if ($iconTypes -notcontains 3 -or $iconTypes -notcontains 14) {
    Fail "Embedded application icon resources missing (PE resource types RT_ICON=3 and RT_GROUP_ICON=14 required)."
}

if ($failures.Count -gt 0) {
    throw "Portable package audit failed with $($failures.Count) finding(s). Fix each finding; do not add broad exclusions."
}
Write-Host "Portable package audit passed: $($allFiles.Count) files; required notices, executable, Qt plugins, DLL allowlist, PE icon, forbidden-artifact and development-path scans all passed."
