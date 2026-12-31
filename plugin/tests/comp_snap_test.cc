// comp_snap_test.cc (plugin stage P2c): matron/src/platform/windows/companion/comp_snap.cc
//   comp_snap_test <scratch dir> [snapshot file made by companion_snapshot_test.lua <its folder>]
// With a snapshot file: the real text the Lua side makes is restored into an empty folder and every file is compared with the one it came from.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include "../../matron/src/platform/windows/companion/comp_snap.h"
#include "../src/snap_text.h"

static int checks = 0, fails = 0;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL: %s\n", what); } } while (0)

static bool exists(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }
static std::string slurp(const std::string &p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void put(const std::string &p, const std::string &d) { std::ofstream f(p, std::ios::binary); f << d; }
static std::string entry(const std::string &rel, const std::string &data) { return "@@ " + std::to_string(data.size()) + " " + rel + "\n" + data + "\n"; }

int main(int argc, char **argv) {
    std::string dir = argc > 1 ? argv[1] : "/tmp/p2c-restore";
    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s'", dir.c_str(), dir.c_str());
    if (system(cmd) != 0) return 2;
    char rep[300];

    // not a snapshot
    CHECK(csn_restore("", dir.c_str(), rep, sizeof rep) == -1, "an empty text is no snapshot");
    CHECK(csn_restore("hello", dir.c_str(), rep, sizeof rep) == -1, "text without the header is no snapshot");
    CHECK(csn_restore(nullptr, dir.c_str(), rep, sizeof rep) == -1, "no text");

    // paths
    CHECK(csn_path_ok("dust/data/system.state") && csn_path_ok("audio.conf") && csn_path_ok("ui.conf") && csn_path_ok("dust/data/awake/awake-01.pset"), "the paths of the settings are fine");
    CHECK(!csn_path_ok("../x") && !csn_path_ok("dust/data/../../x") && !csn_path_ok("/etc/passwd") && !csn_path_ok("C:/x") && !csn_path_ok("dust\\data\\x") && !csn_path_ok("dust/code/x.lua") && !csn_path_ok("norns.exe") && !csn_path_ok("dust/data/") && !csn_path_ok(""),
          "nothing outside the settings can be written: no .., no absolute path, no drive, no backslash, no scripts, no program files");

    // a fresh folder: everything is written, a bad entry is refused
    std::string snap = "VSNAP1\n";
    snap += entry("dust/data/system.state", "norns.state.script = '/home/we/dust/code/awake/awake.lua'\n");
    snap += entry("dust/data/awake/awake-01.pset", "tempo 120\n");
    snap += entry("audio.conf", "monome_serial=m1\n");
    snap += entry("../evil.txt", "no\n");
    snap += entry("dust/code/x/x.lua", "no\n");
    std::string home = dir + "/id-f8b73f07/home";
    int n = csn_restore(snap.c_str(), home.c_str(), rep, sizeof rep);
    printf("%s\n", rep);
    CHECK(n == 3, "three files written, two refused");
    CHECK(slurp(home + "/system/system.state") == "norns.state.script = '/home/we/dust/code/awake/awake.lua'\n", "the text is kept as it is (the virtual /home/we is the same on every computer)");
    CHECK(slurp(home + "/dust/data/awake/awake-01.pset") == "tempo 120\n", "the script's pset is back (its folder is made)");
    CHECK(!exists(dir + "/id-f8b73f07/evil.txt") && !exists(dir + "/evil.txt") && !exists(home + "/dust/code/x/x.lua"), "the refused entries were not written");

    // a file that is there is never overwritten
    put(home + "/audio.conf", "monome_serial=newer\n");
    n = csn_restore(snap.c_str(), home.c_str(), rep, sizeof rep);
    CHECK(n == 0 && slurp(home + "/audio.conf") == "monome_serial=newer\n", "a file that is in the folder already is kept as it is (it is newer than the project)");
    // a file that is missing is written even when the folder is not new
    remove((home + "/dust/data/awake/awake-01.pset").c_str());
    n = csn_restore(snap.c_str(), home.c_str(), rep, sizeof rep);
    CHECK(n == 1 && exists(home + "/dust/data/awake/awake-01.pset"), "a file that is missing is written back");

    // P2d: the project's own entries are always written, even over a file that is there, and only at the top of the home
    CHECK(csn_path_ok("project-params.txt") && csn_path_ok("project-window.txt") && !csn_path_ok("project-other.txt") && !csn_path_ok("dust/project-params.txt") && !csn_path_ok("project-params.txt/x"), "the two project entries are fine, nothing else with that name");
    put(home + "/project-params.txt", "old\n");
    std::string psnap = "VSNAP1\n" + entry("project-params.txt", "@script x\n") + entry("project-window.txt", "pin=1\n") + entry("audio.conf", "monome_serial=other\n");
    n = csn_restore(psnap.c_str(), home.c_str(), rep, sizeof rep);
    printf("%s\n", rep);
    CHECK(slurp(home + "/project-params.txt") == "@script x\n" && slurp(home + "/project-window.txt") == "pin=1\n", "the project entries are written over what was there");
    CHECK(slurp(home + "/audio.conf") == "monome_serial=newer\n", "audio.conf (a setting of the folder) is still kept");
    CHECK(std::string(rep).find("2 project entries") != std::string::npos, "the report names them");
    // P2f: the window files (size and place) are project entries too: always written, only at the top of the home, nothing else with a similar name
    CHECK(csn_path_ok("main-window.conf") && csn_path_ok("grid-window.conf") && csn_path_ok("arc-window.conf") && !csn_path_ok("other-window.conf") && !csn_path_ok("dust/main-window.conf"), "the three window files are fine, nothing else with a similar name");
    put(home + "/main-window.conf", "x=1\ny=1\n");
    std::string wsnap = "VSNAP1\n" + entry("main-window.conf", "x=40\ny=50\nw=700\nh=400\n") + entry("grid-window.conf", "x=5\ny=6\n");
    csn_restore(wsnap.c_str(), home.c_str(), rep, sizeof rep);
    CHECK(slurp(home + "/main-window.conf") == "x=40\ny=50\nw=700\nh=400\n" && slurp(home + "/grid-window.conf") == "x=5\ny=6\n", "the window files of the project are written over the ones that were there");

    // a text that is cut short: what is whole is written, nothing crashes
    std::string cut = snap.substr(0, snap.size() - 20);
    std::string home2 = dir + "/cut/home";
    n = csn_restore(cut.c_str(), home2.c_str(), rep, sizeof rep);
    CHECK(n >= 1, "a cut text: the whole entries come back");
    std::string lie = "VSNAP1\n@@ 99999 dust/data/system.state\nshort\n";
    CHECK(csn_restore(lie.c_str(), (dir + "/lie").c_str(), rep, sizeof rep) == 0, "a length that is longer than the text writes nothing");

    // the real text of the Lua side
    if (argc > 3) {
        std::string text = slurp(argv[2]), src = argv[3];
        std::string home3 = dir + "/fromlua/home";
        n = csn_restore(text.c_str(), home3.c_str(), rep, sizeof rep);
        printf("%s\n", rep);
        CHECK(n >= 6, "the Lua snapshot restores its files");
        CHECK(slurp(home3 + "/project-params.txt").find("@script ") == 0 && slurp(home3 + "/project-params.txt").find("\"tempo\"") != std::string::npos, "the saved params of the running script are back (project-params.txt)");
        const char *same[] = {"audio.conf", "ui.conf", "dust/data/awake/awake-01.pset", "dust/data/awake/pset-last.txt"};
        for (const char *r : same) CHECK(slurp(home3 + "/" + r) == slurp(src + "/" + r), r);
        // P2e: the system's files are in this instance's own folder <home>/system/ (dust/data is shared by every instance)
        CHECK(slurp(home3 + "/system/system.mods") == slurp(src + "/dust/data/system.mods"), "system.mods goes to <home>/system/");
        CHECK(slurp(home3 + "/system/system.display") == slurp(src + "/dust/data/system.display"), "system.display goes to <home>/system/");
        CHECK(!exists(home3 + "/dust/data/system.state") && !exists(home3 + "/dust/data/system.mods"), "no system file is written into the shared dust/data");
        // P2l: a RESTART of the companion (the whole snapshot) and a REOPENED PROJECT (what the plug-in saves: the restart-only entries are left out) both give the look (style, colours) and the MIDI MAP settings
        // (the DEVICE rows) back, as they were; only a restart gives the detached screen's place
        CHECK(slurp(home3 + "/box.conf") == slurp(src + "/box.conf") && slurp(home3 + "/box.conf").find("style=pixel") != std::string::npos && slurp(home3 + "/box.conf").find("box=000000") != std::string::npos, "restart: box.conf (style pixel, box black) is back");
        CHECK(slurp(home3 + "/midimap.conf") == slurp(src + "/midimap.conf") && slurp(home3 + "/midimap.conf").find("global.dev=Ableton Push 2 2") != std::string::npos, "restart: midimap.conf (the DEVICE rows) is back");
        CHECK(slurp(home3 + "/screen-window.conf") == slurp(src + "/screen-window.conf"), "restart: the screen window's place is back");
        {
            std::string proj = companion::dropRestartOnly(text), home5 = dir + "/reopen/home";
            csn_restore(proj.c_str(), home5.c_str(), rep, sizeof rep);
            CHECK(slurp(home5 + "/box.conf") == slurp(src + "/box.conf"), "reopen: box.conf (style pixel, box black) is back");
            CHECK(slurp(home5 + "/midimap.conf") == slurp(src + "/midimap.conf"), "reopen: midimap.conf (the DEVICE rows) is back");
            CHECK(!exists(home5 + "/screen-window.conf"), "reopen: the screen window's place is not part of the project");
        }
        std::string st = slurp(home3 + "/system/system.state");
        CHECK(st.find("script = '/home/we/dust/code/awake/awake.lua'") != std::string::npos, "system.state: the script path is back");
        CHECK(st.find("mix.output = -12") != std::string::npos, "system.state: the mixer setting is back");
    }
    {   // MIDI PORTS step 1, fix round 2: the output ports an instance switched on (midi_outputs.conf) are part of the project: they were refused when a project was reopened (the file was not on the list of paths a snapshot may hold)
        std::string home6 = dir + "/id-outputs/home";
        CHECK(csn_path_ok("midi_outputs.conf") && !csn_path_ok("restart/midi_outputs.conf") && !csn_path_ok("midi_outputs.conf.tmp1"), "midi_outputs.conf is a path a snapshot may hold (and nothing like it)");
        std::string sn = "VSNAP1\n" + entry("midi_outputs.conf", "# Verdandi\non=loopMIDI\non=loop 02\n");
        int w = csn_restore(sn.c_str(), home6.c_str(), rep, sizeof rep);
        CHECK(w == 1 && slurp(home6 + "/midi_outputs.conf") == "# Verdandi\non=loopMIDI\non=loop 02\n", "reopen: midi_outputs.conf is written back with both ports");
        CHECK(std::string(rep).find("refused") == std::string::npos, "and nothing is refused");
    }
    {   // P2k: "restart/" entries (the look, the MIDI MAP settings, the screen window) are written to the home under the name after "restart/"; a file that is there stays; other names after restart/ are refused
        std::string home4 = dir + "/id-restart/home";
        CHECK(csn_path_ok("restart/box.conf") && csn_path_ok("restart/midimap.conf") && csn_path_ok("restart/screen-window.conf") && !csn_path_ok("restart/audio.conf") && !csn_path_ok("restart/../x") && !csn_path_ok("restart/"), "the restart-only paths");
        std::string sn = "VSNAP1\n" + entry("restart/box.conf", "style=pixel\nbox=ff8800\n") + entry("restart/midimap.conf", "on_clash=both\n") + entry("restart/evil.sh", "no\n") + entry("audio.conf", "monome_serial=m2\n");
        csn_restore(sn.c_str(), home4.c_str(), rep, sizeof rep);
        CHECK(slurp(home4 + "/box.conf") == "style=pixel\nbox=ff8800\n" && slurp(home4 + "/midimap.conf") == "on_clash=both\n", "the look and the MIDI MAP settings are back under their own names");
        CHECK(!exists(home4 + "/restart") && !exists(home4 + "/evil.sh") && !exists(home4 + "/restart/evil.sh"), "no restart folder, nothing else written");
        put(home4 + "/box.conf", "style=aluminium\n");
        csn_restore(sn.c_str(), home4.c_str(), rep, sizeof rep);
        CHECK(slurp(home4 + "/box.conf") == "style=aluminium\n", "a file that is there is kept");
    }
    printf("comp_snap_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
