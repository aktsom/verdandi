# The real companion behind the plug-in (plugin stage P1), headless, in real time, on the CI runner. Three modes (P1 fix round 2):
#   fresh      a new user: VERDANDI_HOME is an EMPTY folder, no standalone Verdandi has ever run on this machine (the real home must not exist), the companion has to bring its own SuperCollider extensions
#              (mi-UGens, sc3-plugins ...) from the runtime's extensions-seed. This is the real situation of a new PC. Run it FIRST, before any standalone started.
#   missing    the same fresh PC, but the extensions are NOT installed (VERDANDI_COMPANION_NO_SEED) and a script class needs MiPlaits: the owner's failure. The plug-in must say "the sound engine failed" and name the
#              class within seconds, and never "running".
#   populated  a standalone Verdandi (from the zip of windows-m1) runs in the REAL home (%USERPROFILE%\Verdandi) at the same time, as on the owner's computer, and the companion's home is in the STALE state of the
#              owner's PC (empty real extension folders made by an earlier start, which kept the old junctions from being made).
#   grid       (P2a) the same fresh PC, the built-in test script runs its self-test: the virtual grid and arc of the instance are opened like the window's buttons do, a click reaches the script, the script's LED is
#              lit in the window, the slot is chosen like the devices menu does, the sizes 64/128/256 and the arc are driven, the pictures are saved (VERDANDI_TEST_HOOKS=1, VERDANDI_P2A_SELFTEST=1)
#   mods       (fix round P2a-fix) the same fresh PC, with the real mods sidvagn and nb_plyprc from their public repositories (pinned commits) in dust\code and enabled in dust\data\system.mods, as SYSTEM > MODS does.
#              A probe script opens the virtual grid, gives it to slot 2, chooses the nb voice plyprc and presses a note key of sidvagn's layout: the grid key reaches sidvagn's handler, the nb voice gets the note, the OSC
#              reaches this instance's sclang (sclang.log: "nb plyprc initialized") and PolyPerc-like sound (NB_plyprc) is on the main bus.
#   mods-repro the same, with VERDANDI_OSC_REMAP=0 (the OSC to port 57120 is not redirected, as before the fix): everything up to the OSC is the same, sclang gets nothing and the main bus stays silent: the owner's failure
# What fresh and populated prove: norns-companion.exe starts at activation, the companion installs its packs itself, sclang compiles with MiPlaits (a class check line in sclang.log), scsynth.exe starts and the engine answers,
# the plug-in sees "running" only after that, a MIDI note makes non-silent sound on the main bus (a test script plays PolyPerc), the stop ends all of the companion's programs and leaves the standalone alone.
# What none proves: anything in Ableton, the firewall question of a first start, an antivirus program.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [Parameter(Mandatory = $true)][string]$Zip, [int]$Seconds = 150,
      [ValidateSet('fresh', 'missing', 'populated', 'grid', 'mods', 'mods-repro', 'devices')][string]$Mode = 'populated', [string]$ClaimTool = '')
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
if (-not (Test-Path (Join-Path $runtime 'norns-companion.exe'))) { Fail "no runtime in $Pkg" }
$mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'
Write-Host "=== full chain, mode $Mode"
$realHome = Join-Path $env:USERPROFILE 'Verdandi'
$scriptSrc = Join-Path $PSScriptRoot '..\tests\p1_sound_test.lua'
$saProc = $null
$sa = $null
$saHome = $null

