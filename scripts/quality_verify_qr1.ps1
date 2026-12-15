param(
    [Parameter(Mandatory=$true)][string]$Build,
    [Parameter(Mandatory=$true)][string]$Source,
    [Parameter(Mandatory=$true)][string]$Evidence,
    [ValidateSet('local','fresh')][string]$Mode = 'local'
)
$ErrorActionPreference = 'Stop'
$ctest = 'C:/Users/Ketan/AppData/Local/MacroVix/tools/python-3.13.16-x64/Lib/site-packages/cmake/data/bin/ctest.exe'
$env:QT_QPA_FONTDIR = 'C:/Windows/Fonts'
$env:QT_QPA_PLATFORM = 'offscreen'
$env:TEMP = "$env:LOCALAPPDATA/Temp/opencode"
$env:TMP = $env:TEMP
$expected = '8FB4953F837A141B173645C30B33C2F2345E8F1F9CA63CF331C0BE28A5F15D9C'
New-Item -ItemType Directory -Force $Evidence | Out-Null
function Check-Golden {
    if ((Get-FileHash "$Source/testdata/golden/render_hashes.txt").Hash -ne $expected) {
        throw 'Approved golden reference changed'
    }
}
Check-Golden
$ninjaExe = 'C:/Users/Ketan/AppData/Local/MacroVix/tools/python-3.13.16-x64/Scripts/ninja.exe'
& $ninjaExe -C $Build -n *> "$Evidence/${Mode}_ninja_dry_run.log"
if ($LASTEXITCODE -or
    (Get-Content "$Evidence/${Mode}_ninja_dry_run.log" -Raw) -notmatch 'no work to do') {
    throw 'Build is not current with the source; rebuild before qualification'
}
$rules = Get-Content "$Build/CMakeFiles/rules.ninja" -Raw
if ($rules -notmatch '(?m)^pool compile_pool\r?\n\s+depth = 4\r?$' -or
    $rules -notmatch '(?m)^pool link_pool\r?\n\s+depth = 1\r?$') {
    throw 'Generated Ninja pool depths are not 4/1'
}
$ninja = Get-Content "$Build/build.ninja" -Raw
$compile = [regex]::Matches($ninja, '(?ms)^build [^\r\n]*: (?:CXX|RC)_COMPILER[^\r\n]*\r?\n(.*?)(?=^\S|\z)')
$link = [regex]::Matches($ninja, '(?ms)^build [^\r\n]*: CXX_(?:EXECUTABLE|STATIC_LIBRARY)_LINKER[^\r\n]*\r?\n(.*?)(?=^\S|\z)')
if (!$compile.Count -or !$link.Count) { throw 'No target pool assignments found' }
foreach ($block in $compile) {
    if ($block.Value -notmatch 'pool = compile_pool') { throw 'Compile target lacks required pool' }
}
foreach ($block in $link) {
    if ($block.Value -notmatch 'pool = link_pool') { throw 'Link target lacks required pool' }
}
@("compile_pool depth 4; $($compile.Count) compile assignments",
  "link_pool depth 1; $($link.Count) link assignments") |
    Set-Content "$Evidence/${Mode}_pools.log"
Select-String "$Build/CMakeCache.txt" -Pattern '^CMAKE_(HOME_DIRECTORY|BUILD_TYPE|GENERATOR|JOB_POOLS|JOB_POOL_COMPILE|JOB_POOL_LINK):' |
    ForEach-Object { $_.Line } | Add-Content "$Evidence/${Mode}_pools.log"
function Recorded([string]$Program, [string]$Name, [string[]]$Arguments = @()) {
    & $Program @Arguments *> "$Evidence/${Mode}_${Name}.log"
    $code = $LASTEXITCODE
    "Exit code: $code" | Add-Content "$Evidence/${Mode}_${Name}.log"
    if ($code) {
        Get-Content "$Evidence/${Mode}_${Name}.log" -Tail 30
        throw "$Name failed: $code"
    }
}
Recorded $ctest 'ctest' @('--test-dir', $Build, '-C', 'Release', '-j', '1', '--output-on-failure')
Recorded $ctest 'lifecycle_repeat' @('--test-dir', $Build, '-j', '1', '-V',
    '-R', '^quality_qr1_ui_test$', '--repeat', 'until-fail:10')
Recorded $ctest 'cache_repeat' @('--test-dir', $Build, '-j', '1', '-V',
    '-R', '^quality_qr1_core_test$', '--repeat', 'until-fail:5')
Recorded "$Build/render_golden_test.exe" 'goldens'
if ((Get-Content "$Evidence/${Mode}_goldens.log" -Raw) -notmatch 'all passed \(23 cases\)') {
    throw 'Expected all 23 approved rendering cases'
}
Recorded "$Build/scanner_equivalence_test.exe" 'scanner'
$python = 'C:/Users/Ketan/AppData/Local/MacroVix/tools/python-3.13.16-x64/python.exe'
Recorded $python 'jpx' @('-I', "$Source/spikes/phase7_4_jpx_repro.py",
                         "$Build/phase7_4_jpx_repro.exe", "$Source/testdata", '1')
# The historical driver always returns zero; inspect its recorded outcomes too.
$jpx = Get-Content "$Evidence/${Mode}_jpx.log" -Raw
$scenarioPasses = [regex]::Matches($jpx, "(?m)^scenario [^:]+: \['ok\(rc=0\)'\]\r?$").Count
if ($jpx -notmatch 'summary: 10 child runs, 0 crashed/abnormal terminations' -or
    $scenarioPasses -ne 10 -or
    $jpx -cmatch 'setup-fail|TIMEOUT|CRASH|ok\(rc=[123]\)|failures=[1-9]') {
    throw 'JPX child-process regression did not finish cleanly'
}
Check-Golden
"$expected  testdata/golden/render_hashes.txt" | Set-Content "$Evidence/${Mode}_golden_sha256.log"
Get-FileHash "$Build/LibreXpress.exe" | Format-List | Out-File "$Evidence/${Mode}_executable_sha256.log"
git -C $Source rev-parse HEAD | Set-Content "$Evidence/${Mode}_source_head.log"
git -C $Source status --short | Set-Content "$Evidence/${Mode}_source_status.log"
Get-Content "$Evidence/${Mode}_ctest.log" -Tail 5
Get-Content "$Evidence/${Mode}_goldens.log" -Tail 4
