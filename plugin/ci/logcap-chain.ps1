# Plugin stage P2g, the log cap on the REAL norns-companion.exe: with a small cap (VERDANDI_LOG_CAP_BYTES=20000) a script floods stdout and stderr for about 15 s.
#   Expected: norns-out.log and norns.log each moved to .1 at least once; no file is bigger than the cap plus what is written between two checks; the cap lines are in the log; the plug-in's own log also stays under the cap.
#   sclang.log: its size is reported and checked against the same limit (it needs no flood: it is only checked when it is bigger than the cap).
# What this does not prove: a real 5 MB log in a long session (the cap is made small for the test), Ableton.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost)
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
if (-not (Test-Path (Join-Path $runtime 'norns-companion.exe'))) { Fail "no runtime in $Pkg" }
$mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'
$realHome = Join-Path $env:USERPROFILE 'Verdandi'
if (Test-Path (Join-Path $realHome 'extensions')) { Fail 'a standalone has run on this machine: not a fresh profile' }
$testDir = Join-Path $PSScriptRoot '..\tests'
$cap = 20000
$slack = 12000   # what can be written between two checks (every 500 ms at about 8 KB a second) and the line in progress
$bad = @()
function Slurp($p) {
    if (-not (Test-Path $p)) { return '' }
    try { $fs = [IO.File]::Open($p, 'Open', 'Read', 'ReadWrite'); $sr = New-Object IO.StreamReader($fs); $t = $sr.ReadToEnd(); $sr.Close(); return $t } catch { return '' }
}
function Size($p) { if (Test-Path $p) { return (Get-Item $p).Length } else { return -1 } }
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'
$base = Join-Path $env:RUNNER_TEMP 'logcap'
& cmd.exe /c "rmdir /s /q `"$base`" 2>nul" | Out-Null
New-Item -ItemType Directory -Force -Path $base | Out-Null
$code = Join-Path $base 'companion\shared\code\logcap_probe'
New-Item -ItemType Directory -Force -Path $code | Out-Null
Copy-Item (Join-Path $testDir 'logcap_probe.lua') (Join-Path $code 'logcap_probe.lua') -Force
$id = 'f3a00001'
$env:VERDANDI_HOME = $base
$env:VERDANDI_P2C_ID = $id
$env:VERDANDI_P2D_ID = $id
$env:VERDANDI_LOG_CAP_BYTES = "$cap"
$env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/logcap_probe/logcap_probe.lua'
$plog = Join-Path $env:RUNNER_TEMP 'logcap-plugin.log'
Remove-Item $plog, "$plog.1", "$plog.previous", "$plog.previous2", "$plog.previous3" -ErrorAction SilentlyContinue
$q = { param($x) '"' + $x + '"' }
$args2 = @((& $q $mod), '6', '1', (& $q $plog), (& $q $runtime), 'p2c', 'session', '45', '-', '-')
$p = Start-Process -FilePath $TestHost -ArgumentList $args2 -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $env:RUNNER_TEMP 'logcap-host.out') -RedirectStandardError (Join-Path $env:RUNNER_TEMP 'logcap-host.err')
Remove-Item Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID, Env:VERDANDI_LOG_CAP_BYTES, Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
$null = $p.WaitForExit(240000)
if (-not $p.HasExited) { $p.Kill(); $bad += 'the test host did not end' }
Start-Sleep -Seconds 3
$d = Get-ChildItem (Join-Path $base 'companion\instances') -Directory | Where-Object { (Test-Path (Join-Path $_.FullName 'last-used.txt')) -and ((Slurp (Join-Path $_.FullName 'last-used.txt')) -match "id=$id") } | Select-Object -First 1 -ExpandProperty FullName
if (-not $d) { Fail 'no instance folder for this run' }
$logs = Join-Path $d 'logs'
Get-ChildItem $logs -Force | ForEach-Object { Write-Host "  $($_.Name)  $($_.Length) bytes" }
$out = (Slurp (Join-Path $logs 'norns-out.log')) + (Slurp (Join-Path $logs 'norns-out.1.log'))
if ($out -notmatch 'LOGCAP DONE') { $bad += 'the flood script did not finish' }
foreach ($n in 'norns-out', 'norns') {
    $a = Size (Join-Path $logs "$n.log"); $b = Size (Join-Path $logs "$n.1.log")
    if ($b -lt 0) { $bad += "$n.1.log does not exist: $n.log was never moved at the cap" }
    if ($a -gt ($cap + $slack)) { $bad += "$n.log is $a bytes, over the cap ($cap) plus $slack" }
    if ($b -gt ($cap + $slack)) { $bad += "$n.1.log is $b bytes, over the cap ($cap) plus $slack" }
}
$sa = Size (Join-Path $logs 'sclang.log'); $sb = Size (Join-Path $logs 'sclang.1.log')
Write-Host "  sclang.log $sa bytes, sclang.1.log $sb bytes"
if ($sa -gt ($cap + $slack)) { $bad += "sclang.log is $sa bytes, over the cap" }
if ($sb -gt ($cap + $slack)) { $bad += "sclang.1.log is $sb bytes, over the cap" }
$cl = (Slurp (Join-Path $logs 'norns.log')) + (Slurp (Join-Path $logs 'norns.1.log'))
(($cl -split "`n") | Where-Object { $_ -match 'log cap' } | Select-Object -First 6) | ForEach-Object { Write-Host "  $($_.TrimEnd())" }
if ($cl -notmatch 'log cap: norns') { $bad += 'no "log cap:" line in the companion log' }
$pa = Size $plog; $pb = Size "$plog.1"
Write-Host "  plug-in log $pa bytes, .1 $pb bytes"
if ($pa -gt ($cap + $slack * 2)) { $bad += "the plug-in log is $pa bytes, over the cap" }
if ($pb -gt ($cap + $slack * 2)) { $bad += "the plug-in log .1 is $pb bytes, over the cap" }
if ($bad.Count -gt 0) { $bad | ForEach-Object { Write-Host "  PROBLEM: $_" }; Fail "log cap chain: $($bad -join '; ')" }
Write-Host 'log cap chain passed'
exit 0   # (see p2g-chain.ps1)
