// MIDI PORTS step 1 (the plug-in's companion): every OUTPUT port of the system is a row in norns' device list, for its output only, off until the owner switches it on; the choice is the instance's own file
// (midi_outputs.conf, kept with the project); two ports can be open at once; notes a script leaves on an output are let go when the port closes, is switched off, or on flush; a port another program holds says so.
// Fake WinMM backend and a fake device layer, as in midi_onoff_test.cpp. The standalone's old behaviour (no file given) is checked too.
//   g++ -std=c++17 -Wall -Wextra -I matron/src linux/tests/midi_ports_test.cpp matron/src/platform/windows/midi/midi_monitor.cc matron/src/platform/windows/midi/midi_port.cc -lpthread -o /tmp/midi_ports_test && /tmp/midi_ports_test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "platform/windows/midi/midi_monitor.h"
#include "platform/windows/midi/midi_outputs_conf.h"
#include "platform/windows/midi/midi_port.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static std::vector<std::string> INS, OUTS;
static std::vector<uint8_t> SENT;
static std::vector<std::string> EVENTS; // "send", "close_out" in order
static int BUSY_OUT = -1;
static int list(int input, char names[][64], int max) {
    auto &v = input ? INS : OUTS;
    int n = 0;
    for (auto &s : v) { if (n < max) snprintf(names[n++], 64, "%s", s.c_str()); }
    return n;
}
static void *open_in(int, vmidi_rx_fn, void *, char *, size_t, int *) { return (void *)1; }
static void close_in(void *) {}
static void *open_out(int idx, char *err, size_t en, int *busy) { if (idx == BUSY_OUT) { *busy = 1; snprintf(err, en, "allocated"); return NULL; } return (void *)(intptr_t)(100 + idx); }
static int send_(void *, const uint8_t *d, size_t n) { SENT.insert(SENT.end(), d, d + n); EVENTS.push_back("send"); return (int)n; }
static void close_out(void *) { EVENTS.push_back("close_out"); }
static double now() { return 1000; }
static vmidi_backend BE = {"fake", list, open_in, close_in, open_out, send_, close_out, now};

struct Reg { std::string key, label; int port; bool off; bool open; };
static std::vector<Reg> REG;
static int OPENS = 0, CLOSES = 0;
static std::vector<std::string> ADDED;
static void add(const char *key, const char *name) {
    ADDED.push_back(key);
    vmidi_found f;
    if (!vmidi_monitor_find(key, &f)) return;
    for (int k = 0; k < f.nports; k++) {
        if (f.in_idx[k] < 0 && f.out_idx[k] < 0) continue;
        std::string label = f.nports > 1 ? std::string(name) + " " + std::to_string(k + 1) : name;
        bool already = false;
        for (auto &r : REG) already = already || (r.key == key && r.port == k);
        if (already) continue;
        if (f.port_off[k]) REG.push_back({key, label, k, true, false});
        else { REG.push_back({key, label, k, false, true}); OPENS++; }
    }
}
static void rem(const char *key) {
    for (size_t i = 0; i < REG.size();) {
        if (REG[i].key == key) { if (REG[i].open) CLOSES++; REG.erase(REG.begin() + i); }
        else i++;
    }
}
static void rem_port(const char *key, int port) {
    for (size_t i = 0; i < REG.size(); i++)
        if (REG[i].key == key && REG[i].port == port) { if (REG[i].open) CLOSES++; REG.erase(REG.begin() + i); return; }
}
static int ports_listed(const char *key) { int n = 0; for (auto &r : REG) n += r.key == key; return n; }
static vmidi_sink SINK = {add, rem, ports_listed, rem_port};
static int open_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.open && r.label.compare(0, prefix.size(), prefix) == 0; return n; }
static int off_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.off && r.label.compare(0, prefix.size(), prefix) == 0; return n; }
static int rows_of(const std::string &prefix) { int n = 0; for (auto &r : REG) n += r.label.compare(0, prefix.size(), prefix) == 0; return n; }

static void devices() {
    INS = {"Verdandi", "Verdandi 2", "Ableton Push 2", "MIDIIN2 (Ableton Push 2)"};
    OUTS = {"Verdandi", "Verdandi 2", "GS Synth", "Ableton Push 2", "MIDIOUT2 (Ableton Push 2)"};
}

static std::vector<std::string> LOGS;
static void logfn(const char *l) { LOGS.push_back(l); }

