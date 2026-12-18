# Plugin stage P2e, the REAL norns-companion.exe on the CI runner (a fresh profile: no standalone has run here). Two modes:
#   pool      the working-folder pool and the layout, with the real companion started in its pool-only test mode (VERDANDI_P2E_POOL_ONLY: it takes a working folder, makes the links and ends: no norns, so 50 starts take a minute)
#               1  50 instances one after the other: ONE working folder (norns 01), reused
#               2  12 at once: 12 folders (norns 01 .. norns 12); then 5 at once: still 12, the lowest five are used
#               3  a crash: three at once, the one in norns 02 is killed: the next start takes norns 02, the count stays
#               4  a machine with a standalone: the standalone's files are not changed and not added to; code and samples lead to it, data and tape to the shared folders; data is ONE folder for two instances
#               5  migration: folders of the earlier layout (id-..., instance-N) with files in them go into old; nothing is lost; script data is copied into the shared data where the name was free and never over a file that is there
#   session   two sessions (two instance ids) of a REAL norns one after the other with the plug-in test host: shared data and tape, a pset written through the real ParamSet:write, the system's own files are in the working folder
# What this does not prove: Ableton, real grids, the owner's own scripts, an antivirus program, instances that run at the same moment in a real norns (the writes are tested with two processes in comp_share_test).
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [ValidateSet('pool', 'session')][string]$Mode = 'pool')
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
$exe = Join-Path $runtime 'norns-companion.exe'
if (-not (Test-Path $exe)) { Fail "no runtime in $Pkg" }
$realHome = Join-Path $env:USERPROFILE 'Verdandi'
if (Test-Path (Join-Path $realHome 'extensions')) { Fail 'a standalone has run on this machine: not a fresh profile' }
$bad = @()
function Slurp($p) { if (Test-Path $p) { Get-Content $p -Raw } else { '' } }
function New-Base($name) {
    $b = Join-Path $env:RUNNER_TEMP ("p2e-" + $name)
    & cmd.exe /c "rmdir /s /q `"$b`" 2>nul" | Out-Null
    New-Item -ItemType Directory -Force -Path $b | Out-Null
    return $b
}
function Pool-Dirs($base) { @(Get-ChildItem (Join-Path $base 'companion\instances') -Directory -ErrorAction SilentlyContinue | Sort-Object Name) }
function Link-Target($p) { $i = Get-Item $p -Force -ErrorAction SilentlyContinue; if ($i -and $i.LinkType) { return ($i.Target | Select-Object -First 1) } else { return $null } }
function Hash-Tree($root) {   # name -> hash of every file below root (links are not entered)
    $h = @{}
    if (Test-Path $root) { Get-ChildItem $root -Recurse -File -Force -ErrorAction SilentlyContinue | ForEach-Object { $h[$_.FullName.Substring($root.Length)] = (Get-FileHash $_.FullName -Algorithm SHA256).Hash } }
    return $h
}
# starts the real companion in its pool-only mode; hold = seconds it keeps the folder
function Start-Pool($base, $id, $hold) {
    $env:VERDANDI_HOME = $base
    $env:VERDANDI_P2E_POOL_ONLY = "$hold"
    $p = Start-Process -FilePath $exe -ArgumentList @('--companion', 'p2e-none', '--id', $id, '--instance', '1') -PassThru -WindowStyle Hidden -WorkingDirectory $runtime
    Remove-Item Env:VERDANDI_P2E_POOL_ONLY -ErrorAction SilentlyContinue
    return $p
}
function Wait-Folder($base, $id, $secs) {   # the folder that the instance with this id holds (last-used.txt names the id)
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $secs) {
        foreach ($d in (Pool-Dirs $base)) {
            $lu = Join-Path $d.FullName 'last-used.txt'
            if ((Test-Path $lu) -and ((Get-Content $lu -Raw) -match "id=$id")) { return $d.FullName }
        }
        Start-Sleep -Milliseconds 200
    }
    return $null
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
function Id-Of($n) { '{0:x8}' -f (0xe2e00000 + $n) }

if ($Mode -eq 'pool') {
    $env:VERDANDI_COMPANION_DIR = $runtime
    # ---- 1: 50 in a row
    $base = New-Base 'pool'
    for ($i = 1; $i -le 50; $i++) {
        $p = Start-Pool $base (Id-Of $i) 1
        if (-not $p.WaitForExit(60000)) { $p.Kill(); $bad += "1: instance $i did not end"; }
    }
    $d1 = Pool-Dirs $base
    Write-Host "1: after 50 instances one after the other: $($d1.Count) working folder(s): $(($d1 | ForEach-Object { $_.Name }) -join ', ')"
    if ($d1.Count -ne 1 -or $d1[0].Name -ne 'norns 01') { $bad += "1: 50 instances in a row made $($d1.Count) folders, not exactly norns 01" }
    $lu = Slurp (Join-Path $d1[0].FullName 'last-used.txt')
    if ($lu -notmatch ("id=" + (Id-Of 50))) { $bad += '1: last-used.txt does not name the last instance' }
    if (-not (Test-Path (Join-Path $d1[0].FullName 'home\system'))) { $bad += '1: no home\system in the working folder' }
    # ---- 2: 12 at once, then 5 at once
    $ps = @(); for ($i = 1; $i -le 12; $i++) { $ps += Start-Pool $base (Id-Of (100 + $i)) 25 }
    $folders = @(); for ($i = 1; $i -le 12; $i++) { $folders += (Wait-Folder $base (Id-Of (100 + $i)) 40) }
    $d2 = Pool-Dirs $base
    Write-Host "2: 12 at once: $($d2.Count) working folder(s): $(($d2 | ForEach-Object { $_.Name }) -join ', ')"
    if ($d2.Count -ne 12) { $bad += "2: 12 instances at once made $($d2.Count) folders, not 12" }
    if (($folders | Where-Object { $_ } | Select-Object -Unique).Count -ne 12) { $bad += '2: the 12 instances did not hold 12 different folders' }
    foreach ($p in $ps) { if (-not $p.WaitForExit(90000)) { $p.Kill(); $bad += '2: an instance did not end' } }
    $ps = @(); for ($i = 1; $i -le 5; $i++) { $ps += Start-Pool $base (Id-Of (200 + $i)) 10 }
    $f5 = @(); for ($i = 1; $i -le 5; $i++) { $f5 += (Split-Path (Wait-Folder $base (Id-Of (200 + $i)) 40) -Leaf) }
    foreach ($p in $ps) { $null = $p.WaitForExit(60000) }
    $d3 = Pool-Dirs $base
    Write-Host "2: then 5 at once: $($d3.Count) folder(s) in all, they took: $(($f5 | Sort-Object) -join ', ')"
    if ($d3.Count -ne 12) { $bad += "2: after 5 more at once there are $($d3.Count) folders, not 12 (the folders were not reused)" }
    if ((($f5 | Sort-Object) -join ',') -ne 'norns 01,norns 02,norns 03,norns 04,norns 05') { $bad += "2: the 5 instances took $($f5 -join ', '), not the lowest five" }
    # ---- 3: a crash frees the folder
    $ps = @(); for ($i = 1; $i -le 3; $i++) { $ps += Start-Pool $base (Id-Of (300 + $i)) 60 }
    $f3 = @(); for ($i = 1; $i -le 3; $i++) { $f3 += (Split-Path (Wait-Folder $base (Id-Of (300 + $i)) 40) -Leaf) }
    Write-Host "3: three at once hold: $($f3 -join ', ')"
    $victim = [array]::IndexOf($f3, 'norns 02')
    if ($victim -lt 0) { $bad += '3: nobody holds norns 02' }
    else {
        Stop-Process -Id $ps[$victim].Id -Force   # a crash: nothing is given back by the program
        $null = $ps[$victim].WaitForExit(10000)
        $pn = Start-Pool $base (Id-Of 399) 10
        $fn = Wait-Folder $base (Id-Of 399) 40
        Write-Host "3: after the kill the next instance took: $(Split-Path $fn -Leaf)"
        if ((Split-Path $fn -Leaf) -ne 'norns 02') { $bad += "3: the folder of the killed instance was not reused (the new one took $(Split-Path $fn -Leaf))" }
        if ((Pool-Dirs $base).Count -ne 12) { $bad += '3: the number of folders changed' }
        $null = $pn.WaitForExit(30000)
    }
    foreach ($p in $ps) { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force } }
    # ---- the layout of two folders: data and tape lead to the shared folders; a file written through one is seen through the other
    $a = Join-Path $base 'companion\instances\norns 01\home\dust'; $b = Join-Path $base 'companion\instances\norns 02\home\dust'
    $sd = Join-Path $base 'companion\data'; $st = Join-Path $base 'companion\tape'
    foreach ($x in @(@('data', $sd), @('tape', $st))) {
        foreach ($h in @($a, $b)) { if ((Link-Target (Join-Path $h $x[0])) -ne $x[1]) { $bad += "layout: $(Join-Path $h $x[0]) does not lead to $($x[1]): $(Link-Target (Join-Path $h $x[0]))" } }
    }
    Set-Content -Path (Join-Path $a 'data\shared-probe.txt') -Value 'written through norns 01' -Encoding ascii
    if (-not (Test-Path (Join-Path $b 'data\shared-probe.txt'))) { $bad += 'layout: a file written into dust\data of norns 01 is not seen in norns 02' }
    if (-not (Test-Path (Join-Path $sd 'shared-probe.txt'))) { $bad += 'layout: the file is not in companion\data' }
    if (-not (Test-Path (Join-Path $base 'companion\shared\audio')) -or -not (Link-Target (Join-Path $a 'audio'))) { $bad += 'layout: dust\audio does not lead to the plug-in shared library (no standalone)' }
    # ---- 4: a machine with a standalone: its files are not touched
    $base4 = New-Base 'standalone'
    $sa = Join-Path $base4 'dust'
    foreach ($d in 'code\mine', 'audio', 'data\mlre\sessions\02') { New-Item -ItemType Directory -Force -Path (Join-Path $sa $d) | Out-Null }
    Set-Content -Path (Join-Path $sa 'code\mine\mine.lua') -Value '-- the owner script' -Encoding ascii
    Set-Content -Path (Join-Path $sa 'audio\kick.wav') -Value 'kick' -Encoding ascii
    Set-Content -Path (Join-Path $sa 'data\mlre\mlre-01.pset') -Value 'the standalone pset' -Encoding ascii
    Set-Content -Path (Join-Path $sa 'data\system.state') -Value 'norns.state.script = "standalone"' -Encoding ascii
    Set-Content -Path (Join-Path $sa 'data\mlre\sessions\02\x_session.data') -Value 'session' -Encoding ascii
    $before = Hash-Tree $base4
    $sx = @(); for ($i = 1; $i -le 3; $i++) { $sx += Start-Pool $base4 (Id-Of (400 + $i)) 6 }
    foreach ($p in $sx) { $null = $p.WaitForExit(60000) }
    $after = Hash-Tree $sa
    $beforeSa = @{}; foreach ($k in $before.Keys) { if ($k -like '\dust\*') { $beforeSa[$k.Substring(5)] = $before[$k] } }
    $afterSa = @{}; foreach ($k in $after.Keys) { $afterSa[$k] = $after[$k] }
    foreach ($k in @($afterSa.Keys)) { if ($k -like '\code\verdandi plug-in test\*') { continue }   # (the plug-in puts its test script into the code folder it shows, as the builds before did)
        if (-not $beforeSa.ContainsKey($k)) { $bad += "4: a file was added to the standalone's dust: $k" } elseif ($beforeSa[$k] -ne $afterSa[$k]) { $bad += "4: a file of the standalone's dust was changed: $k" } }
    foreach ($k in @($beforeSa.Keys)) { if (-not $afterSa.ContainsKey($k)) { $bad += "4: a file of the standalone's dust is gone: $k" } }
    $dirs4 = @(Get-ChildItem $sa -Directory | ForEach-Object { $_.Name }) -join ','
    Write-Host "4: standalone's dust folders after 3 instances: $dirs4; files: $($afterSa.Count)"
    if ($dirs4 -ne 'audio,code,data') { $bad += "4: the standalone's dust has other folders now: $dirs4" }
    $h = Join-Path $base4 'companion\instances\norns 01\home\dust'
    if ((Link-Target (Join-Path $h 'code')) -ne (Join-Path $sa 'code')) { $bad += "4: dust\code does not lead to the standalone's code: $(Link-Target (Join-Path $h 'code'))" }
    if ((Link-Target (Join-Path $h 'audio')) -ne (Join-Path $sa 'audio')) { $bad += "4: dust\audio does not lead to the standalone's samples" }
    if ((Link-Target (Join-Path $h 'data')) -ne (Join-Path $base4 'companion\data')) { $bad += "4: dust\data does not lead to the plug-in's own data folder (it must never be the standalone's)" }
    if ((Link-Target (Join-Path $h 'tape')) -ne (Join-Path $base4 'companion\tape')) { $bad += "4: dust\tape does not lead to the plug-in's own tape folder" }
    if ((Slurp (Join-Path $sa 'data\system.state')) -notmatch 'standalone') { $bad += "4: the standalone's system.state was changed" }
    # ---- 5: migration
    $base5 = New-Base 'migrate'
    $c5 = Join-Path $base5 'companion'
    function Mk($p, $t) { New-Item -ItemType Directory -Force -Path (Split-Path $p) | Out-Null; Set-Content -Path $p -Value $t -Encoding ascii }
    Mk (Join-Path $c5 'id-aaaa0001\home\dust\data\mlre\mlre-01.pset') 'pset of the first instance'
    Mk (Join-Path $c5 'id-aaaa0001\home\dust\data\mlre\sessions\02\mlre_session.data') 'session of the first instance'
    Mk (Join-Path $c5 'id-aaaa0001\home\dust\data\system.state') 'norns.state.script = "mlre"'
    Mk (Join-Path $c5 'id-aaaa0001\home\dust\tape\0001.wav') 'tape of the first instance'
    Mk (Join-Path $c5 'id-aaaa0001\home\project-params.txt') '@script mlre'
    Mk (Join-Path $c5 'instance-3\home\dust\data\awake\awake-01.pset') 'awake pset of instance 3 (old)'
    Mk (Join-Path $c5 'instance-3\home\dust\data\mlre\mlre-01.pset') 'pset of instance 3 (another one)'
    Mk (Join-Path $c5 'data\awake\awake-01.pset') 'awake pset already in the shared data'
    Mk (Join-Path $c5 'old\something-older\file.txt') 'was in old before'
    $beforeAll = Hash-Tree $c5
    (Get-Item (Join-Path $c5 'id-aaaa0001')).LastWriteTime = (Get-Date).AddDays(-1)
    (Get-Item (Join-Path $c5 'instance-3')).LastWriteTime = (Get-Date).AddDays(-10)
    $p = Start-Pool $base5 (Id-Of 500) 3
    $null = $p.WaitForExit(90000)
    foreach ($n in 'id-aaaa0001', 'instance-3') { if (Test-Path (Join-Path $c5 $n)) { $bad += "5: $n is still beside the new folders (it was not moved into old)" } }
    $afterAll = Hash-Tree $c5
    foreach ($k in $beforeAll.Keys) {
        $nk = $k
        if ($k -match '^\\(id-aaaa0001|instance-3)\\') { $nk = '\old' + $k }
        if ($k -match '^\\data\\') { $nk = $k }
        if (-not $afterAll.ContainsKey($nk)) { $bad += "5: nothing may be lost: $k is not at $nk" }
        elseif ($afterAll[$nk] -ne $beforeAll[$k]) { $bad += "5: $k changed on the way to $nk" }
    }
    if ((Slurp (Join-Path $c5 'data\awake\awake-01.pset')) -notmatch 'already in the shared data') { $bad += '5: a pset that was already in the shared data was overwritten by an old one' }
    if ((Slurp (Join-Path $c5 'data\mlre\mlre-01.pset')) -notmatch 'first instance') { $bad += '5: the newest old folder did not win a name that is in two old folders' }
    if (-not (Test-Path (Join-Path $c5 'data\mlre\sessions\02\mlre_session.data'))) { $bad += '5: the mlre session of the old folder was not copied into the shared data' }
    if (Test-Path (Join-Path $c5 'data\system.state')) { $bad += "5: an old instance's system.state went into the shared data" }
    if (Test-Path (Join-Path $c5 'tape\0001.wav')) { $bad += '5: old tape was moved into the shared tape (it stays in old)' }
    Write-Host "5: migration: companion now holds: $((Get-ChildItem $c5 -Directory | ForEach-Object { $_.Name }) -join ', '); old holds: $((Get-ChildItem (Join-Path $c5 'old') -Directory | ForEach-Object { $_.Name }) -join ', ')"
}
else {
    $mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'
    $env:VERDANDI_COMPANION_DIR = $runtime
    $env:VERDANDI_COMPANION_HEADLESS = '1'
    $base = New-Base 'session'
    $code = Join-Path $base 'companion\shared\code\p2e_folders_test'
    New-Item -ItemType Directory -Force -Path $code | Out-Null
    Copy-Item (Join-Path $PSScriptRoot '..\tests\p2e_folders_test.lua') (Join-Path $code 'p2e_folders_test.lua') -Force
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/p2e_folders_test/p2e_folders_test.lua'
    $env:VERDANDI_HOME = $base
    $ids = @('e2e00a01', 'e2e00a02')
    foreach ($id in $ids) {
        $env:VERDANDI_P2C_ID = $id
        $env:VERDANDI_P2D_ID = $id
        Wait-Pool-Free $base
        $log = Join-Path $env:RUNNER_TEMP "p2e-session-$id-plugin.log"
        Write-Host "=== session of instance $id"
        & $TestHost $mod 6 1 $log $runtime p2c session 75 '-' (Join-Path $env:RUNNER_TEMP "p2e-session-$id.bin") | Out-Host
        if ($LASTEXITCODE -ne 0) { $bad += "session ${id}: the plug-in test host reported failures (exit $LASTEXITCODE)" }
        Start-Sleep -Seconds 3
        $lg = Join-Path $base 'companion\instances\norns 01\logs'
        List-Data $base $id
        (Slurp (Join-Path $env:RUNNER_TEMP "p2e-session-$id-norns.log")) -split "`n" | Where-Object { $_ -match 'working folder|previous tenant|snapshot:' } | ForEach-Object { Write-Host "    norns.log: $($_.TrimEnd())" }
        foreach ($f in 'norns.log', 'norns-out.log') { if (Test-Path (Join-Path $lg $f)) { Copy-Item (Join-Path $lg $f) (Join-Path $env:RUNNER_TEMP "p2e-session-$id-$f") -Force } }
    }
    $pool = Pool-Dirs $base
    Write-Host "working folders after two sessions one after the other: $(($pool | ForEach-Object { $_.Name }) -join ', ')"
    if ($pool.Count -gt 2) { $bad += "two sessions one after the other made $($pool.Count) working folders" }
    foreach ($id in $ids) {
        $o = Slurp (Join-Path $env:RUNNER_TEMP "p2e-session-$id-norns-out.log")
        ($o -split "`n") | Where-Object { $_ -match 'P2E FOLDERS|pset|data folder' } | ForEach-Object { Write-Host "  ${id}: $($_.TrimEnd())" }
        if ($o -notmatch 'P2E FOLDERS DONE') { $bad += "${id}: the test script did not finish" }
        if ($o -notmatch 'P2E FOLDERS system=/home/we/system/') { $bad += "${id}: _path.system is not the instance's own <home>/system/" }
        if ($o -notmatch 'P2E FOLDERS system.state-in-data=no') { $bad += "${id}: system.state is in the shared dust/data" }
        if ($o -notmatch 'P2E FOLDERS claim-replace-functions=true') { $bad += "${id}: the claim and replace functions are not there" }
        if ($id -eq $ids[0]) {
            if ($o -notmatch 'P2E FOLDERS tape names differ=false' -or $o -notmatch 'P2E FOLDERS tape plain=true,true') { $bad += "${id}: an instance that asks twice for its OWN recording name must get that name (as on norns)" }
        } else {
            if ($o -notmatch 'P2E FOLDERS tape names differ=true' -or $o -notmatch 'P2E FOLDERS tape plain=false,false') { $bad += "${id}: the name of ANOTHER instance's recording was given out (it must get dated names)" }
        }
        if ($o -notmatch 'P2E FOLDERS pset written=true') { $bad += "${id}: the pset was not written" }
        if ($o -notmatch 'P2E FOLDERS pset tmp left=false') { $bad += "${id}: a temporary pset file was left" }
    }
    if ((Link-Target (Join-Path $base 'companion\h\n01')) -ne (Join-Path $base 'companion\instances\norns 01\home')) { $bad += 'the blank-free home link companion\h\n01 does not lead to the working folder home' }
    if ((Slurp (Join-Path $env:RUNNER_TEMP 'p2e-session-e2e00a02-norns.log')) -notmatch 'norns home is [^\r\n]*companion\\h\\n01') { $bad += 'norns.log does not say that norns uses the blank-free home' }
    $sd = Join-Path $base 'companion\data'
    foreach ($id in $ids) { if (-not (Test-Path (Join-Path $sd "p2e-shared-$id.txt"))) { $bad += "the data file of $id is not in the shared data folder" } }
    if (-not (Test-Path (Join-Path $sd 'p2e_folders_test\p2e_folders_test-07.pset'))) { $bad += 'the pset is not in the shared data folder' }
    if ((Get-ChildItem (Join-Path $sd 'p2e_folders_test') -Filter '*.tmp' -ErrorAction SilentlyContinue)) { $bad += 'a .tmp file is in the script data' }
    if (Test-Path (Join-Path $sd 'system.state')) { $bad += 'system.state is in the shared data' }
    if (-not (Test-Path (Join-Path $base 'companion\instances\norns 01\home\system\system.state'))) { $bad += "no system.state in the instance's own working folder (norns 01\home\system)" }
    $tp = @(Get-ChildItem (Join-Path $base 'companion\tape') -Filter '*.wav' | ForEach-Object { $_.Name })
    Write-Host "tape folder: $($tp -join ', ')"
    if ($tp.Count -ne 3) { $bad += "the shared tape folder holds $($tp.Count) recording names, not 3 (the first instance 1, the second instance 2 dated ones)" }
    if ($tp -notcontains '0001.wav') { $bad += '0001.wav is missing' }
    if ((@($tp) | Select-Object -Unique).Count -ne $tp.Count) { $bad += 'a tape name appears twice' }
    foreach ($id in $ids) { if (-not (Test-Path (Join-Path $base "companion\tape\tape-of-$id.txt"))) { $bad += "the tape file of $id is not in the shared tape folder" } }
    Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT, Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID -ErrorAction SilentlyContinue
}
Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)" }
if ($left.Count -gt 0) { $bad += 'programs of the companion are still running after the test' }
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ("p2e chain ($Mode): " + ($bad -join '; ')) }
Write-Host "p2e chain passed ($Mode)"
exit 0
