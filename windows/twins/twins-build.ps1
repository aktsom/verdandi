# windows/twins/twins-build.ps1: builds the engine of the script twins ON THIS PC from the script's own source (D-TWINS-1: twins has no licence, so a compiled copy is never shipped).
# Started by twins-engine.exe (sync/start) as a background process at low priority. One build per PC: build.lock is held for the whole run.
# A compiler (MSYS2 UCRT64 gcc, the versions and checksums of windows\ci\msys2-packages.lock, set "twins", copied next to this script as twins-packages.lock) is downloaded into a temp folder, used, and the folder is deleted.
# Only Twins.scx (about 300 KB) and its manifest stay (<state>\TwinsEngine). Windows PowerShell 5.1.
param(
    [Parameter(Mandatory = $true)][string]$Script,  # the script folder of twins (dust\code\twins): read only
    [Parameter(Mandatory = $true)][string]$App,     # the program folder (twins\twins-engine.exe, twins\twins-packages.lock, twins\sc-headers, twins\zstd.exe are in it)
    [Parameter(Mandatory = $true)][string]$State    # %USERPROFILE%\Verdandi\twins-engine
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$tw = Join-Path $App 'twins'
$tool = Join-Path $tw 'twins-engine.exe'
$log = Join-Path $State 'build.log'
$tmp = Join-Path $State ("tmp-" + $PID)
$urls = @('https://repo.msys2.org/mingw/ucrt64', 'https://mirror.msys2.org/mingw/ucrt64')
if ($env:TWINS_BUILD_URLS) { $urls = $env:TWINS_BUILD_URLS -split ' ' }   # CI only: the place of a local test

function Log([string]$m) {
    $line = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + ' ' + $m
    try { Add-Content -LiteralPath $log -Value $line -Encoding UTF8 } catch { }
}
function Get-Kv([string]$path, [string]$key) {
    if (-not (Test-Path -LiteralPath $path)) { return '' }
    foreach ($l in Get-Content -LiteralPath $path -Encoding UTF8) { if ($l.StartsWith($key + '=')) { return $l.Substring($key.Length + 1) } }
    return ''
}
$script:src = ''
function Set-Status([string]$st, [string]$step, [string]$detail, [string]$kind) {
    $built = Get-Kv (Join-Path $State 'TwinsEngine\twins-engine.txt') 'hash'
    $failSrc = ''
    if ($st -eq 'failed') { $failSrc = $script:src }
    $t = "state=$st`nsrc=$($script:src)`nbuilt=$built`nstep=$step`ndetail=$detail`nfail_kind=$kind`nfail_src=$failSrc`ntime=$([int][double]::Parse((Get-Date -UFormat %s)))`n"
    $p = Join-Path $State 'status.txt'
    $t2 = $p + '.w' + $PID
    [IO.File]::WriteAllText($t2, $t, (New-Object Text.UTF8Encoding($false)))
    Move-Item -LiteralPath $t2 -Destination $p -Force
}
function Fail([string]$kind, [string]$detail) {
    Log ("FAILED ($kind): $detail")
    Set-Status 'failed' '' $detail $kind
    throw [Exception]'twins-build-failed'
}
function Run([string]$file, [string[]]$argv, [string]$what) {
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $file
    $psi.Arguments = ($argv | ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join ' '
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $p = [Diagnostics.Process]::Start($psi)
    $so = $p.StandardOutput.ReadToEndAsync()
    $se = $p.StandardError.ReadToEndAsync()
    $p.WaitForExit()
    $out = $so.Result + $se.Result
    if ($out.Trim().Length -gt 0) { Log ("$what output:`n" + $out.TrimEnd()) }
    return [pscustomobject]@{ Code = $p.ExitCode; Out = $out }
}

New-Item -ItemType Directory -Force -Path $State | Out-Null
# the lock: exclusive, for the whole run. a second worker finds it held and ends.
$lockStream = $null
try {
    $lockStream = New-Object IO.FileStream((Join-Path $State 'build.lock'), [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
} catch {
    exit 0
}
$code = 0
try {
    # stale temp folders of earlier runs that died
    Get-ChildItem -LiteralPath $State -Directory -Filter 'tmp-*' -ErrorAction SilentlyContinue | ForEach-Object { try { Remove-Item -LiteralPath $_.FullName -Recurse -Force } catch { } }
    Log "build started (pid $PID, script $Script)"
    $hash = (& $tool hash $Script 2>&1 | Select-Object -First 1)
    if ($LASTEXITCODE -ne 0 -or $hash.Length -ne 64) { $script:src = ''; Fail 'source' "the engine source of twins cannot be read ($hash)" }
    $script:src = $hash
    if ((Get-Kv (Join-Path $State 'TwinsEngine\twins-engine.txt') 'hash') -eq $hash -and (Test-Path -LiteralPath (Join-Path $State 'TwinsEngine\Twins.scx'))) {
        Log 'the engine of this source is built already'
        Set-Status 'built-restart' '' 'the engine was built by another instance' ''
        return
    }
    New-Item -ItemType Directory -Force -Path $tmp | Out-Null

    # 1. the compiler
    $lock = Join-Path $tw 'twins-packages.lock'
    if (-not (Test-Path -LiteralPath $lock)) { Fail 'tools' 'the package list of the compiler is missing from the Verdandi folder (twins-packages.lock): reinstall Verdandi' }
    $pk = @(Get-Content -LiteralPath $lock -Encoding UTF8 | Where-Object { $_ -match '^ucrt64 ' } | ForEach-Object { $f = $_ -split '\s+'; [pscustomobject]@{ Name = $f[1]; Ver = $f[2]; Sha = $f[3].TrimStart('\') } })
    if ($pk.Count -lt 10) { Fail 'tools' 'the package list of the compiler is incomplete: reinstall Verdandi' }
    $dl = Join-Path $tmp 'dl'; $root = Join-Path $tmp 'root'
    New-Item -ItemType Directory -Force -Path $dl, $root | Out-Null
    $i = 0
    foreach ($p in $pk) {
        $i++
        $file = "$($p.Name)-$($p.Ver)-any.pkg.tar.zst"
        $dst = Join-Path $dl $file
        Set-Status 'building' "downloading the compiler ($i of $($pk.Count))" '' ''
        $got = $false; $netfail = $true; $last = ''
        foreach ($u in $urls) {
            $r = Run (Join-Path $env:SystemRoot 'System32\curl.exe') @('-fsSL', '--retry', '2', '--connect-timeout', '20', '--max-time', '900', '-o', $dst, ($u + '/' + $file)) "download $file"
            if ($r.Code -eq 0) { $got = $true; break }
            $last = "curl exit $($r.Code)"
            if ($r.Code -notin 5, 6, 7, 28, 35, 56) { $netfail = $false }
        }
        if (-not $got) {
            if ($netfail) { Fail 'nonet' "the compiler could not be downloaded: no internet connection ($last). Connect to the internet and press K3 to try again" }
            Fail 'download' "the compiler could not be downloaded ($file, $last). Press K3 to try again"
        }
        $fs = [IO.File]::OpenRead($dst); $sha1 = [Security.Cryptography.SHA256]::Create()
        try { $sha = (($sha1.ComputeHash($fs) | ForEach-Object { $_.ToString('x2') }) -join '') } finally { $fs.Dispose(); $sha1.Dispose() }
        if ($sha -ne $p.Sha.ToLower()) { Fail 'download' "the downloaded file $file has the wrong checksum (got $sha, expected $($p.Sha)): not used" }
    }
    # 2. unpack (zstd, then Windows' own tar)
    $zstd = Join-Path $tw 'zstd.exe'
    $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
    if (-not (Test-Path -LiteralPath $zstd)) { Fail 'tools' 'zstd.exe is missing from the Verdandi folder: reinstall Verdandi' }
    if (-not (Test-Path -LiteralPath $tar)) { Fail 'tools' 'tar.exe is missing from Windows (Windows 10 1803 or newer is needed)' }
    $i = 0
    foreach ($p in $pk) {
        $i++
        Set-Status 'building' "unpacking the compiler ($i of $($pk.Count))" '' ''
        $file = Join-Path $dl "$($p.Name)-$($p.Ver)-any.pkg.tar.zst"
        $tarf = $file.Substring(0, $file.Length - 4)   # .pkg.tar.zst -> .pkg.tar
        $r = Run $zstd @('-d', '-q', '-f', $file, '-o', $tarf) "zstd $($p.Name)"
        if ($r.Code -ne 0) { Fail 'tools' "the compiler file $($p.Name) could not be unpacked (zstd exit $($r.Code))" }
        $r = Run $tar @('-x', '-f', $tarf, '-C', $root) "unpack $($p.Name)"
        Remove-Item -LiteralPath $tarf, $file -Force -ErrorAction SilentlyContinue
        if ($r.Code -ne 0) { Fail 'tools' "the compiler file $($p.Name) could not be unpacked (tar exit $($r.Code))" }
    }
    $bin = Join-Path $root 'ucrt64\bin'
    $gpp = Join-Path $bin 'g++.exe'
    if (-not (Test-Path -LiteralPath $gpp)) { Fail 'tools' 'the compiler is not where it should be after unpacking (g++.exe)' }
    $env:PATH = $bin + ';' + $env:PATH

    # 3. the sources of the recipe (keys.h made, the .symver line out) in a folder of ours
    Set-Status 'building' 'preparing the source' '' ''
    $srcdir = Join-Path $tmp 'src'
    $r = Run $tool @('prepare', $Script, $srcdir) 'prepare'
    if ($r.Code -ne 0) { Fail 'source' "the engine source of twins could not be prepared: $($r.Out.Trim())" }
    $defs = ($r.Out -split "`n")[0].Trim() -split ' '

    # 4. compile (the flags of twins' own build.sh for x86_64, for Windows: no glibc libraries, a self-contained .scx)
    Set-Status 'building' 'compiling the engine (a few minutes)' '' ''
    $inc = Join-Path $tw 'sc-headers'
    $scx = Join-Path $tmp 'Twins.scx'
    $ccargs = @() + $defs + @('-std=c++17', '-O3', '-funroll-loops', '--param', 'max-unroll-times=4', '-ffast-math', '-fno-finite-math-only', '-fno-math-errno', '-fno-exceptions', '-fno-rtti', '-fvisibility=hidden', '-fno-stack-protector', '-U_FORTIFY_SOURCE',
        '-msse3', '-mno-mmx', '-shared', '-static', '-static-libgcc', '-static-libstdc++', '-s', '-DNOMINMAX', '-D_USE_MATH_DEFINES',
        ('-I' + (Join-Path $inc 'plugin_interface')), ('-I' + (Join-Path $inc 'common')), ('-I' + (Join-Path $inc 'server')), ('-I' + $srcdir), '-o', $scx, (Join-Path $srcdir 'Twins.cpp'))
    $r = Run $gpp $ccargs 'g++'
    if ($r.Code -ne 0 -or -not (Test-Path -LiteralPath $scx)) {
        $why = ($r.Out -split "`n" | Where-Object { $_ -match 'error' } | Select-Object -First 3) -join ' | '
        Fail 'compile' "the engine of twins could not be compiled on this PC (twins changed something the recipe does not know: $why). The recipe of Verdandi needs an update"
    }
    $size = (Get-Item -LiteralPath $scx).Length
    if ($size -lt 20000) { Fail 'compile' "the compiled engine is too small ($size bytes)" }

    # 5. publish: the file and its manifest (last), atomic
    Set-Status 'building' 'installing the engine' '' ''
    $r = Run $tool @('publish', $State, $scx, $hash) 'publish'
    if ($r.Code -ne 0) { Fail 'copy' 'the engine could not be saved in the Verdandi folder' }
    Log "engine built and saved ($size bytes, source $hash)"
    Set-Status 'built-restart' '' 'the engine is built: restart norns' ''
} catch {
    if ($_.Exception.Message -ne 'twins-build-failed') {
        Log ("unexpected error: " + $_.Exception.Message + "`n" + $_.ScriptStackTrace)
        try { Set-Status 'failed' '' ("the engine build stopped with an unexpected error: " + $_.Exception.Message) 'tools' } catch { }
    }
    $code = 1
} finally {
    try { if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue } } catch { }
    if ($lockStream) { $lockStream.Dispose() }
}
exit $code
