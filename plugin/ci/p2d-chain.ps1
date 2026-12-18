# Plugin stage P2d, the REAL companion behind the plug-in, headless, on the CI runner (a fresh profile: no standalone has ever run here). Two modes:
#   params   -Which awake|mlre   A real public script (pinned commit) in a project that is saved, closed and reopened. The "owner's hands" are done by a probe mod (plugin/tests/p2d_mod): it sets params, SAVES pset 1, LOADS it
#            (the menu's own params:read(1)) and edits more params AFTER the load. Sessions of the plug-in test host, the project state travels between them in a file:
#              A   author   the script and the mod are installed, the probe makes the values above. The project is saved (it carries the snapshot with the params).
#              B0  control  the project is reopened with the apply of the saved params switched off (VERDANDI_P2D_NO_APPLY=1, a test switch): the values must NOT be the ones before. Without this the
#                           check below could pass for a reason that has nothing to do with the new code (this is what the owner saw: the script is loaded again but its params are not)
#              B   reopen   the same project: the script is loaded again by norns, the saved params are applied once its start-up is done; the values are the ones of A
#              C   moved    the instance's settings folder is DELETED (another computer): the snapshot fills a fresh folder, the values are the ones of A again
#   psets    -Which awake|mlre   (P2f) the pset that was LAST USED comes back, saved or loaded: three cases of what the owner does by hand with the menu (the probe mod, VERDANDI_P2F_CASE a, b, c), each in a project that is saved and reopened;
#            the last "pset >> read:" line of the reopened run must name the pset that was last used, and norns' own pset_last must be that number
#              a  save 1, save 2, LOAD 1 -> 1      b  save 1, save 2, no load -> 2      c  save 1, LOAD 1, edit, save 2 -> 2 (the project had READ 1: the case the owner lost)
# What this does not prove: Ableton, real grids, the owner's own scripts (these two scripts are the public ones), an antivirus program.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [ValidateSet('params', 'psets')][string]$Mode = 'params', [ValidateSet('awake', 'mlre')][string]$Which = 'awake')
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
if (-not (Test-Path (Join-Path $runtime 'norns-companion.exe'))) { Fail "no runtime in $Pkg" }
$mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'
$realHome = Join-Path $env:USERPROFILE 'Verdandi'
if (Test-Path (Join-Path $realHome 'extensions')) { Fail 'a standalone has run on this machine: not a fresh profile' }
$testDir = Join-Path $PSScriptRoot '..\tests'
$bad = @()
function Slurp($p) { if (Test-Path $p) { Get-Content $p -Raw } else { '' } }
$tag0 = "p2d-$Which"
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'

function New-Base($name) {
    $b = Join-Path $env:RUNNER_TEMP ("state-home-" + $name)
    Remove-Item -Recurse -Force $b -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $b | Out-Null
    return $b
}
function Inst-Dir($base, $id) {   # P2e: the working folder that the instance with this id used last (last-used.txt says which)
    $d = Join-Path $base 'companion\instances'
    if (-not (Test-Path $d)) { return $d }
    $f = Get-ChildItem $d -Directory | Where-Object { (Test-Path (Join-Path $_.FullName 'last-used.txt')) -and ((Get-Content (Join-Path $_.FullName 'last-used.txt') -Raw) -match "id=$id") } | Select-Object -First 1 -ExpandProperty FullName
    if ($f) { return $f } else { return $d }
}
function Keep-Logs($base, $id, $tag) {   # the logs of a session are rotated by the next start: copy them aside
    $l = Join-Path (Inst-Dir $base $id) 'logs'
    foreach ($f in 'norns.log', 'norns-out.log') { if (Test-Path (Join-Path $l $f)) { Copy-Item (Join-Path $l $f) (Join-Path $env:RUNNER_TEMP "$tag0-$tag-$f") -Force } }
}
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
function Run-Session($base, $id, $tag, $seconds, $stIn, $stOut) {
    Wait-Pool-Free $base
    $env:VERDANDI_HOME = $base
    $env:VERDANDI_P2C_ID = $id
    $env:VERDANDI_P2D_ID = $id
    $log = Join-Path $env:RUNNER_TEMP "$tag0-$tag-plugin.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    Write-Host "=== session $tag ($seconds s, instance id $id)"
    & $TestHost $mod 6 1 $log $runtime p2c session $seconds $stIn $stOut | Out-Host
    $rc = $LASTEXITCODE
    Start-Sleep -Seconds 3
    Keep-Logs $base $id $tag
    List-Data $base $tag
    (Slurp (Join-Path $env:RUNNER_TEMP "$tag0-$tag-norns.log")) -split "`n" | Where-Object { $_ -match 'working folder|previous tenant|snapshot:' } | ForEach-Object { Write-Host "    norns.log: $($_.TrimEnd())" }
    if ($rc -ne 0) { $script:bad += "session ${tag}: the plug-in test host reported failures (exit $rc)" }
    Remove-Item Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID -ErrorAction SilentlyContinue
    return $log
}
function Lines($t, $prefix) { (($t -split "`n") | ForEach-Object { $_.TrimEnd("`r") } | Where-Object { $_ -match "^$prefix" }) -join "`n" }

