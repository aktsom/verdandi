# Plugin stage P2f, the REAL norns-companion.exe on the CI runner (a fresh profile: no standalone has run here). Two modes:
#   keys   a real norns of the plug-in: the keys of the standalone's mapping (1 2 3, enter, space, esc, backspace, Q W A S Z X, the arrows, Shift) are sent through keyboard.process, the function the window code calls for a key; and the
#          size and place of the windows (main-window.conf, grid-window.conf) travel with the project into a FRESH working folder
#            A  author  the probe script (plugin/tests/p2f_probe.lua) sends the keys and writes the window files; the project is saved
#            B  reopen  the working folders are removed (another computer); the window files must be back in the new working folder, as the project had them
#   warn   several instances at the same time (each one a plug-in test host with its own real companion): the same script twice (the warning is shown on the norns screen and logged, both run), another script (no warning), the first
#          instance has ended (no warning), a crashed instance (the registry is free), and a saved project with the same script in two instances
# What this does not prove: Ableton, real grids, the owner's own scripts, a real keyboard and a real window (the key events are sent to norns' own key function), a monitor that is gone.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [ValidateSet('keys', 'warn')][string]$Mode = 'keys')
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
function New-Base($name) {
    $b = Join-Path $env:RUNNER_TEMP ("p2f-" + $name)
    & cmd.exe /c "rmdir /s /q `"$b`" 2>nul" | Out-Null
    New-Item -ItemType Directory -Force -Path $b | Out-Null
    return $b
}
function Inst-Dir($base, $id) {   # the working folder that the instance with this id used last (last-used.txt says which)
    $d = Join-Path $base 'companion\instances'
    if (-not (Test-Path $d)) { return $null }
    $f = Get-ChildItem $d -Directory | Where-Object { (Test-Path (Join-Path $_.FullName 'last-used.txt')) -and ((Slurp (Join-Path $_.FullName 'last-used.txt')) -match "id=$id") } | Select-Object -First 1 -ExpandProperty FullName
    return $f
}
function Wait-Pool-Free($base) {
    for ($i = 0; $i -lt 60; $i++) {
        $busy = 0
        foreach ($d in (Get-ChildItem (Join-Path $base 'companion\instances') -Directory -ErrorAction SilentlyContinue)) {
            try { $f = [IO.File]::Open((Join-Path $d.FullName '.lock'), 'OpenOrCreate', 'ReadWrite', 'None'); $f.Close() } catch { $busy++ }
        }
        if ($busy -eq 0) { return }
        Start-Sleep -Milliseconds 500
    }
}
# one plug-in test host with its own real companion, started in the background. The environment is read when the program starts: set it, start, and the next one may change it.
$script:hostNo = 0
function Start-Host($base, $id, $script, $seconds, $stIn, $stOut, $tag) {
    $script:hostNo++
    $env:VERDANDI_P2F_INSTANCE_NO = "$($script:hostNo)"   # (the test host is one program per plug-in: the number of the plug-in in its program decides the ports, so every host gets its own number, as two plug-ins in one Live do)
    $env:VERDANDI_HOME = $base
    $env:VERDANDI_P2C_ID = $id
    $env:VERDANDI_P2D_ID = $id
    if ($script) { $env:VERDANDI_COMPANION_TEST_SCRIPT = $script } else { Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue }
    $log = Join-Path $env:RUNNER_TEMP "p2f-$tag-plugin.log"
    Remove-Item $log -ErrorAction SilentlyContinue
    $q = { param($x) '"' + $x + '"' }
    $args2 = @((& $q $mod), '6', '1', (& $q $log), (& $q $runtime), 'p2c', 'session', "$seconds", (& $q $stIn), (& $q $stOut))
    $p = Start-Process -FilePath $TestHost -ArgumentList $args2 -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $env:RUNNER_TEMP "p2f-$tag-host.out") -RedirectStandardError (Join-Path $env:RUNNER_TEMP "p2f-$tag-host.err")
    Remove-Item Env:VERDANDI_P2C_ID, Env:VERDANDI_P2D_ID, Env:VERDANDI_COMPANION_TEST_SCRIPT, Env:VERDANDI_P2F_INSTANCE_NO -ErrorAction SilentlyContinue
    return @{ proc = $p; id = $id; tag = $tag; base = $base }
}
function Host-Out($h) { $d = Inst-Dir $h.base $h.id; if ($d) { return (Slurp (Join-Path $d 'logs\norns-out.log')) } else { return '' } }
function Host-Log($h) { $d = Inst-Dir $h.base $h.id; if ($d) { return (Slurp (Join-Path $d 'logs\norns.log')) } else { return '' } }
function Wait-Out($h, $pattern, $secs) {
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $secs) {
        if ((Host-Out $h) -match $pattern) { return $true }
        if ($h.proc.HasExited -and -not ((Host-Out $h) -match $pattern)) { Start-Sleep -Seconds 1; if ((Host-Out $h) -match $pattern) { return $true }; return $false }
        Start-Sleep -Seconds 1
    }
    return $false
}
function Keep($h) {   # the logs of an instance, copied aside before the folder is lent to the next one
    $d = Inst-Dir $h.base $h.id
    if ($d) { foreach ($f in 'norns.log', 'norns-out.log') { $s = Join-Path $d "logs\$f"; if (Test-Path $s) { Copy-Item $s (Join-Path $env:RUNNER_TEMP "p2f-$($h.tag)-$f") -Force -ErrorAction SilentlyContinue } } }
}
function Stop-Host($h) {   # a crash: the program of the instance and its host are ended at once
    if (-not $h.proc.HasExited) { Stop-Process -Id $h.proc.Id -Force -ErrorAction SilentlyContinue }
    Get-CimInstance Win32_Process -Filter "Name='norns-companion.exe'" -ErrorAction SilentlyContinue | Where-Object { $_.CommandLine -match $h.id } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
}
function Dump-Host($h, $why) {   # what a host that did not do its job shows
    Write-Host "--- diagnosis of host $($h.tag) ($why): exited=$($h.proc.HasExited); working folder: $(Inst-Dir $h.base $h.id)"
    $o = Host-Out $h; $l = Host-Log $h
    ($o -split "`n") | Select-Object -Last 12 | ForEach-Object { Write-Host "    out: $($_.TrimEnd())" }
    ($l -split "`n") | Select-Object -Last 12 | ForEach-Object { Write-Host "    log: $($_.TrimEnd())" }
    $pl = Slurp (Join-Path $env:RUNNER_TEMP "p2f-$($h.tag)-plugin.log")
    ($pl -split "`n") | Select-Object -Last 8 | ForEach-Object { Write-Host "    plug-in: $($_.TrimEnd())" }
}
function Put-Code($base, $files) {
    foreach ($f in $files.Keys) {
        $dir = Join-Path $base "companion\shared\code\$f"
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        Copy-Item (Join-Path $testDir $files[$f]) (Join-Path $dir "$f.lua") -Force
    }
}
function Script-Path($n) { "/home/we/dust/code/$n/$n.lua" }

