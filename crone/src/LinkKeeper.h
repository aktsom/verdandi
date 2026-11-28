// M47 (Linux desktop only, docs/port/phase-m47.md): the links between crone's mixer client and the softcut client are made once, at start (crone_main), and nothing looked at them again: when the
// softcut -> crone link did not come (or went later: a sound system that drops or reorders links) softcut played into nothing, with no line in the log. the keeper looks at them every second and makes
// a missing one again, and says so in the log: once for each link at the first look, and a link made again at most once a minute per link (a flapping link cannot flood the log). plain C++, no JACK here: the
// part that decides is a function that tests can call; the thread that does the JACK calls is in main.cpp
#pragma once

#include <map>
#include <string>
#include <vector>

namespace crone {
namespace LinkKeeper {

struct Link {
    std::string from, to; // JACK port names, "client:port": from is an output, to an input
    bool operator==(const Link &o) const { return from == o.from && to == o.to; }
    std::string key() const { return from + " -> " + to; }
};

// the links wanted of `want` that `have` does not have
inline std::vector<Link> missing(const std::vector<Link> &want, const std::vector<Link> &have) {
    std::vector<Link> m;
    for (const auto &w : want) {
        bool found = false;
        for (const auto &h : have) {
            if (h == w) {
                found = true;
                break;
            }
        }
        if (!found) {
            m.push_back(w);
        }
    }
    return m;
}

// what to say for a link: the log line, or "" for none. `seen` says whether this link was ever said before. kinds: 0 it is there at the look, 1 it was made now, 2 jack_connect said no (err)
struct Voice {
    std::map<std::string, double> last;
    std::map<std::string, bool> said;
    bool throttled(const std::string &key, double now) {
        auto it = last.find(key);
        if (it != last.end() && now - it->second < 60.0) {
            return true;
        }
        last[key] = now;
        return false;
    }
    std::string line(const Link &l, int kind, int err, double now) {
        const std::string k = l.key();
        if (kind == 0) { // there at a look: said once (the state of the start in the log)
            if (said[k]) {
                return "";
            }
            said[k] = true;
            return "crone: link " + l.from + " to " + l.to + " is there";
        }
        if (kind == 1) {
            bool again = said[k];
            said[k] = true;
            if (again && throttled(k, now)) {
                return "";
            }
            return std::string("crone: ") + (again ? "linked again " : "linked ") + l.from + " to " + l.to + (again ? " (it was gone)" : "");
        }
        if (throttled("fail " + k, now)) {
            return "";
        }
        return "crone: could not link " + l.from + " to " + l.to + " (jack_connect said " + std::to_string(err) + "); it is tried again";
    }
};

} // namespace LinkKeeper
} // namespace crone
