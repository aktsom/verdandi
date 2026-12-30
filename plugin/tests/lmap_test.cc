// LIVE MAP (version 13): the map text of the plug-in (src/lmap.h): parse, write, titles, the project chunk. Plain C++, no SDK.
// build: g++ -std=c++17 -I../src lmap_test.cc -o lmap_test && ./lmap_test lmap_golden.txt
#include <cstdio>
#include <fstream>
#include <sstream>
#include "lmap.h"
using namespace companion;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { fails++; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(int argc, char **argv) {
    // empty text = a valid empty map; not a map = refused
    { LmapMap m; CHECK(lmapParse("", m)); CHECK(m.empty()); CHECK(m.mapped() == 0); }
    { LmapMap m; CHECK(!lmapParse("hello\n", m)); CHECK(m.empty()); }
    // titles
    { LmapMap m; CHECK(lmapTitle(m, 0) == "Slot 001"); CHECK(lmapTitle(m, 127) == "Slot 128"); CHECK(lmapTitle(m, 128) == ""); CHECK(lmapTitle(m, -1) == ""); }
    // the golden text (the same file norns' Lua test reads)
    if (argc > 1) {
        std::ifstream f(argv[1], std::ios::binary);
        std::stringstream ss; ss << f.rdbuf();
        const std::string g = ss.str();
        CHECK(!g.empty());
        LmapMap m;
        CHECK(lmapParse(g, m));
        CHECK(m.on && m.hint);
        CHECK(m.slot[0].state == 'M' && m.slot[0].id == "output_level" && m.slot[0].name == "out level" && m.slot[0].touched);
        CHECK(m.slot[1].state == 'R' && m.slot[1].id.empty());
        CHECK(m.slot[2].state == 'M' && !m.slot[2].touched);
        CHECK(m.slot[3].state == 0);
        CHECK(m.slot[76].state == 'M' && m.slot[76].scope == "my script" && m.slot[76].id == "cutoff\tid" && m.slot[76].name == "cut\\off \n 2");
        CHECK(m.slot[127].state == 'R');
        CHECK(m.mapped() == 3 && m.retired() == 2 && m.touchedCount() == 2);
        CHECK(lmapTitle(m, 0) == "out level");
        CHECK(lmapTitle(m, 1) == "Slot 002");  // retired: the default title, the slot stays empty
        CHECK(lmapTitle(m, 3) == "Slot 004");
        CHECK(lmapTitle(m, 127) == "Slot 128");
        // what we write is what norns writes (the unknown line is dropped): reading it again gives the same map
        const std::string w = lmapSerialize(m);
        LmapMap m2;
        CHECK(lmapParse(w, m2));
        CHECK(lmapSerialize(m2) == w);
        CHECK(m2.slot[76].name == m.slot[76].name && m2.slot[76].id == m.slot[76].id);
    }
    // mapped line without an id points at nothing: it becomes retired
    { LmapMap m; CHECK(lmapParse("LM1\ns\t5\tM\tsys\t\tname\t-\n", m)); CHECK(m.slot[4].state == 'R'); CHECK(lmapTitle(m, 4) == "Slot 005"); }
    // slots out of range, short lines, CRLF
    { LmapMap m; CHECK(lmapParse("LM1\r\ns\t0\tM\tsys\ta\tb\t-\r\ns\t129\tM\tsys\ta\tb\t-\r\ns\t3\tM\r\ns\t4\tM\tsys\ta\tb\t-\r\n", m)); CHECK(m.mapped() == 1 && m.slot[3].state == 'M'); }
    // long names are cut at a character boundary, control characters go
    { LmapMap m; m.slot[0].state = 'M'; m.slot[0].id = "x"; m.slot[0].name = std::string(40, 'a'); CHECK(lmapTitle(m, 0).size() == 24);
      std::string u; for (int i = 0; i < 20; i++) u += "\xC3\xA4"; m.slot[1].state = 'M'; m.slot[1].id = "y"; m.slot[1].name = u;
      std::string t = lmapTitle(m, 1); CHECK(t.size() == 24); CHECK(((unsigned char)t.back() & 0xC0) != 0x80 || t.size() % 2 == 0);
      m.slot[2].state = 'M'; m.slot[2].id = "z"; m.slot[2].name = "\x01\x02"; CHECK(lmapTitle(m, 2) == "Slot 003"); }
    // canon: an empty map and "" are the same; a changed name is not
    { LmapMap m; m.on = false; CHECK(lmapCanon("LM1\nh\ton=0\thint=0\n").empty()); CHECK(lmapCanon("") .empty());
      CHECK(!lmapCanon("LM1\nh\ton=1\thint=0\n").empty()); }
    // the project chunk
    { float v[kLmapSlots]; for (int i = 0; i < kLmapSlots; i++) v[i] = i / 127.f;
      const std::string c = lmapMakeChunk("LM1\n", v);
      std::string t; std::vector<float> vals;
      CHECK(lmapParseChunk(c, t, vals)); CHECK(t == "LM1\n"); CHECK(vals.size() == 128); CHECK(vals[127] == 1.f && vals[0] == 0.f && vals[64] == v[64]);
      CHECK(!lmapParseChunk(c.substr(0, 6), t, vals));         // cut
      CHECK(!lmapParseChunk(std::string(3, '\0'), t, vals));
      std::string cut = c.substr(0, c.size() - 10); t.clear(); vals.clear();   // values cut short: the ones that are whole are taken
      CHECK(lmapParseChunk(cut, t, vals)); CHECK(vals.size() == 125);
      std::string bad = c; bad[0] = (char)0xff; bad[1] = (char)0xff; bad[2] = (char)0xff; bad[3] = (char)0x7f;  // a text length that cannot be
      CHECK(!lmapParseChunk(bad, t, vals));
      float nan = 0.f / 0.f, w[kLmapSlots] = {}; w[5] = nan; w[6] = 2.f; w[7] = 0.25f;
      CHECK(lmapParseChunk(lmapMakeChunk("", w), t, vals)); CHECK(vals[5] == 0.f && vals[6] == 0.f && vals[7] == 0.25f); }
    std::printf(fails ? "lmap_test: %d FAILED\n" : "lmap_test: all passed\n", fails);
    return fails ? 1 : 0;
}
