// P2r/P2s: midi_devices_conf.h (one switch per PORT since P2s): the file that keeps which MIDI devices are off, the one-time migration of midi_ignore=, and the rules of "off". Pure code and a file: runs on Linux.
//   g++ -std=c++17 -Wall -Wextra -I matron/src linux/tests/midi_devices_conf_test.cpp -o /tmp/midi_devices_conf_test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "platform/windows/midi/midi_core.h"
#include "platform/windows/midi/midi_devices_conf.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
using namespace vmidi::devconf;

// a port as the monitor sees it: the exact name Windows gives it, the device's base name; the ids are the same name (and the base)
static Seen P(const std::string &name, const std::string &base) { return Seen{name, base, {name}}; }
static const Seen MID1 = P("Midronome", "Midronome"), MID2 = P("MIDIIN2 (Midronome)", "Midronome"), MID3 = P("MIDIIN3 (Midronome)", "Midronome");
static const Seen PUSH1 = P("Ableton Push 2", "Ableton Push 2"), PUSH2 = P("MIDIIN2 (Ableton Push 2)", "Ableton Push 2");
static const Seen BEAT = P("Arturia BeatStep Pro", "Arturia BeatStep Pro"), UC = P("Fireface UC MIDI", "Fireface UC MIDI");
static const std::vector<Seen> ALL = {MID1, MID2, MID3, PUSH1, PUSH2, BEAT, UC};

