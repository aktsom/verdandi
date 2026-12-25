// P2r/P2s: on/off per MIDI PORT in the monitor of the Windows MIDI layer (midi_monitor.cc), with a fake WinMM backend and a fake device layer that counts what it would open and close: a port that is off keeps its slot and
// opens nothing; each port has its own switch (the other ports of the device are not touched); switching opens and closes exactly once; the file is shared by programs, kept across a restart, and a P2r file keeps working.
//   g++ -std=c++17 -Wall -Wextra -I matron/src linux/tests/midi_onoff_test.cpp matron/src/platform/windows/midi/midi_monitor.cc -lpthread -o /tmp/midi_onoff_test && /tmp/midi_onoff_test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "platform/windows/midi/midi_monitor.h"
#include "platform/windows/midi/midi_devices_conf.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static std::vector<std::string> INS, OUTS;
static int list(int input, char names[][64], int max) {
    auto &v = input ? INS : OUTS;
    int n = 0;
    for (auto &s : v) { if (n < max) snprintf(names[n++], 64, "%s", s.c_str()); }
    return n;
}
static vmidi_backend BE = {"fake", list, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};

// the fake device layer: what norns does with add / remove (device_midi_win.inc: a port that is off is registered with no port open; Lua keeps the slot by name; add skips ports that are listed already)
struct Reg { std::string key, label; int port; bool off; bool open; };
static std::vector<Reg> REG;
static std::map<std::string, int> SLOT;   // label -> slot number, kept after the port went (norns' vport name)
static int NEXT_SLOT = 1, OPENS = 0, CLOSES = 0;
static std::map<std::string, int> OPENS_BY, CLOSES_BY; // label -> times
static void add(const char *key, const char *name) {
    vmidi_found f;
    if (!vmidi_monitor_find(key, &f)) return;
    for (int k = 0; k < f.nports; k++) {
        if (f.in_idx[k] < 0 && f.out_idx[k] < 0) continue;
        std::string label = f.nports > 1 ? std::string(name) + " " + std::to_string(k + 1) : name;
        if (!SLOT.count(label)) SLOT[label] = NEXT_SLOT++;
        bool already = false;
        for (auto &r : REG) already = already || (r.key == key && r.port == k);
        if (already) continue;
        if (f.port_off[k]) REG.push_back({key, label, k, true, false});
        else { REG.push_back({key, label, k, false, true}); OPENS++; OPENS_BY[label]++; }
    }
}
static void rem(const char *key) {
    for (size_t i = 0; i < REG.size();) {
        if (REG[i].key == key) { if (REG[i].open) { CLOSES++; CLOSES_BY[REG[i].label]++; } REG.erase(REG.begin() + i); }
        else i++;
    }
}
static void rem_port(const char *key, int port) {
    for (size_t i = 0; i < REG.size(); i++)
        if (REG[i].key == key && REG[i].port == port) { if (REG[i].open) { CLOSES++; CLOSES_BY[REG[i].label]++; } REG.erase(REG.begin() + i); return; }
}
static int ports_listed(const char *key) { int n = 0; for (auto &r : REG) n += r.key == key; return n; }
static vmidi_sink SINK = {add, rem, ports_listed, rem_port};
static int open_count_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.open && r.label.compare(0, prefix.size(), prefix) == 0; return n; }
static int off_count_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.off && r.label.compare(0, prefix.size(), prefix) == 0; return n; }
static const char *MID = "winmm:midronome";
static const char *PUSH = "winmm:ableton push 2";

static void devices() {
    INS = {"Midronome", "MIDIIN2 (Midronome)", "MIDIIN3 (Midronome)", "Arturia BeatStep Pro", "Ableton Push 2", "MIDIIN2 (Ableton Push 2)"};
    OUTS = {"Midronome", "Arturia BeatStep Pro", "Ableton Push 2", "MIDIOUT2 (Ableton Push 2)"};
}

