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

// MIDI PORTS step 1 (fix round 2): the text of one entry of a snapshot (for the log: which ports the project keeps). found = false when the entry is not there
inline std::string snapEntry(const std::string &snap, const std::string &rel, bool *found) {
    if (found) *found = false;
    if (snap.compare(0, 7, "VSNAP1\n") != 0) return "";
    size_t p = 7;
    while (p < snap.size()) {
        if (snap.compare(p, 3, "@@ ") != 0) return "";
        size_t q = p + 3;
        char *e = nullptr;
        unsigned long len = std::strtoul(snap.c_str() + q, &e, 10);
        if (e == snap.c_str() + q || *e != ' ') return "";
        size_t nameStart = (size_t)(e - snap.c_str()) + 1;
        size_t nl = snap.find('\n', nameStart);
        if (nl == std::string::npos) return "";
        size_t dataStart = nl + 1, end = dataStart + len;
        if (end > snap.size()) return "";
        if (snap.compare(nameStart, nl - nameStart, rel) == 0) {
            if (found) *found = true;
            return snap.substr(dataStart, len);
        }
        if (end < snap.size() && snap[end] == '\n') end++;
        p = end;
    }
    return "";
}

// the ports an entry "midi_outputs.conf" lists as on, as text for the log: 'loopMIDI', 'loop 02' (or "none"); "(the project holds no midi_outputs.conf)" when the entry is not there
inline std::string outputsForLog(const std::string &snap) {
    bool found = false;
    std::string t = snapEntry(snap, "midi_outputs.conf", &found);
    if (!found) return "(the snapshot holds no midi_outputs.conf: no port was switched on)";
    std::string out;
    size_t pos = 0;
    while (pos <= t.size()) {
        size_t e = t.find('\n', pos);
        if (e == std::string::npos) e = t.size();
        std::string l = t.substr(pos, e - pos);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.compare(0, 3, "on=") == 0 && l.size() > 3) out += (out.empty() ? "'" : ", '") + l.substr(3) + "'";
        pos = e + 1;
    }
    return out.empty() ? "midi_outputs.conf: no port on" : "midi_outputs.conf: ports on: " + out;
}

} // namespace companion