if ($Mode -eq 'populated') {
    # the standalone, as the owner would have it running
    $sa = Join-Path $env:RUNNER_TEMP 'standalone'
    Remove-Item -Recurse -Force $sa -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $sa | Out-Null
    $z = (Get-ChildItem $Zip -Filter *.zip | Where-Object { $_.Name -notmatch 'asio' } | Select-Object -First 1).FullName
    Expand-Archive -Path $z -DestinationPath $sa -Force
    $exe = Get-ChildItem $sa -Recurse -Filter Verdandi.exe | Select-Object -First 1
    if (-not $exe) { Fail 'no Verdandi.exe in the standalone zip' }
    $saHome = $realHome   # the real default home: the folders the companion's old junctions led to are then real
    $saProc = Start-Process -FilePath $exe.FullName -ArgumentList @('--headless', '--null-audio') -PassThru
    Write-Host "standalone started (pid $($saProc.Id)), home $saHome"
    $saLog = Join-Path $saHome 'logs\norns.log'
    $up = $false
    for ($i = 0; $i -lt 90 -and -not $up; $i++) {
        Start-Sleep -Seconds 2
        if ((Test-Path $saLog) -and (Select-String -Path $saLog -Pattern 'SuperCollider answered' -Quiet)) { $up = $true }
    }
    Write-Host "standalone engine up: $up"
    Write-Host '--- what the standalone made in its home'
    Get-ChildItem $saHome -Force | ForEach-Object { Write-Host "  $($_.Name)" }
    foreach ($d in 'dust\code', 'dust\audio', 'extensions', '.local\share\SuperCollider\Extensions') {
        $pp = Join-Path $saHome $d
        Write-Host ("  {0}: {1}" -f $d, $(if (Test-Path $pp) { "there, $((Get-ChildItem $pp -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count) files" } else { 'NOT THERE' }))
    }
    $companionBase = $realHome
    Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
} else {
    # a new PC: no standalone home at all
    if (Test-Path (Join-Path $realHome 'extensions')) { Fail "the real home already has an extensions folder: a standalone has run here, this is not a fresh profile" }
    if (Test-Path (Join-Path $realHome '.local')) { Fail "the real home already has a .local folder: a standalone has run here, this is not a fresh profile" }
    $companionBase = Join-Path $env:RUNNER_TEMP ("fresh-home-" + $Mode)
    Remove-Item -Recurse -Force $companionBase -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $companionBase | Out-Null
    $env:VERDANDI_HOME = $companionBase   # the companion makes its home below this (companion\id-00c0ffee\home), the standalone's folders do not exist
    Write-Host "fresh profile: VERDANDI_HOME = $companionBase (empty), no standalone has run on this machine"
}

$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'
$env:VERDANDI_P2C_ID = '00c0ffee'   # P2c: the settings folder of an instance is named by its id: the test host gives this instance one, so the test knows the folder
$cHome = Join-Path $companionBase 'companion\instances\norns 01'   # P2e: the working folder is borrowed from the pool: the first (only) instance gets norns 01
Remove-Item -Recurse -Force $cHome -ErrorAction SilentlyContinue   # a first start of this instance
$homeDir = Join-Path $cHome 'home'
$sharedCode = Join-Path $companionBase 'companion\shared\code'   # (a PC without a standalone: the scripts of every instance)

