// P2r: midi_devices_conf.h: the file that keeps which MIDI devices are off, the one-time migration of midi_ignore=, and the rules of "off". Pure code and a file: runs on Linux.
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

    // --- parse and write back
    Store s = parse("# x\nmigrated=midi_ignore\noff=Midronome\noff*=UC MIDI\nnonsense\n\noff=\n");
    CHECK(s.migrated && s.off.size() == 1 && s.off[0] == "Midronome" && s.off_like.size() == 1 && s.off_like[0] == "UC MIDI", "parse");
    Store s2 = parse(serialize(s));
    CHECK(s2.migrated && s2.off == s.off && s2.off_like == s.off_like, "write and read again gives the same");

    // --- the rules of off
    CHECK(is_off(s, "Midronome", {"MIDIIN2 (Midronome)"}), "exact name is off");
    CHECK(is_off(s, "midronome", {}), "without case");
    CHECK(!is_off(s, "Midronome Pro", {}), "an exact line does not catch a longer name");
    CHECK(is_off(s, "Fireface UC MIDI", {"Fireface UC MIDI"}), "a line from midi_ignore catches every name that contains it");
    CHECK(!is_off(s, "Arturia BeatStep Pro", {"Arturia BeatStep Pro"}), "other devices stay on");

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
    CHECK(is_off(m1, "Midronome", {"MIDIIN3 (Midronome)"}), "the owner's Midronome is off after the first start");
    CHECK(!migrate(path, "Something Else"), "the second start does not migrate again");
    Store m2;
    load(path, &m2);
    CHECK(m2.off_like.size() == 2 && !is_off(m2, "Something Else", {}), "and midi_ignore is not read any more");
    // a toggle after the migration, then another start: the switch is kept and the migration does not come back
    Seen mid{"Midronome", {"Midronome", "MIDIIN2 (Midronome)", "MIDIIN3 (Midronome)"}};
    Seen uc{"Fireface UC MIDI", {"Fireface UC MIDI"}};
    set_off(&m2, mid, false, {mid, uc});
    save(path, m2);
    CHECK(!migrate(path, "Midronome"), "no migration after a switch");
    Store m3;
    load(path, &m3);
    CHECK(!is_off(m3, "Midronome", mid.ids) && is_off(m3, "Fireface UC MIDI", uc.ids), "Midronome is on, the other entry still off after a restart");
    remove(path.c_str());
    CHECK(migrate(path, ""), "no midi_ignore at all: the marker is written all the same");
    Store m4;
    load(path, &m4);
    CHECK(m4.migrated && m4.off.empty() && m4.off_like.empty(), "empty marker file");

    // --- switching: off writes the base name; a "contains" line that goes is replaced by exact lines of the other devices it caught
    Store t;
    t.migrated = true;
    t.off_like.push_back("UC");
    Seen a{"Fireface UC MIDI", {"Fireface UC MIDI"}}, b{"Behringer UC44", {"Behringer UC44"}}, c{"Arturia BeatStep Pro", {}};
    CHECK(is_off(t, a.base, a.ids) && is_off(t, b.base, b.ids), "the line caught both");
    set_off(&t, a, false, {a, b, c});
    CHECK(!is_off(t, a.base, a.ids) && is_off(t, b.base, b.ids) && !is_off(t, c.base, c.ids), "switching one on keeps the other off");
    CHECK(t.off_like.empty() && t.off.size() == 1 && t.off[0] == "Behringer UC44", "the pattern became an exact line");
    set_off(&t, c, true, {a, b, c});
    set_off(&t, c, true, {a, b, c});
    CHECK(t.off.size() == 2, "switching off twice writes one line (%zu)", t.off.size());
    // a second device of the same name shares one off
    Store u;
    Seen f1{"Foo", {"Foo"}}, f2{"Foo", {"2- Foo"}};
    set_off(&u, f1, true, {f1, f2});
    CHECK(is_off(u, f2.base, f2.ids), "the second device of that name is off with the first");
    set_off(&u, f2, false, {f1, f2});
    CHECK(!is_off(u, f1.base, f1.ids), "and on with it");

    // --- two programs: each reads the file as the other left it
    Store p1, p2;
    save(path, Store());
    load(path, &p1);
    set_off(&p1, mid, true, {mid});
    save(path, p1);
    load(path, &p2);    // the second program (a plug-in instance) reads it before it writes
    set_off(&p2, uc, true, {mid, uc});
    save(path, p2);
    Store fin;
    load(path, &fin);
    CHECK(is_off(fin, "Midronome", mid.ids) && is_off(fin, "Fireface UC MIDI", uc.ids), "both switches are in the file");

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
        CHECK(is_off(s5, "Midronome", {"MIDIIN2 (Midronome)"}), "after the first start the Midronome is off");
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
        CHECK(!is_off(s5, "Something", {}), "and has no effect");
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
    CHECK(!load(dir + "/nothing.conf", &none) && !is_off(none, "Midronome", {}), "no file: nothing off");
    printf(fails == 0 ? "midi_devices_conf: all passed\n" : "midi_devices_conf: %d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
