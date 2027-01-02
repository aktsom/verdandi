/* twins_hook.h: what the launcher (standalone) and the companion (every plug-in instance) do BEFORE sclang starts, for the script twins: ask twins-engine.exe to put the engine in place for this home (or take it away and
 * start the build on this PC when the script's source changed), and tell the Lua side where things are (VERDANDI_TWINS_*; lua/core/twins_shim.lua). Windows only. No effect when twins-engine.exe is not in the program folder.
 * The program runs a few hundred milliseconds (hashing about 1 MB, copying 300 KB); the build itself is a separate background process (twins-build.ps1). docs: plugin/docs/phase-twins-engine.md */
#pragma once
#include <windows.h>
#include <wchar.h>

typedef void (*twins_say_fn)(const char *text);
typedef void (*twins_env_fn)(const wchar_t *name, const wchar_t *value);

static void twins_fwd(const wchar_t *in, wchar_t *out, size_t n) {
    size_t i;
    for (i = 0; i + 1 < n && in[i]; i++) out[i] = in[i] == L'\\' ? L'/' : in[i];
    out[i] = 0;
}

/* home: the folder with dust\code\twins (the user's folder of the standalone, or the home of the plug-in instance); state_parent: %USERPROFILE%\Verdandi. returns the exit code of the tool (0 ok, 10 a build runs, 11 failed, 12 built, restart needed), -1 when there is no tool or twins */
static int twins_hook(const wchar_t *app, const wchar_t *home, const wchar_t *state_parent, twins_say_fn say, twins_env_fn setenv_w) {
    wchar_t tool[MAX_PATH * 2], state[MAX_PATH * 2], cmd[MAX_PATH * 8], fw[MAX_PATH * 2];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 1, attr;
    char msg[160];
    _snwprintf(tool, MAX_PATH * 2, L"%ls\\twins\\twins-engine.exe", app);
    attr = GetFileAttributesW(tool);
    if (attr == INVALID_FILE_ATTRIBUTES) return -1;
    _snwprintf(state, MAX_PATH * 2, L"%ls\\twins-engine", state_parent);
    CreateDirectoryW(state, NULL);
    _snwprintf(cmd, MAX_PATH * 8, L"\"%ls\" sync \"%ls\" \"%ls\" \"%ls\"", tool, home, app, state);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, app, &si, &pi)) {
        if (say) say("twins engine: twins-engine.exe could not be started");
        return -1;
    }
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) {
        if (say) say("twins engine: twins-engine.exe did not end in 60 s (left running)");
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return -1;
    }
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (code == 1) return -1; /* no twins in this home */
    _snprintf(msg, sizeof msg, "twins engine: checked before the engines start (exit %lu: 0 = in place, 10 = a build runs, 11 = failed, 12 = built but the old engine file is in use: restart; details in twins-engine.log in the twins-engine folder)", (unsigned long)code);
    if (say) say(msg);
    if (setenv_w) {
        setenv_w(L"VERDANDI_TWINS_STATE", (twins_fwd(state, fw, MAX_PATH * 2), fw));
        setenv_w(L"VERDANDI_TWINS_TOOL", (twins_fwd(tool, fw, MAX_PATH * 2), fw));
        setenv_w(L"VERDANDI_TWINS_APP", (twins_fwd(app, fw, MAX_PATH * 2), fw));
        setenv_w(L"VERDANDI_TWINS_HOME", (twins_fwd(home, fw, MAX_PATH * 2), fw));
    }
    return (int)code;
}
