// midi_outputs_conf.h: MIDI PORTS, step 1 (the plug-in's companion only). Which OUTPUT ports of the system this instance has switched ON (SYSTEM > DEVICES > MIDI, E3). Every output port of the system is listed
// there, off until the owner switches it on; the choice belongs to the project: the file lives in the instance's own home (midi_outputs.conf) and is part of the project's snapshot (core/companion_snapshot.lua),
// so it is saved and restored with the project and nothing is kept for the user as a whole. Windows only in use (midi_monitor.cc); the part that has no system calls is tested on Linux (linux/tests/midi_outputs_test.cpp).
//   # comment
//   on=loopMIDI Port        this output port is on: the exact port name Windows gives, compared without case, blanks, "_" and "-"
// unknown lines are ignored and not written back. A port that is not named is off.
#pragma once

#include <string>
#include <vector>

#include "midi_devices_conf.h"

namespace vmidi {
namespace outconf {

struct Store {
    std::vector<std::string> on;
};

static inline Store parse(const std::string &text) {
    Store s;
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
        if (k == "on" && !v.empty()) s.on.push_back(v);
    }
    return s;
}

static inline std::string serialize(const Store &s) {
    std::string t = "# Verdandi: MIDI output ports switched ON in this plug-in instance (SYSTEM > DEVICES > MIDI, E3). Kept with the project.\n";
    for (const auto &n : s.on) t += "on=" + n + "\n";
    return t;
}

static inline bool is_on(const Store &s, const std::string &name) {
    for (const auto &l : s.on)
        if (devconf::exact(l, name)) return true;
    return false;
}

static inline void set_on(Store *s, const std::string &name, bool on) {
    s->on.erase(std::remove_if(s->on.begin(), s->on.end(), [&](const std::string &l) { return devconf::exact(l, name); }), s->on.end());
    if (on) s->on.push_back(name);
}

static inline bool load(const std::string &path, Store *s) {
    std::string t;
    if (!devconf::read_text(path, &t)) {
        *s = Store();
        return false;
    }
    *s = parse(t);
    return true;
}

static inline bool save(const std::string &path, const Store &s) { return devconf::write_atomic(path, serialize(s)); }

} // namespace outconf
} // namespace vmidi
