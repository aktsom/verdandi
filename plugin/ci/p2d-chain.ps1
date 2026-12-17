# Plugin stage P2d, the REAL companion behind the plug-in, headless, on the CI runner (a fresh profile: no standalone has ever run here). Two modes:
#   params   -Which awake|mlre   A real public script (pinned commit) in a project that is saved, closed and reopened. The "owner's hands" are done by a probe mod (plugin/tests/p2d_mod): it sets params, SAVES pset 1, LOADS it
#            (the menu's own params:read(1)) and edits more params AFTER the load. Sessions of the plug-in test host, the project state travels between them in a file:
#              A   author   the script and the mod are installed, the probe makes the values above. The project is saved (it carries the snapshot with the params).
#              B0  control  the project is reopened with the apply of the saved params switched off (VERDANDI_P2D_NO_APPLY=1, a test switch): the values must NOT be the ones before. Without this the
#                           check below could pass for a reason that has nothing to do with the new code (this is what the owner saw: the script is loaded again but its params are not)
#              B   reopen   the same project: the script is loaded again by norns, the saved params are applied once its start-up is done; the values are the ones of A
#              C   moved    the instance's settings folder is DELETED (another computer): the snapshot fills a fresh folder, the values are the ones of A again
#   folders  the sample library and the tape folders: two instances of one machine, a machine with the standalone's audio folder, and an instance folder from an earlier build that has its own audio folder with files.
# What this does not prove: Ableton, real grids, the owner's own scripts (these two scripts are the public ones), an antivirus program.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [ValidateSet('params', 'folders')][string]$Mode = 'params', [ValidateSet('awake', 'mlre')][string]$Which = 'awake')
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
$tag0 = if ($Mode -eq 'params') { "p2d-$Which" } else { 'p2d-folders' }
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'

function New-Base($name) {
    $b = Join-Path $env:RUNNER_TEMP ("state-home-" + $name)
    Remove-Item -Recurse -Force $b -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $b | Out-Null
    return $b
}
function Keep-Logs($base, $id, $tag) {   # the logs of a session are rotated by the next start: copy them aside
    $l = Join-Path $base "companion\id-$id\logs"
    foreach ($f in 'norns.log', 'norns-out.log') { if (Test-Path (Join-Path $l $f)) { Copy-Item (Join-Path $l $f) (Join-Path $env:RUNNER_TEMP "$tag0-$tag-$f") -Force } }
}
function Run-Session($base, $id, $tag, $seconds, $stIn, $stOut) {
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
    if ($rc -ne 0) { $script:bad += "session ${tag}: the plug-in test host reported failures (exit $rc)" }
    Remove-Item Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID -ErrorAction SilentlyContinue
    return $log
}
function Lines($t, $prefix) { (($t -split "`n") | ForEach-Object { $_.TrimEnd("`r") } | Where-Object { $_ -match "^$prefix" }) -join "`n" }

