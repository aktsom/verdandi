#!/usr/bin/env bash
# windows/ci/preflight.sh (M48): sourced by smoke-m1.sh. does norns.exe start at all? the program is started headless once, for a short time, and norns.log must have the line
# "Verdandi Windows build ..." (the first line norns.exe writes) within PREFLIGHT_WAIT seconds. when it does not, there is no point in running the 90 minutes of checks that follow (each one waits for
# something that never comes: on 2026-11-28 the checks of a build of the same source ran into their time limit, 100 minutes, with nothing in norns.log): the step says what it can see (the processes, the
# modules norns.exe had loaded, the Application event log of Windows, the files of the program folder) and the job stops at once.
# needs (from smoke-m1.sh): APP, EXE, WORK, native(), seed_home(). PREFLIGHT_WAIT (default 45) and PREFLIGHT_RUN (default 40) are seconds.
# shellcheck disable=SC2329

preflight_diag() { # the program folder, the home
    local app="$1" home="$2" ps1
    echo "--- norns.log (all of it):"
    if [ -s "$home/logs/norns.log" ]; then cat "$home/logs/norns.log"; else echo "(empty or missing: norns.exe wrote nothing)"; fi
    # a program that crashes at its start leaves a report: matron's own (logs/crash/*.txt, the exception code, the address and the stack, and a .dmp). the unhandled-exception filter returns to Windows, whose
    # error handling (WerFault) can hold the dying process for a long time with one thread waiting, nothing in the log and no window: what the CI saw on 2026-11-29 (norns.exe, all its DLLs loaded, dbgcore.dll
    # loaded, one thread in "Wait, UserRequest", CPU 0)
    echo "--- the crash reports of matron (logs/crash):"
    if ls "$home/logs/crash"/* > /dev/null 2>&1; then
        ls -l "$home/logs/crash"
        local f
        for f in "$home/logs/crash"/*.txt; do
            [ -f "$f" ] || continue
            echo "=== $f"
            head -n 80 "$f"
        done
    else
        echo "(none: no crash report was written)"
    fi
    echo "--- launcher.log (last 30 lines):"
    tail -n 30 "$home/logs/launcher.log" 2> /dev/null || echo "(missing)"
    echo "--- what the launcher printed:"
    cat "$WORK/preflight-launcher.txt" 2> /dev/null | head -n 30
    if command -v tasklist > /dev/null 2>&1; then
        echo "--- tasklist (this program's processes):"
        tasklist 2> /dev/null | grep -i -E "norns|ws-wrapper|verdandi|sclang|scsynth|maiden|WerFault" || echo "(none)"
    fi
    if command -v powershell.exe > /dev/null 2>&1; then
        ps1="$WORK/preflight-diag.ps1"
        cat > "$ps1" << 'PS'
param([string]$App)
$ErrorActionPreference = 'Continue'
"--- the processes of the program: id, CPU seconds, threads, memory"
Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -match 'norns|ws-wrapper|Verdandi|sclang|scsynth|maiden|WerFault' } |
    Format-Table Id, ProcessName, Responding, CPU, @{n='Threads';e={$_.Threads.Count}}, @{n='MB';e={[int]($_.WorkingSet64/1MB)}}, StartTime -AutoSize | Out-String -Width 200
foreach ($p in @(Get-Process -Name norns -ErrorAction SilentlyContinue)) {
    "--- norns.exe $($p.Id): the modules it has loaded (a loader that stops shows its last one)"
    try { $p.Modules | Select-Object ModuleName, @{n='KB';e={[int]($_.ModuleMemorySize/1KB)}} | Format-Table -AutoSize | Out-String -Width 200 } catch { "(could not list: $_)" }
    "--- its threads by state and wait reason"
    $p.Threads | Group-Object ThreadState, WaitReason | Select-Object Count, Name | Format-Table -AutoSize | Out-String -Width 200
}
"--- the windows of norns.exe (a message box that waits for a click shows its title and text here)"
Add-Type -TypeDefinition @'
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public class VerdandiWin {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    public static List<string> Of(int pid) {
        var r = new List<string>();
        EnumWindows((h, l) => {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p != (uint)pid) return true;
            var t = new StringBuilder(512); var c = new StringBuilder(128);
            GetWindowText(h, t, 512); GetClassName(h, c, 128);
            r.Add("window class=" + c + " visible=" + IsWindowVisible(h) + " title=[" + t + "]");
            EnumChildWindows(h, (ch, l2) => {
                var ct = new StringBuilder(2048); var cc = new StringBuilder(128);
                GetWindowText(ch, ct, 2048); GetClassName(ch, cc, 128);
                r.Add("    child class=" + cc + " text=[" + ct + "]");
                return true;
            }, IntPtr.Zero);
            return true;
        }, IntPtr.Zero);
        return r;
    }
}
'@
foreach ($p in @(Get-Process -Name norns -ErrorAction SilentlyContinue)) { "norns.exe $($p.Id):"; [VerdandiWin]::Of($p.Id) }
"--- services that a font or audio call may wait for"
Get-Service -Name FontCache, 'FontCache3.0.0.0', Audiosrv, AudioEndpointBuilder, Themes -ErrorAction SilentlyContinue | Format-Table Name, Status, StartType -AutoSize | Out-String -Width 200
"--- Windows Application event log of the last 5 minutes: errors, and anything about error reporting or hangs"
Get-WinEvent -FilterHashtable @{LogName='Application'; StartTime=(Get-Date).AddMinutes(-5)} -MaxEvents 60 -ErrorAction SilentlyContinue |
    Where-Object { $_.Level -le 2 -or $_.ProviderName -match 'Error|Hang|WER|Fault' } | Select-Object -First 15 |
    Format-List TimeCreated, ProviderName, Id, Message | Out-String -Width 200
"--- the DLLs and exe files of the program folder (size, version)"
Get-ChildItem -LiteralPath $App -Recurse -File -Include *.dll, norns.exe, ws-wrapper.exe, Verdandi.exe -ErrorAction SilentlyContinue |
    Select-Object Name, Length, @{n='Version';e={$_.VersionInfo.FileVersion}} | Format-Table -AutoSize | Out-String -Width 200
PS
        echo "--- Windows' view:"
        powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$(native "$ps1")" -App "$(native "$app")" 2>&1 | head -n 200
    fi
    # the stacks of norns.exe's threads: where it waits. cdb (Debugging Tools for Windows) attaches without stopping it; without symbols it still names the exported function of each frame (ntdll, DWrite, ...)
    local cdb pid
    for cdb in "/c/Program Files (x86)/Windows Kits/10/Debuggers/x64/cdb.exe" "/c/Program Files/Windows Kits/10/Debuggers/x64/cdb.exe" "/c/Program Files (x86)/Windows Kits/11/Debuggers/x64/cdb.exe"; do
        [ -x "$cdb" ] && break
        cdb=""
    done
    pid="$(tasklist 2> /dev/null | tr -d '\r' | awk 'tolower($1) == "norns.exe" { print $2; exit }')"
    if [ -n "$cdb" ] && [ -n "$pid" ]; then
        echo "--- the stacks of norns.exe $pid (cdb, no symbols: the names are the exports of each module):"
        timeout 60 "$cdb" -pv -p "$pid" -y "$(native "$WORK")" -c "~*kn 30;q" 2>&1 | head -n 120
    else
        echo "--- the stacks of norns.exe: not taken (cdb.exe: '${cdb:-not on this runner}', norns.exe process: '${pid:-none}')"
    fi
}

preflight_norns() {
    local home="$WORK/user home preflight" wait="${PREFLIGHT_WAIT:-45}" run="${PREFLIGHT_RUN:-40}" i pid ok=0
    rm -rf "$home"
    mkdir -p "$home"
    seed_home "$home"
    echo "preflight: the program is started headless for at most $run s; norns.exe must write its first line within $wait s"
    "$APP/Verdandi$EXE" --headless --exit-after="$run" --home="$(native "$home")" > "$WORK/preflight-launcher.txt" 2>&1 &
    pid=$!
    for ((i = 0; i < wait; i++)); do
        if grep -a -q '^Verdandi Windows build' "$home/logs/norns.log" 2> /dev/null; then
            ok=1
            break
        fi
        sleep 1
    done
    if [ "$ok" -eq 1 ]; then
        echo "found: norns.exe wrote its first line after $i s: $(grep -a -m1 '^Verdandi Windows build' "$home/logs/norns.log")"
    else
        echo "NOT FOUND: norns.exe wrote nothing to norns.log within $wait s (the line 'Verdandi Windows build ...' is missing): the program does not start, so the checks that follow would all fail the same way and wait for their time limits"
        preflight_diag "$APP" "$home"
    fi
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe //IM maiden.exe > /dev/null 2>&1 || true; fi
    kill "$pid" 2> /dev/null || true
    wait "$pid" 2> /dev/null || true
    [ "$ok" -eq 1 ]
}
