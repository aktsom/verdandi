# Tests install.cmd and uninstall.cmd on the CI runner (administrator there), for the shared folder and for a folder of your own.
# usage: test-install.ps1 <unzipped folder with install.cmd>
param([Parameter(Mandatory = $true)][string]$Pkg)
$ErrorActionPreference = 'Stop'
$env:COMPANION_NO_PAUSE = '1'
$n6 = 'Verdandi Companion Test 6 mono.vst3'
$n3 = 'Verdandi Companion Test 3 stereo.vst3'
$n1 = 'Verdandi Companion Test SINGLE.vst3'
$sys = Join-Path $env:CommonProgramFiles 'VST3'
$rec = Join-Path $env:ProgramData 'Verdandi Companion Test'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
function Run($script, $arg) {
    # a tiny wrapper file keeps the quoting of paths with spaces simple
    $w = Join-Path $env:RUNNER_TEMP 'run-one.cmd'
    $line = "call `"$Pkg\$script`""
    if ($arg) { $line += " `"$arg`"" }
    Set-Content -Path $w -Value @('@echo off', $line, 'exit /b %errorlevel%') -Encoding ASCII
    & cmd.exe /d /c $w
    if ($LASTEXITCODE -ne 0) { Fail "$script exited with $LASTEXITCODE" }
}
# an unrelated file and folder in the shared folder must survive
New-Item -ItemType Directory -Force -Path $sys | Out-Null
$other = Join-Path $sys 'Unrelated Other Plugin.vst3'
New-Item -ItemType Directory -Force -Path $other | Out-Null
Set-Content -Path (Join-Path $other 'keep.txt') -Value 'keep'
$otherFile = Join-Path $sys 'unrelated.txt'
Set-Content -Path $otherFile -Value 'keep'

Write-Host '--- install to the shared folder'
Run 'install.cmd' $null
foreach ($n in @($n6, $n3, $n1)) {
    $dll = Join-Path $sys "$n\Contents\x86_64-win\$n"
    if (-not (Test-Path $dll)) { Fail "missing $dll" }
}
if (-not (Test-Path (Join-Path $rec 'installed.txt'))) { Fail 'no installed.txt' }
Get-Content (Join-Path $rec 'installed.txt')
$hasRuntime = Test-Path (Join-Path $Pkg 'runtime\norns-companion.exe')
if ($hasRuntime) {
    $rt = Join-Path $rec 'runtime'
    if (-not (Test-Path (Join-Path $rt 'norns-companion.exe'))) { Fail 'runtime not installed' }
    $txt = (Get-Content (Join-Path $rec 'runtime.txt') -Raw).Trim()
    if ($txt -ne $rt) { Fail "runtime.txt says '$txt', want '$rt'" }
    Write-Host "runtime installed: $rt"
}
Write-Host '--- install again (must replace, not duplicate)'
Run 'install.cmd' $null
$lines = @(Get-Content (Join-Path $rec 'installed.txt') | Where-Object { $_ -like '*.vst3' })
Write-Host "record has $($lines.Count) vst3 lines"
Write-Host '--- uninstall'
Run 'uninstall.cmd' $null
foreach ($n in @($n6, $n3, $n1)) { if (Test-Path (Join-Path $sys $n)) { Fail "still there: $n" } }
if (Test-Path $rec) { Fail 'record folder still there (runtime not removed?)' }
if (-not (Test-Path (Join-Path $other 'keep.txt'))) { Fail 'unrelated plug-in folder was touched' }
if (-not (Test-Path $otherFile)) { Fail 'unrelated file was touched' }

Write-Host '--- install to a folder of its own (names with a space)'
$custom = Join-Path $env:RUNNER_TEMP 'my plugins\VST3'
if (Test-Path $custom) { Remove-Item -Recurse -Force $custom }
Run 'install.cmd' $custom
foreach ($n in @($n6, $n3, $n1)) {
    if (-not (Test-Path (Join-Path $custom "$n\Contents\x86_64-win\$n"))) { Fail "missing custom $n" }
}
Run 'uninstall.cmd' $null
foreach ($n in @($n6, $n3, $n1)) { if (Test-Path (Join-Path $custom $n)) { Fail "still there (custom): $n" } }
if (Test-Path (Join-Path $env:RUNNER_TEMP 'my plugins\VST3')) { Fail 'the folder that install.cmd made was not removed' }
if (-not (Test-Path (Join-Path $other 'keep.txt'))) { Fail 'unrelated plug-in folder was touched (custom run)' }
Remove-Item -Recurse -Force $other, $otherFile
Write-Host 'install and uninstall tests passed'
