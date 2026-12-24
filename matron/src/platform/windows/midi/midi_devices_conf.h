// midi_devices_conf.h: P2r. which MIDI devices are switched off (SYSTEM > DEVICES > MIDI, E3), the file that keeps it, and the one-time migration of midi_ignore= from audio.conf.
// The part that has no system calls except a file: tested on Linux (linux/tests/midi_devices_conf_test.cpp). Windows only in use (midi_win.cc); nothing of it is compiled into the Linux or macOS builds.
//
// the file (%USERPROFILE%\Verdandi\midi_devices.conf, one for the user: the standalone and every plug-in instance read the same one):
//   # comment
//   migrated=midi_ignore        the entries of audio.conf's midi_ignore= were taken over once; after that midi_ignore is not read any more
//   ports=1                     (P2s) every off= line below is ONE PORT, named as Windows names it. A file without this line is a P2r file: its off= lines name a whole device
//   off=MIDIIN2 (Midronome)     this port is off: the exact port name Windows gives (the input's name; the output's when the port has no input). Compared without case, blanks, "_" and "-".
//                               Two ports with the same name (identical devices) cannot be told apart and share the switch
//   off_device=Midronome        (a P2r file's off= lines, kept as they are) every port of the device of this name (without wrapper and number) is off, until one of its ports is switched
//   off*=UC MIDI                taken over from midi_ignore: off for every port whose name, or whose device's name, CONTAINS this (the rule midi_ignore had)
// When a port is switched ON that one of the last two kinds of line keeps off, that line goes and exact off= lines are written for the other ports it kept off.
// unknown lines are ignored and not written back.
#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <algorithm>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "platform/linux/midi_ignore.h"

namespace vmidi {
namespace devconf {

struct Store {
    bool migrated = false;
    std::vector<std::string> off;        // exact port names
    std::vector<std::string> off_device; // a whole device (the base name), from a P2r file
    std::vector<std::string> off_like;   // contains
};

static inline Store parse(const std::string &text) {
    Store s;
    bool ports_marker = false;
    std::vector<std::string> offs;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = midi_ignore::trim(text.substr(pos, e - pos));
        pos = e + 1;
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = midi_ignore::trim(line.substr(0, eq)), v = midi_ignore::trim(line.substr(eq + 1));
        if (k == "migrated") s.migrated = true;
        else if (k == "ports") ports_marker = true;
        else if (k == "off" && !v.empty()) offs.push_back(v);
        else if (k == "off_device" && !v.empty()) s.off_device.push_back(v);
        else if (k == "off*" && !v.empty()) s.off_like.push_back(v);
    }
    // a file of P2r has no ports= line: its off= lines name a whole device
    if (ports_marker) s.off = offs;
    else for (const auto &v : offs) s.off_device.push_back(v);
    return s;
}

static inline std::string serialize(const Store &s) {
    std::string t = "# Verdandi: MIDI ports that are switched off (SYSTEM > DEVICES > MIDI, E3). Written by the page; one file for the standalone and every plug-in instance.\n";
    if (s.migrated) t += "migrated=midi_ignore\n";
    t += "ports=1\n";
    for (const auto &n : s.off) t += "off=" + n + "\n";
    for (const auto &n : s.off_device) t += "off_device=" + n + "\n";
    for (const auto &n : s.off_like) t += "off*=" + n + "\n";
    return t;
}

static inline bool read_text(const std::string &path, std::string *out) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[4096];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out->append(buf, n);
    fclose(f);
    return true;
}

// a temporary file next to it, then a rename that replaces: another program never sees half a file
static inline bool write_atomic(const std::string &path, const std::string &text) {
    std::string tmp = path + ".tmp" + std::to_string((unsigned long)
#ifdef _WIN32
                                                          GetCurrentProcessId()
#else
                                                          getpid()
#endif
    );
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fflush(f) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(tmp.c_str());
        return false;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove(tmp.c_str());
        return false;
    }
#else
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        remove(tmp.c_str());
        return false;
    }
#endif
    return true;
}

// the time the file was last changed (0 = not there), as a number that changes when the file does
static inline long long stamp(const std::string &path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return 0;
    return (long long)st.st_mtime * 1000003LL + (long long)st.st_size;
}

static inline bool load(const std::string &path, Store *s) {
    std::string t;
    if (!read_text(path, &t)) {
        *s = Store();
        return false;
    }
    *s = parse(t);
    return true;
}

static inline bool save(const std::string &path, const Store &s) { return write_atomic(path, serialize(s)); }

static inline bool exact(const std::string &line, const std::string &name) { return midi_ignore::normalize(line) == midi_ignore::normalize(name); }