if ($Mode -eq 'params' -or $Mode -eq 'psets') {
    $pins = @{ awake = @('https://github.com/tehn/awake', '19c68fef950e2d54bee5add49cd5612074a9a99e');
               mlre  = @('https://github.com/sonocircuit/mlre', 'ba88531bd31656ec33b54beee4f67c5438ae7d35') }
    $src = Join-Path $env:RUNNER_TEMP "p2d-src-$Which"
    Remove-Item -Recurse -Force $src -ErrorAction SilentlyContinue
    & git clone --quiet $pins[$Which][0] $src
    if ($LASTEXITCODE -ne 0) { Fail ("could not clone " + $pins[$Which][0] + " (no GitHub from this runner?)") }
    & git -C $src checkout --quiet $pins[$Which][1]
    if ($LASTEXITCODE -ne 0) { Fail ("could not check out " + $pins[$Which][1]) }
    Write-Host "script $Which at $(& git -C $src rev-parse HEAD)"
    Remove-Item -Recurse -Force (Join-Path $src '.git') -ErrorAction SilentlyContinue
    $base = New-Base $tag0
    $id = if ($Which -eq 'awake') { 'f8b73f21' } else { 'f8b73f22' }
    $scriptPath = "/home/we/dust/code/$Which/$Which.lua"
    function Put-Scripts([bool]$mods) {
        $code = Join-Path $base 'companion\shared\code'   # (no standalone on this machine: the scripts of every instance)
        New-Item -ItemType Directory -Force -Path $code | Out-Null
        Remove-Item -Recurse -Force (Join-Path $code $Which) -ErrorAction SilentlyContinue
        Copy-Item -Recurse -Force $src (Join-Path $code $Which)
        New-Item -ItemType Directory -Force -Path (Join-Path $code 'p2d_mod\lib') | Out-Null
        Copy-Item (Join-Path $testDir 'p2d_mod\lib\mod.lua') (Join-Path $code 'p2d_mod\lib\mod.lua') -Force
        if ($mods) {
            $dataDir = Join-Path $env:RUNNER_TEMP 'p2d-system-seed'   # P2e: the instance's system files are in its borrowed working folder: a CI switch hands the companion this one to start with
            New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
            $env:VERDANDI_P2E_SYSTEM_SEED = $dataDir
            Set-Content -Path (Join-Path $dataDir 'system.mods') -Value "return {`n-- Table: {1}`n{`n   `"p2d_mod`",`n},`n}" -Encoding ascii
        }
    }
    if ($Mode -eq 'psets') {
        $expect = @{ a = 1; b = 2; c = 2 }
        foreach ($case in 'a', 'b', 'c') {
            $base = New-Base "$tag0-$case"
            $stP = Join-Path $env:RUNNER_TEMP "$tag0-psets-$case.bin"; $stQ = Join-Path $env:RUNNER_TEMP "$tag0-psets-$case-after.bin"
            Remove-Item $stP, $stQ -ErrorAction SilentlyContinue
            $n = $expect[$case]
            $env:VERDANDI_P2D_SCRIPT = $Which
            $env:VERDANDI_P2F_CASE = $case
            Put-Scripts $true
            $env:VERDANDI_P2D_PHASE = 'psets'
            $env:VERDANDI_COMPANION_TEST_SCRIPT = $scriptPath
            $null = Run-Session $base $id "P$case-A" 100 '-' $stP
            Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT, Env:VERDANDI_P2E_SYSTEM_SEED -ErrorAction SilentlyContinue
            $outA = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-P$case-A-norns-out.log")
            ($outA -split "`n") | Where-Object { $_ -match 'P2D (pset|PSETS)' } | ForEach-Object { Write-Host "  case ${case} A: $($_.TrimEnd())" }
            if ($outA -notmatch "P2D PSETS DONE case $case") { $bad += "case ${case} A: the probe did not finish" }
            if (-not (Test-Path $stP)) { $bad += "case ${case} A: the project state was not saved" }
            $env:VERDANDI_P2D_PHASE = 'check'
            $env:VERDANDI_P2D_WAIT = '30'
            $null = Run-Session $base $id "P$case-B" 110 $stP $stQ
            $outB = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-P$case-B-norns-out.log")
            $nlB = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-P$case-B-norns.log")
            $reads = @([regex]::Matches($outB, 'pset >> read: [^\r\n]*-(\d\d)\.pset') | ForEach-Object { [int]$_.Groups[1].Value })
            Write-Host "case ${case}: the psets read in the reopened run, in order: $($reads -join ', '); expected last: $n"
            ($outB -split "`n") | Where-Object { $_ -match 'project params|P2D STATE pset_last' } | ForEach-Object { Write-Host "  case ${case} B: $($_.TrimEnd())" }
            if ($outB -notmatch 'P2D CHECK DONE') { $bad += "case ${case} B: the probe did not finish" }
            if ($reads.Count -eq 0 -or $reads[-1] -ne $n) { $bad += "case ${case}: the last pset read after the reopen is $(if ($reads.Count) { $reads[-1] } else { 'none' }), not $n (the one last used)" }
            if ($outB -notmatch "P2D STATE pset_last=$n") { $bad += "case ${case}: norns' pset_last after the reopen is not $n" }
            if ($outB -notmatch "project params: applied to [^\r\n]*: pset read $n") { $bad += "case ${case}: norns.log does not say that pset $n was read when the saved params were applied" }
            Remove-Item Env:VERDANDI_P2D_PHASE, Env:VERDANDI_P2D_WAIT -ErrorAction SilentlyContinue
        }
        Remove-Item Env:VERDANDI_P2F_CASE, Env:VERDANDI_P2D_SCRIPT -ErrorAction SilentlyContinue
    }
    else {
    $stA = Join-Path $env:RUNNER_TEMP "$tag0-state-A.bin"; $stB0 = Join-Path $env:RUNNER_TEMP "$tag0-state-B0.bin"; $stB = Join-Path $env:RUNNER_TEMP "$tag0-state-B.bin"; $stC = Join-Path $env:RUNNER_TEMP "$tag0-state-C.bin"
    Remove-Item $stA, $stB0, $stB, $stC -ErrorAction SilentlyContinue
    $env:VERDANDI_P2D_SCRIPT = $Which
    # ---- A: author
    Put-Scripts $true
    $env:VERDANDI_P2D_PHASE = 'author'
    $env:VERDANDI_COMPANION_TEST_SCRIPT = $scriptPath
    $logA = Run-Session $base $id 'A' 130 '-' $stA
    Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
    $outA = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-A-norns-out.log")
    $stateA = Lines $outA 'P2D STATE '
    Write-Host '--- values after the author (A)'; Write-Host $stateA
    ($outA -split "`n") | Where-Object { $_ -match 'P2D |pset|data folder|project params' } | Select-Object -First 30 | ForEach-Object { Write-Host "  A: $($_.TrimEnd())" }
    if ($outA -notmatch 'P2D AUTHOR DONE') { $bad += 'A: the probe did not finish (no P2D AUTHOR DONE): the script did not start, or the mod was not loaded' }
    if ($outA -notmatch 'P2D pset 1 written: true') { $bad += 'A: the pset was not written' }
    if ($outA -notmatch 'P2D pset 1 loaded: true') { $bad += 'A: the pset was not loaded' }
    $expect = if ($Which -eq 'awake') { @('step_div=7', 'root_note=50', 'probability=33', 'note_length=3', 'scale_mode=4', 'pset_last=1') }
              else { @('time_signature=7', 'scale=3', 'rec_threshold=-20', 'quant_rate=5', '1vol=0.37', 'pset_last=1') }
    foreach ($e in $expect) { if ($stateA -notmatch [regex]::Escape("STATE $e")) { $bad += "A: the probe's value $e is not in the state after the author" } }
    $plA = Slurp $logA
    if ($plA -notmatch 'settings snapshot of this instance, as the project will keep it: \d+ bytes') { $bad += 'A: the plug-in did not take a snapshot of the settings' }
    if (-not (Test-Path $stA)) { $bad += 'A: the project state was not saved' }
    # ---- B0: the control, the apply switched off
    Remove-Item Env:VERDANDI_P2D_PHASE -ErrorAction SilentlyContinue
    $env:VERDANDI_P2D_PHASE = 'check'
    $env:VERDANDI_P2D_NO_APPLY = '1'
    $env:VERDANDI_P2D_WAIT = '30'
    Remove-Item Env:VERDANDI_P2E_SYSTEM_SEED -ErrorAction SilentlyContinue
    $logB0 = Run-Session $base $id 'B0' 110 $stA $stB0
    Remove-Item Env:VERDANDI_P2D_NO_APPLY -ErrorAction SilentlyContinue
    $outB0 = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-B0-norns-out.log")
    $stateB0 = Lines $outB0 'P2D STATE '
    Write-Host '--- values after a reopen WITHOUT the apply (B0, the control: what the owner saw)'; Write-Host $stateB0
    if ($outB0 -notmatch 'P2D CHECK DONE') { $bad += 'B0: the probe did not finish' }
    if ($stateB0 -eq $stateA) { $bad += 'B0: the values are the same without the apply: the test would pass for any reason (the control did not show the problem)' }
    # ---- B: reopen
    $logB = Run-Session $base $id 'B' 110 $stA $stB
    $outB = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-B-norns-out.log")
    $stateB = Lines $outB 'P2D STATE '
    Write-Host '--- values after the reopen (B)'; Write-Host $stateB
    ($outB -split "`n") | Where-Object { $_ -match 'project params|pset|data folder|last file loaded' } | Select-Object -First 20 | ForEach-Object { Write-Host "  B: $($_.TrimEnd())" }
    if ($outB -notmatch 'P2D CHECK DONE') { $bad += 'B: the probe did not finish' }
    if ($stateB -ne $stateA) { $bad += "B: the values after the reopen are not the ones before:`n--- A`n$stateA`n--- B`n$stateB" }
    if ($outB -notmatch "last file loaded: $([regex]::Escape($scriptPath))") { $bad += 'B: norns did not load the script again by itself' }
    if ($outB -notmatch 'project params: applied to [^\r\n]*: pset (read 1|read 1 by the script itself)') { $bad += 'B: norns.log lacks the line that says the saved params were applied' }
    # ---- C: moved: the folder is gone
    & cmd.exe /c "rmdir /s /q `"$(Join-Path $base 'companion\instances')`"" | Out-Host   # (rmdir does not follow the links into the shared folders)
    Put-Scripts $false   # (the scripts and mods are on the other computer; the settings travel in the project)
    $logC = Run-Session $base $id 'C' 110 $stB $stC
    $outC = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-C-norns-out.log")
    $nlC = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-C-norns.log")
    $stateC = Lines $outC 'P2D STATE '
    Write-Host '--- values after the move to a fresh folder (C)'; Write-Host $stateC
    ($outC -split "`n") | Where-Object { $_ -match 'project params|pset >> read|pset ::|last file loaded' } | Select-Object -First 20 | ForEach-Object { Write-Host "  C: $($_.TrimEnd())" }
    if ($outC -notmatch 'P2D CHECK DONE') { $bad += 'C: the probe did not finish' }
    if ($nlC -notmatch 'settings snapshot: ([1-9]\d*) file\(s\) restored') { $bad += 'C: norns.log does not say that files were restored from the project snapshot' }
    if ($outC -notmatch 'project params: applied to [^\r\n]*: pset (read 1|read 1 by the script itself)') { $bad += 'C: the pset of the project (pset 1) was not read after the move (the project keeps which pset was loaded: P2e)' }
    if ($stateC -ne $stateA) { $bad += "C: the values in a fresh folder are not the ones before:`n--- A`n$stateA`n--- C`n$stateC" }
    Remove-Item Env:VERDANDI_P2D_PHASE, Env:VERDANDI_P2D_SCRIPT, Env:VERDANDI_P2D_WAIT -ErrorAction SilentlyContinue
    }
}
# (the 'folders' mode of P2d is replaced by plugin/ci/p2e-chain.ps1: the sample library, the tape and the data are now shared and the working folders are a pool)
Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)" }
if ($left.Count -gt 0) { $bad += 'programs of the companion are still running after the plug-in ended' }
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ("p2d chain ($Mode $Which): " + ($bad -join '; ')) }
Write-Host "p2d chain passed ($Mode $Which)"
exit 0
