# The real companion behind the plug-in (plugin stage P1), headless, in real time, on the CI runner. A standalone Verdandi (from the zip of windows-m1) runs at the same time, with its own home.
# What it proves: norns-companion.exe starts at activation, SuperCollider boots next to a running standalone (own ports) and answers, the plug-in sees "running" only after that, blocks flow for the whole time,
# a MIDI note sent through the plug-in makes sound on the main output (a test script plays PolyPerc), scsynth.exe is a child of the companion's sclang, sclang's output is in its log, the stop ends all of the
# companion's programs and leaves the standalone alone. The standalone runs in the REAL home (%USERPROFILE%\Verdandi), so the companion's junctions point at the standalone's real folders, as on the owner's
# computer (in P1 round 1 they pointed at nothing and the CI missed the failure of the owner's machine). What it does NOT prove: anything in Ableton, and the firewall question of a first start.
param([Parameter(Mandatory = $true)][string]$Pkg, [Parameter(Mandatory = $true)][string]$TestHost, [Parameter(Mandatory = $true)][string]$Zip, [int]$Seconds = 150)
$ErrorActionPreference = 'Stop'
function Fail($m) { Write-Host "FAIL: $m"; exit 1 }
$runtime = Join-Path $Pkg 'runtime'
if (-not (Test-Path (Join-Path $runtime 'norns-companion.exe'))) { Fail "no runtime in $Pkg" }
$mod = Join-Path $Pkg 'Verdandi Companion Test 6 mono.vst3'

# the standalone, as the owner would have it running
$sa = Join-Path $env:RUNNER_TEMP 'standalone'
Remove-Item -Recurse -Force $sa -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $sa | Out-Null
$z = (Get-ChildItem $Zip -Filter *.zip | Where-Object { $_.Name -notmatch 'asio' } | Select-Object -First 1).FullName
Expand-Archive -Path $z -DestinationPath $sa -Force
$exe = Get-ChildItem $sa -Recurse -Filter Verdandi.exe | Select-Object -First 1
if (-not $exe) { Fail 'no Verdandi.exe in the standalone zip' }
$saHome = Join-Path $env:USERPROFILE 'Verdandi'   # the real default home: the folders the companion's junctions lead to are then real
$saProc = Start-Process -FilePath $exe.FullName -ArgumentList @('--headless', '--null-audio') -PassThru
Write-Host "standalone started (pid $($saProc.Id)), home $saHome"
$saLog = Join-Path $saHome 'logs\norns.log'
$up = $false
for ($i = 0; $i -lt 90 -and -not $up; $i++) {
    Start-Sleep -Seconds 2
    if ((Test-Path $saLog) -and (Select-String -Path $saLog -Pattern 'SuperCollider answered' -Quiet)) { $up = $true }
}
Write-Host "standalone engine up: $up"
Write-Host '--- what the standalone made in its home (the companion links these)'
Get-ChildItem $saHome -Force | ForEach-Object { Write-Host "  $($_.Name)" }
foreach ($d in 'dust\code', 'dust\audio', 'extensions', '.local\share\SuperCollider\Extensions') {
    $pp = Join-Path $saHome $d
    Write-Host ("  {0}: {1}" -f $d, $(if (Test-Path $pp) { "there, $((Get-ChildItem $pp -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count) files" } else { 'NOT THERE' }))
}

# the companion's own home sits below the USER's Verdandi folder (the plug-in's default), not below the standalone's test home
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'
# norns loads scripts from ~/dust: the test script goes into the (shared) dust\code of the standalone's home, which the companion's home links to
$tsd = Join-Path $saHome 'dust\code\p1_sound_test'
New-Item -ItemType Directory -Force -Path $tsd | Out-Null
Copy-Item (Join-Path $PSScriptRoot '..\tests\p1_sound_test.lua') (Join-Path $tsd 'p1_sound_test.lua') -Force
$env:VERDANDI_COMPANION_TEST_SCRIPT = '/home/we/dust/code/p1_sound_test/p1_sound_test.lua'
$env:VERDANDI_P1_EXPECT_SOUND = '1'
$cHome = Join-Path $env:USERPROFILE 'Verdandi\companion\instance-1'
Remove-Item -Recurse -Force $cHome -ErrorAction SilentlyContinue   # a first start of this instance, as on the owner's computer (junctions are made, nothing is cached)
$log = Join-Path $env:RUNNER_TEMP 'full.log'
& $TestHost $mod 6 1 $log $runtime full $Seconds
$rc = $LASTEXITCODE
Start-Sleep -Seconds 3