// the child of the restart test: a new program. prints what its monitor did with the file
static int child(const char *path) {
    vmidi_monitor_init(&BE, &SINK, NULL);
    vmidi_monitor_set_devices_conf(path);
    devices();
    vmidi_monitor_scan();
    printf("mid_open=%d mid_off=%d m1=%d m2=%d m3=%d beat_open=%d push_open=%d\n", open_count_of("Midronome"), off_count_of("Midronome"),
           off_count_of("Midronome 1"), off_count_of("Midronome 2"), off_count_of("Midronome 3"), open_count_of("Arturia"), open_count_of("Ableton Push 2"));
    return 0;
}
static std::string run_child(const char *self, const std::string &path) {
    std::string cmd = std::string(self) + " child " + path;
    FILE *p = popen(cmd.c_str(), "r");
    char buf[300] = "";
    if (p) { if (!fgets(buf, sizeof buf, p)) buf[0] = 0; pclose(p); }
    return buf;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "child") == 0) return child(argv[2]);
    char tmpl[] = "/tmp/onoffXXXXXX";
    std::string dir = mkdtemp(tmpl), path = dir + "/midi_devices.conf";

    vmidi_monitor_init(&BE, &SINK, NULL);
    devices();
    // 0. without a file nothing is off, and everything is opened as before (the standalone's old behaviour)
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome") == 3 && open_count_of("Arturia") == 1 && open_count_of("Ableton Push 2") == 2 && OPENS == 6, "no file: every port is opened (%d)", OPENS);
    CHECK(!vmidi_monitor_key_off(MID) && !vmidi_monitor_port_off("Midronome 2"), "no file: nothing is off");
    CHECK(vmidi_monitor_set_off(MID, 1, 1) == 0, "no file: nothing can be switched (the old behaviour)");

    // 1. the owner's P2r file: migrated=midi_ignore and off*=Midronome. All three Midronome ports are off from the first scan on; the rest is as before
    {
        FILE *f = fopen(path.c_str(), "w");
        fputs("# Verdandi: MIDI devices that are switched off (SYSTEM > DEVICES > MIDI, E3). Written by the page; one file for the standalone and every plug-in instance.\nmigrated=midi_ignore\noff*=Midronome\n", f);
        fclose(f);
    }
    int o0 = OPENS, c0 = CLOSES;
    int slot_before[3] = {SLOT["Midronome 1"], SLOT["Midronome 2"], SLOT["Midronome 3"]};
    vmidi_monitor_set_devices_conf(path.c_str());
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 3 && OPENS == o0, "P2r file: the three Midronome ports close once (%d), nothing opens", CLOSES - c0);
    CHECK(off_count_of("Midronome") == 3 && open_count_of("Midronome") == 0 && open_count_of("Arturia") == 1 && open_count_of("Ableton Push 2") == 2, "P2r file: three rows off in their slots, the other devices untouched");
    CHECK(SLOT["Midronome 1"] == slot_before[0] && SLOT["Midronome 2"] == slot_before[1] && SLOT["Midronome 3"] == slot_before[2], "P2r file: the slots are the same");
    CHECK(vmidi_monitor_port_off("Midronome 1") && vmidi_monitor_port_off("Midronome 2") && vmidi_monitor_port_off("Midronome 3") && vmidi_monitor_port_off("Midronome"), "all three names and the device say off");

    // 2. switch ONE port on: only that port opens, once; the others stay off and are not touched
    o0 = OPENS; c0 = CLOSES;
    CHECK(vmidi_monitor_set_off(MID, 1, 0) == 1, "port 2 on");
    vmidi_monitor_scan();
    CHECK(OPENS - o0 == 1 && CLOSES == c0, "only one port opened, none closed (opens %d closes %d)", OPENS - o0, CLOSES - c0);
    CHECK(open_count_of("Midronome 2") == 1 && off_count_of("Midronome 1") == 1 && off_count_of("Midronome 3") == 1, "port 2 is on, 1 and 3 still off");
    CHECK(!vmidi_monitor_port_off("Midronome 2") && vmidi_monitor_port_off("Midronome 1") && vmidi_monitor_port_off("Midronome 3"), "the names say the same per port");
    CHECK(!vmidi_monitor_port_off("Midronome"), "the whole device is not off any more");
    CHECK(SLOT["Midronome 2"] == slot_before[1], "same slot");
    vmidi_monitor_scan();
    CHECK(OPENS - o0 == 1 && CLOSES == c0, "a scan again changes nothing");

    // 3. the three are independent: switch 2 off again, 1 on
    o0 = OPENS; c0 = CLOSES;
    CHECK(vmidi_monitor_set_off(MID, 1, 1) == 1 && vmidi_monitor_set_off(MID, 1, 1) == 1, "port 2 off (twice)");
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 1 && OPENS == o0 && off_count_of("Midronome") == 3, "port 2 closed once, off twice = one close");
    CHECK(vmidi_monitor_set_off(MID, 0, 0) == 1, "port 1 on");
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome 1") == 1 && off_count_of("Midronome 2") == 1 && off_count_of("Midronome 3") == 1, "port 1 on, 2 and 3 off");
    CHECK(OPENS_BY["Midronome 3"] == 1 && CLOSES_BY["Midronome 1"] == 1 && CLOSES_BY["Midronome 3"] == 1, "port 3 was closed once and not opened again");

    // 4. the Push: switching the User port (port 2) leaves the Live port (port 1) alone: no close, no open
    o0 = OPENS; c0 = CLOSES;
    int push1_closes = CLOSES_BY["Ableton Push 2 1"];
    CHECK(vmidi_monitor_set_off(PUSH, 1, 1) == 1, "Push port 2 off");
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 1 && CLOSES_BY["Ableton Push 2 2"] == 1 && CLOSES_BY["Ableton Push 2 1"] == push1_closes && OPENS == o0, "only the second Push port was closed");
    CHECK(open_count_of("Ableton Push 2 1") == 1 && off_count_of("Ableton Push 2 2") == 1, "Push: Live port open, User port off");
    CHECK(vmidi_monitor_set_off(PUSH, 1, 0) == 1, "Push port 2 on");
    vmidi_monitor_scan();
    CHECK(open_count_of("Ableton Push 2") == 2 && CLOSES_BY["Ableton Push 2 1"] == push1_closes, "both open again, the first one never closed");

    // 5. the file is kept: a program that starts now finds exactly this state (restart, and the same file for a second program)
    std::string out = run_child(argv[0], path);
    CHECK(out.find("mid_open=1 mid_off=2 m1=0 m2=1 m3=1 beat_open=1 push_open=2") == 0, "a new program: port 1 on, 2 and 3 off, BeatStep and Push open: '%s'", out.c_str());

    // 6. another program switches the BeatStep off (writes the file): this one sees it at the next scan
    {
        vmidi::devconf::Store st;
        vmidi::devconf::load(path, &st);
        st.off.push_back("Arturia BeatStep Pro");
        vmidi::devconf::save(path, st);
    }
    int c1 = CLOSES;
    vmidi_monitor_scan();
    CHECK(CLOSES - c1 == 1 && off_count_of("Arturia") == 1 && open_count_of("Arturia") == 0, "a switch made by another program is picked up at the next scan");

    // 7. unplugged while off: it leaves the list, the off stays by its name, plugged in again it is off and opens nothing
    CHECK(vmidi_monitor_set_off(MID, 2, 1) == 1 && vmidi_monitor_set_off(MID, 0, 1) == 1, "ports 1 and 3 off");
    vmidi_monitor_scan();
    devices();
    INS = {"Arturia BeatStep Pro", "Ableton Push 2", "MIDIIN2 (Ableton Push 2)"};
    OUTS = {"Arturia BeatStep Pro", "Ableton Push 2", "MIDIOUT2 (Ableton Push 2)"};
    vmidi_monitor_scan();
    CHECK(ports_listed(MID) == 0 && !vmidi_monitor_present(MID), "unplugged: the device left the list");
    int o2 = OPENS;
    devices();
    vmidi_monitor_scan();
    CHECK(OPENS == o2 && off_count_of("Midronome") == 3 && open_count_of("Midronome") == 0, "plugged in again: all three ports off, in their slots, nothing opened");
    CHECK(SLOT["Midronome 1"] == slot_before[0] && SLOT["Midronome 3"] == slot_before[2], "plugged in again: the same slots");
    CHECK(vmidi_monitor_port_off("Midronome 2"), "and it is off by its name");

    // 8. ANY (the plug-in's "*"): every port that is on is opened; a port that is off stays closed in its slot
    vmidi_monitor_set_allow("*");
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome") == 0 && off_count_of("Midronome") == 3, "ANY: ports that are off stay closed");
    CHECK(vmidi_monitor_set_off("winmm:arturia beatstep pro", 0, 0) == 1, "BeatStep on");
    vmidi_monitor_scan();
    CHECK(open_count_of("Arturia") == 1, "ANY: a port that is on is opened");
    // ANY with ONE Midronome port on: that port opens, the others do not
    CHECK(vmidi_monitor_set_off(MID, 1, 0) == 1, "Midronome port 2 on");
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome 2") == 1 && open_count_of("Midronome") == 1 && off_count_of("Midronome") == 2, "ANY: only the port that is on is open");
    vmidi_monitor_set_off(MID, 1, 1);
    vmidi_monitor_scan();
    // a DEVICE row that names a port of the device that is off (the plug-in): registered, closed
    vmidi_monitor_set_allow("Midronome 2");
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome") == 0, "a mapping that names a port that is off opens nothing");
    CHECK(vmidi_monitor_port_off("Midronome 2"), "and the port says off for the row");
    vmidi_monitor_set_off(MID, 1, 0);
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome 2") == 1 && vmidi_monitor_port_off("Midronome 1") && !vmidi_monitor_port_off("Midronome 2"), "switched on: the named port opens, a port that is not named stays off");
    vmidi_monitor_set_allow(NULL);

    // 9. a new device (never seen) takes the next free slot and starts on
    {
        int next = NEXT_SLOT;
        INS.push_back("New Synth");
        OUTS.push_back("New Synth");
        vmidi_monitor_scan();
        CHECK(SLOT["New Synth"] == next && open_count_of("New Synth") == 1 && !vmidi_monitor_port_off("New Synth"), "a new device takes the next free slot and is on");
    }

    // 10. two ports with the same name (identical devices): one switch for both
    {
        INS.push_back("Twin"); INS.push_back("Twin");
        OUTS.push_back("Twin"); OUTS.push_back("Twin");
        vmidi_monitor_scan();
        CHECK(open_count_of("Twin") == 2, "two identical devices are both open (%d)", open_count_of("Twin"));
        CHECK(vmidi_monitor_set_off("winmm:twin", 0, 1) == 1, "switch one");
        vmidi_monitor_scan();
        CHECK(open_count_of("Twin") == 0 && off_count_of("Twin") == 2, "the identical one is off with it");
    }

    // 11. an unknown key or port, and a file that cannot be written
    CHECK(vmidi_monitor_set_off("winmm:not there", 0, 1) == 0, "a device that is not in the last scan is not switched");
    CHECK(vmidi_monitor_set_off(MID, 7, 1) == 0, "a port that is not there is not switched");
    vmidi_monitor_set_devices_conf((dir + "/gone/midi_devices.conf").c_str());
    vmidi_monitor_scan();
    CHECK(vmidi_monitor_set_off("winmm:arturia beatstep pro", 0, 1) == -1, "a file that cannot be written says so");

    // 12. P2v: the plug-in's own device "Verdandi host" is switched by its exact name, through the same file (the other devices are not touched, and the page's word follows the file)
    {
        vmidi_monitor_set_devices_conf(path.c_str());
        vmidi_monitor_scan();
        CHECK(!vmidi_monitor_port_off("Verdandi host"), "the host device is on to start with");
        const int arturia_open = open_count_of("Arturia");
        CHECK(vmidi_monitor_name_set_off("Verdandi host", 1) == 1, "switch the host device off");
        CHECK(vmidi_monitor_port_off("Verdandi host") == 1, "the page's word reads off");
        vmidi_monitor_scan();
        CHECK(open_count_of("Arturia") == arturia_open, "no other device is touched");
        {
            vmidi::devconf::Store st;
            vmidi::devconf::load(path, &st);
            bool has = false;
            for (auto &l : st.off) has = has || l == "Verdandi host";
            CHECK(has, "the file holds the exact name 'Verdandi host'");
        }
        CHECK(vmidi_monitor_name_set_off("Verdandi host", 0) == 1 && !vmidi_monitor_port_off("Verdandi host"), "switch it on again");
        CHECK(vmidi_monitor_name_set_off("Verdandi host", 0) == 1, "on twice is fine");
        vmidi_monitor_set_devices_conf("");
        CHECK(vmidi_monitor_name_set_off("Verdandi host", 1) == 0, "without a file nothing can be switched (the old behaviour)");
    }

    printf(fails == 0 ? "midi_onoff: all passed\n" : "midi_onoff: %d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