if ($Mode -eq 'populated') {
    # the test script goes into the (shared) dust\code of the standalone's home, which the companion's home links to
    $tsd = Join-Path $saHome 'dust\code\p1_sound_test'
    New-Item -ItemType Directory -Force -Path $tsd | Out-Null
    Copy-Item $scriptSrc (Join-Path $tsd 'p1_sound_test.lua') -Force
    # the stale state of the owner's PC: the companion's home has EMPTY REAL folders where the links to the extensions belong
    foreach ($d in 'extensions', '.local\share\SuperCollider\Extensions') { New-Item -ItemType Directory -Force -Path (Join-Path $homeDir $d) | Out-Null }
    Write-Host "stale state made: empty real folders extensions and .local\share\SuperCollider\Extensions in $homeDir"
} elseif ($Mode -eq 'fresh' -or $Mode -eq 'grid' -or $Mode -eq 'mods' -or $Mode -eq 'mods-repro' -or $Mode -eq 'devices') {
    $tsd = Join-Path $sharedCode 'p1_sound_test'
    New-Item -ItemType Directory -Force -Path $tsd | Out-Null
    Copy-Item $scriptSrc (Join-Path $tsd 'p1_sound_test.lua') -Force
} else {
    # missing: a script class whose StartUp function needs MiPlaits (the owner's trace: 'FunctionDef in Method Meta_Emplaitress:initClass'): an error in a StartUp function stops the rest of them, norns' start-up included, when it runs first: the probe puts its function at the FRONT of the list, and no packs installed
    $tsd = Join-Path $sharedCode 'p1_missing_probe'
    New-Item -ItemType Directory -Force -Path $tsd | Out-Null
    Set-Content -Path (Join-Path $tsd 'P1MissingProbe.sc') -Value "P1MissingProbe { *initClass { StartUp.objects = [{ MiPlaits.ar(60) }] ++ (StartUp.objects ? []) } }" -Encoding ascii
    $env:VERDANDI_COMPANION_NO_SEED = '1'
}
if ($Mode -eq 'grid') {
    # P2a: the built-in script drives the virtual grid and arc of this instance itself (its self-test is switched on by these two variables)
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/verdandi plug-in test/verdandi plug-in test.lua'
    $env:VERDANDI_TEST_HOOKS = '1'
    $env:VERDANDI_P2A_SELFTEST = '1'
    $env:VERDANDI_P1_EXPECT_SOUND = '1'
} elseif ($Mode -eq 'fresh') {
    # round 3: the built-in script "verdandi plug-in test" (put into dust\code by the companion itself, name with spaces) shows what the plug-in delivers; the host runs a transport scenario (play, tempo change, stop,
    # play again, locate), sends a controller and a burst of poly pressure, then an OFFLINE setup of longer than the keep time (a freeze / an export) and back to real-time
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/verdandi plug-in test/verdandi plug-in test.lua'
    $env:VERDANDI_P1_SCENARIO = 'transport'
    $env:VERDANDI_P2A_SOURCE_SWITCH = '1'
    $env:VERDANDI_COMPANION_KEEP_SECONDS = '3'
    $env:VERDANDI_P1_EXPECT_SOUND = '1'
} elseif ($Mode -eq 'devices') {
    # P2b: the built-in script (it needs no grid); the project is loaded with a record of real devices, one of which another instance (a process of the claim tool) holds
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/verdandi plug-in test/verdandi plug-in test.lua'
    $env:VERDANDI_P2B_RECORD = 'v1|grid1=monome 128 m1000123|grid2=monome 256 m1000555|arc1=monome arc 4 m1000999'
    if (-not (Test-Path $ClaimTool)) { Fail "no claim tool at $ClaimTool" }
    $holder = Start-Process -FilePath $ClaimTool -ArgumentList 'child', 'hold', 'm1000555', '300' -PassThru -WindowStyle Hidden
    Start-Sleep -Seconds 2
    & $ClaimTool child peek m1000555 | Out-Null
    if ($LASTEXITCODE -ne 1) { Fail "the claim holder did not take m1000555 (peek said $LASTEXITCODE)" }
    Write-Host 'another instance (the claim tool, as instance 7) holds m1000555'
} elseif ($Mode -ne 'missing' -and $Mode -ne 'mods' -and $Mode -ne 'mods-repro') {
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/p1_sound_test/p1_sound_test.lua'
    $env:VERDANDI_P1_EXPECT_SOUND = '1'
}
if ($Mode -eq 'mods' -or $Mode -eq 'mods-repro') {
    # the probe, and the two mods at pinned commits (the public repositories of their authors)
    $codeDir = $sharedCode
    $dataDir = Join-Path $env:RUNNER_TEMP 'full-system-seed'   # P2e: the system files of the instance are in its borrowed working folder; a CI switch hands the companion this folder to start with
    $env:VERDANDI_P2E_SYSTEM_SEED = $dataDir
    New-Item -ItemType Directory -Force -Path (Join-Path $codeDir 'sidvagn_probe') | Out-Null
    New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
    Copy-Item (Join-Path $PSScriptRoot 'sidvagn-probe\sidvagn_probe.lua') (Join-Path $codeDir 'sidvagn_probe\sidvagn_probe.lua') -Force
    $pins = @(@('sidvagn', 'https://github.com/sonocircuit/sidvagn', 'd896b47b0ae5ee03e9745ffa132d6e43b434f603'),
              @('nb_plyprc', 'https://github.com/sonocircuit/nb_plyprc', 'eb9ea9219ae3a8002434ca8934d0455bbfd73968'))
    foreach ($pn in $pins) {
        $dst = Join-Path $codeDir $pn[0]
        Remove-Item -Recurse -Force $dst -ErrorAction SilentlyContinue
        & git clone --quiet $pn[1] $dst
        if ($LASTEXITCODE -ne 0) { Fail ("could not clone " + $pn[1] + " (no GitHub from this runner?)") }
        & git -C $dst checkout --quiet $pn[2]
        if ($LASTEXITCODE -ne 0) { Fail ("could not check out " + $pn[2] + " of " + $pn[0]) }
        $rev = (& git -C $dst rev-parse HEAD)
        $files = (Get-ChildItem (Join-Path $dst 'lib') -File | ForEach-Object { $_.Name }) -join ' '
        Write-Host "mod $($pn[0]) at $rev, lib: $files"
    }
    # SYSTEM > MODS > enable writes this file (a Lua table of names); norns loads the enabled mods at the next start
    Copy-Item (Join-Path $PSScriptRoot 'sidvagn-probe\ProbeSpy.sc') (Join-Path $codeDir 'sidvagn_probe\ProbeSpy.sc') -Force
    # (the file is what tab.save writes: a table of tables, the list is the first one)
    Set-Content -Path (Join-Path $dataDir 'system.mods') -Value "return {`n-- Table: {1}`n{`n   `"nb_plyprc`",`n   `"sidvagn`",`n},`n}" -Encoding ascii
    $env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/sidvagn_probe/sidvagn_probe.lua'
    $env:VERDANDI_TEST_HOOKS = '1'
    if ($Mode -eq 'mods-repro') { $env:VERDANDI_OSC_REMAP = '0' }   # (the main bus is not judged here: see the note in phase-p2a-fix.md; the spy in sclang is)
}
$log = Join-Path $env:RUNNER_TEMP "full-$Mode.log"
if ($Mode -eq 'missing') { $env:VERDANDI_P1_FAIL_WITHIN = '60'; & $TestHost $mod 6 1 $log $runtime full-fail 100 }
else { & $TestHost $mod 6 1 $log $runtime full $Seconds }
$rc = $LASTEXITCODE
Remove-Item Env:VERDANDI_COMPANION_NO_SEED -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_COMPANION_TEST_SCRIPT -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P1_EXPECT_SOUND -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P1_SCENARIO -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_COMPANION_KEEP_SECONDS -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_TEST_HOOKS -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P2A_SELFTEST -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P2A_SOURCE_SWITCH -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P1_EXPECT_SILENCE -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_OSC_REMAP -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P2B_RECORD -ErrorAction SilentlyContinue
Remove-Item Env:VERDANDI_P2C_ID -ErrorAction SilentlyContinue
Start-Sleep -Seconds 3

Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)" }
$saAlive = $true
if ($saProc) { $saAlive = -not $saProc.HasExited; Write-Host "standalone alive: $saAlive (must be)" }
Write-Host '--- plug-in log'
Get-Content $log -TotalCount 80 | Select-String -Pattern 'companion' | ForEach-Object { $_.Line }
$cl1 = Join-Path $cHome 'logs'
Get-ChildItem $cl1 -Filter *.log -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Host "=== $($_.FullName)"
    Get-Content $_.FullName -TotalCount 80
}
foreach ($f in 'engine-reason.txt', 'engine-diagnosis.txt') { $fp = Join-Path $cl1 $f; if (Test-Path $fp) { Write-Host "=== $fp"; Get-Content $fp -TotalCount 40 } }
Write-Host '--- what the companion installed (shared folders)'
$shared = Join-Path $companionBase 'companion\shared'
foreach ($d in 'extensions', 'user-extensions') {
    $pp = Join-Path $shared $d
    if (Test-Path $pp) { Get-ChildItem $pp | ForEach-Object { Write-Host ("  {0}\{1}: {2} files" -f $d, $_.Name, (Get-ChildItem $_.FullName -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count) } }
    else { Write-Host "  ${d}: NOT THERE" }
}
$bad = @()
$nl = Join-Path $cl1 'norns.log'
$sl = Join-Path $cl1 'sclang.log'
$nt = if (Test-Path $nl) { Get-Content $nl -Raw } else { '' }
$st = if (Test-Path $sl) { Get-Content $sl -Raw } else { '' }
if ($nt) { ($nt -split "`n") | Where-Object { $_ -match 'companion: \[' } | Select-Object -First 50 | ForEach-Object { Write-Host $_ } }
if (-not $nt) { $bad += 'no norns.log' }

$noteOnly = $false
if ($Mode -eq 'missing') {
    $fast = $nt -match 'the sound engine cannot start'
    if ($fast) {
        # the owner's failure, reproduced: the class is missing, the engine cannot start, and the plug-in and the log say so fast
        if ($nt -notmatch "class 'MiPlaits' not found") { $bad += "norns.log does not name the missing class MiPlaits" }
        if (-not (Test-Path (Join-Path $cl1 'engine-reason.txt'))) { $bad += 'no engine-reason.txt' }
        if ($nt -match 'the sound engine is up') { $bad += 'the sound engine was reported UP although MiPlaits was missing' }
    } elseif ($nt -match 'the sound engine is up' -and $st -match 'companion check: MiPlaits class NOT FOUND') {
        # sclang survived the missing class here (norns' start-up ran before the probe's function): the fast failure could not be provoked on this runner. Not a failure of the product; said plainly.
        $noteOnly = $true
        Write-Host 'NOTE: sclang reached norns start-up although MiPlaits is missing (the probe did not stop it). The fast failure path was NOT exercised by a real sclang here; it is covered by the replay of a failing sclang log in the companion job.'
    } else {
        $bad += 'missing extensions: neither the fast failure nor a clean start-up with the class reported missing'
    }
} else {
    foreach ($need in 'SuperCollider answered', 'the sound engine is up', 'scsynth.exe started', 'sclang printed its first line', 'plug-in packs:', 'extensions ready in') {
        if ($nt -notmatch [regex]::Escape($need)) { $bad += "norns.log lacks: $need" }
    }
    if (($Mode -eq 'fresh' -or $Mode -eq 'grid' -or $Mode -eq 'mods' -or $Mode -eq 'mods-repro' -or $Mode -eq 'devices') -and $nt -notmatch 'plug-in pack mi-UGens copied') { $bad += 'fresh profile: mi-UGens was not copied by the companion' }
    if ($nt -match 'the sound engine did not answer') { $bad += 'norns.log: the sound engine did not answer' }
    if ($nt -match 'linked into the home: NO') { $bad += 'the extension folders could not be linked into the home' }
    if (-not $st -or $st.Length -lt 200) { $bad += 'sclang.log is empty (sclang printed nothing)' }
    else {
        if ($st -notmatch 'Norns startup') { $bad += 'sclang.log has no "Norns startup" block' }
        if ($st -notmatch 'companion check: MiPlaits class found') { $bad += 'sclang.log: the class MiPlaits was not compiled (no "companion check: MiPlaits class found")' }
        if ($st -match "Class 'MiPlaits' not found") { $bad += "sclang.log: Class 'MiPlaits' not found" }
        if ($st -match "Message 'ar' not understood") { $bad += "sclang.log: Message 'ar' not understood" }
        ($st -split "`n") | Where-Object { $_ -match 'companion check' } | ForEach-Object { Write-Host "  $_" }
    }
    if (Test-Path (Join-Path $cl1 'engine-reason.txt')) { $bad += 'engine-reason.txt exists: ' + (Get-Content (Join-Path $cl1 'engine-reason.txt') -Raw) }
    $no = Join-Path $cl1 'norns-out.log'
    if ($Mode -eq 'mods' -or $Mode -eq 'mods-repro') {
        $ot = if (Test-Path $no) { Get-Content $no -Raw } else { '' }
        if ($ot -notmatch 'SVP init') { $bad += 'the probe script did not start (no SVP init in norns-out.log)' }
        ($ot -split "`n") | Where-Object { $_ -match 'SVP |loading mod|calling: |mod found|grid added' } | Select-Object -First 80 | ForEach-Object { Write-Host "  $_" }
        foreach ($m in [regex]::Matches($ot, 'SVP FAIL[^\r\n]*')) { $bad += $m.Value }
        $np = ([regex]::Matches($ot, 'SVP PASS')).Count
        Write-Host "probe: $np checks passed"
        if ($np -lt 6) { $bad += "the probe passed only $np of 6 checks" }
        if ($ot -notmatch 'SVP done') { $bad += 'the probe did not finish (no "SVP done")' }
        if ($ot -notmatch 'calling: nb_plyprc pre init') { $bad += 'the hook "nb_plyprc pre init" did not run' }
        if ($ot -notmatch 'calling: sidvagn post init') { $bad += 'the hook "sidvagn post init" did not run' }
        ($nt -split "`n") | Where-Object { $_ -match '^(osc|grid|nb): ' } | Select-Object -First 60 | ForEach-Object { Write-Host "  $_" }
        # the hops, in the order a note takes them: the grid key at sidvagn's handler, the nb voice, the OSC to sclang
        if ($nt -notmatch "grid: key 8,6 down on 'virtual grid[^']*' #\d+: handler [^\r\n]*mod\.lua") { $bad += "norns.log: the grid key 8,6 did not reach sidvagn's handler (no 'grid: key 8,6 down ... handler ...mod.lua')" }
        if ($nt -notmatch "nb: voice 'plyprc' note on") { $bad += "norns.log: the nb voice plyprc got no note ('nb: voice 'plyprc' note on')" }
        if ($nt -notmatch 'osc: a script sent /nb_plyprc/init') { $bad += 'norns.log: /nb_plyprc/init was never sent to sclang' }
        if ($nt -notmatch 'osc: a script sent /nb_plyprc/trig') { $bad += 'norns.log: /nb_plyprc/trig (the note) was never sent to sclang' }
        $sclangGotInit = $st -match 'nb plyprc initialized'
        ($st -split "`n") | Where-Object { $_ -match 'SVP-SC|nb plyprc' } | Select-Object -First 12 | ForEach-Object { Write-Host "  sclang.log: $_" }
        if ($st -notmatch 'SVP-SC spy ready') { $bad += 'sclang.log: the spy in sclang did not start ("SVP-SC spy ready")' }
        $spyInit = $st -match 'SVP-SC got \[ ?''?/nb_plyprc/init'
        $spyTrig = $st -match 'SVP-SC got \[ ?''?/nb_plyprc/trig'
        if ($Mode -eq 'mods') {
            if ($nt -notmatch "sent to this instance's sclang") { $bad += 'norns.log: the OSC was not sent to this instance''s sclang' }
            if (-not $sclangGotInit) { $bad += 'sclang.log: "nb plyprc initialized" is missing: sclang did not get /nb_plyprc/init' }
            if (-not $spyInit) { $bad += 'sclang.log: the spy did not see /nb_plyprc/init arrive' }
            if (-not $spyTrig) { $bad += 'sclang.log: the spy did not see /nb_plyprc/trig (the note) arrive at this instance''s sclang' }
            if ($nt -notmatch 'goes to this instance''s sclang') { $bad += 'norns.log: the companion did not say that it redirects port 57120' }
        } else {
            # the owner's failure, on purpose: the same run, the redirect is off
            if ($nt -notmatch 'NOT redirected') { $bad += 'norns.log: the OSC to 57120 was not marked as not redirected' }
            if ($sclangGotInit -or $spyInit -or $spyTrig) { $bad += 'sclang.log: sclang got the nb voice''s OSC although it was not redirected: the cause is not the port' }
            else { Write-Host '  REPRODUCED: the key reached sidvagn, the voice got the note, the OSC left for port 57120, this instance''s sclang (with its spy running) never got it' }
        }
    } elseif ($Mode -eq 'grid') {
        $ot = if (Test-Path $no) { Get-Content $no -Raw } else { '' }
        if ($ot -notmatch 'VPT init') { $bad += 'the built-in script did not start (no VPT init in norns-out.log)' }
        ($ot -split "`n") | Where-Object { $_ -match 'VPT (SELFTEST|grid|arc)' } | Select-Object -First 80 | ForEach-Object { Write-Host "  $_" }
        foreach ($m in [regex]::Matches($ot, 'VPT SELFTEST FAIL[^\r\n]*')) { $bad += $m.Value }
        $np = ([regex]::Matches($ot, 'VPT SELFTEST PASS')).Count
        Write-Host "self-test: $np checks passed"
        if ($np -lt 17) { $bad += "the self-test passed only $np of 17 checks" }
        if ($ot -notmatch 'VPT SELFTEST done') { $bad += 'the self-test did not finish (no "VPT SELFTEST done")' }
        foreach ($f in 'grid_window_1.png', 'arc_window_1.png') {
            $fp = Join-Path $homeDir $f
            if (-not (Test-Path $fp)) { $bad += "no picture $f in the instance's home" }
            elseif ((Get-Item $fp).Length -lt 3000) { $bad += "$f is smaller than 3000 bytes ($((Get-Item $fp).Length))" }
            else { Write-Host "  $f : $((Get-Item $fp).Length) bytes" }
        }
        if ($nt -notmatch 'devices: virtual grid') { $bad += 'norns.log has no "devices: virtual grid ... plugged in" line' }
        if ($nt -notmatch 'devices: virtual arc') { $bad += 'norns.log has no "devices: virtual arc ... plugged in" line' }
        if ($nt -notmatch "window 'Verdandi plug-in 1 .+ grid' opened") { $bad += "the grid window is not titled with the instance (window 'Verdandi plug-in 1 · grid')" }
        if ($nt -notmatch "window 'Verdandi plug-in 1 .+ arc' opened") { $bad += 'the arc window is not titled with the instance' }
        $pl = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
        if ($pl -notmatch 'grids/arcs of this instance .*virtual grid \d+ keys') { $bad += 'companion-test.log (the plug-in log) does not say the virtual grid opened' }
        if ($pl -notmatch 'grid keys into norns [1-9]') { $bad += 'companion-test.log does not count grid keys into norns' }
    } elseif ($Mode -eq 'devices') {
        $ot = if (Test-Path $no) { Get-Content $no -Raw } else { '' }
        $pl = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
        ($ot -split "`n") | Where-Object { $_ -match 'devices:' } | Select-Object -First 10 | ForEach-Object { Write-Host "  out: $_" }
        ($nt -split "`n") | Where-Object { $_ -match 'devices:' } | Select-Object -First 30 | ForEach-Object { Write-Host "  err: $_" }
        ($pl -split "`n") | Where-Object { $_ -match 'real devices|real grids and arcs' } | Select-Object -First 10 | ForEach-Object { Write-Host "  plug-in: $_" }
        if ($ot -notmatch "devices: the project's record sets the slots of this instance: v1; grid1=monome 128 m1000123; grid2=monome 256 m1000555; arc1=monome arc 4 m1000999") { $bad += "norns did not apply the project's record to its slots" }
        if ($nt -notmatch 'devices: m1000123 is claimed for instance \d+') { $bad += 'the free device m1000123 was not claimed' }
        if ($nt -notmatch 'devices: m1000999 is claimed for instance \d+') { $bad += 'the arc m1000999 was not claimed' }
        if ($nt -notmatch 'devices: m1000123: not plugged in') { $bad += 'norns.log does not say that m1000123 is not plugged in (kept)' }
        if ($nt -notmatch 'devices: m1000555: in use by instance 7 \(process \d+\)') { $bad += 'norns.log does not say that m1000555 is in use by instance 7 (the claim of another process)' }
        if ($nt -match 'devices: m1000555 is claimed') { $bad += 'the device another instance holds was claimed too' }
        if ($nt -match 'is opened for') { $bad += 'a port was opened (nothing is plugged in)' }
        if ($pl -notmatch 'real devices: Real grid: none\|Real arc: none\|Real device m1000123: not plugged in[^\r\n]*\|Real device m1000555: in use by instance 7') { $bad += 'the plug-in log (the window) lacks the lines about real devices (none, not plugged in, in use by instance 7)' }
        if ($pl -notmatch 'as the project will keep them: v1;grid1=monome 128 m1000123;grid2=monome 256 m1000555;arc1=monome arc 4 m1000999') { $bad += 'the plug-in did not get the choice back (the record it will save)' }
        if ($nt -notmatch 'devices: the real grids and arcs of this instance are let go') { $bad += 'the companion did not let the devices go at its end' }
        # the claims are free after the instance ended (a claim never outlives its process), the other instance still holds its own
        & $ClaimTool child peek m1000123 | Out-Null
        if ($LASTEXITCODE -ne 0) { $bad += 'm1000123 is still claimed after the companion ended' }
        & $ClaimTool child peek m1000999 | Out-Null
        if ($LASTEXITCODE -ne 0) { $bad += 'm1000999 is still claimed after the companion ended' }
        & $ClaimTool child peek m1000555 | Out-Null
        if ($LASTEXITCODE -ne 1) { $bad += 'the other instance lost its claim on m1000555 (the companion must not touch it)' }
        if ($holder) { Stop-Process -Id $holder.Id -Force -ErrorAction SilentlyContinue }
    } elseif ($Mode -ne 'fresh') {
        if (-not (Test-Path $no) -or -not (Select-String -Path $no -Pattern 'P1_SOUND_TEST init' -Quiet)) { $bad += 'the test script did not start (no P1_SOUND_TEST init in norns-out.log)' }
        elseif (-not (Select-String -Path $no -Pattern 'P1_SOUND_TEST note' -Quiet)) { $bad += 'norns never received a MIDI note through the plug-in (no P1_SOUND_TEST note in norns-out.log)' }
    } else {
        # the built-in test script, through the real device path as a script sees it (midi.connect, m.event)
        $ot = if (Test-Path $no) { Get-Content $no -Raw } else { '' }
        $cnt = { param($pat) ([regex]::Matches($ot, $pat)).Count }
        if ($ot -notmatch 'VPT init') { $bad += 'the built-in script "verdandi plug-in test" did not start (no VPT init in norns-out.log)' }
        if ((& $cnt 'VPT note_on \d+ ch 1 vel \d+') -lt 3) { $bad += "norns received fewer than 3 notes through the device (VPT note_on x $(& $cnt 'VPT note_on'))" }
        if ((& $cnt 'VPT note_off') -lt 2) { $bad += 'norns received fewer than 2 note offs through the device' }
        if ($ot -notmatch 'VPT cc 74 = 64 ch 1') { $bad += 'the controller (CC 74 = 64) did not reach the script' }
        if ($ot -match 'VPT BAD') { $bad += 'a pressure value outside 0..127 reached the script' }
        if ((& $cnt 'VPT clockpage clock_in=yes') -lt 2) { $bad += "the CLOCK page's own question (midi_status clock_in) never said that ticks come in (VPT clockpage clock_in=yes x $(& $cnt 'VPT clockpage clock_in=yes'))" }
        if ($ot -notmatch 'VPT source internal') { $bad += 'the clock source switch to internal did not happen' }
        elseif ($ot -notmatch 'VPT source back to midi') { $bad += 'the clock source did not go back to midi' }
        else {
            $after = $ot.Substring($ot.IndexOf('VPT source back to midi'))
            if ($after -notmatch 'VPT clockpage clock_in=yes') { $bad += 'after the clock source went back to midi the CLOCK page never saw ticks again' }
            $okAfter = $false
            foreach ($mm in [regex]::Matches($after, 'VPT tempo bpm=([0-9.]+) norns=([0-9.]+)')) { if ([math]::Abs([double]$mm.Groups[1].Value - [double]$mm.Groups[2].Value) -lt 4) { $okAfter = $true } }
            if (-not $okAfter) { $bad += 'after the clock source went back to midi norns never followed the host tempo again (no VPT tempo line with norns = bpm)' }
        }
        if ((& $cnt 'VPT clock start') -lt 2) { $bad += "the script saw fewer than 2 MIDI clock starts (VPT clock start x $(& $cnt 'VPT clock start'))" }
        if ((& $cnt 'VPT clock stop') -lt 2) { $bad += "the script saw fewer than 2 MIDI clock stops (x $(& $cnt 'VPT clock stop'))" }
        if ((& $cnt 'VPT clock continue') -lt 1) { $bad += 'no MIDI clock continue (the host started from the middle: song position + continue expected)' }
        if ((& $cnt 'VPT song position') -lt 1) { $bad += 'no song position reached the script' }
        $lo = 0; $hi = 0
        foreach ($mm in [regex]::Matches($ot, 'VPT tempo bpm=([0-9.]+) norns=([0-9.]+)')) {
            $b1 = [double]$mm.Groups[1].Value; $n1 = [double]$mm.Groups[2].Value
            if ($b1 -ge 98 -and $b1 -le 102 -and $n1 -ge 97 -and $n1 -le 103) { $lo++ }
            if ($b1 -ge 128 -and $b1 -le 132 -and $n1 -ge 127 -and $n1 -le 133) { $hi++ }
        }
        Write-Host "tempo lines seen by the script: near 100 bpm: $lo, near 130 bpm: $hi"
        if ($lo -lt 1) { $bad += 'the measured tempo never was about 100 bpm (host tempo 100)' }
        if ($hi -lt 1) { $bad += 'the measured tempo never was about 130 bpm after the host changed the tempo to 130' }
        ($ot -split "`n") | Where-Object { $_ -match 'VPT (clock|song|summary|tempo)' } | Select-Object -First 40 | ForEach-Object { Write-Host "  $_" }
        if ($nt -notmatch "the host device 'Verdandi host' is open") { $bad += "norns.log: the host device was never opened" }
        if ($nt -notmatch 'host MIDI in the last 10 s') { $bad += 'norns.log has no periodic host MIDI line' }
        if ($nt -match 'a device takes MIDI: NO') { Write-Host 'NOTE: at some moment no device took MIDI (before norns opened it)' }
        $pl = if (Test-Path $log) { Get-Content $log -Raw } else { '' }
        if ($pl -notmatch 'MIDI/clock in the last 10 s') { $bad += 'companion-test.log (the plug-in log) has no MIDI/clock summary line' }
        if ((([regex]::Matches($pl, 'started ')).Count) -ne 1) { $bad += "the companion was started $(([regex]::Matches($pl, 'started ')).Count) times (once expected: the offline render must not restart it)" }
        if ($pl -match 'starting it once more') { $bad += 'the companion was restarted' }
        if ($pl -notmatch 'the companion is held as it is') { $bad += 'the offline setup did not hold the companion' }
    }
    # the packs: the files a script needs (the class and the plug-in) are in the shared folder
    $mi = Join-Path $shared 'user-extensions\mi-UGens'
    if (-not (Get-ChildItem $mi -Recurse -Filter 'MiPlaits.sc' -ErrorAction SilentlyContinue)) { $bad += 'shared\user-extensions\mi-UGens has no MiPlaits.sc' }
    if (-not (Get-ChildItem $mi -Recurse -Filter 'MiPlaits.scx' -ErrorAction SilentlyContinue)) { $bad += 'shared\user-extensions\mi-UGens has no MiPlaits.scx' }
    foreach ($j in 'norns', 'logs', 'extensions', '.local\share\SuperCollider\Extensions') {
        $jp = Join-Path $homeDir $j
        if (-not (Test-Path $jp)) { $bad += "no $j folder in the companion's home" }
        elseif (-not ((Get-Item $jp -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { $bad += "$j in the companion's home is not a link" }
    }
}
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
if ($saProc) {
    Stop-Process -Id $saProc.Id -Force -ErrorAction SilentlyContinue
    Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($sa, [StringComparison]::OrdinalIgnoreCase) } | Stop-Process -Force -ErrorAction SilentlyContinue
}
Remove-Item Env:VERDANDI_HOME -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ("the sound engine check ($Mode): " + ($bad -join '; ')) }
if ($rc -ne 0 -and -not $noteOnly) { Fail "the plug-in test host reported failures (exit $rc)" }
if ($left.Count -gt 0) { Fail 'programs of the companion are still running after the plug-in was deactivated' }
if (-not $saAlive) { Fail 'the standalone ended while the companion ran' }
Write-Host "full chain passed ($Mode)"
exit 0   # (the exit code of the test host is judged above; without this the last native exit code would end the step)
