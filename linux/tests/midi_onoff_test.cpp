// P2r: on/off per MIDI device in the monitor of the Windows MIDI layer (midi_monitor.cc), with a fake WinMM backend and a fake device layer that counts what it would open: a device that is off keeps its slot and opens
// nothing; switching opens and closes exactly once; the file is shared by programs and kept across a restart; ANY and the plug-in's named ports leave the devices that are off closed.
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

// the fake device layer: what norns does with add / remove (device_midi_win.inc: an off device is registered with no port; Lua keeps the slot by name)
struct Reg { std::string key, label; bool off; bool open; };
static std::vector<Reg> REG;
static std::map<std::string, int> SLOT;   // label -> slot number, kept after the device went (norns' vport name)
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
        for (auto &r : REG) already = already || (r.key == key && r.label == label);
        if (already) continue;
        if (f.off) REG.push_back({key, label, true, false});
        else { REG.push_back({key, label, false, true}); OPENS++; OPENS_BY[label]++; }
    }
}
static void rem(const char *key) {
    for (size_t i = 0; i < REG.size();) {
        if (REG[i].key == key) { if (REG[i].open) { CLOSES++; CLOSES_BY[REG[i].label]++; } REG.erase(REG.begin() + i); }
        else i++;
    }
}
static int ports_listed(const char *key) { int n = 0; for (auto &r : REG) n += r.key == key; return n; }
static vmidi_sink SINK = {add, rem, ports_listed};
static int open_count_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.open && r.label.compare(0, prefix.size(), prefix) == 0; return n; }
static int off_count_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.off && r.label.compare(0, prefix.size(), prefix) == 0; return n; }
static const char *MID = "winmm:midronome";

static void devices() {
    INS = {"Midronome", "MIDIIN2 (Midronome)", "MIDIIN3 (Midronome)", "Arturia BeatStep Pro"};
    OUTS = {"Midronome", "Arturia BeatStep Pro"};
}

