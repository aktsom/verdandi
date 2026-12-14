# The real companion behind the plug-in (plugin stage P1), headless, in real time, on the CI runner. A standalone Verdandi (from the zip of windows-m1) runs at the same time, with its own home.
# What it proves: norns-companion.exe starts at activation, SuperCollider boots next to a running standalone (own ports), the plug-in sees "running", blocks flow for the whole time, the stop ends all of
# the companion's programs and leaves the standalone alone. What it does NOT prove: sound content (Verdandi plays nothing until a script makes sound) and anything in Ableton.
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
$saHome = Join-Path $env:RUNNER_TEMP 'standalone-home'
New-Item -ItemType Directory -Force -Path $saHome | Out-Null
$saProc = Start-Process -FilePath $exe.FullName -ArgumentList @('--headless', '--null-audio', "--home=$saHome") -PassThru
Write-Host "standalone started (pid $($saProc.Id)), home $saHome"
Start-Sleep -Seconds 40

# the companion's own home sits below the USER's Verdandi folder (the plug-in's default), not below the standalone's test home
$env:VERDANDI_COMPANION_DIR = $runtime
$env:VERDANDI_COMPANION_HEADLESS = '1'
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
Stop-Process -Id $saProc.Id -Force -ErrorAction SilentlyContinue
Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($sa, [StringComparison]::OrdinalIgnoreCase) } | Stop-Process -Force -ErrorAction SilentlyContinue
if ($rc -ne 0) { Fail "the plug-in test host reported failures (exit $rc)" }
if ($left.Count -gt 0) { Fail 'programs of the companion are still running after the plug-in was deactivated' }
if (-not $saAlive) { Fail 'the standalone ended while the companion ran' }
Write-Host 'full chain passed'
