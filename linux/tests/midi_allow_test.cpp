// P2k: the monitor of the plug-in's companion: nothing is opened until a port is named (vmidi_monitor_set_allow), the ports of the system are listed anyway, a changed list takes the device out and adds it again with the new ports.
//   g++ -std=c++17 -I matron/src linux/tests/midi_allow_test.cpp matron/src/platform/windows/midi/midi_monitor.cc -lpthread -o /tmp/midi_allow_test
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <algorithm>
#include "platform/windows/midi/midi_monitor.h"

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
static std::vector<std::string> list_now, events;
static int listed_ports = 0;
static void add(const char *k, const char *n) { if (std::find(list_now.begin(), list_now.end(), k) == list_now.end()) list_now.push_back(k); events.push_back(std::string("+") + n); }
static void rem(const char *k) { list_now.erase(std::remove(list_now.begin(), list_now.end(), std::string(k)), list_now.end()); events.push_back(std::string("-") + k); }
static int ports_listed(const char *k) { return std::find(list_now.begin(), list_now.end(), k) != list_now.end() ? listed_ports : 0; }
static vmidi_sink SINK = {add, rem, ports_listed};

int main() {
    vmidi_monitor_init(&BE, &SINK, NULL);
    vmidi_monitor_set_allow(""); // the companion: nothing is opened
    // Windows names the Push's two ports "Ableton Push 2" and "MIDIIN2 (Ableton Push 2)"; and a keyboard with one port
    INS = {"Ableton Push 2", "MIDIIN2 (Ableton Push 2)", "Minilab"};
    OUTS = {"Ableton Push 2", "MIDIOUT2 (Ableton Push 2)"};
    CHECK(vmidi_monitor_scan() == 0 && list_now.empty(), "nothing is opened when nothing is named");
    char all[400];
    int n = vmidi_monitor_all_ports(all, sizeof all);
    CHECK(n == 3 && strstr(all, "Ableton Push 2 1") && strstr(all, "Ableton Push 2 2") && strstr(all, "Minilab"), "the system's ports are listed: %d '%s'", n, all);
    // one port is named (the second): only it is opened
    vmidi_monitor_set_allow("Ableton Push 2 2");
    events.clear();
    CHECK(vmidi_monitor_scan() == 1 && list_now.size() == 1, "the named port opens its device");
    vmidi_found f;
    CHECK(vmidi_monitor_find("winmm:ableton push 2", &f) && f.nports == 2 && f.in_idx[0] == -1 && f.out_idx[0] == -1 && f.in_idx[1] == 1 && f.out_idx[1] == 1, "port 2 only: port 1 has no index (not opened)");
    listed_ports = 1;
    events.clear();
    CHECK(vmidi_monitor_scan() == 0 && events.empty(), "a second scan with the same list changes nothing and does not try the closed port again");
    // another port: the device is taken out and added again
    vmidi_monitor_set_allow("ableton push 2 1");
    events.clear();
    int c = vmidi_monitor_scan();
    CHECK(c == 2 && events.size() == 2 && events[0] == "-winmm:ableton push 2" && events[1] == "+Ableton Push 2", "another port: out and in again (%d, %zu)", c, events.size());
    CHECK(vmidi_monitor_find("winmm:ableton push 2", &f) && f.in_idx[0] == 0 && f.in_idx[1] == -1, "now port 1 only");
    // the whole device by its own name, and a one-port device
    vmidi_monitor_set_allow("Ableton Push 2\nMinilab");
    events.clear();
    c = vmidi_monitor_scan();
    CHECK(list_now.size() == 2 && vmidi_monitor_find("winmm:ableton push 2", &f) && f.in_idx[0] == 0 && f.in_idx[1] == 1, "the device's own name opens every port");
    // the list becomes empty: everything is taken out
    vmidi_monitor_set_allow("");
    events.clear();
    vmidi_monitor_scan();
    CHECK(list_now.empty(), "an empty list closes everything");
    // the order the system lists the ports in changes (Live open or closed): the names stay, the indices follow
    INS = {"Minilab", "MIDIIN2 (Ableton Push 2)", "Ableton Push 2"};
    vmidi_monitor_set_allow("Ableton Push 2 2");
    vmidi_monitor_scan();
    CHECK(vmidi_monitor_find("winmm:ableton push 2", &f) && f.in_idx[1] == 1 && f.in_idx[0] == -1, "the name picks the port, not the index");
    // NULL: the standalone's way, everything is opened
    vmidi_monitor_set_allow(NULL);
    vmidi_monitor_scan();
    CHECK(list_now.size() == 2, "no allow list: every device is opened");
    // P2l: "*" (the plug-in's ANY): every port is opened, and the ports that were trimmed before are added again with all their ports; back to a named list trims them again
    INS = {"Ableton Push 2", "MIDIIN2 (Ableton Push 2)", "Minilab"};
    vmidi_monitor_set_allow("Ableton Push 2 2");
    vmidi_monitor_scan();
    CHECK(vmidi_monitor_find("winmm:ableton push 2", &f) && f.in_idx[0] == -1 && f.in_idx[1] != -1, "before ANY: port 2 only");
    vmidi_monitor_set_allow("*");
    events.clear();
    vmidi_monitor_scan();
    CHECK(list_now.size() == 2 && vmidi_monitor_find("winmm:ableton push 2", &f) && f.in_idx[0] != -1 && f.in_idx[1] != -1, "ANY: every port of every device is open (%zu devices)", list_now.size());
    vmidi_monitor_set_allow("Ableton Push 2 2");
    events.clear();
    vmidi_monitor_scan();
    CHECK(list_now.size() == 1 && vmidi_monitor_find("winmm:ableton push 2", &f) && f.in_idx[0] == -1 && f.in_idx[1] != -1, "a named port again: only that one");
    // P2m: the device "Verdandi host" (the host's clock, notes and controllers) is not a port: it stays listed whatever ports are named, even none and one single Push port
    vmidi_monitor_set_extra("host:plugin", "Verdandi host");
    for (const char *names : {"", "Ableton Push 2 2", "*"}) {
        vmidi_monitor_set_allow(names);
        vmidi_monitor_scan();
        CHECK(std::find(list_now.begin(), list_now.end(), "host:plugin") != list_now.end(), "Verdandi host is listed with the allow list '%s' (its clock reaches norns)", names);
    }
    if (!fails) printf("midi_allow: all passed\n");
    return fails != 0;
}
