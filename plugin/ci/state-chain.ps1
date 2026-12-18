# Plugin stage P2c, the REAL companion behind the plug-in, headless, on the CI runner (a fresh profile: no standalone has ever run here). Two modes:
#   persist   a project is made, saved, closed, reopened, and moved. Three "Ableton sessions" (the plug-in test host, state file between them):
#             A  author   the instance (id chosen by the test) loads a script, sets a param and saves a pset, chooses real grids and an arc in its device slots, changes the mixer and ui.conf, enables a mod. The state of the
#                         project is saved (it carries the snapshot of the settings and the record of the devices).
#             B  reopen   the same project on the same computer: the script comes back by itself (no test script is named), params, slots, mixer, ui.conf and the mod are what they were; the settings folder is named
#                         by the id, not by the number.
#             C  moved    the instance's settings folder is DELETED (another computer, a restore from a backup): the project's snapshot fills a fresh folder, and everything is the same again.
#   restarts  SYSTEM > RESTART five times in a row through the menu's own code (exit code 42); the plug-in must start the companion every time. Then two crashes (the plug-in stops and says so), recovered by the device
#             switch (off, on) and by deactivate / activate.
# What this does not prove: Ableton, real grids (the devices are named, not plugged in), the owner's mods, an antivirus program.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [ValidateSet('persist', 'restarts')][string]$Mode = 'persist')
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
if (-not (Test-Path (Join-Path $runtime 'norns-companion.exe'))) { Fail "no runtime in $Pkg" }
$mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'
$realHome = Join-Path $env:USERPROFILE 'Verdandi'
if (Test-Path (Join-Path $realHome 'extensions')) { Fail 'a standalone has run on this machine: not a fresh profile' }
$base = Join-Path $env:RUNNER_TEMP ("state-home-" + $Mode)
Remove-Item -Recurse -Force $base -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $base | Out-Null
$env:VERDANDI_HOME = $base
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'
$id = 'f8b73f07'
# P2e: the working folder is BORROWED from the pool (companion\instances\norns 01, ...): the one that the instance with this id used last says so in last-used.txt
function Inst-Dir {
    $d = Join-Path $base 'companion\instances'
    if (-not (Test-Path $d)) { return $null }
    Get-ChildItem $d -Directory | Where-Object { (Test-Path (Join-Path $_.FullName 'last-used.txt')) -and ((Get-Content (Join-Path $_.FullName 'last-used.txt') -Raw) -match "id=$id") } | Select-Object -First 1 -ExpandProperty FullName
}
$testDir = Join-Path $PSScriptRoot '..\tests'
function Put-Scripts {
    $code = Join-Path $base 'companion\shared\code'   # (no standalone here: the scripts of every instance are in companion\shared\code)
    New-Item -ItemType Directory -Force -Path (Join-Path $code 'p2c_state_test'), (Join-Path $code 'p2c_mod\lib') | Out-Null
    Copy-Item (Join-Path $testDir 'p2c_state_test.lua') (Join-Path $code 'p2c_state_test\p2c_state_test.lua') -Force
    Copy-Item (Join-Path $testDir 'p2c_mod\lib\mod.lua') (Join-Path $code 'p2c_mod\lib\mod.lua') -Force
}
$script = '/home/we/dust/code/p2c_state_test/p2c_state_test.lua'
$bad = @()
function Slurp($p) { if (Test-Path $p) { Get-Content $p -Raw } else { '' } }
function Keep-Logs($tag) {   # the logs of a session are rotated by the next start: copy them aside
    $l = Join-Path (Inst-Dir) 'logs'
    foreach ($f in 'norns.log', 'norns-out.log') { if (Test-Path (Join-Path $l $f)) { Copy-Item (Join-Path $l $f) (Join-Path $env:RUNNER_TEMP "$Mode-$tag-$f") -Force } }
}
function State-Lines($t) { (($t -split "`n") | ForEach-Object { $_.TrimEnd("`r") } | Where-Object { $_ -match '^P2C STATE ' }) -join "`n" }
function Wait-Pool-Free($base) {   # the working folders are free again when the program that held them has ended (it may take a moment after the host has finished): the next session must find them free
    for ($i = 0; $i -lt 60; $i++) {
        $busy = 0
        foreach ($d in (Get-ChildItem (Join-Path $base 'companion\instances') -Directory -ErrorAction SilentlyContinue)) {
            try { $f = [IO.File]::Open((Join-Path $d.FullName '.lock'), 'OpenOrCreate', 'ReadWrite', 'None'); $f.Close() } catch { $busy++ }
        }
        if ($busy -eq 0) { return }
        Start-Sleep -Milliseconds 500
    }
}
function List-Data($base, $tag) { Write-Host "--- companion\data after ${tag}:"; Get-ChildItem (Join-Path $base 'companion\data') -Recurse -File -ErrorAction SilentlyContinue | Select-Object -First 40 | ForEach-Object { Write-Host "    $($_.FullName.Substring($base.Length)) ($($_.Length) bytes)" } }
function Run-Session($tag, $seconds, $stIn, $stOut) {
    Wait-Pool-Free $base
    $log = Join-Path $env:RUNNER_TEMP "$Mode-$tag-plugin.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    Write-Host "=== session $tag ($seconds s)"
    & $TestHost $mod 6 1 $log $runtime p2c session $seconds $stIn $stOut | Out-Host
    $rc = $LASTEXITCODE
    Start-Sleep -Seconds 3
    Keep-Logs $tag
    List-Data $base $tag
    (Slurp (Join-Path $env:RUNNER_TEMP "$Mode-$tag-norns.log")) -split "`n" | Where-Object { $_ -match 'working folder|previous tenant|snapshot:' } | ForEach-Object { Write-Host "    norns.log: $($_.TrimEnd())" }
    if ($rc -ne 0) { $script:bad += "session ${tag}: the plug-in test host reported failures (exit $rc)" }
    return $log
}

