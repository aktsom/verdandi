// P2k: the settings snapshot text ("VSNAP1\n" then "@@ <length> <relative path>\n<bytes>\n" per file, lua/core/companion_snapshot.lua, matron/.../comp_snap.h).
// Entries whose path starts with "restart/" are for a restart of the companion only (the look, the MIDI MAP settings, the detached screen's place): the plug-in keeps them while it runs and hands
// them to the next start of the companion, but it never writes them into the project (what a saved project restores does not change).
#pragma once
#include <cstdlib>
#include <cstring>
#include <string>

namespace companion {

// the entries of a snapshot without the ones that dropEntry(name) says no to (a text that is not understood is kept as it is)
template <class F> inline std::string filterEntries(const std::string &snap, F dropEntry) {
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
        if (!dropEntry(snap.substr(nameStart, nl - nameStart))) out.append(snap, p, end - p);
        p = end;
    }
    return out;
}

inline std::string dropRestartOnly(const std::string &snap) {
    return filterEntries(snap, [](const std::string &n) { return n.compare(0, 8, "restart/") == 0; });
}

// P2m: what counts as "the project's saved state changed" (the Live project gets its cross): the project's entries without the places of the windows (moving or sizing a window is not a change worth a save)
inline std::string dirtyView(const std::string &snap) {
    return filterEntries(snap, [](const std::string &n) {
        return n.compare(0, 8, "restart/") == 0 || n == "main-window.conf" || n == "grid-window.conf" || n == "arc-window.conf";
    });
}

} // namespace companion