if ($Mode -eq 'keys') {
    $base = New-Base 'keys'
    $id = 'f2f00001'
    Put-Code $base @{ p2f_probe = 'p2f_probe.lua' }
    $st = Join-Path $env:RUNNER_TEMP 'p2f-keys-state.bin'; $st2 = Join-Path $env:RUNNER_TEMP 'p2f-keys-state2.bin'
    Remove-Item $st, $st2 -ErrorAction SilentlyContinue
    $env:VERDANDI_P2F_PHASE = 'author'
    $a = Start-Host $base $id (Script-Path 'p2f_probe') 75 '-' $st 'keysA'
    $null = $a.proc.WaitForExit(240000)
    if (-not $a.proc.HasExited) { $a.proc.Kill(); $bad += 'A: the test host did not end' }
    Start-Sleep -Seconds 3
    $o = Host-Out $a
    Keep $a
    ($o -split "`n") | Where-Object { $_ -match 'P2F ' } | ForEach-Object { Write-Host "  A: $($_.TrimEnd())" }
    if ($o -notmatch 'P2F AUTHOR DONE') { $bad += 'A: the probe script did not finish' }
    if ($o -notmatch 'P2F KEYS hardware_keys=true') { $bad += 'A: the computer keyboard is not switched on as the norns keys in the plug-in (NORNS_HARDWARE_KEYS)' }
    if ($o -notmatch 'P2F KEYS ok=\d+ bad=0') { $bad += 'A: some keys of the standalone mapping did not do what they do in the standalone (see the KEYS BAD lines)' }
    $m = [regex]::Match($o, 'P2F KEYS ok=(\d+)'); if (-not $m.Success -or [int]$m.Groups[1].Value -lt 25) { $bad += 'A: fewer than 25 keys were checked' }
    if (-not (Test-Path $st)) { $bad += 'A: the project state was not saved' }
    $env:VERDANDI_P2F_PHASE = 'check'
    & cmd.exe /c "rmdir /s /q `"$(Join-Path $base 'companion\instances')`"" | Out-Null   # another computer: the working folder is gone
    Wait-Pool-Free $base
    $b = Start-Host $base $id $null 60 $st $st2 'keysB'
    $null = $b.proc.WaitForExit(240000)
    if (-not $b.proc.HasExited) { $b.proc.Kill(); $bad += 'B: the test host did not end' }
    Start-Sleep -Seconds 3
    $o2 = Host-Out $b
    Keep $b
    ($o2 -split "`n") | Where-Object { $_ -match 'P2F ' } | ForEach-Object { Write-Host "  B: $($_.TrimEnd())" }
    $d = Inst-Dir $base $id
    $mw = if ($d) { Slurp (Join-Path $d 'home\main-window.conf') } else { '' }
    $gw = if ($d) { Slurp (Join-Path $d 'home\grid-window.conf') } else { '' }
    Write-Host "  B: main-window.conf in the new working folder: $($mw -replace '\s+', '|')   grid-window.conf: $($gw -replace '\s+', '|')"
    # (the files in the folder are only shown: a window of the headless run may rewrite them after the start; what the script saw at its start is the proof)
    if ($o2 -notmatch 'P2F WINDOW grid line x=7') { $bad += 'B: the place of the grid window did not come back' }
    if ($o2 -notmatch 'P2F WINDOW main line w=700' -or $o2 -notmatch 'P2F WINDOW main line h=420' -or $o2 -notmatch 'P2F WINDOW main line x=40') { $bad += 'B: the size and place of the norns window did not come back in a fresh working folder' }
    if ($o2 -notmatch 'P2F WINDOW main=[^\r\n]*x=40') { $bad += 'B: the script (norns) does not see the window file in its home' }
    Remove-Item Env:VERDANDI_P2F_PHASE -ErrorAction SilentlyContinue
}
else {
    $base = New-Base 'warn'
    Put-Code $base @{ p2f_warn_a = 'p2f_warn.lua'; p2f_warn_b = 'p2f_warn.lua' }
    $sa = Script-Path 'p2f_warn_a'; $sb = Script-Path 'p2f_warn_b'
    $stA = Join-Path $env:RUNNER_TEMP 'p2f-warn-A.bin'
    Remove-Item $stA -ErrorAction SilentlyContinue
    $runDir = Join-Path $base 'companion\running'
    function Run-Files($n) { @(Get-ChildItem $runDir -Filter "$n`__*.run" -ErrorAction SilentlyContinue).Count }
    # ---- 1: the same script twice
    $A = Start-Host $base 'f2f0000a' $sa 400 '-' $stA 'A'
    if (-not (Wait-Out $A 'P2F WARN init p2f_warn_a' 150)) { $bad += '1: the first instance did not start the script' }
    $B = Start-Host $base 'f2f0000b' $sa 200 '-' '-' 'B'
    if (-not (Wait-Out $B 'P2F WARN DONE p2f_warn_a' 200)) { $bad += '1: the second instance did not finish (script did not run)'; Dump-Host $B 'second instance'; Dump-Host $A 'first instance' }
    $reg1 = Run-Files 'p2f_warn_a'
    Write-Host "1: registry files of p2f_warn_a while two instances run it: $reg1"
    if ($reg1 -ne 2) { $bad += "1: $reg1 registry files for the script, not 2" }
    $oB = Host-Out $B; $lB = Host-Log $B; $lA = Host-Log $A
    ($lB -split "`n") | Where-Object { $_ -match 'WARNING|already running' } | ForEach-Object { Write-Host "  B log: $($_.TrimEnd())" }
    if ($lB -notmatch 'already running in 1 other') { $bad += '1: the second instance did not log the warning' }
    if ($oB -notmatch 'P2F WARN DONE p2f_warn_a banner-seen=true') { $bad += '1: the warning was not shown on the norns screen of the second instance (banner)' }
    if ($oB -notmatch 'P2F WARN init p2f_warn_a') { $bad += '1: the script did not run in the second instance' }
    if ($lA -match 'already running in') { $bad += '1: the FIRST instance was warned about itself' }
    if ((Host-Out $A) -match 'banner-seen=true') { $bad += '1: the first instance showed the banner' }
    Keep $B
    # ---- 2: another script: no warning
    $C = Start-Host $base 'f2f0000c' $sb 120 '-' '-' 'C'
    if (-not (Wait-Out $C 'P2F WARN DONE p2f_warn_b' 200)) { $bad += '2: the third instance did not finish' }
    if ((Host-Log $C) -match 'already running in') { $bad += '2: a different script was reported as running elsewhere' }
    if ((Host-Out $C) -match 'banner-seen=true') { $bad += '2: a banner for a different script' }
    Keep $C
    $null = $B.proc.WaitForExit(120000); $null = $C.proc.WaitForExit(120000)
    # ---- 3: the first instance ends: no warning for the next one
    $null = $A.proc.WaitForExit(420000)
    if (-not $A.proc.HasExited) { $A.proc.Kill(); $bad += '3: the first instance did not end' }
    Start-Sleep -Seconds 3
    Keep $A
    Write-Host "3: registry files of p2f_warn_a after the first instance ended: $(Run-Files 'p2f_warn_a')"
    if ((Run-Files 'p2f_warn_a') -ne 0) { $bad += '3: a registry file is left after every instance ended' }
    Wait-Pool-Free $base
    $D = Start-Host $base 'f2f0000d' $sa 200 '-' '-' 'D'
    if (-not (Wait-Out $D 'P2F WARN DONE p2f_warn_a' 200)) { $bad += '3: the fourth instance did not finish' }
    if ((Host-Log $D) -match 'already running in') { $bad += '3: the script was reported as running elsewhere after the other instance had ended' }
    Keep $D
    # ---- 4: a crashed instance: the registry is free
    $E = Start-Host $base 'f2f0000e' $sa 300 '-' '-' 'E'
    if (-not (Wait-Out $E 'P2F WARN init p2f_warn_a' 200)) { $bad += '4: the instance to crash did not start the script' }
    Write-Host "4: registry files before the crash: $(Run-Files 'p2f_warn_a') (D and E)"
    Stop-Host $E
    Stop-Host $D
    Start-Sleep -Seconds 3
    $reg4 = Run-Files 'p2f_warn_a'
    Write-Host "4: registry files after both programs were killed: $reg4"
    if ($reg4 -ne 0) { $bad += "4: $reg4 registry file(s) left after the programs were killed" }
    Wait-Pool-Free $base
    $F = Start-Host $base 'f2f0000f' $sa 200 '-' '-' 'F'
    if (-not (Wait-Out $F 'P2F WARN DONE p2f_warn_a' 200)) { $bad += '4: the instance after the crash did not finish' }
    if ((Host-Log $F) -match 'already running in') { $bad += '4: a crashed instance still counted as running the script' }
    Keep $F
    $null = $F.proc.WaitForExit(240000)
    # ---- 5: a saved project with the same script in two instances (the state of A has the script)
    Wait-Pool-Free $base
    if (-not (Test-Path $stA)) { $bad += '5: the state of the first instance was not saved' }
    $t5 = Get-Date
    $G = Start-Host $base 'f2f00010' $null 160 $stA '-' 'G'
    Start-Sleep -Seconds 20
    $H = Start-Host $base 'f2f00011' $null 160 $stA '-' 'H'   # (both carry the id of the saved project: the second one gets a new id, as a duplicated track does, so the folders are found by what they logged)
    $found = @()
    for ($i = 0; $i -lt 150 -and $found.Count -lt 2; $i++) {
        Start-Sleep -Seconds 2
        $found = @()
        foreach ($dd in (Get-ChildItem (Join-Path $base 'companion\instances') -Directory -ErrorAction SilentlyContinue)) {
            $of = Join-Path $dd.FullName 'logs\norns-out.log'
            if ((Test-Path $of) -and ((Get-Item $of).LastWriteTime -gt $t5) -and ((Slurp $of) -match 'P2F WARN DONE p2f_warn_a')) { $found += $dd.FullName }
        }
    }
    Write-Host "5: instances of the reopened project that ran the script to its end: $($found.Count)"
    if ($found.Count -ne 2) { $bad += "5: the script ran to its end in $($found.Count) instance(s) of the reopened project, not 2" }
    $warned = 0; $banner = 0
    foreach ($dd in $found) {
        $lg = Slurp (Join-Path $dd 'logs\norns.log'); $ou = Slurp (Join-Path $dd 'logs\norns-out.log')
        if ($lg -match 'already running in') { $warned++ }
        if ($ou -match 'banner-seen=true') { $banner++ }
        foreach ($f in 'norns.log', 'norns-out.log') { Copy-Item (Join-Path $dd "logs\$f") (Join-Path $env:RUNNER_TEMP "p2f-GH-$(Split-Path $dd -Leaf)-$f") -Force -ErrorAction SilentlyContinue }
    }
    Write-Host "5: two instances of a reopened project with the same script: $warned warned, $banner with the banner on the screen"
    if ($warned -lt 1) { $bad += '5: neither instance of the reopened project was warned' }
    if ($banner -lt 1) { $bad += '5: no banner on the screen of either instance of the reopened project' }
    if ($warned -eq 2) { Write-Host '   (both were warned: they started at the same moment and each saw the other)' }
    $null = $G.proc.WaitForExit(240000); $null = $H.proc.WaitForExit(240000)
    $left = @(Get-ChildItem $runDir -Filter '*.run' -ErrorAction SilentlyContinue)
    if ($left.Count -gt 0) { $bad += "$($left.Count) registry file(s) left at the end" }
}
Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)"; Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
if ($left.Count -gt 0 -and $Mode -eq 'keys') { $bad += 'programs of the companion are still running after the test' }
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ("p2f chain ($Mode): " + ($bad -join '; ')) }
Write-Host "p2f chain passed ($Mode)"
exit 0
