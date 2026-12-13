// M57 (docs/port/phase-m57.md): the OSC front (matron/src/platform/windows/osc_front/osc_front.cc) over loopback, with a liblo client that plays "the other program": it lists the devices, asks to be told of a new one, draws
// on the grid and the arc (the messages land in the real device state, vgrid_proto.c), sends /sys messages and gets keys and encoder turns back. the blocked case holds port 12002 with a liblo server, as a real serialosc
// does (it shares the port: the front still has to see it as held). the same file runs on Windows in the CI probe of the real program.
//   g++ -std=gnu++14 -pthread linux/tests/osc_front_test.cc matron/src/platform/windows/osc_front/osc_front.cc matron/src/platform/macos/vgrid_proto.c ... $(pkg-config --cflags --libs liblo)
#include <lo/lo.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include "../../matron/src/platform/macos/vgrid_proto.h"
#include "../../matron/src/platform/windows/osc_front/osc_front.h"
}

static int fails = 0;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fails++;                                                                                                   \
            printf("FAIL " __VA_ARGS__);                                                                               \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static vgrid_proto_t grid_dev, arc_dev;
static std::mutex dev_lock;
static std::atomic<int> changed_calls{0};
static std::string owner_name = "testprog.exe";

static void host_feed(void *dev, const uint8_t *b, size_t n) {
    std::lock_guard<std::mutex> g(dev_lock);
    int changed = 0;
    uint8_t reply[64];
    vgrid_proto_feed((vgrid_proto_t *)dev, b, n, reply, sizeof reply, &changed);
}
static int host_owner(int, char *name, size_t cap) {
    snprintf(name, cap, "%s", owner_name.c_str());
    return 1;
}
static void host_changed(void) { changed_calls++; }

// ---- the other program: one liblo server that collects what it is sent
struct Got {
    std::string path;
    std::string types;
    std::vector<std::string> args;
};
static std::mutex got_lock;
static std::vector<Got> got;
static int collect(const char *path, const char *types, lo_arg **argv, int argc, lo_message, void *) {
    Got g;
    g.path = path;
    g.types = types;
    for (int i = 0; i < argc; i++) {
        char b[96];
        if (types[i] == 'i') snprintf(b, sizeof b, "%d", argv[i]->i);
        else if (types[i] == 's') snprintf(b, sizeof b, "%s", &argv[i]->s);
        else snprintf(b, sizeof b, "?");
        g.args.push_back(b);
    }
    std::lock_guard<std::mutex> l(got_lock);
    got.push_back(g);
    return 0;
}
static lo_server client;
static std::thread client_thread;
static std::atomic<bool> client_run{true};
static int client_port;