Write-Host '--- programs of the runtime folder still running after the stop (must be none)'
$left = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($runtime, [StringComparison]::OrdinalIgnoreCase) })
$left | ForEach-Object { Write-Host "  $($_.Name) $($_.Id)" }
Write-Host '--- the standalone is still running (must be)'
$saAlive = -not $saProc.HasExited
Write-Host "standalone alive: $saAlive"
Write-Host '--- plug-in log'
Get-Content $log -TotalCount 80 | Select-String -Pattern 'companion' | ForEach-Object { $_.Line }
$cl = Join-Path $env:USERPROFILE 'Verdandi\companion'
Get-ChildItem $cl -Recurse -Filter *.log -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Host "=== $($_.FullName)"
    Get-Content $_.FullName -TotalCount 60
}
Write-Host '--- the engine, from the companion logs'
$cl1 = Join-Path $cHome 'logs'
$nl = Join-Path $cl1 'norns.log'
$sl = Join-Path $cl1 'sclang.log'
$bad = @()
if (-not (Test-Path $nl)) { $bad += 'no norns.log' }
else {
    $t = Get-Content $nl -Raw
    foreach ($need in 'SuperCollider answered', 'the sound engine is up', 'scsynth.exe started', 'sclang printed its first line') {
        if ($t -notmatch [regex]::Escape($need)) { $bad += "norns.log lacks: $need" }
    }
    if ($t -match 'the sound engine did not answer') { $bad += 'norns.log: the sound engine did not answer' }
    ($t -split "`n") | Where-Object { $_ -match 'companion: \[' } | Select-Object -First 40 | ForEach-Object { Write-Host $_ }
}
if (-not (Test-Path $sl) -or (Get-Item $sl).Length -lt 200) { $bad += 'sclang.log is empty (sclang printed nothing)' }
elseif ((Get-Content $sl -Raw) -notmatch 'Norns startup') { $bad += 'sclang.log has no "Norns startup" block' }
if (Test-Path (Join-Path $cl1 'engine-reason.txt')) { $bad += 'engine-reason.txt exists: ' + (Get-Content (Join-Path $cl1 'engine-reason.txt') -Raw) }
$no = Join-Path $cl1 'norns-out.log'
if (-not (Test-Path $no) -or -not (Select-String -Path $no -Pattern 'P1_SOUND_TEST init' -Quiet)) { $bad += 'the test script did not start (no P1_SOUND_TEST init in norns-out.log)' }
elseif (-not (Select-String -Path $no -Pattern 'P1_SOUND_TEST note' -Quiet)) { $bad += 'norns never received a MIDI note through the plug-in (no P1_SOUND_TEST note in norns-out.log)' }
foreach ($j in 'norns', 'logs') {
    $jp = Join-Path (Join-Path $cHome 'home') $j
    if (-not (Test-Path $jp)) { $bad += "no $j folder in the companion's home" }
    elseif (-not ((Get-Item $jp -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { $bad += "$j in the companion's home is not a junction" }
}
$bad | ForEach-Object { Write-Host "  PROBLEM: $_" }
Stop-Process -Id $saProc.Id -Force -ErrorAction SilentlyContinue
Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($sa, [StringComparison]::OrdinalIgnoreCase) } | Stop-Process -Force -ErrorAction SilentlyContinue
if ($bad.Count -gt 0) { Fail ('the sound engine check: ' + ($bad -join '; ')) }
if ($rc -ne 0) { Fail "the plug-in test host reported failures (exit $rc)" }
if ($left.Count -gt 0) { Fail 'programs of the companion are still running after the plug-in was deactivated' }
if (-not $saAlive) { Fail 'the standalone ended while the companion ran' }
Write-Host 'full chain passed'