int main() {
    char tmpl[] = "/tmp/devconfXXXXXX";
    std::string dir = mkdtemp(tmpl);
    std::string path = dir + "/midi_devices.conf";

    // --- the three ports of one device are one device (the grouping that already exists), and its base name has no wrapper and no number
    std::vector<std::string> ins = {"Midronome", "MIDIIN2 (Midronome)", "MIDIIN3 (Midronome)", "Arturia BeatStep Pro"}, outs = {"Midronome", "Arturia BeatStep Pro"};
    auto devs = vmidi::group(ins, outs);
    CHECK(devs.size() == 2, "three ports of the Midronome are one device (%zu devices)", devs.size());
    CHECK(devs[0].base == "Midronome" && devs[0].nports == 3, "base name '%s' with %d ports", devs[0].base.c_str(), devs[0].nports);
    // a second device of the same name: the name in the list has a number, the base has not
    auto two = vmidi::group({"Foo", "2- Foo"}, {"Foo", "2- Foo"});
    CHECK(two.size() == 2 && two[1].name == "Foo 2" && two[1].base == "Foo" && two[0].base == "Foo", "two devices of one name share the base 'Foo' ('%s' / '%s')", two[1].name.c_str(), two[1].base.c_str());

    // --- parse and write back. A P2r file has no ports= line: its off= lines name a whole device
    Store s = parse("# x\nmigrated=midi_ignore\nports=1\noff=MIDIIN2 (Midronome)\noff_device=Ableton Push 2\noff*=UC MIDI\nnonsense\n\noff=\n");
    CHECK(s.migrated && s.off.size() == 1 && s.off[0] == "MIDIIN2 (Midronome)" && s.off_device.size() == 1 && s.off_like.size() == 1, "parse (P2s)");
    Store s2 = parse(serialize(s));
    CHECK(s2.migrated && s2.off == s.off && s2.off_device == s.off_device && s2.off_like == s.off_like, "write and read again gives the same");
    Store old = parse("# Verdandi: MIDI devices that are switched off ...\nmigrated=midi_ignore\noff=Midronome\noff*=UC MIDI\n");
    CHECK(old.off.empty() && old.off_device.size() == 1 && old.off_device[0] == "Midronome", "a P2r file: off= is a whole device");
    CHECK(serialize(old).find("ports=1") != std::string::npos && serialize(old).find("off_device=Midronome") != std::string::npos, "written back it keeps the device line and says ports=1");

    // --- the rules of off, per port
    CHECK(is_off(s, MID2) && !is_off(s, MID1) && !is_off(s, MID3), "an exact line is ONE port");
    CHECK(is_off(s, P("midiin2 (midronome)", "Midronome")), "without case");
    CHECK(is_off(s, PUSH1) && is_off(s, PUSH2) && !is_off(s, BEAT), "a device line is every port of that device");
    CHECK(is_off(s, UC), "a line from midi_ignore catches every name that contains it");

    // --- the file: atomic write, read back, a stamp that changes
    CHECK(stamp(path) == 0, "no file yet");
    CHECK(save(path, s), "written");
    long long st1 = stamp(path);
    Store r;
    CHECK(load(path, &r) && r.off == s.off, "read back");
    CHECK(access((path + ".tmp" + std::to_string((unsigned long)getpid())).c_str(), F_OK) != 0, "no temporary file is left behind");
    r.off.push_back("Other");
    save(path, r);
    CHECK(stamp(path) != st1, "the stamp changes with the file");
    remove(path.c_str());

    // --- migration: once. audio.conf is not a parameter of anything that writes: it is only given as a string
    CHECK(migrate(path, "Midronome;UC MIDI"), "the first start migrates");
    Store m1;
    load(path, &m1);
    CHECK(m1.migrated && m1.off_like.size() == 2, "two entries taken over, marker written (%zu)", m1.off_like.size());
    CHECK(is_off(m1, MID1) && is_off(m1, MID2) && is_off(m1, MID3), "the owner's Midronome: all three ports are off after the first start");
    CHECK(!migrate(path, "Something Else"), "the second start does not migrate again");
    Store m2;
    load(path, &m2);
    CHECK(m2.off_like.size() == 2 && !is_off(m2, P("Something Else", "Something Else")), "and midi_ignore is not read any more");
    // a toggle after the migration, then another start: the switch is kept and the migration does not come back
    set_off(&m2, MID1, false, ALL);
    set_off(&m2, MID2, false, ALL);
    set_off(&m2, MID3, false, ALL);
    save(path, m2);
    CHECK(!migrate(path, "Midronome"), "no migration after a switch");
    Store m3;
    load(path, &m3);
    CHECK(!is_off(m3, MID1) && !is_off(m3, MID2) && is_off(m3, UC), "Midronome is on, the other entry still off after a restart");
    remove(path.c_str());
    CHECK(migrate(path, ""), "no midi_ignore at all: the marker is written all the same");
    Store m4;
    load(path, &m4);
    CHECK(m4.migrated && m4.off.empty() && m4.off_like.empty(), "empty marker file");

    // --- switching: ONE port. The owner's P2r file (migrated=midi_ignore, off*=Midronome) keeps all three Midronome ports off until one is switched on
    {
        Store o = parse("migrated=midi_ignore\noff*=Midronome\n");
        CHECK(is_off(o, MID1) && is_off(o, MID2) && is_off(o, MID3) && !is_off(o, BEAT), "the old rule keeps all three ports off");
        set_off(&o, MID2, false, ALL);
        CHECK(is_off(o, MID1) && !is_off(o, MID2) && is_off(o, MID3), "switching the middle port on changes only that port");
        CHECK(o.off_like.empty() && o.off.size() == 2, "the rule became two exact lines (%zu)", o.off.size());
        CHECK(!is_off(o, BEAT) && !is_off(o, PUSH1), "no other device is touched");
        set_off(&o, MID1, false, ALL);
        CHECK(!is_off(o, MID1) && !is_off(o, MID2) && is_off(o, MID3), "then the first");
        set_off(&o, MID3, false, ALL);
        CHECK(o.off.empty(), "then the third: no line is left");
        set_off(&o, MID2, true, ALL);
        CHECK(!is_off(o, MID1) && is_off(o, MID2) && !is_off(o, MID3), "off writes one exact line: the three ports are independent");
        set_off(&o, MID2, true, ALL);
        CHECK(o.off.size() == 1, "off twice writes one line");
    }
    // the Push: Live port and User port are independent
    {
        Store p;
        set_off(&p, PUSH2, true, ALL);
        CHECK(is_off(p, PUSH2) && !is_off(p, PUSH1), "Push: switching the second port off leaves the first as it was");
        set_off(&p, PUSH1, true, ALL);
        set_off(&p, PUSH2, false, ALL);
        CHECK(!is_off(p, PUSH2) && is_off(p, PUSH1), "Push: switching the second on leaves the first off");
        // a P2r file that switched the whole Push off
        Store q = parse("migrated=midi_ignore\noff=Ableton Push 2\n");
        CHECK(is_off(q, PUSH1) && is_off(q, PUSH2), "P2r file: both Push ports are off");
        set_off(&q, PUSH2, false, ALL);
        CHECK(is_off(q, PUSH1) && !is_off(q, PUSH2) && q.off_device.empty() && q.off.size() == 1, "switching one on: the other stays off by its own line, the device line is gone");
    }
    // two identical names (identical devices; their numbering can swap after a replug): they cannot be told apart, so they share the switch
    {
        Store u;
        Seen a = P("USB MIDI Interface", "USB MIDI Interface"), b = P("USB MIDI Interface", "USB MIDI Interface");
        std::vector<Seen> two = {a, b};
        set_off(&u, a, true, two);
        CHECK(is_off(u, b) && u.off.size() == 1, "identical names: one line, both ports are off");
        set_off(&u, b, false, two);
        CHECK(!is_off(u, a) && !is_off(u, b), "and on together");
        // different names ("2- " prefix as Windows gives it) are different ports
        Seen c = P("2- USB MIDI Interface", "USB MIDI Interface");
        set_off(&u, a, true, {a, c});
        CHECK(is_off(u, a) && !is_off(u, c), "a name that differs (2- prefix) is another port");
    }

    // --- two programs: each reads the file as the other left it
    {
        Store p1, p2;
        save(path, Store());
        load(path, &p1);
        set_off(&p1, MID2, true, ALL);
        save(path, p1);
        load(path, &p2);    // the second program (a plug-in instance) reads it before it writes
        set_off(&p2, UC, true, ALL);
        save(path, p2);
        Store fin;
        load(path, &fin);
        CHECK(is_off(fin, MID2) && is_off(fin, UC) && !is_off(fin, MID1), "both switches are in the file");
    }

    // --- the start of a program, end to end: audio.conf with midi_ignore=Midronome, a folder, two starts
    {
        char t2[] = "/tmp/devstartXXXXXX";
        std::string d2 = mkdtemp(t2);
        std::string ac = d2 + "/audio.conf";
        FILE *f = fopen(ac.c_str(), "w");
        fputs("rate=48000\nmidi_ignore=Midronome\nosc_in_port=9201\n", f);
        fclose(f);
        std::string before_text;
        read_text(ac, &before_text);
        std::string taken;
        CHECK(startup(d2, NULL, &taken) == 1 && taken == "Midronome", "first start: midi_ignore is taken over ('%s')", taken.c_str());
        Store s5;
        load(d2 + "/midi_devices.conf", &s5);
        CHECK(is_off(s5, MID1) && is_off(s5, MID3), "after the first start the Midronome is off");
        std::string after_text;
        read_text(ac, &after_text);
        CHECK(before_text == after_text, "audio.conf is byte for byte the same");
        CHECK(startup(d2, NULL, &taken) == 0, "second start: nothing is migrated again");
        // the owner puts a new entry into audio.conf later: it is not read
        f = fopen(ac.c_str(), "w");
        fputs("midi_ignore=Midronome;Something\n", f);
        fclose(f);
        CHECK(startup(d2, NULL, &taken) == 0, "a changed midi_ignore is not read any more");
        load(d2 + "/midi_devices.conf", &s5);
        CHECK(!is_off(s5, P("Something", "Something")), "and has no effect");
        // no audio.conf in the folder: the value found in the program's own folder is used (a plug-in instance), once
        char t3[] = "/tmp/devstartXXXXXX";
        std::string d3 = mkdtemp(t3);
        CHECK(startup(d3, "UC MIDI", &taken) == 1 && taken == "UC MIDI", "the fallback value is taken over when the folder has no audio.conf");
        // no audio.conf anywhere: a marker only
        char t4[] = "/tmp/devstartXXXXXX";
        std::string d4 = mkdtemp(t4);
        CHECK(startup(d4, NULL, &taken) == 1 && taken.empty(), "nothing to take over: the marker is written");
        CHECK(startup(d4, NULL, &taken) == 0, "and not again");
        // a folder that is not there: said, not a crash
        CHECK(startup(d4 + "/gone", NULL, &taken) == -1, "a folder that is not there: -1");
    }

    // a file that is not there or not readable is "nothing is off"
    Store none;
    CHECK(!load(dir + "/nothing.conf", &none) && !is_off(none, MID1), "no file: nothing off");
    printf(fails == 0 ? "midi_devices_conf: all passed\n" : "midi_devices_conf: %d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