static int child(const char *path) {
    vmidi_monitor_init(&BE, &SINK, NULL);
    vmidi_monitor_set_log(logfn);
    vmidi_monitor_set_allow("");
    vmidi_monitor_set_outputs(path);
    devices();
    vmidi_monitor_scan();
    printf("rows=%zu verdandi_open=%d verdandi2_open=%d gs_open=%d\n", REG.size(), open_of("Verdandi") - open_of("Verdandi 2"), open_of("Verdandi 2"), open_of("GS"));
    return 0;
}
static std::string run_child(const char *self, const std::string &path) {
    std::string cmd = std::string(self) + " child " + path;
    FILE *p = popen(cmd.c_str(), "r");
    char buf[300] = "";
    if (p) { if (!fgets(buf, sizeof buf, p)) buf[0] = 0; pclose(p); }
    return buf;
}

static size_t count_msgs(uint8_t status, uint8_t d1, int d2) { // how many such messages are in SENT (d2 < 0: any value)
    size_t n = 0;
    for (size_t i = 0; i + 2 < SENT.size(); i += 3) n += SENT[i] == status && SENT[i + 1] == d1 && (d2 < 0 || SENT[i + 2] == d2);
    return n;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "child") == 0) return child(argv[2]);
    char tmpl[] = "/tmp/portsXXXXXX";
    std::string dir = mkdtemp(tmpl), path = dir + "/midi_outputs.conf";

    // ---- the monitor
    vmidi_monitor_init(&BE, &SINK, NULL);
    vmidi_monitor_set_log(logfn);
    vmidi_monitor_set_allow(""); // the companion: nothing is opened until a mapping names a port
    devices();
    // 0. no file given (the old behaviour, the standalone's and the P2k tests'): nothing is listed
    vmidi_monitor_scan();
    CHECK(REG.empty() && OPENS == 0, "without the outputs file nothing is listed (the old rule), rows %zu", REG.size());

    vmidi_monitor_set_extra("host:plugin", "Verdandi host");
    // 1. with the file: every output port is a row, off, nothing opened; the input side is closed for all
    vmidi_monitor_set_outputs(path.c_str());
    vmidi_monitor_scan();
    CHECK(!ADDED.empty() && ADDED[0] == "host:plugin", "Verdandi host is added first, so it keeps the first free slot (first added: %s)", ADDED.empty() ? "none" : ADDED[0].c_str());
    CHECK(REG.size() == 5 && OPENS == 0, "five output rows (Verdandi, Verdandi 2, GS Synth, Push 1, Push 2), nothing opened (rows %zu opens %d)", REG.size(), OPENS);
    CHECK(off_of("Verdandi") == 2 && off_of("GS Synth") == 1 && off_of("Ableton Push 2") == 2, "all of them off");
    vmidi_found f;
    CHECK(vmidi_monitor_find("winmm:verdandi", &f) && f.in_idx[0] < 0 && f.out_idx[0] >= 0 && f.port_out_only[0] && f.port_off[0], "Verdandi: output only, off");
    CHECK(vmidi_monitor_find("winmm:ableton push 2", &f) && f.nports == 2 && f.in_idx[0] < 0 && f.in_idx[1] < 0 && f.out_idx[1] >= 0, "Push: both inputs closed, both outputs listed");
    {
        char all[512];
        int n = vmidi_monitor_all_ports(all, sizeof all);
        CHECK(n == 4 && !strstr(all, "GS Synth"), "the list of input ports (the MIDI MAP DEVICE row) is still inputs only (%d)", n);
    }

    // 1b. what the page asks (by label) for an output row comes from this instance's file; a user-wide off line for the same name does not decide it
    CHECK(vmidi_monitor_port_off("Verdandi") == 1 && vmidi_monitor_port_off("Verdandi 2") == 1, "the page asks by label: output rows are off");
    CHECK(LOGS.size() >= 1 && LOGS[0].find("output ports") != std::string::npos, "the log line with the system's output ports and their WinMM numbers is written");

    // 2. switch ONE port on: it opens, once; nothing else
    int o0 = OPENS, c0 = CLOSES;
    CHECK(vmidi_monitor_set_off("winmm:verdandi", 0, 0) == 1, "Verdandi on");
    vmidi_monitor_scan();
    CHECK(OPENS - o0 == 1 && CLOSES == c0 && open_of("Verdandi") == 1 && off_of("Verdandi 2") == 1, "one port opened, the others still off");
    CHECK(vmidi_monitor_port_off("Verdandi") == 0 && vmidi_monitor_port_off("Verdandi 2") == 1, "the page's answer by label follows: Verdandi on, Verdandi 2 off");
    {
        bool sw = false, row = false;
        for (auto &l : LOGS) { sw = sw || (l.find("'Verdandi'") != std::string::npos && l.find("switched ON") != std::string::npos); row = row || l.find("MIDI row 'Verdandi': ON") != std::string::npos; }
        CHECK(sw && row, "the log says the switch and the row's new state");
    }
    // a row without a device (its port did not open) is switched by its label
    CHECK(vmidi_monitor_label_set_off("Verdandi", 1) == 1 && vmidi_monitor_label_set_off("nothing here", 1) == 0, "an output row is switched off by its label; an unknown label is no row");
    vmidi_monitor_scan();
    CHECK(open_of("Verdandi") == 0 && vmidi_monitor_port_off("Verdandi") == 1, "off again by label");
    CHECK(vmidi_monitor_label_set_off("Verdandi", 0) == 1, "and on by label");
    vmidi_monitor_scan();
    o0 = OPENS - 1; c0 = CLOSES; // (the port was closed and opened again by the two switches: count from here as before)
    {
        vmidi::outconf::Store st;
        vmidi::outconf::load(path, &st);
        CHECK(st.on.size() == 1 && vmidi::outconf::is_on(st, "Verdandi") && !vmidi::outconf::is_on(st, "Verdandi 2"), "the file says on=Verdandi");
    }
    vmidi_monitor_scan();
    CHECK(OPENS - o0 == 1 && CLOSES == c0, "a scan again changes nothing");

    // 3. a second port on at the same time: both open
    CHECK(vmidi_monitor_set_off("winmm:verdandi 2", 0, 0) == 1, "Verdandi 2 on");
    vmidi_monitor_scan();
    CHECK(open_of("Verdandi") == 2 && open_of("Verdandi 2") == 1 && OPENS - o0 == 2 && CLOSES == c0, "two ports open at the same time, the first one was not touched (opens %d closes %d)", OPENS - o0, CLOSES - c0);
    CHECK(open_of("GS") == 0 && open_of("Ableton") == 0, "the others stay closed");

    // 4. the file is kept: a program that starts now finds both on; the third port is off
    std::string out = run_child(argv[0], path);
    CHECK(out.find("rows=5 verdandi_open=1 verdandi2_open=1 gs_open=0") == 0, "a new program: both on, the rest off: '%s'", out.c_str());

    // 5. one off again: closes once, the other stays
    c0 = CLOSES;
    CHECK(vmidi_monitor_set_off("winmm:verdandi", 0, 1) == 1, "Verdandi off");
    vmidi_monitor_scan();
    CHECK(CLOSES - c0 == 1 && open_of("Verdandi 2") == 1 && off_of("Verdandi") >= 1 && rows_of("Verdandi") == 2, "closed once, in its slot (row kept), the other port stays open");

    // 6. unplugged while on: leaves the list, plugged in again it is on
    INS = {"Ableton Push 2", "MIDIIN2 (Ableton Push 2)"};
    OUTS = {"GS Synth", "Ableton Push 2", "MIDIOUT2 (Ableton Push 2)"};
    vmidi_monitor_scan();
    CHECK(rows_of("Verdandi") == 0, "unplugged: the rows are gone");
    devices();
    o0 = OPENS;
    vmidi_monitor_scan();
    CHECK(open_of("Verdandi 2") == 1 && OPENS - o0 == 1, "plugged in again: still on, opened once");

    // 7. a port that a MIDI MAP row names is not an output-only row: the old rules (the user-wide file) apply to it
    vmidi_monitor_set_allow("Verdandi 2");
    vmidi_monitor_scan();
    CHECK(vmidi_monitor_find("winmm:verdandi 2", &f) && f.in_idx[0] >= 0 && f.out_idx[0] >= 0 && !f.port_out_only[0], "named by a mapping: input and output, not an output-only row");
    CHECK(vmidi_monitor_set_off("winmm:verdandi 2", 0, 1) == 0, "no user-wide file here: the old switch says 'not a port of the file'");
    vmidi_monitor_set_allow("");
    vmidi_monitor_scan();
    CHECK(vmidi_monitor_find("winmm:verdandi 2", &f) && f.in_idx[0] < 0 && f.port_out_only[0], "the mapping removed: back to an output row");
    {   // fix round 3 (the Push): a row that is ON as an output-only row, and a mapping that names its port afterwards: the device is put in again, now with its input (it stayed output-only before). And back.
        size_t added0 = ADDED.size();
        int closes0 = CLOSES;
        vmidi_monitor_set_allow("Verdandi 2");
        vmidi_monitor_scan();
        CHECK(ADDED.size() > added0 && CLOSES > closes0, "named by a mapping while it is open as an output row: taken out and put in again (added %zu times more, closed %d times)", ADDED.size() - added0, CLOSES - closes0);
        CHECK(vmidi_monitor_find("winmm:verdandi 2", &f) && f.in_idx[0] >= 0 && f.out_idx[0] >= 0 && !f.port_out_only[0] && !f.port_off[0], "and it is a full port now, on");
        bool said = false;
        for (auto &l : LOGS) said = said || (l.find("what is opened for its ports changed") != std::string::npos && l.find("x -> 1") != std::string::npos);
        CHECK(said, "the log says why the device was put in again");
        added0 = ADDED.size();
        vmidi_monitor_scan();
        CHECK(ADDED.size() == added0, "a scan again changes nothing");
        vmidi_monitor_set_allow("");
        vmidi_monitor_scan();
        CHECK(ADDED.size() > added0 && vmidi_monitor_find("winmm:verdandi 2", &f) && f.in_idx[0] < 0 && f.port_out_only[0], "the mapping removed: put in again as an output row, input closed");
    }

    {   // a Push's port as an output row: switched on, the log carries the warning (Live needs these outputs for the Push in user mode; the first program to open one holds the other out)
        LOGS.clear();
        CHECK(vmidi_monitor_label_set_off("Ableton Push 2 2", 0) == 1, "the Push's second port is a row and is switched on by its label");
        vmidi_monitor_scan();
        bool warn = false;
        for (auto &l : LOGS) warn = warn || (l.find("MIDI row 'Ableton Push 2 2': ON") != std::string::npos && l.find("WARNING: this is a port of an Ableton Push") != std::string::npos);
        CHECK(warn, "the log warns about a Push port that is switched on as an output row");
        bool other = false;
        LOGS.clear();
        CHECK(vmidi_monitor_label_set_off("Verdandi", 0) == 1, "an ordinary port is switched on");
        vmidi_monitor_scan();
        for (auto &l : LOGS) other = other || l.find("WARNING") != std::string::npos;
        CHECK(!other, "no warning for an ordinary port");
        vmidi_monitor_label_set_off("Ableton Push 2 2", 1);
        vmidi_monitor_label_set_off("Verdandi", 1);
        vmidi_monitor_scan();
    }

    {   // fix round 4: the mapping's open wins. The last scan said "output row", then the mappings name the port (no scan yet): the row switch is ignored, nothing is written, the log says so
        vmidi_monitor_set_allow("");
        vmidi_monitor_scan();
        vmidi::outconf::Store before;
        vmidi::outconf::load(path, &before);
        const bool was_on = vmidi::outconf::is_on(before, "Verdandi 2");
        vmidi_monitor_set_allow("Verdandi 2");   // (no scan: what the monitor knows of the rows is one scan old)
        LOGS.clear();
        int closes0 = CLOSES;
        int r = vmidi_monitor_set_off("winmm:verdandi 2", 0, was_on ? 1 : 0);
        CHECK(r == 0, "a row switch for a port that a mapping names now is ignored (answer %d)", r);
        bool said = false;
        for (auto &l : LOGS) said = said || (l.find("row switch") != std::string::npos && l.find("IGNORED") != std::string::npos && l.find("mapping's open wins") != std::string::npos);
        CHECK(said, "the log says that the switch was ignored and why");
        vmidi::outconf::Store after;
        vmidi::outconf::load(path, &after);
        CHECK(vmidi::outconf::is_on(after, "Verdandi 2") == was_on, "nothing was written to the outputs file");
        CHECK(CLOSES == closes0, "nothing was closed");
        vmidi_monitor_scan();
        CHECK(vmidi_monitor_find("winmm:verdandi 2", &f) && f.in_idx[0] >= 0 && f.out_idx[0] >= 0 && !f.port_out_only[0], "the next scan: the mapping's port is open as input and output");
        vmidi_monitor_set_allow("");
        vmidi_monitor_scan();
    }

    {   // fix round 5: a port a mapping names by name is never off by the shared file (plug-in); the page asks `named`; a stray off= line is ignored with a log line
        vmidi::devconf::Store st;
        vmidi::devconf::Seen me;
        me.name = me.base = "Verdandi 2"; me.ids.push_back("Verdandi 2");
        std::vector<vmidi::devconf::Seen> seen; seen.push_back(me);
        vmidi::devconf::set_off(&st, me, true, seen);
        std::string dpath = dir + "/midi_devices.conf";
        CHECK(vmidi::devconf::save(dpath, st), "the stray shared file is written");
        vmidi_monitor_set_devices_conf(dpath.c_str());
        vmidi_monitor_set_allow("Verdandi 2");
        LOGS.clear();
        vmidi_monitor_scan();
        vmidi_monitor_scan();
        CHECK(vmidi_monitor_port_named("Verdandi 2") == 1, "the port a mapping names is `named`");
        CHECK(vmidi_monitor_port_named("GS Synth") == 0, "a port no mapping names is not");
        CHECK(vmidi_monitor_port_off("Verdandi 2") == 0, "a named port is not off for the page, whatever the shared file says");
        vmidi_found f2;
        CHECK(vmidi_monitor_find("winmm:verdandi 2", &f2) && f2.in_idx[0] >= 0 && f2.out_idx[0] >= 0 && !f2.off, "and it is open as input and output");
        bool said = false;
        for (auto &l : LOGS) said = said || (l.find("off line") != std::string::npos && l.find("IGNORED") != std::string::npos);
        CHECK(said, "the log says the off line was ignored");
        vmidi_monitor_set_allow("");
        vmidi_monitor_scan();
        CHECK(vmidi_monitor_port_named("Verdandi 2") == 0, "no mapping names it any more: not named");
        vmidi_monitor_set_devices_conf("");
    }

    // ---- the outputs file on its own
    {
        vmidi::outconf::Store st = vmidi::outconf::parse("# c\non=Loop A\non = Loop_b\nbogus\nOFF=x\n");
        CHECK(st.on.size() == 2 && vmidi::outconf::is_on(st, "loop a") && vmidi::outconf::is_on(st, "LOOPB") == true && !vmidi::outconf::is_on(st, "Loop C"), "parse: names compared without case, blanks and _");
        vmidi::outconf::set_on(&st, "Loop A", false);
        vmidi::outconf::set_on(&st, "Loop C", true);
        vmidi::outconf::Store again = vmidi::outconf::parse(vmidi::outconf::serialize(st));
        CHECK(again.on.size() == 2 && vmidi::outconf::is_on(again, "Loop C") && !vmidi::outconf::is_on(again, "Loop A"), "set_on, serialize, parse");
    }

    // ---- the port: hanging notes
    {
        char note[200];
        SENT.clear(); EVENTS.clear();
        vmidi_port *p = vmidi_port_open(&BE, -1, 0, NULL, NULL, note, sizeof note);
        CHECK(p && vmidi_port_has_output(p) && !vmidi_port_has_input(p), "output-only port opens");
        vmidi_port_set_flush(p, 1);
        uint8_t m1[] = {0x90, 60, 100, 0x92, 64, 90, 0xb0, 64, 127};   // note on ch1, note on ch3, pedal down ch1
        vmidi_port_send(p, m1, sizeof m1);
        uint8_t m2[] = {0x90, 62, 100, 64, 100};                       // running status: two more notes on ch1
        vmidi_port_send(p, m2, sizeof m2);
        uint8_t m3[] = {0x80, 62, 0};                                  // one of them off
        vmidi_port_send(p, m3, sizeof m3);
        uint8_t m4[] = {0xf0, 0x7e, 0x01, 0xf7};                       // a system exclusive passes and changes nothing
        vmidi_port_send(p, m4, sizeof m4);
        uint8_t m5[] = {0x93, 70, 100, 0x93, 70, 0};                   // on then velocity-0 off
        vmidi_port_send(p, m5, sizeof m5);
        SENT.clear();
        size_t before = 0;
        int n = vmidi_port_flush(p);
        // ch1: notes 60, 64 + pedal + cc123 = 4; ch3: note 64 + cc123 = 2  -> 6 messages
        CHECK(n == 6 && SENT.size() - before == 18, "flush: 6 messages (%d)", n);
        CHECK(count_msgs(0x80, 60, 0) == 1 && count_msgs(0x80, 64, 0) == 1 && count_msgs(0x82, 64, 0) == 1, "note-offs for the notes that were on (60, 64 on ch1; 64 on ch3)");
        CHECK(count_msgs(0x80, 62, -1) == 0 && count_msgs(0x83, 70, -1) == 0, "nothing for 62 (the script ended it) or for the note that ended with velocity 0");
        CHECK(count_msgs(0xb0, 64, 0) == 1 && count_msgs(0xb0, 123, 0) == 1 && count_msgs(0xb2, 123, 0) == 1 && count_msgs(0xb3, 123, -1) == 0, "pedal up on ch1, all-notes-off on the channels with notes (not ch4: nothing hung)");
        CHECK(vmidi_port_flush(p) == 0, "a second flush has nothing to let go");
        {   // MIDI PANIC: CC 120, CC 123 and a note off for each of the 128 notes, on 16 channels (as midi_win.cc sends it, one channel at a time): the port's own tracking of held notes is cleared by it
            uint8_t on[] = {0x91, 50, 100, 0x9f, 51, 100};
            vmidi_port_send(p, on, sizeof on);
            SENT.clear();
            for (unsigned ch = 0; ch < 16; ch++) {
                uint8_t buf[130 * 3];
                size_t k = 0;
                buf[k++] = (uint8_t)(0xb0 | ch); buf[k++] = 120; buf[k++] = 0;
                buf[k++] = (uint8_t)(0xb0 | ch); buf[k++] = 123; buf[k++] = 0;
                for (unsigned note = 0; note < 128; note++) { buf[k++] = (uint8_t)(0x80 | ch); buf[k++] = (uint8_t)note; buf[k++] = 0; }
                vmidi_port_send(p, buf, k);
            }
            CHECK(SENT.size() == 16 * 130 * 3, "panic: 130 messages on each of the 16 channels all reached the port (%zu bytes)", SENT.size());
            CHECK(count_msgs(0xb0, 120, 0) == 1 && count_msgs(0xbf, 123, 0) == 1 && count_msgs(0x80, 0, 0) == 1 && count_msgs(0x8f, 127, 0) == 1 && count_msgs(0x85, 64, 0) == 1, "panic: CC 120 and CC 123 on channel 1 and 16, note offs 0 .. 127 on every channel");
            SENT.clear();
            CHECK(vmidi_port_flush(p) == 0, "after a panic the port holds no note and no pedal any more: nothing more to let go on close");
        }
        // close: what hangs goes before close_out
        uint8_t m6[] = {0x95, 40, 100};
        vmidi_port_send(p, m6, sizeof m6);
        SENT.clear();
        EVENTS.clear();
        vmidi_port_close(p);
        CHECK(EVENTS.size() >= 3 && EVENTS.back() == "close_out" && EVENTS[0] == "send", "close: the note-off goes first, then the port closes");
        CHECK(count_msgs(0x85, 40, 0) == 1, "the note of the closed port was let go");
        vmidi_port_unref(p);
        // not asked for (the standalone): nothing is tracked, nothing is sent on close
        SENT.clear(); EVENTS.clear();
        vmidi_port *q = vmidi_port_open(&BE, -1, 0, NULL, NULL, note, sizeof note);
        vmidi_port_send(q, m6, sizeof m6);
        size_t b = SENT.size();
        CHECK(vmidi_port_flush(q) == 0, "without set_flush nothing is tracked");
        vmidi_port_close(q);
        CHECK(SENT.size() == b, "without set_flush the close sends nothing (the standalone is as before)");
        vmidi_port_unref(q);
    }
    // ---- a port that another program holds
    {
        char note[200];
        BUSY_OUT = 0;
        vmidi_port *p = vmidi_port_open(&BE, -1, 0, NULL, NULL, note, sizeof note);
        CHECK(p == NULL && strcmp(note, "held by another program (its output)") == 0, "held by another program: says so ('%s')", note);
        BUSY_OUT = -1;
    }
    printf(fails ? "FAILED: %d\n" : "midi_ports_test: all checks passed\n", fails);
    return fails ? 1 : 0;
}
