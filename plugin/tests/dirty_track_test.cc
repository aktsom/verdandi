// P2m: when the plug-in tells the host that its state changed (DirtyTracker). g++ -std=c++17 -I plugin/src plugin/tests/dirty_track_test.cc
#include <cstdio>
#include "dirty_track.h"
using namespace companion;
static int fails = 0;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("FAIL: %s\n", m); } } while (0)
static std::string entry(const std::string &n, const std::string &d) { return "@@ " + std::to_string(d.size()) + " " + n + "\n" + d + "\n"; }
int main() {
    std::string params = entry("project-params.txt", "@script a\n\"x\": 1\n"), mods = entry("dust/data/system.mods", "mod\n");
    std::string win = entry("main-window.conf", "x=1\n"), midi = entry("midimap.conf", "global.dev=ANY\n"), box = entry("box.conf", "style=aluminium\n"), rs = entry("restart/screen-window.conf", "x=1\n");
    auto S = [&](std::string extra) { return "VSNAP1\n" + params + mods + extra; };
    DirtyTracker t;
    t.baseline(S(midi + box));                       // the project was opened
    t.companionStarted(1000);
    CHECK(!t.onSnapshot(S(midi + box + win), 2000), "opening a project: nothing changed (the first snapshots settle)");
    CHECK(!t.onSnapshot(S(midi + box), 40000), "after the settling: the same as the baseline: nothing");
    CHECK(!t.onSnapshot(S(midi + box + win), 41000), "a window moved: nothing");
    CHECK(!t.onSnapshot(S(midi + box + rs), 42000), "the detached screen's place (restart only): nothing");
    CHECK(!t.onSnapshot(S(midi + box), 43000), "again nothing");
    CHECK(t.onSnapshot(S(entry("midimap.conf", "global.dev=Ableton Push 2 2\n") + box), 50000), "DEVICE changed: the host is told");
    CHECK(!t.onSnapshot(S(entry("midimap.conf", "global.dev=ANY\n") + box), 51000) && t.raised(), "told once only until the host has saved");
    t.baseline(S(entry("midimap.conf", "global.dev=ANY\n") + box)); // saved
    CHECK(!t.raised(), "after the save the cross is gone");
    CHECK(!t.onSnapshot(S(entry("midimap.conf", "global.dev=ANY\n") + box), 60000), "nothing changed after the save: nothing");
    CHECK(t.onSnapshot(S(midi + entry("box.conf", "style=pixel\n")), 61000), "the box style changed: told");
    t.baseline(S(midi + entry("box.conf", "style=pixel\n")));
    CHECK(t.onSnapshot("VSNAP1\n" + params + entry("dust/data/system.mods", "mod\nmod2\n") + midi + entry("box.conf", "style=pixel\n"), 62000), "a mod enabled: told");
    t.baseline("VSNAP1\n" + params + entry("dust/data/system.mods", "mod\nmod2\n") + midi + entry("box.conf", "style=pixel\n"));
    t.companionStarted(70000); // a restart of the companion
    CHECK(!t.onSnapshot("VSNAP1\n" + entry("project-params.txt", "@script a\n\"x\": 2\n") + mods, 71000), "after a restart: the first snapshots only set the baseline");
    printf(fails ? "dirty_track: FAILED\n" : "dirty_track: all passed\n");
    return fails != 0;
}
