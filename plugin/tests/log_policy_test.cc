// log_policy_test.cc: the two rules of the plug-in's log (plugin/src/log_policy.h): the heartbeat gate and the keeping of earlier sessions' logs. Plain C++17, no host.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "log_policy.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; std::printf("FAIL "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
namespace fs = std::filesystem;
using namespace companion;

static void put(const fs::path &p, const std::string &s) { std::ofstream f(p, std::ios::binary); f << s; }
static std::string get(const fs::path &p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }

int main() {
    // the heartbeat: 1 day of a steady host = 2 s windows
    {
        HeartbeatGate g;
        int lines = 0;
        for (int i = 0; i < 43200; i++) { // 24 h, one check per 2 s
            if (g.due(false, 120.0, 512, 512, 2.0 * i)) lines++;
        }
        CHECK(lines >= 286 && lines <= 290, "a steady day: one line at the start and one every five minutes (%d lines; it was 43,200)", lines);
        g = HeartbeatGate();
        CHECK(g.due(false, 120.0, 512, 512, 0.0), "the first one is written");
        CHECK(!g.due(false, 120.0, 512, 512, 2.0), "nothing changed: not written");
        CHECK(g.due(true, 120.0, 512, 512, 4.0), "play: written");
        CHECK(!g.due(true, 120.0, 512, 512, 6.0), "playing on: not written");
        CHECK(g.due(false, 120.0, 512, 512, 8.0), "stop: written");
        CHECK(g.due(false, 121.5, 512, 512, 10.0), "a new tempo: written");
        CHECK(!g.due(false, 121.5004, 512, 512, 12.0), "a tempo that moved by less than 0.001: not written");
        CHECK(g.due(false, 121.5, 256, 512, 14.0), "the range of block sizes changed: written");
        CHECK(!g.due(false, 121.5, 256, 512, 14.0 + 299.0), "a quiet host for 299 s: not written");
        CHECK(g.due(false, 121.5, 256, 512, 14.0 + 300.0), "a quiet host for 300 s: one line to show that it is alive");
    }
    // the sessions: the log of the session before is kept, three generations, nothing more
    {
        fs::path dir = fs::temp_directory_path() / "log_policy_test";
        fs::remove_all(dir);
        fs::create_directories(dir);
        fs::path log = dir / "companion-test.log";
        CHECK(!rotateForNewSession(log), "no log yet: nothing to keep");
        put(log, "session 1\n");
        CHECK(rotateForNewSession(log) && !fs::exists(log) && get(dir / "companion-test.log.previous") == "session 1\n", "session 1 is kept as .previous");
        put(log, "session 2\n");
        put(dir / "companion-test.log.1", "older half of session 2\n");
        CHECK(rotateForNewSession(log), "session 2 ends");
        CHECK(get(dir / "companion-test.log.previous") == "session 2\n" && get(dir / "companion-test.log.previous2") == "session 1\n", "2 is .previous, 1 is .previous2");
        CHECK(!fs::exists(dir / "companion-test.log.1"), "the older half of the session that ended is not left to be mistaken for the new session's");
        put(log, "session 3\n"); rotateForNewSession(log);
        put(log, "session 4\n"); rotateForNewSession(log);
        put(log, "session 5\n"); rotateForNewSession(log);
        CHECK(get(dir / "companion-test.log.previous") == "session 5\n" && get(dir / "companion-test.log.previous2") == "session 4\n" && get(dir / "companion-test.log.previous3") == "session 3\n", "three generations are kept");
        int files = 0;
        for (auto &e : fs::directory_iterator(dir)) { (void)e; files++; }
        CHECK(files == 3, "nothing older is kept: %d files (3 expected: previous, previous2, previous3)", files);
        put(log, ""); // an empty log (nothing was written) does not push a good one out
        CHECK(!rotateForNewSession(log) && get(dir / "companion-test.log.previous") == "session 5\n", "an empty log does not replace a kept one");
        fs::remove_all(dir);
    }
    std::printf(fails ? "log_policy_test: %d FAILED\n" : "log_policy_test: all passed\n", fails);
    return fails ? 1 : 0;
}