// one port as the monitor sees it. `name`: the exact name Windows gives the port (its input's, else its output's); `base`: the device's name without wrapper and number; `ids`: the names Windows gave this port
// (input and output) and the device's name, for a "contains" line
struct Seen {
    std::string name;
    std::string base;
    std::vector<std::string> ids;
};

static inline bool is_off(const Store &s, const Seen &p) {
    for (const auto &l : s.off)
        if (exact(l, p.name)) return true;
    for (const auto &l : s.off_device)
        if (exact(l, p.base)) return true;
    if (!s.off_like.empty()) {
        std::vector<std::string> all = p.ids;
        all.push_back(p.base);
        all.push_back(p.name);
        if (midi_ignore::matches(s.off_like, all)) return true;
    }
    return false;
}

// one-time migration: if the file has no marker, the entries of midi_ignore (";" list) become off* lines and the marker is written. returns true when it wrote. audio.conf is never touched
static inline bool migrate(const std::string &path, const char *midi_ignore_value) {
    Store s;
    load(path, &s);
    if (s.migrated) return false;
    for (const auto &e : midi_ignore::parseList(midi_ignore_value)) {
        bool have = false;
        for (const auto &x : s.off_like) have = have || midi_ignore::normalize(x) == midi_ignore::normalize(e);
        if (!have && !midi_ignore::normalize(e).empty()) s.off_like.push_back(e);
    }
    s.migrated = true;
    return save(path, s);
}


// the value of key= in the audio.conf of a folder ("" and *found false when there is none). Read only: audio.conf is never written by this code
static inline std::string conf_value_in(const std::string &dir, const char *key, bool *found) {
    *found = false;
    if (dir.empty()) return "";
    FILE *f = fopen((dir + "/audio.conf").c_str(), "r");
    if (!f) return "";
    char line[512];
    std::string out;
    size_t kl = strlen(key);
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            out = line + kl + 1;
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
            *found = true;
        }
    }
    fclose(f);
    return out;
}

// what a program does at its start: the first time it takes over midi_ignore= of <dir>/audio.conf into <dir>/midi_devices.conf (marker, once); afterwards nothing is read from audio.conf.
// `fallback_ignore` is the value found in another folder (the program's own HOME) when <dir>/audio.conf has none. returns 1 migrated now, 0 already done, -1 the file could not be written
static inline int startup(const std::string &dir, const char *fallback_ignore, std::string *taken) {
    std::string path = dir + "/midi_devices.conf";
    Store cur;
    load(path, &cur);
    if (cur.migrated) return 0;
    bool found = false;
    std::string ig = conf_value_in(dir, "midi_ignore", &found);
    if (!found && fallback_ignore) { ig = fallback_ignore; found = true; }
    if (taken) *taken = found ? ig : "";
    return migrate(path, found ? ig.c_str() : "") ? 1 : -1;
}

// switch ONE PORT on or off in the store. `ports` are all the ports of the last scan: a line that goes (a whole-device line or a "contains" line that kept this port off) is replaced by exact off= lines of the
// OTHER ports it kept off, so that nothing else turns on. A port with the same name as this one is this port (identical devices share the switch).
static inline void set_off(Store *s, const Seen &port, bool off, const std::vector<Seen> &ports) {
    if (off) {
        if (!is_off(*s, port)) s->off.push_back(port.name);
        return;
    }
    s->off.erase(std::remove_if(s->off.begin(), s->off.end(), [&](const std::string &l) { return exact(l, port.name); }), s->off.end());
    std::vector<std::string> gone_dev, gone_like;
    {
        std::vector<std::string> keep;
        for (const auto &l : s->off_device) (exact(l, port.base) ? gone_dev : keep).push_back(l);
        s->off_device = keep;
    }
    {
        std::vector<std::string> keep;
        std::vector<std::string> all = port.ids;
        all.push_back(port.base);
        all.push_back(port.name);
        for (const auto &l : s->off_like) (midi_ignore::matches(std::vector<std::string>{l}, all) ? gone_like : keep).push_back(l);
        s->off_like = keep;
    }
    for (const auto &o : ports) {
        if (exact(o.name, port.name)) continue;
        bool caught = false;
        for (const auto &l : gone_dev) caught = caught || exact(l, o.base);
        if (!caught) {
            std::vector<std::string> all = o.ids;
            all.push_back(o.base);
            all.push_back(o.name);
            for (const auto &l : gone_like) caught = caught || midi_ignore::matches(std::vector<std::string>{l}, all);
        }
        if (!caught) continue;
        bool have = false;
        for (const auto &x : s->off) have = have || exact(x, o.name);
        if (!have) s->off.push_back(o.name);
    }
}

} // namespace devconf
} // namespace vmidi
