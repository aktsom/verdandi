// the ONE place where the plug-in starts another program: norns-companion.exe (stage P1). The plug-in starts it when audio is activated, never while the host scans.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace companion {

struct Proc {
#ifdef _WIN32
    void *handle = nullptr;
    unsigned long pid = 0;
#else
    int pid = 0;
#endif
    bool valid() const {
#ifdef _WIN32
        return handle != nullptr;
#else
        return pid > 0;
#endif
    }
};

// where the companion runtime is: the environment VERDANDI_COMPANION_DIR, or the folder named in runtime.txt (written by install.cmd). empty + a reason when it is not found
std::string findRuntimeDir(std::string &why);
std::string companionExe(const std::string &dir);
// starts the program with these arguments. the child ends when the DAW ends (Windows: a job object that kills on close)
bool launchProgram(const std::string &exe, const std::vector<std::string> &args, Proc &out, std::string &err);
// true while it runs; false and its exit code when it ended
bool procAlive(Proc &p, int *exitCode);
void procKill(Proc &p);
void procClose(Proc &p);

} // namespace companion