static void pump_client() {
    while (client_run) {
        lo_server_recv_noblock(client, 10);
    }
}
static void clear_got() {
    std::lock_guard<std::mutex> l(got_lock);
    got.clear();
}
static bool wait_for(const char *path, Got *out = nullptr, int ms = 1500) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        {
            std::lock_guard<std::mutex> l(got_lock);
            for (auto &g : got) {
                if (g.path == path) {
                    if (out) *out = g;
                    return true;
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}
static int count_of(const char *path) {
    std::lock_guard<std::mutex> l(got_lock);
    int n = 0;
    for (auto &g : got) n += g.path == path;
    return n;
}
static void settle() { std::this_thread::sleep_for(std::chrono::milliseconds(120)); }

static lo_address to_port(int port) {
    char p[16];
    snprintf(p, sizeof p, "%d", port);
    return lo_address_new("127.0.0.1", p);
}

static int level(int x, int y) {
    std::lock_guard<std::mutex> g(dev_lock);
    return grid_dev.level[y][x];
}
static int ring(int r, int x) {
    std::lock_guard<std::mutex> g(dev_lock);
    return arc_dev.ring[r][x];
}

static bool loopback_only(int port) {
    // Linux: /proc/net/udp lists the local address in hex (0100007F = 127.0.0.1)
    FILE *f = fopen("/proc/net/udp", "r");
    if (!f) return true; // (not Linux: the CI probe of the real program checks it there)
    char line[512];
    bool seen = false, ok = true;
    char want[16];
    snprintf(want, sizeof want, ":%04X", port);
    while (fgets(line, sizeof line, f)) {
        char *colon = strchr(line, ':');
        if (!colon) continue;
        char addr[64];
        if (sscanf(colon + 1, " %63s", addr) != 1) continue;
        if (strstr(addr, want) != NULL) {
            seen = true;
            if (strncmp(addr, "0100007F", 8) != 0) ok = false;
        }
    }
    fclose(f);
    return seen && ok;
}

int main() {
    osc_front_host_t host = {host_feed, host_owner, host_changed};
    osc_front_init(&host);
    vgrid_proto_init(&grid_dev, "virtual grid", 16, 8);
    vgrid_proto_init_arc(&arc_dev, "monome arc virtual", 4);

    client = lo_server_new(nullptr, nullptr);
    lo_server_add_method(client, nullptr, nullptr, collect, nullptr);
    client_port = lo_server_get_port(client);
    client_thread = std::thread(pump_client);
    char state[96];

    // ---- nothing on: no discovery
    CHECK(strcmp(osc_front_state(OSC_FRONT_GRID, state, sizeof state), "off") == 0, "both off at the start: %s", state);

    // ---- blocked: a liblo server holds 12002 (it shares the port, as a real serialosc does)
    {
        lo_server held = lo_server_new("12002", nullptr);
        CHECK(held != nullptr, "the test could not hold port 12002");
        if (held) {
            int r = osc_front_set_share(OSC_FRONT_GRID, 1);
            CHECK(r == -1, "a held port does not switch on (got %d)", r);
            CHECK(strcmp(osc_front_state(OSC_FRONT_GRID, state, sizeof state), "blocked: testprog.exe") == 0, "the state names the program: %s", state);
            CHECK(!osc_front_wanted(OSC_FRONT_GRID), "a blocked switch is not on");
            r = osc_front_set_share(OSC_FRONT_ARC, 1);
            CHECK(r == -1, "the arc switch is blocked the same way (got %d)", r);
            lo_server_free(held);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
        CHECK(strcmp(osc_front_state(OSC_FRONT_GRID, state, sizeof state), "off") == 0, "the port is free again: off (%s)", state);
    }

    // ---- the grid on
    changed_calls = 0;
    CHECK(osc_front_set_share(OSC_FRONT_GRID, 1) == 1, "SHARE GRID on");
    CHECK(changed_calls == 1, "the host is told once (%d)", changed_calls.load());
    CHECK(strcmp(osc_front_state(OSC_FRONT_GRID, state, sizeof state), "on") == 0, "state on: %s", state);
    CHECK(strcmp(osc_front_state(OSC_FRONT_ARC, state, sizeof state), "off") == 0, "the arc is independent: off (%s)", state);
    CHECK(loopback_only(12002), "port 12002 is bound to 127.0.0.1 only");
    // asks before a device exists: nothing is listed
    lo_address disc = to_port(12002);
    lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
    settle();
    CHECK(count_of("/serialosc/device") == 0, "no device before it is attached");
    lo_send(disc, "/serialosc/notify", "si", "127.0.0.1", client_port);
    settle();
    int gport = osc_front_attach(OSC_FRONT_GRID, 16, 8, &grid_dev);
    CHECK(gport > 0, "attach gives the device its own port");
    CHECK(gport != 12002, "the device port is not the discovery port");
    CHECK(loopback_only(gport), "the device port is bound to 127.0.0.1 only");
    Got g;
    CHECK(wait_for("/serialosc/add", &g), "the program that asked for news is told of the device");
    CHECK(g.types == "ssi" && g.args.size() == 3 && g.args[0] == "m0000001" && g.args[1] == "monome 128 (virtual)" && g.args[2] == std::to_string(gport), "/serialosc/add m0000001 monome 128 (virtual) <port>: %s %s %s", g.args.size() > 0 ? g.args[0].c_str() : "", g.args.size() > 1 ? g.args[1].c_str() : "", g.args.size() > 2 ? g.args[2].c_str() : "");
    // the notification is sent once
    clear_got();
    lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
    CHECK(wait_for("/serialosc/device", &g), "/serialosc/list answers with the device");
    CHECK(g.types == "ssi" && g.args[0] == "m0000001" && g.args[2] == std::to_string(gport), "the list entry: id and port");
    CHECK(count_of("/serialosc/device") == 1, "only the grid is listed (the arc switch is off)");

    // ---- the arc on: its own entry; the program asks again for news first
    lo_send(disc, "/serialosc/notify", "si", "127.0.0.1", client_port);
    settle();
    clear_got();
    CHECK(osc_front_set_share(OSC_FRONT_ARC, 1) == 1, "SHARE ARC on while the grid is on");
    int aport = osc_front_attach(OSC_FRONT_ARC, 0, 0, &arc_dev);
    CHECK(aport > 0 && aport != gport, "the arc has its own port");
    CHECK(wait_for("/serialosc/add", &g) && g.args[0] == "m0000002" && g.args[1].find("virtual") != std::string::npos && g.args[1].find("arc") != std::string::npos, "the arc is announced with its own id and a name that says virtual: %s", g.args.size() > 1 ? g.args[1].c_str() : "?");
    clear_got();
    lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
    settle();
    CHECK(count_of("/serialosc/device") == 2, "both devices are listed (%d)", count_of("/serialosc/device"));

    // ---- the device protocol: /sys/info, /sys/port, /sys/prefix
    lo_address dev = to_port(gport);
    clear_got();
    lo_send(dev, "/sys/port", "i", client_port);
    lo_send(dev, "/sys/info", "");
    CHECK(wait_for("/sys/rotation"), "/sys/info is answered");
    settle();
    {
        std::lock_guard<std::mutex> l(got_lock);
        std::vector<std::string> order;
        for (auto &x : got) order.push_back(x.path);
        const char *want[] = {"/sys/id", "/sys/size", "/sys/host", "/sys/port", "/sys/prefix", "/sys/rotation"};
        bool ok = order.size() == 6;
        for (int i = 0; ok && i < 6; i++) ok = order[i] == want[i];
        CHECK(ok, "/sys/info: id, size, host, port, prefix, rotation (got %zu messages)", order.size());
        for (auto &x : got) {
            if (x.path == "/sys/id") CHECK(x.args[0] == "m0000001", "/sys/id");
            if (x.path == "/sys/size") CHECK(x.args[0] == "16" && x.args[1] == "8", "/sys/size 16 8");
            if (x.path == "/sys/port") CHECK(x.args[0] == std::to_string(client_port), "/sys/port is the one set");
            if (x.path == "/sys/prefix") CHECK(x.args[0] == "/monome", "default prefix /monome");
            if (x.path == "/sys/rotation") CHECK(x.args[0] == "0", "rotation 0");
            if (x.path == "/sys/host") CHECK(x.args[0] == "127.0.0.1", "host 127.0.0.1");
        }
    }
    clear_got();
    lo_send(dev, "/sys/rotation", "i", 90);
    lo_send(dev, "/sys/info", "");
    wait_for("/sys/rotation");
    {
        std::lock_guard<std::mutex> l(got_lock);
        for (auto &x : got) if (x.path == "/sys/rotation") CHECK(x.args[0] == "0", "a rotation is not applied: still 0");
    }

    // ---- LEDs: every message lands in the device state as it does for a script
    lo_send(dev, "/monome/grid/led/set", "iii", 3, 2, 1);
    settle();
    CHECK(level(3, 2) == 15, "/grid/led/set x y 1");
    lo_send(dev, "/monome/grid/led/set", "iii", 3, 2, 0);
    settle();
    CHECK(level(3, 2) == 0, "/grid/led/set x y 0");
    lo_send(dev, "/monome/grid/led/all", "i", 1);
    settle();
    CHECK(level(0, 0) == 15 && level(15, 7) == 15, "/grid/led/all 1");
    lo_send(dev, "/monome/grid/led/all", "i", 0);
    settle();
    CHECK(level(0, 0) == 0 && level(15, 7) == 0, "/grid/led/all 0");
    lo_send(dev, "/monome/grid/led/map", "iiiiiiiiii", 8, 0, 1, 2, 4, 8, 16, 32, 64, 128);
    settle();
    CHECK(level(8, 0) == 15 && level(9, 0) == 0 && level(9, 1) == 15 && level(15, 7) == 15 && level(14, 7) == 0, "/grid/led/map (a bit per LED, 8 x 8 from x 8)");
    lo_send(dev, "/monome/grid/led/all", "i", 0);
    lo_send(dev, "/monome/grid/led/row", "iiii", 0, 3, 0x81, 0x01);
    settle();
    CHECK(level(0, 3) == 15 && level(7, 3) == 15 && level(8, 3) == 15 && level(9, 3) == 0, "/grid/led/row x y d d: 8 LEDs per number");
    lo_send(dev, "/monome/grid/led/all", "i", 0);
    lo_send(dev, "/monome/grid/led/col", "iii", 5, 0, 0x03);
    settle();
    CHECK(level(5, 0) == 15 && level(5, 1) == 15 && level(5, 2) == 0, "/grid/led/col x y d");
    lo_send(dev, "/monome/grid/led/level/set", "iii", 4, 4, 9);
    lo_send(dev, "/monome/grid/led/intensity", "i", 7);
    settle();
    CHECK(level(4, 4) == 9, "/grid/led/level/set");
    {
        std::lock_guard<std::mutex> l(dev_lock);
        CHECK(grid_dev.intensity == 7, "/grid/led/intensity");
    }
    lo_send(dev, "/monome/grid/led/level/all", "i", 3);
    settle();
    CHECK(level(0, 0) == 3 && level(15, 7) == 3, "/grid/led/level/all");
    {
        lo_message m = lo_message_new();
        lo_message_add_int32(m, 0);
        lo_message_add_int32(m, 0);
        for (int i = 0; i < 64; i++) lo_message_add_int32(m, i % 16);
        lo_send_message(dev, "/monome/grid/led/level/map", m);
        lo_message_free(m);
        settle();
        CHECK(level(0, 0) == 0 && level(1, 0) == 1 && level(7, 0) == 7 && level(0, 1) == 8 && level(7, 7) == 15, "/grid/led/level/map: 64 levels, row by row");
        m = lo_message_new();
        lo_message_add_int32(m, 0);
        lo_message_add_int32(m, 6);
        for (int i = 0; i < 16; i++) lo_message_add_int32(m, i % 16);
        lo_send_message(dev, "/monome/grid/led/level/row", m);
        lo_message_free(m);
        settle();
        CHECK(level(0, 6) == 0 && level(7, 6) == 7 && level(8, 6) == 8 && level(15, 6) == 15, "/grid/led/level/row x y l*16: two groups of 8");
        m = lo_message_new();
        lo_message_add_int32(m, 2);
        lo_message_add_int32(m, 0);
        for (int i = 0; i < 8; i++) lo_message_add_int32(m, 15 - i);
        lo_send_message(dev, "/monome/grid/led/level/col", m);
        lo_message_free(m);
        settle();
        CHECK(level(2, 0) == 15 && level(2, 7) == 8, "/grid/led/level/col x y l*8");
    }
    // a message for the arc is not for the grid, a malformed one does nothing
    lo_send(dev, "/monome/ring/set", "iii", 0, 5, 9);
    lo_send(dev, "/monome/grid/led/set", "s", "nonsense");
    settle();
    CHECK(ring(0, 5) == 0, "a ring message on the grid's port does nothing");

    // ---- keys out, with the prefix as set
    clear_got();
    osc_front_device_event((void *)(intptr_t)OSC_FRONT_GRID, OSC_FRONT_EV_KEY, 5 | (3 << 8), 1);
    CHECK(wait_for("/monome/grid/key", &g) && g.types == "iii" && g.args[0] == "5" && g.args[1] == "3" && g.args[2] == "1", "/monome/grid/key 5 3 1");
    lo_send(dev, "/sys/prefix", "s", "pad");
    settle();
    clear_got();
    osc_front_device_event((void *)(intptr_t)OSC_FRONT_GRID, OSC_FRONT_EV_KEY, 5 | (3 << 8), 0);
    CHECK(wait_for("/pad/grid/key", &g) && g.args[2] == "0", "a prefix without a slash gets one: /pad/grid/key 5 3 0");
    lo_send(dev, "/sys/prefix", "s", "/monome");
    settle();

    // ---- the arc
    lo_address arc = to_port(aport);
    lo_send(arc, "/sys/port", "i", client_port);
    clear_got();
    lo_send(arc, "/sys/info", "");
    CHECK(wait_for("/sys/rotation"), "the arc answers /sys/info");
    settle();
    {
        std::lock_guard<std::mutex> l(got_lock);
        bool size = false, id = false;
        for (auto &x : got) { size = size || x.path == "/sys/size"; if (x.path == "/sys/id") id = x.args[0] == "m0000002"; }
        CHECK(id, "the arc's /sys/id is m0000002");
        CHECK(!size, "an arc has no /sys/size");
    }
    lo_send(arc, "/monome/ring/set", "iii", 1, 10, 12);
    lo_send(arc, "/monome/ring/all", "ii", 2, 5);
    lo_send(arc, "/monome/ring/range", "iiii", 3, 60, 1, 9);
    settle();
    CHECK(ring(1, 10) == 12, "/ring/set");
    CHECK(ring(2, 0) == 5 && ring(2, 63) == 5, "/ring/all");
    CHECK(ring(3, 60) == 9 && ring(3, 63) == 9 && ring(3, 0) == 9 && ring(3, 1) == 9 && ring(3, 2) == 0 && ring(3, 59) == 0, "/ring/range wraps through the top");
    {
        lo_message m = lo_message_new();
        lo_message_add_int32(m, 0);
        for (int i = 0; i < 64; i++) lo_message_add_int32(m, i % 16);
        lo_send_message(arc, "/monome/ring/map", m);
        lo_message_free(m);
        settle();
        CHECK(ring(0, 0) == 0 && ring(0, 5) == 5 && ring(0, 15) == 15 && ring(0, 17) == 1, "/ring/map: 64 levels");
    }
    clear_got();
    osc_front_device_event((void *)(intptr_t)OSC_FRONT_ARC, OSC_FRONT_EV_ENC, 2, -3);
    CHECK(wait_for("/monome/enc/delta", &g) && g.types == "ii" && g.args[0] == "2" && g.args[1] == "-3", "/monome/enc/delta 2 -3");
    osc_front_device_event((void *)(intptr_t)OSC_FRONT_ARC, OSC_FRONT_EV_ENC_KEY, 1, 1);
    CHECK(wait_for("/monome/enc/key", &g) && g.args[0] == "1" && g.args[1] == "1", "/monome/enc/key 1 1");
    // the grid does not get arc events and the arc does not get grid keys
    CHECK(count_of("/monome/grid/key") == 0, "no grid key from an arc event");

    // ---- hand-over back: the device is wiped, the program is told, the port is closed
    lo_send(disc, "/serialosc/notify", "si", "127.0.0.1", client_port);
    settle();
    clear_got();
    lo_send(dev, "/monome/grid/led/all", "i", 1);
    settle();
    osc_front_set_share(OSC_FRONT_GRID, 0);
    CHECK(!osc_front_wanted(OSC_FRONT_GRID) && osc_front_attached(OSC_FRONT_GRID), "off: the switch is off, the host still has the device to give back");
    osc_front_detach(OSC_FRONT_GRID);
    CHECK(wait_for("/serialosc/remove", &g) && g.args[0] == "m0000001", "/serialosc/remove m0000001");
    CHECK(level(0, 0) == 0 && level(15, 7) == 0, "what the other program drew is wiped before the device goes back");
    clear_got();
    lo_send(dev, "/sys/info", "");
    settle();
    CHECK(count_of("/sys/id") == 0, "the closed device port does not answer");
    clear_got();
    lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
    settle();
    CHECK(count_of("/serialosc/device") == 1, "the list has the arc only");
    CHECK(strcmp(osc_front_state(OSC_FRONT_ARC, state, sizeof state), "on") == 0, "the arc is still on");

    // ---- again: on, attach, off, detach: nothing is left
    CHECK(osc_front_set_share(OSC_FRONT_GRID, 1) == 1, "the grid on again");
    CHECK(osc_front_attach(OSC_FRONT_GRID, 8, 8, &grid_dev) > 0, "attached at 64");
    lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
    clear_got();
    lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
    settle();
    {
        std::lock_guard<std::mutex> l(got_lock);
        bool ok = false;
        for (auto &x : got) if (x.args.size() > 1 && x.args[0] == "m0000001") ok = x.args[1] == "monome 64 (virtual)";
        CHECK(ok, "the size is in the name: monome 64 (virtual)");
    }
    osc_front_set_share(OSC_FRONT_GRID, 0);
    osc_front_detach(OSC_FRONT_GRID);
    osc_front_set_share(OSC_FRONT_ARC, 0);
    osc_front_detach(OSC_FRONT_ARC);
    settle();
    {
        lo_server again = lo_server_new_multicast_iface(nullptr, "12002", nullptr, "127.0.0.1", nullptr);
        CHECK(again != nullptr, "both off and detached: the discovery port is closed");
        if (again) lo_server_free(again);
    }
    CHECK(strcmp(osc_front_state(OSC_FRONT_GRID, state, sizeof state), "off") == 0, "off again: %s", state);

    // ---- M71: real grids: a slot for every grid (by serial), its own id, name and port, its own feed, independent switches, and the virtual devices keep their ids
    {
        static vgrid_proto_t real_a, real_b;
        vgrid_proto_init(&real_a, "m1000001", 16, 8);
        vgrid_proto_init(&real_b, "m1000002", 16, 16);
        auto feed_to = [](void *dev, const uint8_t *b, size_t n) {
            std::lock_guard<std::mutex> g(dev_lock);
            int changed = 0;
            uint8_t reply[64];
            vgrid_proto_feed((vgrid_proto_t *)dev, b, n, reply, sizeof reply, &changed);
        };
        int sa = osc_front_slot_for("m1000001"), sb = osc_front_slot_for("m1000002");
        CHECK(sa >= OSC_FRONT_KINDS && sb >= OSC_FRONT_KINDS && sa != sb, "every real grid has a slot of its own (%d %d)", sa, sb);
        CHECK(osc_front_slot_for("m1000001") == sa && strcmp(osc_front_slot_key(sa), "m1000001") == 0, "the same serial is the same slot, and the slot knows its serial");
        CHECK(osc_front_set_share(sa, 1) == 1 && osc_front_set_share(sb, 1) == 1, "both real grids on, each independently");
        int pa = osc_front_attach_real(sa, 16, 8, &real_a, "m1000001", "monome 128", feed_to);
        int pb = osc_front_attach_real(sb, 16, 16, &real_b, "m1000002", "monome 256", feed_to);
        CHECK(pa > 0 && pb > 0 && pa != pb && pa != 12002 && pb != 12002, "each has its own port (%d %d)", pa, pb);
        CHECK(loopback_only(pa) && loopback_only(pb), "the ports of the real grids are on 127.0.0.1 only");
        clear_got();
        lo_send(disc, "/serialosc/list", "si", "127.0.0.1", client_port);
        settle();
        {
            std::lock_guard<std::mutex> l(got_lock);
            int found = 0;
            for (auto &x : got) {
                if (x.path != "/serialosc/device") continue;
                if (x.args[0] == "m1000001" && x.args[1] == "monome 128" && x.args[2] == std::to_string(pa)) found |= 1;
                if (x.args[0] == "m1000002" && x.args[1] == "monome 256" && x.args[2] == std::to_string(pb)) found |= 2;
            }
            CHECK(found == 3, "/serialosc/list names each real grid with its own id, name and port");
        }
        lo_address da = to_port(pa), db = to_port(pb);
        lo_send(da, "/sys/port", "i", client_port);
        lo_send(db, "/sys/port", "i", client_port);
        lo_send(da, "/monome/grid/led/set", "iii", 3, 2, 1);
        lo_send(db, "/monome/grid/led/all", "i", 1);
        settle();
        {
            std::lock_guard<std::mutex> g(dev_lock);
            CHECK(real_a.level[2][3] == 15 && real_a.level[0][0] == 0, "LEDs of the first grid go to the first grid only");
            CHECK(real_b.level[0][0] == 15 && real_b.level[15][15] == 15, "LEDs of the second grid go to the second grid only (all 256)");
        }
        clear_got();
        osc_front_device_event((void *)(intptr_t)sa, OSC_FRONT_EV_KEY, 4 | (5 << 8), 1);
        osc_front_device_event((void *)(intptr_t)sb, OSC_FRONT_EV_KEY, 15 | (14 << 8), 1);
        settle();
        {
            std::lock_guard<std::mutex> l(got_lock);
            int n = 0;
            for (auto &x : got) if (x.path == "/monome/grid/key") n++;
            CHECK(n == 2, "the key of each real grid is sent to the other program (%d)", n);
        }
        // unplugged while shared: the other program is told, the switch stays on; plugged in again: told, a (new) port, keeps working
        clear_got();
        lo_send(disc, "/serialosc/notify", "si", "127.0.0.1", client_port);
        settle();
        osc_front_detach(sa);
        CHECK(wait_for("/serialosc/remove"), "a detached (unplugged) shared grid is announced as removed");
        CHECK(osc_front_wanted(sa) == 1, "the switch of an unplugged grid stays on");
        clear_got();
        lo_send(disc, "/serialosc/notify", "si", "127.0.0.1", client_port);
        settle();
        int pa2 = osc_front_attach_real(sa, 16, 8, &real_a, "m1000001", "monome 128", feed_to);
        Got add;
        CHECK(pa2 > 0 && wait_for("/serialosc/add", &add) && add.args[0] == "m1000001" && add.args[2] == std::to_string(pa2), "plugged in again: /serialosc/add with the port");
        // off and on again, many times, nothing stays behind
        for (int i = 0; i < 20; i++) {
            osc_front_set_share(sb, 0);
            osc_front_detach(sb);
            osc_front_set_share(sb, 1);
            CHECK(osc_front_attach_real(sb, 16, 16, &real_b, "m1000002", "monome 256", feed_to) > 0, "attach again, round %d", i);
        }
        osc_front_set_share(sa, 0); osc_front_detach(sa);
        osc_front_set_share(sb, 0); osc_front_detach(sb);
        settle();
        char st[160];
        CHECK(strcmp(osc_front_state(sa, st, sizeof st), "off") == 0 && strcmp(osc_front_state(sb, st, sizeof st), "off") == 0, "all off");
        lo_address_free(da);
        lo_address_free(db);
    }

    client_run = false;
    client_thread.join();
    osc_front_shutdown();
    lo_address_free(disc);
    lo_address_free(dev);
    lo_address_free(arc);
    lo_server_free(client);
    if (fails == 0) printf("osc_front_test: all passed\n");
    else printf("osc_front_test: %d failed\n", fails);
    return fails == 0 ? 0 : 1;
}
