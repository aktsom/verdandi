# Plugin stage P2h, the REAL norns-companion.exe on the CI runner: the X of the norns window must not end the companion.
#   The probe script (plugin/tests/p2h_probe.lua) closes the window twice the way the X does (VERDANDI_TEST_HOOKS), then uses the plug-in's show/hide path twice. Expected: the program is still alive after each (the lines
#   P2H ALIVE ... are printed by the program itself), the window is reported hidden after each X and shown after the button, and the plug-in's log has no 'the companion program ended'.
# What this does not prove: the real X with a real mouse, the button in the plug-in's window (the counter in the shared memory), Ableton.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost)
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
if (-not (Test-Path (Join-Path $runtime 'norns-companion.exe'))) { Fail "no runtime in $Pkg" }
$mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'
$realHome = Join-Path $env:USERPROFILE 'Verdandi'
if (Test-Path (Join-Path $realHome 'extensions')) { Fail 'a standalone has run on this machine: not a fresh profile' }
$testDir = Join-Path $PSScriptRoot '..\tests'
$bad = @()
function Slurp($p) {
    if (-not (Test-Path $p)) { return '' }
    try { $fs = [IO.File]::Open($p, 'Open', 'Read', 'ReadWrite'); $sr = New-Object IO.StreamReader($fs); $t = $sr.ReadToEnd(); $sr.Close(); return $t } catch { return '' }
}
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'
$base = Join-Path $env:RUNNER_TEMP 'p2h-closewin'
& cmd.exe /c "rmdir /s /q `"$base`" 2>nul" | Out-Null
New-Item -ItemType Directory -Force -Path $base | Out-Null
function Inst-Dir($id) {
    $d = Join-Path $base 'companion\instances'
    if (-not (Test-Path $d)) { return $null }
    return (Get-ChildItem $d -Directory | Where-Object { (Test-Path (Join-Path $_.FullName 'last-used.txt')) -and ((Slurp (Join-Path $_.FullName 'last-used.txt')) -match "id=$id") } | Select-Object -First 1 -ExpandProperty FullName)
}
function Run-Host($id, $phase, $tag) {
    $env:VERDANDI_HOME = $base
    $env:VERDANDI_P2C_ID = $id
    $env:VERDANDI_P2D_ID = $id
    $env:VERDANDI_TEST_HOOKS = '1'
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/p2h_probe/p2h_probe.lua'
    $log = Join-Path $env:RUNNER_TEMP "p2h-$tag-plugin.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    $q = { param($x) '"' + $x + '"' }
    $args2 = @((& $q $mod), '6', '1', (& $q $log), (& $q $runtime), 'p2c', 'session', '90', '-', '-')
    $p = Start-Process -FilePath $TestHost -ArgumentList $args2 -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $env:RUNNER_TEMP "p2h-$tag-host.out") -RedirectStandardError (Join-Path $env:RUNNER_TEMP "p2h-$tag-host.err")
    Remove-Item Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID, Env:VERDANDI_TEST_HOOKS, Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
    $null = $p.WaitForExit(240000)
    if (-not $p.HasExited) { $p.Kill(); $script:bad += "${tag}: the test host did not end" }
    Start-Sleep -Seconds 3
    $d = Inst-Dir $id
    $o = if ($d) { Slurp (Join-Path $d 'logs\norns-out.log') } else { '' }
    $home_ = if ($d) { Join-Path $d 'home' } else { $null }
    foreach ($f in 'norns.log', 'norns-out.log') { if ($d) { $s = Join-Path $d "logs\$f"; if (Test-Path $s) { Copy-Item $s (Join-Path $env:RUNNER_TEMP "p2h-$tag-$f") -Force -ErrorAction SilentlyContinue } } }
    ($o -split "`n") | Where-Object { $_ -match 'P2H ' } | ForEach-Object { Write-Host "  ${tag}: $($_.TrimEnd())" }
    if ($o -notmatch "P2H DONE") { $script:bad += "${tag}: the probe script did not finish"; if ($d) { (Slurp (Join-Path $d 'logs\norns.log') -split "`n") | Select-Object -Last 25 | ForEach-Object { Write-Host "    log: $($_.TrimEnd())" } } }
    $conf = if ($home_) { Slurp (Join-Path $home_ 'midimap.conf') } else { '' }
    Write-Host "  ${tag}: midimap.conf of this instance: $(($conf -split "`n" | Select-Object -First 12) -join '|')"
    $isLink = $false
    if ($home_ -and (Test-Path (Join-Path $home_ 'midimap-presets'))) { $isLink = [bool]((Get-Item (Join-Path $home_ 'midimap-presets') -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) }
    return @{ out = $o; conf = $conf; link = $isLink }
}

$code = Join-Path $base 'companion\shared\code\p2h_probe'
New-Item -ItemType Directory -Force -Path $code | Out-Null
Copy-Item (Join-Path $testDir 'p2h_probe.lua') (Join-Path $code 'p2h_probe.lua') -Force
$R = Run-Host 'f4a00001' 'x' 'X'
$d = Inst-Dir 'f4a00001'
$nlog = if ($d) { (Slurp (Join-Path $d 'logs\norns.log')) + (Slurp (Join-Path $d 'logs\norns.1.log')) } else { '' }
$rep = @(($nlog -split "`n") | Where-Object { $_ -match 'window report:' })
$rep | ForEach-Object { Write-Host "  report: $($_.TrimEnd())" }
$plog = Slurp (Join-Path $env:RUNNER_TEMP 'p2h-X-plugin.log')
if ($R.out -notmatch 'P2H HOOKS true') { $bad += 'the test hooks did not work (no norns window in this run?)' }
if ($R.out -notmatch 'P2H ALIVE AFTER X 1') { $bad += 'the program did not live on after the first X' }
if ($R.out -notmatch 'P2H ALIVE AFTER X 2') { $bad += 'the program did not live on after the second X' }
if ($R.out -notmatch 'P2H DONE') { $bad += 'the probe did not finish' }
if (@($rep | Where-Object { $_ -match 'hidden=1 \(the X of the window' }).Count -lt 2) { $bad += 'the window was not reported hidden after each X' }
if (@($rep | Where-Object { $_ -match 'hidden=0 \(shown by the plug-in' }).Count -lt 2) { $bad += 'the plug-in path did not show the window again (twice)' }
if (@($rep | Where-Object { $_ -match 'hidden=1 \(hidden by the plug-in' }).Count -lt 1) { $bad += 'the plug-in path did not hide the window' }
if ($plog -match 'the companion program ended') { $bad += 'the plug-in log says the companion program ended' }
if ($plog -match 'starting it once more') { $bad += 'the plug-in started the companion again (it had ended)' }
if ($bad.Count -gt 0) { $bad | ForEach-Object { Write-Host "  PROBLEM: $_" }; Fail "p2h chain (closewin): $($bad -join '; ')" }
Write-Host 'p2h chain passed (closewin)'
exit 0
