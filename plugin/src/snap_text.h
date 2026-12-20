// P2k: the settings snapshot text ("VSNAP1\n" then "@@ <length> <relative path>\n<bytes>\n" per file, lua/core/companion_snapshot.lua, matron/.../comp_snap.h).
// Entries whose path starts with "restart/" are for a restart of the companion only (the look, the MIDI MAP settings, the detached screen's place): the plug-in keeps them while it runs and hands
// them to the next start of the companion, but it never writes them into the project (what a saved project restores does not change).
#pragma once
#include <cstdlib>
#include <cstring>
#include <string>

namespace companion {

inline std::string dropRestartOnly(const std::string &snap) {
    if (snap.compare(0, 7, "VSNAP1\n") != 0) return snap;
    std::string out = "VSNAP1\n";
    size_t p = 7;
    while (p < snap.size()) {
        if (snap.compare(p, 3, "@@ ") != 0) return snap; // not understood: kept as it is
        size_t q = p + 3;
        char *e = nullptr;
        unsigned long len = std::strtoul(snap.c_str() + q, &e, 10);
        if (e == snap.c_str() + q || *e != ' ') return snap;
        size_t nameStart = (size_t)(e - snap.c_str()) + 1;
        size_t nl = snap.find('\n', nameStart);
        if (nl == std::string::npos) return snap;
        size_t dataStart = nl + 1, end = dataStart + len;
        if (end > snap.size()) return snap;
        if (end < snap.size() && snap[end] == '\n') end++;
        if (snap.compare(nameStart, 8, "restart/") != 0) out.append(snap, p, end - p);
        p = end;
    }
    return out;
}

} // namespace companion
