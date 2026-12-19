# Plugin stage P2g, the REAL norns-companion.exe on the CI runner (a fresh profile: no standalone has run here). Mode push2: the MIDI MAP preset "push 2" in the plug-in's norns.
#   The "standalone" side is played by this script: a preset file midimap-presets\push-2.midimap in the standalone's folder (<VERDANDI_HOME>), as SAVE AS PUSH 2 of the standalone writes it.
#   A  a new instance (no midimap.conf of its own): it starts with PUSH 2 (the owner's saved "push 2" wins: e1 = CC 30 from that file), the settings of the owner's file, the device 'Verdandi host'; it sees the standalone's folder
#      through the link in its home; it saves "push 2" itself (E1 = CC 31)
#   B  another new instance: it sees what A saved (CC 31); the file in the standalone's folder is the one A wrote (no device lines in it)
#   C  the owner's "push 2" is removed (the standalone's DELETE): the next new instance has the shipped PUSH 2 (E1 = CC 15, sens 2, gain 14, low acceleration, the ARC KEY CC 105, the grid action CC 106)
# What this does not prove: Ableton, a real Push 2, the owner's own midimap, the MIDI MAP page on a real keyboard.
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
$base = Join-Path $env:RUNNER_TEMP 'p2g-push2'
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
    $env:VERDANDI_P2G_PHASE = $phase
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/p2g_probe/p2g_probe.lua'
    $log = Join-Path $env:RUNNER_TEMP "p2g-$tag-plugin.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    $q = { param($x) '"' + $x + '"' }
    $args2 = @((& $q $mod), '6', '1', (& $q $log), (& $q $runtime), 'p2c', 'session', '45', '-', '-')
    $p = Start-Process -FilePath $TestHost -ArgumentList $args2 -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $env:RUNNER_TEMP "p2g-$tag-host.out") -RedirectStandardError (Join-Path $env:RUNNER_TEMP "p2g-$tag-host.err")
    Remove-Item Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID, Env:VERDANDI_P2G_PHASE, Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
    $null = $p.WaitForExit(240000)
    if (-not $p.HasExited) { $p.Kill(); $script:bad += "${tag}: the test host did not end" }
    Start-Sleep -Seconds 3
    $d = Inst-Dir $id
    $o = if ($d) { Slurp (Join-Path $d 'logs\norns-out.log') } else { '' }
    $home_ = if ($d) { Join-Path $d 'home' } else { $null }
    foreach ($f in 'norns.log', 'norns-out.log') { if ($d) { $s = Join-Path $d "logs\$f"; if (Test-Path $s) { Copy-Item $s (Join-Path $env:RUNNER_TEMP "p2g-$tag-$f") -Force -ErrorAction SilentlyContinue } } }
    ($o -split "`n") | Where-Object { $_ -match 'P2G ' } | ForEach-Object { Write-Host "  ${tag}: $($_.TrimEnd())" }
    if ($o -notmatch "P2G DONE $phase") { $script:bad += "${tag}: the probe script did not finish"; if ($d) { (Slurp (Join-Path $d 'logs\norns.log') -split "`n") | Select-Object -Last 25 | ForEach-Object { Write-Host "    log: $($_.TrimEnd())" } } }
    $conf = if ($home_) { Slurp (Join-Path $home_ 'midimap.conf') } else { '' }
    Write-Host "  ${tag}: midimap.conf of this instance: $(($conf -split "`n" | Select-Object -First 12) -join '|')"
    $isLink = $false
    if ($home_ -and (Test-Path (Join-Path $home_ 'midimap-presets'))) { $isLink = [bool]((Get-Item (Join-Path $home_ 'midimap-presets') -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) }
    return @{ out = $o; conf = $conf; link = $isLink }
}
# the code folder of the probe: the same place the instances read their scripts from (a fresh profile: companion\shared\code)
$code = Join-Path $base 'companion\shared\code\p2g_probe'
New-Item -ItemType Directory -Force -Path $code | Out-Null
Copy-Item (Join-Path $testDir 'p2g_probe.lua') (Join-Path $code 'p2g_probe.lua') -Force
# the standalone's side: its folder has a "push 2" the owner saved there (E1 = CC 30)
$pdir = Join-Path $base 'midimap-presets'
New-Item -ItemType Directory -Force -Path $pdir | Out-Null
$seed = "verdandi-midimap-preset=1`nsens_scale=2`ngain_scale=2`nname=push 2`ne1.type=cc`ne1.num=30`ne1.mode=rel2c`ne1.sens=2`ne2.type=cc`ne2.num=71`ne2.mode=rel2c`ne2.sens=2`ne3.type=cc`ne3.num=72`ne3.mode=rel2c`ne3.sens=2`nk1.type=cc`nk1.num=9`nk1.threshold=63`n"
[IO.File]::WriteAllText((Join-Path $pdir 'push-2.midimap'), $seed.Replace("`n", "`r`n"))

