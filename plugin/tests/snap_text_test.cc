// P2k: dropRestartOnly keeps the project's entries and drops the "restart/" ones (what is saved in the project does not change)
#include <stdio.h>
#include "../src/snap_text.h"
static int fails = 0;
#define CHECK(c, w) do { if (!(c)) { fails++; printf("FAIL %s\n", w); } } while (0)
static std::string entry(const std::string &name, const std::string &data) { return "@@ " + std::to_string(data.size()) + " " + name + "\n" + data + "\n"; }
int main() {
    using companion::dropRestartOnly;
    std::string a = entry("audio.conf", "x=1\n"), b = entry("restart/box.conf", "style=pixel\n"), c = entry("dust/data/system.mods", "mod\n"), d = entry("restart/midimap.conf", "@@ 5 restart/x\nfake\n");
    CHECK(dropRestartOnly("VSNAP1\n" + a + b + c + d) == "VSNAP1\n" + a + c, "restart entries are dropped, the others kept in order (also a body that looks like an entry)");
    CHECK(dropRestartOnly("VSNAP1\n" + a + c) == "VSNAP1\n" + a + c, "a snapshot without them is unchanged");
    CHECK(dropRestartOnly("VSNAP1\n") == "VSNAP1\n", "an empty snapshot");
    CHECK(dropRestartOnly("") == "", "no text");
    CHECK(dropRestartOnly("VSNAP1\n@@ 99 x\nshort") == "VSNAP1\n@@ 99 x\nshort", "a cut text is returned as it is");
    CHECK(dropRestartOnly("VSNAP1\n" + a + b) == "VSNAP1\n" + a, "the last entry too");
    if (!fails) printf("snap_text: all passed\n");
    return fails != 0;
}
