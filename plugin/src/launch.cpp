#include "launch.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace companion {

#ifdef _WIN32
static std::wstring widen(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string narrow(const std::wstring &w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
#endif

std::string findRuntimeDir(std::string &why) {
#ifdef _WIN32
    { // the operating system's environment, not the C runtime's copy of it (this DLL has its own runtime, which saw the environment only when it was loaded)
        wchar_t ev[1200];
        DWORD n = GetEnvironmentVariableW(L"VERDANDI_COMPANION_DIR", ev, 1200);
        if (n > 0 && n < 1200) return narrow(ev);
    }
#else
    if (const char *e = std::getenv("VERDANDI_COMPANION_DIR")) {
        if (*e) return e;
    }
#endif
#ifdef _WIN32
    const wchar_t *pd = _wgetenv(L"ProgramData");
    if (!pd || !*pd) {
        why = "the folder ProgramData is not known";
        return "";
    }
    std::wstring path = std::wstring(pd) + L"\\Verdandi Companion Test\\runtime.txt";
    FILE *f = _wfopen(path.c_str(), L"rb");
    if (!f) {
        why = "the Verdandi runtime is not installed (no " + narrow(path) + "): run install.cmd of the zip that has the folder 'runtime'";
        return "";
    }
    char buf[1200] = {0};
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    std::string dir(buf);
    while (!dir.empty() && (dir.back() == '\n' || dir.back() == '\r' || dir.back() == ' ')) dir.pop_back();
    size_t nl = dir.find('\n');
    if (nl != std::string::npos) dir.resize(nl);
    while (!dir.empty() && (dir.back() == '\r' || dir.back() == ' ')) dir.pop_back();
    if (dir.empty()) why = "runtime.txt is empty";
    return dir;
#else
    why = "no VERDANDI_COMPANION_DIR (the runtime folder) is set";
    return "";
#endif
}

std::string companionExe(const std::string &dir) {
#ifdef _WIN32
    return dir + "\\norns-companion.exe";
#else
    return dir + "/norns-companion";
#endif
}

#ifdef _WIN32
static HANDLE jobObject() {
    static HANDLE job = []() -> HANDLE {
        HANDLE j = CreateJobObjectW(nullptr, nullptr);
        if (j) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
            memset(&info, 0, sizeof info);
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(j, JobObjectExtendedLimitInformation, &info, sizeof info);
        }
        return j;
    }();
    return job;
}

static std::wstring quote(const std::wstring &a) {
    if (a.find_first_of(L" \t\"") == std::wstring::npos && !a.empty()) return a;
    std::wstring q = L"\"";
    for (wchar_t c : a) {
        if (c == L'"') q += L'\\';
        q += c;
    }
    return q + L"\"";
}

bool launchProgram(const std::string &exe, const std::vector<std::string> &args, Proc &out, std::string &err) {
    std::wstring wexe = widen(exe);
    if (GetFileAttributesW(wexe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "the program is not there: " + exe;
        return false;
    }
    std::wstring cmd = quote(wexe);
    for (auto &a : args) cmd += L" " + quote(widen(a));
    std::wstring dir = wexe.substr(0, wexe.find_last_of(L"\\/"));
    STARTUPINFOW si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    std::vector<wchar_t> mut(cmd.begin(), cmd.end());
    mut.push_back(0);
    // CREATE_SUSPENDED: the child is in the job before it runs one instruction (so it can never outlive the DAW)
    if (!CreateProcessW(wexe.c_str(), mut.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        err = "Windows could not start it (error " + std::to_string(GetLastError()) + "); an antivirus program may have blocked it";
        return false;
    }
    if (HANDLE j = jobObject()) {
        if (!AssignProcessToJobObject(j, pi.hProcess)) {
            // (the host may already be in a job that does not allow this: the companion also stops by itself when the plug-in's heartbeat stops)
        }
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    out.handle = pi.hProcess;
    out.pid = pi.dwProcessId;
    return true;
}

bool procAlive(Proc &p, int *exitCode) {
    if (!p.handle) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess((HANDLE)p.handle, &code)) return false;
    if (code == STILL_ACTIVE) return true;
    if (exitCode) *exitCode = (int)code;
    return false;
}
void procKill(Proc &p) {
    if (p.handle) {
        TerminateProcess((HANDLE)p.handle, 1);
        WaitForSingleObject((HANDLE)p.handle, 3000);
    }
}
void procClose(Proc &p) {
    if (p.handle) CloseHandle((HANDLE)p.handle);
    p.handle = nullptr;
    p.pid = 0;
}
#else
bool launchProgram(const std::string &exe, const std::vector<std::string> &args, Proc &out, std::string &err) {
    if (access(exe.c_str(), X_OK) != 0) {
        err = "the program is not there: " + exe;
        return false;
    }
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(exe.c_str()));
    for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0) {
        err = "fork failed";
        return false;
    }
    if (pid == 0) {
        execv(exe.c_str(), argv.data());
        _exit(127);
    }
    out.pid = pid;
    return true;
}
bool procAlive(Proc &p, int *exitCode) {
    if (p.pid <= 0) return false;
    int st = 0;
    pid_t r = waitpid(p.pid, &st, WNOHANG);
    if (r == 0) return true;
    if (exitCode) *exitCode = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
    p.pid = -1;
    return false;
}
void procKill(Proc &p) {
    if (p.pid > 0) {
        kill(p.pid, SIGKILL);
        int st;
        waitpid(p.pid, &st, 0);
        p.pid = -1;
    }
}
void procClose(Proc &p) { p.pid = 0; }
#endif

} // namespace companion