// the child of the restart test: a new program. prints what its monitor did with the file
static int child(const char *path) {
    vmidi_monitor_init(&BE, &SINK, NULL);
    vmidi_monitor_set_devices_conf(path);
    devices();
    vmidi_monitor_scan();
    printf("mid_off=%d mid_open=%d mid_regs_off=%d beat_open=%d\n", vmidi_monitor_key_off(MID), open_count_of("Midronome"), off_count_of("Midronome"), open_count_of("Arturia"));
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
    CHECK(open_count_of("Midronome") == 3 && open_count_of("Arturia") == 1 && OPENS == 4, "no file: every port is opened (%d)", OPENS);
    CHECK(!vmidi_monitor_key_off(MID) && !vmidi_monitor_port_off("Midronome 2"), "no file: nothing is off");
    CHECK(vmidi_monitor_set_off(MID, 1) == 0, "no file: nothing can be switched (the old behaviour)");

    // 1. the file is set: the devices are as before; three ports of one device are one device
    vmidi_monitor_set_devices_conf(path.c_str());
    CHECK(vmidi_monitor_scan() == 0 && OPENS == 4 && CLOSES == 0, "a file with nothing in it changes nothing (opens %d closes %d)", OPENS, CLOSES);
    int slot_before[3] = {SLOT["Midronome 1"], SLOT["Midronome 2"], SLOT["Midronome 3"]};
    CHECK(slot_before[0] && slot_before[1] && slot_before[2], "the three ports have slots");

    // 2. switch the Midronome off: its three ports close once, the three rows stay in the same slots, the BeatStep is not touched
    int o0 = OPENS, c0 = CLOSES;
    CHECK(vmidi_monitor_set_off(MID, 1) == 1, "switched off");
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 3 && OPENS == o0, "off: three ports closed once, nothing opened (closes %d opens %d)", CLOSES - c0, OPENS - o0);
    CHECK(off_count_of("Midronome") == 3 && open_count_of("Midronome") == 0, "off: three rows in their slots, none open");
    CHECK(SLOT["Midronome 1"] == slot_before[0] && SLOT["Midronome 2"] == slot_before[1] && SLOT["Midronome 3"] == slot_before[2], "off: the slots are the same");
    CHECK(open_count_of("Arturia") == 1 && CLOSES_BY["Arturia BeatStep Pro"] == 0, "the other device was not touched");
    CHECK(vmidi_monitor_key_off(MID) && vmidi_monitor_port_off("Midronome") && vmidi_monitor_port_off("Midronome 2") && !vmidi_monitor_port_off("Arturia BeatStep Pro"), "the three names of the Midronome say off");
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 3 && OPENS == o0, "a scan again changes nothing");
    CHECK(vmidi_monitor_set_off(MID, 1) == 1, "off again");
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 3 && OPENS == o0, "off twice: no second close");

    // 3. the file is kept: a program that starts now finds it off (restart, and the same file for a second program)
    std::string out = run_child(argv[0], path);
    CHECK(out.find("mid_off=1 mid_open=0 mid_regs_off=3 beat_open=1") == 0, "a new program: off, three rows closed, BeatStep open: '%s'", out.c_str());

    // 4. switch on: opened once
    CHECK(vmidi_monitor_set_off(MID, 0) == 1, "switched on");
    vmidi_monitor_scan();
    CHECK(OPENS - o0 == 3 && open_count_of("Midronome") == 3 && off_count_of("Midronome") == 0, "on: three ports opened once (%d)", OPENS - o0);
    CHECK(SLOT["Midronome 2"] == slot_before[1], "on: the same slots");
    CHECK(!vmidi_monitor_key_off(MID) && !vmidi_monitor_port_off("Midronome 3"), "on: not off");
    out = run_child(argv[0], path);
    CHECK(out.find("mid_off=0 mid_open=3") == 0, "a new program: on: '%s'", out.c_str());

    // 5. another program switches the BeatStep off (writes the file): this one sees it at its next scan
    {
        vmidi::devconf::Store st;
        vmidi::devconf::load(path, &st);
        st.off.push_back("Arturia BeatStep Pro");
        vmidi::devconf::save(path, st);
    }
    int c1 = CLOSES;
    vmidi_monitor_scan();
    CHECK(CLOSES - c1 == 1 && off_count_of("Arturia") == 1 && open_count_of("Arturia") == 0, "a switch made by another program is picked up at the next scan");

    // 6. unplugged while off: it leaves the list, the off stays by name, plugged in again it is off and opens nothing
    CHECK(vmidi_monitor_set_off(MID, 1) == 1, "off before unplugging");
    vmidi_monitor_scan();
    INS = {"Arturia BeatStep Pro"};
    OUTS = {"Arturia BeatStep Pro"};
    vmidi_monitor_scan();
    CHECK(ports_listed(MID) == 0 && !vmidi_monitor_present(MID), "unplugged: the device left the list");
    CHECK(vmidi_monitor_port_off("Midronome 2") && vmidi_monitor_port_off("Midronome"), "unplugged: it is still off by its name");
    int o2 = OPENS;
    devices();
    vmidi_monitor_scan();
    CHECK(OPENS == o2 && off_count_of("Midronome") == 3, "plugged in again: off, in its slots, nothing opened");
    CHECK(SLOT["Midronome 1"] == slot_before[0], "plugged in again: the same slot");

    // 7. ANY (the plug-in's "*"): every device that is on is opened, the device that is off is in its slots with nothing open
    vmidi_monitor_set_allow("*");
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome") == 0 && off_count_of("Midronome") == 3, "ANY: the device that is off stays closed");
    vmidi_monitor_set_off("winmm:arturia beatstep pro", 0);
    vmidi_monitor_scan();
    CHECK(open_count_of("Arturia") == 1, "ANY: a device that is on is opened");
    // a DEVICE row that names a port of the device that is off (the plug-in): registered, closed
    vmidi_monitor_set_allow("Midronome 2");
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome") == 0, "a mapping that names a port of a device that is off opens nothing");
    CHECK(off_count_of("Midronome") >= 1 && vmidi_monitor_port_off("Midronome 2"), "and the port says off for the row");
    vmidi_monitor_set_off(MID, 0);
    vmidi_monitor_scan();
    CHECK(open_count_of("Midronome 2") == 1, "switched on: the named port opens");
    vmidi_monitor_set_allow(NULL);

    // 7b. a new device (never seen): it takes the next free slot and starts on, nothing is asked
    {
        int next = NEXT_SLOT;
        INS.push_back("New Synth");
        OUTS.push_back("New Synth");
        vmidi_monitor_scan();
        CHECK(SLOT["New Synth"] == next && open_count_of("New Synth") == 1 && !vmidi_monitor_port_off("New Synth"), "a new device takes the next free slot and is on");
    }

    // 8. a device is switched on while another of the same name is not there: unknown key
    CHECK(vmidi_monitor_set_off("winmm:not there", 1) == 0, "a device that is not in the last scan is not switched");

    // 9. a file that cannot be written: said, nothing breaks (the directory is gone)
    vmidi_monitor_set_devices_conf((dir + "/gone/midi_devices.conf").c_str());
    vmidi_monitor_scan();
    CHECK(vmidi_monitor_set_off("winmm:arturia beatstep pro", 1) == -1, "a file that cannot be written says so");

    printf(fails == 0 ? "midi_onoff: all passed\n" : "midi_onoff: %d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