if ($Mode -eq 'persist') {
    $st1 = Join-Path $env:RUNNER_TEMP 'p2c-state-1.bin'; $st2 = Join-Path $env:RUNNER_TEMP 'p2c-state-2.bin'; $st3 = Join-Path $env:RUNNER_TEMP 'p2c-state-3.bin'
    Remove-Item $st1, $st2, $st3 -ErrorAction SilentlyContinue
    $env:VERDANDI_P2C_ID = $id
    # ---- A: author
    Put-Scripts
    $env:VERDANDI_P2C_PHASE = 'author'
    $env:VERDANDI_COMPANION_TEST_SCRIPT = $script
    $logA = Run-Session 'A' 100 '-' $st1
    Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
    Remove-Item Env:VERDANDI_P2C_ID -ErrorAction SilentlyContinue
    $outA = Slurp (Join-Path $env:RUNNER_TEMP "persist-A-norns-out.log")
    $plA = Slurp $logA
    $stateA = State-Lines $outA
    Write-Host '--- state after the author (A)'; Write-Host $stateA
    if ($outA -notmatch 'P2C AUTHOR DONE') { $bad += 'A: the script did not make its settings (no P2C AUTHOR DONE)' }
    if ($stateA -notmatch 'STATE amount=77') { $bad += 'A: the param was not 77' }
    if ($plA -notmatch 'settings snapshot of this instance, as the project will keep it: \d+ bytes') { $bad += 'A: the plug-in did not take a snapshot of the settings from the companion' }
    if ($plA -notmatch 'as the project will keep them: v1;grid1=monome 128 m1000123;grid3=monome 256 m1000555;arc2=monome arc 4 m1000999') { $bad += 'A: the plug-in did not get the choice of the real grids and the arc (the record it will save)' }
    if (-not (Test-Path $st1) -or (Get-Item $st1).Length -lt 600) { $bad += 'A: the project state was not saved or is small' }
    else {
        $b = [IO.File]::ReadAllBytes($st1)
        $gotId = '{0:x8}' -f [BitConverter]::ToUInt32($b, 24)
        Write-Host "project state: $($b.Length) bytes, instance id $gotId"
        if ($gotId -ne $id) { $bad += "A: the saved instance id is $gotId, not $id" }
        if ($b.Length -gt 100000) { $bad += "A: the project state is $($b.Length) bytes: not small" }
    }
    $instA = Inst-Dir
    if (-not $instA -or -not (Test-Path (Join-Path $instA 'home'))) { $bad += 'A: no working folder (companion\instances\norns NN) was lent to the instance' } else { Write-Host "A: working folder $instA" }
    if ((Get-ChildItem (Join-Path $base 'companion') -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -like 'id-*' -or $_.Name -like 'instance-*' })) { $bad += 'A: a folder of the earlier layout (id-... or instance-N) was made' }
    # ---- B: reopen
    $env:VERDANDI_P2C_PHASE = 'check'
    $logB = Run-Session 'B' 80 $st1 $st2
    $outB = Slurp (Join-Path $env:RUNNER_TEMP "persist-B-norns-out.log")
    $nlB = Slurp (Join-Path $env:RUNNER_TEMP "persist-B-norns.log")
    $plB = Slurp $logB
    $stateB = State-Lines $outB
    Write-Host '--- state after the reopen (B)'; Write-Host $stateB
    if ($stateB -ne $stateA) { $bad += "B: the settings after the reopen are not the ones before:`n--- A`n$stateA`n--- B`n$stateB" }
    if ($outB -notmatch 'last file loaded: /home/we/dust/code/p2c_state_test/p2c_state_test.lua') { $bad += 'B: norns did not load the script again by itself' }
    if ($outB -notmatch 'P2C MOD LOADED') { $bad += 'B: the enabled mod was not loaded' }
    if ($outB -notmatch "devices: the project's record sets the slots of this instance: v1; grid1=monome 128 m1000123; grid3=monome 256 m1000555; arc2=monome arc 4 m1000999") { $bad += "B: the project's record did not set the grid and arc slots" }
    if ($plB -notmatch 'as the project will keep them: v1;grid1=monome 128 m1000123;grid3=monome 256 m1000555;arc2=monome arc 4 m1000999\s+\(the same as the project had\)') { $bad += 'B: the plug-in does not say that the companion has the same choice as the project' }
    if ($nlB -notmatch 'settings snapshot: ([1-9]\d*) file\(s\) restored') { $bad += 'B: norns.log lacks the snapshot line (the borrowed working folder is filled from the project: P2e)' }
    if ($nlB -notmatch 'previous tenant|working folder norns 01') { $bad += 'B: norns.log does not name the working folder' }
    $dn = @(Get-ChildItem (Join-Path $base 'companion\instances') -Directory | ForEach-Object { $_.Name })
    Write-Host "B: working folders after two sessions one after the other: $($dn -join ', ')"
    if ($dn.Count -gt 2) { $bad += "B: $($dn.Count) working folders after two sessions one after the other" }
    # ---- C: moved to another computer: the settings folder is gone
    & cmd.exe /c "rmdir /s /q `"$(Join-Path $base 'companion\instances')`"" | Out-Host   # (rmdir does not follow the links into the shared folders)
    Put-Scripts     # (the scripts and mods of the owner are on the other computer; only the settings travel in the project)
    $logC = Run-Session 'C' 80 $st2 $st3
    $outC = Slurp (Join-Path $env:RUNNER_TEMP "persist-C-norns-out.log")
    $nlC = Slurp (Join-Path $env:RUNNER_TEMP "persist-C-norns.log")
    $stateC = State-Lines $outC
    Write-Host '--- state after the move (C)'; Write-Host $stateC
    if ($nlC -notmatch 'settings snapshot: ([1-9]\d*) file\(s\) restored') { $bad += 'C: norns.log does not say that files were restored from the project snapshot' } else { Write-Host "C: $($Matches[0])" }
    if ($stateC -ne $stateA) { $bad += "C: the settings in a fresh folder, restored from the snapshot, are not the ones before:`n--- A`n$stateA`n--- C`n$stateC" }
    if ($outC -notmatch 'P2C MOD LOADED') { $bad += 'C: the enabled mod was not loaded after the move' }
    if ($outC -notmatch 'last file loaded: /home/we/dust/code/p2c_state_test/p2c_state_test.lua') { $bad += 'C: norns did not load the script again after the move' }
    Remove-Item Env:VERDANDI_P2C_PHASE -ErrorAction SilentlyContinue
} else {
    $env:VERDANDI_P2C_ID = $id
    Put-Scripts
    $env:VERDANDI_COMPANION_TEST_SCRIPT = $script
    $log = Join-Path $env:RUNNER_TEMP 'restarts-plugin.log'
    Remove-Item $log -ErrorAction SilentlyContinue
    & $TestHost $mod 6 1 $log $runtime p2c restarts | Out-Host
    $rc = $LASTEXITCODE
    Start-Sleep -Seconds 3
    Keep-Logs 'R'
    $pl = Slurp $log
    ($pl -split "`n") | Where-Object { $_ -match 'norns asked for a restart|Output is silent|starting it again|Verdandi is running|started ' } | Select-Object -First 60 | ForEach-Object { Write-Host "  plug-in: $_" }
    if ($rc -ne 0) { $bad += "the plug-in test host reported failures (exit $rc)" }
    $out = Slurp (Join-Path (Inst-Dir) 'logs\norns-out.log')
    ($out -split "`n") | Where-Object { $_ -match 'P2C' } | Select-Object -First 20 | ForEach-Object { Write-Host "  norns-out: $_" }
    Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
    Remove-Item Env:VERDANDI_P2C_ID -ErrorAction SilentlyContinue
}
Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)" }
if ($left.Count -gt 0) { $bad += 'programs of the companion are still running after the plug-in ended' }
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ("state chain ($Mode): " + ($bad -join '; ')) }
Write-Host "state chain passed ($Mode)"
exit 0