if ($Mode -eq 'params') {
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
    $inst = Join-Path $base "companion\id-$id"
    $homeDir = Join-Path $inst 'home'
    $scriptPath = "/home/we/dust/code/$Which/$Which.lua"
    function Put-Scripts([bool]$mods) {
        $code = Join-Path $homeDir 'dust\code'
        New-Item -ItemType Directory -Force -Path $code | Out-Null
        Remove-Item -Recurse -Force (Join-Path $code $Which) -ErrorAction SilentlyContinue
        Copy-Item -Recurse -Force $src (Join-Path $code $Which)
        New-Item -ItemType Directory -Force -Path (Join-Path $code 'p2d_mod\lib') | Out-Null
        Copy-Item (Join-Path $testDir 'p2d_mod\lib\mod.lua') (Join-Path $code 'p2d_mod\lib\mod.lua') -Force
        if ($mods) {
            $dataDir = Join-Path $homeDir 'dust\data'
            New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
            Set-Content -Path (Join-Path $dataDir 'system.mods') -Value "return {`n-- Table: {1}`n{`n   `"p2d_mod`",`n},`n}" -Encoding ascii
        }
    }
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
    ($outA -split "`n") | Where-Object { $_ -match 'P2D |pset >> |project params' } | Select-Object -First 30 | ForEach-Object { Write-Host "  A: $($_.TrimEnd())" }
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
    ($outB -split "`n") | Where-Object { $_ -match 'project params|pset >> read|last file loaded' } | Select-Object -First 20 | ForEach-Object { Write-Host "  B: $($_.TrimEnd())" }
    if ($outB -notmatch 'P2D CHECK DONE') { $bad += 'B: the probe did not finish' }
    if ($stateB -ne $stateA) { $bad += "B: the values after the reopen are not the ones before:`n--- A`n$stateA`n--- B`n$stateB" }
    if ($outB -notmatch "last file loaded: $([regex]::Escape($scriptPath))") { $bad += 'B: norns did not load the script again by itself' }
    if ($outB -notmatch 'project params: applied to [^\r\n]*: pset (read 1|read 1 by the script itself)') { $bad += 'B: norns.log lacks the line that says the saved params were applied' }
    # ---- C: moved: the folder is gone
    Remove-Item -Recurse -Force $inst
    Put-Scripts $false   # (the scripts and mods are on the other computer; the settings travel in the project)
    $logC = Run-Session $base $id 'C' 110 $stB $stC
    $outC = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-C-norns-out.log")
    $nlC = Slurp (Join-Path $env:RUNNER_TEMP "$tag0-C-norns.log")
    $stateC = Lines $outC 'P2D STATE '
    Write-Host '--- values after the move to a fresh folder (C)'; Write-Host $stateC
    ($outC -split "`n") | Where-Object { $_ -match 'project params|pset >> read|pset ::|last file loaded' } | Select-Object -First 20 | ForEach-Object { Write-Host "  C: $($_.TrimEnd())" }
    if ($outC -notmatch 'P2D CHECK DONE') { $bad += 'C: the probe did not finish' }
    if ($nlC -notmatch 'settings snapshot: ([1-9]\d*) file\(s\) restored') { $bad += 'C: norns.log does not say that files were restored from the project snapshot' }
    if ($stateC -ne $stateA) { $bad += "C: the values in a fresh folder are not the ones before:`n--- A`n$stateA`n--- C`n$stateC" }
    Remove-Item Env:VERDANDI_P2D_PHASE, Env:VERDANDI_P2D_SCRIPT, Env:VERDANDI_P2D_WAIT -ErrorAction SilentlyContinue
}
else {
    # ---------------------------------------------------------------- folders
    $fscript = '/home/we/dust/code/p2d_folders_test/p2d_folders_test.lua'
    function Put-Folders-Script($homeDir) {
        $code = Join-Path $homeDir 'dust\code\p2d_folders_test'
        New-Item -ItemType Directory -Force -Path $code | Out-Null
        Copy-Item (Join-Path $testDir 'p2d_folders_test.lua') (Join-Path $code 'p2d_folders_test.lua') -Force
    }
    $env:VERDANDI_COMPANION_TEST_SCRIPT = $fscript
    # 1) a machine without the standalone's audio folder: the plug-in's shared library, two instances, tape apart
    $base = New-Base 'p2d-folders'
    $idA = 'f8b73f31'; $idB = 'f8b73f32'
    $shared = Join-Path $base 'companion\shared\audio'
    Put-Folders-Script (Join-Path $base "companion\id-$idA\home")
    Put-Folders-Script (Join-Path $base "companion\id-$idB\home")
    $null = Run-Session $base $idA 'one' 75 '-' (Join-Path $env:RUNNER_TEMP 'p2d-folders-one.bin')
    New-Item -ItemType Directory -Force -Path $shared | Out-Null
    Set-Content -Path (Join-Path $shared 'library-sample.txt') -Value 'a sample of the shared library' -Encoding ascii   # (the owner copies samples here: both instances must see it)
    # the window's PIN as a project had it (the companion writes this file from the project's snapshot; here it is put in place by hand): the window is pinned when it opens, and the snapshot made in this session keeps it
    Set-Content -Path (Join-Path $base "companion\id-$idA\home\project-window.txt") -Value 'pin=1' -Encoding ascii
    $stOne2 = Join-Path $env:RUNNER_TEMP 'p2d-folders-one2.bin'
    $null = Run-Session $base $idA 'one-again' 75 '-' $stOne2
    $null = Run-Session $base $idB 'two' 75 '-' (Join-Path $env:RUNNER_TEMP 'p2d-folders-two.bin')
    $nlA = Slurp (Join-Path $env:RUNNER_TEMP 'p2d-folders-one-again-norns.log'); $nlB = Slurp (Join-Path $env:RUNNER_TEMP 'p2d-folders-two-norns.log')
    $outA = Slurp (Join-Path $env:RUNNER_TEMP 'p2d-folders-one-again-norns-out.log'); $outB = Slurp (Join-Path $env:RUNNER_TEMP 'p2d-folders-two-norns-out.log')
    Write-Host '--- the folders of the two instances (norns.log)'
    foreach ($t in @($nlA, $nlB)) { ($t -split "`n") | Where-Object { $_ -match 'samples:|tape:' } | ForEach-Object { Write-Host "  $($_.TrimEnd())" } }
    if ($nlA -notmatch 'window: always on top \(PIN\) is on, as the project had it') { $bad += '1: the window was not pinned although the project had PIN on (norns.log has no "always on top (PIN) is on, as the project had it")' }
    if ($nlB -match 'always on top \(PIN\) is on') { $bad += '1: the other instance, whose project had no PIN, was pinned' }
    $st = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes($stOne2))
    if ($st -notmatch 'project-window\.txt\n?pin=1' -and $st -notmatch '@@ 6 project-window\.txt\s+pin=1') { $bad += '1: the project state made in that session does not carry the PIN (project-window.txt pin=1)' }
    foreach ($pair in @(@($idA, $outA), @($idB, $outB))) {
        $i = $pair[0]; $o = $pair[1]
        $audio = Join-Path $base "companion\id-$i\home\dust\audio"
        $tape = Join-Path $base "companion\id-$i\home\dust\tape"
        $item = Get-Item $audio -Force -ErrorAction SilentlyContinue
        if (-not $item -or $item.LinkType -ne 'Junction') { $bad += "1: id-${i}: dust\audio is not a link to the shared library" }
        elseif (($item.Target | Select-Object -First 1) -ne $shared) { $bad += "1: id-${i}: dust\audio leads to $($item.Target), not to $shared" }
        if (-not (Test-Path $tape) -or (Get-Item $tape -Force).LinkType) { $bad += "1: id-${i}: no own tape folder (dust\tape)" }
        if ($o -notmatch "P2D FOLDERS tape=/home/we/dust/tape/") { $bad += "1: id-${i}: norns' tape folder is not /home/we/dust/tape/ (_path.tape)" }
        if ($o -notmatch 'P2D FOLDERS library-sample=yes') { $bad += "1: id-${i}: the sample of the shared library is not seen from the instance" }
        $mine = Get-ChildItem $tape -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }
        if ($mine -notcontains "tape-of-$i.txt") { $bad += "1: id-${i}: its tape file is not in its own tape folder (found: $($mine -join ', '))" }
        $other = if ($i -eq $idA) { $idB } else { $idA }
        if ($mine -contains "tape-of-$other.txt") { $bad += "1: id-${i}: it holds the tape file of the other instance" }
    }
    $inLib = Get-ChildItem $shared -Recurse -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }
    Write-Host "shared library holds: $($inLib -join ', ')"
    if ($inLib -notcontains "sample-from-$idA.txt" -or $inLib -notcontains "sample-from-$idB.txt") { $bad += '1: a file written into dust\audio by one instance is not in the shared library (both instances should write into the same library)' }
    if ($inLib | Where-Object { $_ -like 'tape-of-*' }) { $bad += '1: tape files are in the shared library' }
    # 2) a machine WITH the standalone's audio folder: it is the library, as before
    $base2 = New-Base 'p2d-folders-sa'
    $sa = Join-Path $base2 'dust\audio'
    New-Item -ItemType Directory -Force -Path $sa | Out-Null
    Set-Content -Path (Join-Path $sa 'library-sample.txt') -Value 'a sample of the standalone' -Encoding ascii
    $idC = 'f8b73f33'
    Put-Folders-Script (Join-Path $base2 "companion\id-$idC\home")
    $null = Run-Session $base2 $idC 'standalone' 75 '-' (Join-Path $env:RUNNER_TEMP 'p2d-folders-sa.bin')
    $outC = Slurp (Join-Path $env:RUNNER_TEMP 'p2d-folders-standalone-norns-out.log')
    $item = Get-Item (Join-Path $base2 "companion\id-$idC\home\dust\audio") -Force -ErrorAction SilentlyContinue
    if (-not $item -or $item.LinkType -ne 'Junction' -or (($item.Target | Select-Object -First 1) -ne $sa)) { $bad += "2: dust\audio of the instance is not a link to the standalone's audio folder ($sa): $($item.Target)" }
    if ($outC -notmatch 'P2D FOLDERS library-sample=yes') { $bad += "2: the standalone's sample is not seen from the instance" }
    if (-not (Test-Path (Join-Path $base2 "companion\id-$idC\home\dust\tape\tape-of-$idC.txt"))) { $bad += '2: the tape file is not in the instance own tape folder' }
    if (Test-Path (Join-Path $sa 'tape')) { $bad += "2: a tape folder was made inside the standalone's audio folder" }
    if (Test-Path (Join-Path $sa "tape-of-$idC.txt")) { $bad += "2: the tape file went into the standalone's audio folder" }
    # 3) an instance folder from an earlier build: its own real audio folder with files is kept, nothing is deleted
    $base3 = New-Base 'p2d-folders-old'
    $idD = 'f8b73f34'
    $oldHome = Join-Path $base3 "companion\id-$idD\home"
    Put-Folders-Script $oldHome
    New-Item -ItemType Directory -Force -Path (Join-Path $oldHome 'dust\audio\tape') | Out-Null
    Set-Content -Path (Join-Path $oldHome 'dust\audio\tape\old-recording.txt') -Value 'a recording of an earlier build' -Encoding ascii
    Set-Content -Path (Join-Path $oldHome 'dust\audio\old-sample.txt') -Value 'a sample of an earlier build' -Encoding ascii
    $null = Run-Session $base3 $idD 'old' 75 '-' (Join-Path $env:RUNNER_TEMP 'p2d-folders-old.bin')
    $nlD = Slurp (Join-Path $env:RUNNER_TEMP 'p2d-folders-old-norns.log')
    $itemD = Get-Item (Join-Path $oldHome 'dust\audio') -Force
    if ($itemD.LinkType) { $bad += '3: the old real audio folder was replaced by a link' }
    foreach ($f in 'dust\audio\old-sample.txt', 'dust\audio\tape\old-recording.txt') { if (-not (Test-Path (Join-Path $oldHome $f))) { $bad += "3: $f is gone (nothing may be deleted)" } }
    if ($nlD -notmatch 'samples: this instance.s dust.audio is a real folder with files in it') { $bad += '3: norns.log does not say that the old audio folder was kept' }
    if (-not (Test-Path (Join-Path $oldHome "dust\tape\tape-of-$idD.txt"))) { $bad += '3: the tape file is not in the instance own tape folder' }
    Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
}
Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)" }
if ($left.Count -gt 0) { $bad += 'programs of the companion are still running after the plug-in ended' }
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ("p2d chain ($Mode $Which): " + ($bad -join '; ')) }
Write-Host "p2d chain passed ($Mode $Which)"
exit 0