$A = Run-Host 'f2a00001' 'a' 'A'
if ($A.out -notmatch 'P2G STATE label=push 2 e1=30 ') { $bad += 'A: a new instance did not start with the "push 2" that the standalone saved (E1 = CC 30)' }
if ($A.out -notmatch 'P2G LIST name=push 2 builtin=false') { $bad += 'A: the list does not hold the owner''s push 2 in place of the shipped one' }
if ($A.out -notmatch 'P2G DEVICES global=Verdandi host ak=Verdandi host grid=Verdandi host ch=1 e1=ANY') { $bad += 'A: the devices are not the host feed (top row, ARC KEY, grid action) with channel 1, the others ANY' }
if ($A.out -notmatch 'P2G SETTINGS trail=42 arc_keys=true accel=false drag=updown actions=true clash=params') { $bad += 'A: the settings of the owner''s file are not the defaults of a new instance' }
if ($A.out -notmatch 'P2G MATCH true') { $bad += 'A: the device name does not match the host feed' }
if ($A.out -notmatch 'P2G FILES [^\r\n]*push-2\.midimap') { $bad += 'A: the instance does not see the standalone''s presets folder' }
if (-not $A.link) { $bad += 'A: midimap-presets in the instance''s home is not a link to the standalone''s folder' }
if ($A.out -notmatch 'P2G SAVED true') { $bad += 'A: SAVE AS PUSH 2 did not work' }
if ($A.conf -notmatch 'preset=push 2' -or $A.conf -notmatch 'global\.dev=Verdandi host') { $bad += 'A: the instance''s midimap.conf is not the preset and the host feed' }
$saved = Slurp (Join-Path $pdir 'push-2.midimap')
if ($saved -notmatch 'e1\.num=31') { $bad += 'A: the file in the standalone''s folder does not hold what the instance saved (E1 = CC 31)' }
if ($saved -match '\.dev=' -or $saved -match '\.ch=') { $bad += 'A: the saved preset has device or channel lines' }
Write-Host "  standalone folder after A: $(($saved -split "`n" | Select-Object -First 8) -join '|')"

$B = Run-Host 'f2a00002' 'b' 'B'
if ($B.out -notmatch 'P2G STATE label=push 2 e1=31 ') { $bad += 'B: another new instance does not see the push 2 that A saved (E1 = CC 31)' }
if ($B.out -notmatch 'P2G DEVICES global=Verdandi host ak=Verdandi host grid=Verdandi host') { $bad += 'B: the devices are not the host feed' }

Remove-Item (Join-Path $pdir 'push-2.midimap') -Force
$C = Run-Host 'f2a00003' 'c' 'C'
if ($C.out -notmatch 'P2G STATE label=PUSH 2 e1=15 e1sens=2 a1gain=14 a1accel=low ak=105 gridact=106') { $bad += 'C: without the owner''s push 2 the shipped PUSH 2 is not the akt01 mapping (E1 15, sens 2, gain 14, low, ARC KEY 105, grid 106)' }
if ($C.out -notmatch 'P2G LIST name=PUSH 2 builtin=true') { $bad += 'C: the shipped PUSH 2 is not back in the list' }
if ($C.out -notmatch 'P2G DEVICES global=Verdandi host ak=Verdandi host grid=Verdandi host ch=1') { $bad += 'C: the devices are not the host feed' }
if ($bad.Count -gt 0) { $bad | ForEach-Object { Write-Host "  PROBLEM: $_" }; Fail "p2g chain (push2): $($bad -join '; ')" }
Write-Host 'p2g chain passed (push2)'
exit 0   # (the last native call, cmd.exe rmdir of a folder that is not there, leaves exit code 1 in the step otherwise)
