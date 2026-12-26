// comp_real_test.cc (plugin stage P2b): the device manager of one plug-in instance against FAKE serial devices (no hardware, no Windows).
// A fake world has the COM ports; each fake instance has its own manager, its own device list (the sink) and shares ONE claim registry with the others, like two norns-companion.exe on one computer.
// What is checked: nothing is opened without a slot naming it; claim; release; conflict between two instances; a port held by another program; unplug and reclaim (also on another port); several grids at once;
// an arc; release at the end of an instance; the thread.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "platform/windows/companion/comp_devices.h"
#include "platform/windows/companion/comp_real.h"

static int failed = 0, checks = 0;
#define CHECK(c, what) do { checks++; if (!(c)) { failed++; printf("FAIL: %s  [%s:%d]\n", what, __FILE__, __LINE__); } } while (0)

struct FakePort {
    std::string name, serial, friendly = "USB Serial Device";
    int vid = 0xCAFE, pid = 0x1110;
    int cols = 16, rows = 8;
    bool held_by_program = false; // the standalone or serialosc has it open
    std::string open_by;          // the instance whose device list has it open
    int probes = 0;
};
struct World {
    std::vector<FakePort> ports;
    std::map<std::string, std::string> claims; // key -> instance (the registry)
    FakePort *find(const std::string &n) { for (auto &p : ports) if (p.name == n) return &p; return nullptr; }
    void plug(const std::string &name, const std::string &serial, int cols = 16, int rows = 8, int vid = 0xCAFE, int pid = 0x1110) {
        FakePort p; p.name = name; p.serial = serial; p.cols = cols; p.rows = rows; p.vid = vid; p.pid = pid; ports.push_back(p);
    }
    void unplug(const std::string &name) {
        for (size_t i = 0; i < ports.size(); i++) if (ports[i].name == name) { ports.erase(ports.begin() + i); return; }
    }
    int total_probes() { int n = 0; for (auto &p : ports) n += p.probes; return n; }
};
static World W;

struct Inst {
    std::string me;
    std::set<std::string> listed; // the device list of this instance (paths)
    creal_manager *m = nullptr;
    int adds = 0, removes = 0;
};
static Inst *CUR; // the sink has no user pointer (as in the real one): the current instance is set around each call
static Inst *I1, *I2;

static int be_list(vgrid_port_info *out, int max) {
    int n = 0;
    for (auto &p : W.ports) {
        if (n >= max) break;
        snprintf(out[n].name, sizeof out[n].name, "%s", p.name.c_str());
        out[n].vid = p.vid; out[n].pid = p.pid;
        snprintf(out[n].serial, sizeof out[n].serial, "%s", p.serial.c_str());
        snprintf(out[n].friendly, sizeof out[n].friendly, "%s", p.friendly.c_str());
        n++;
    }
    return n;
}
static int be_probe(const char *port, char *why, size_t n) {
    FakePort *p = W.find(port);
    if (!p) { snprintf(why, n, "no such port"); return 2; }
    p->probes++;
    if (p->held_by_program || !p->open_by.empty()) return 1;
    return 0;
}
static void sk_add(const char *path, const char *) {
    FakePort *p = W.find(path);
    if (p && !p->held_by_program && p->open_by.empty()) { p->open_by = CUR->me; CUR->listed.insert(path); }
    CUR->adds++;
}
static std::vector<std::string> OFFLOG; // P2c: the ports whose LEDs went off, and ("remove:<port>") when a port was closed
static void rg_off(const char *port) { OFFLOG.push_back(std::string("off:") + port); }
static void sk_remove(const char *path) {
    OFFLOG.push_back(std::string("remove:") + path);
    FakePort *p = W.find(path);
    if (p && p->open_by == CUR->me) p->open_by.clear();
    CUR->listed.erase(path);
    CUR->removes++;
}
static int sk_listed(const char *path) { return CUR->listed.count(path) ? 1 : 0; }
static int sk_info(const char *path, char *name, size_t nn, char *serial, size_t sn, int *cols, int *rows) {
    FakePort *p = W.find(path);
    if (!p || !CUR->listed.count(path)) return 0;
    snprintf(name, nn, "%s", p->cols == 0 ? "monome arc 4" : (p->cols * p->rows == 256 ? "monome 256" : "monome 128"));
    snprintf(serial, sn, "%s", p->serial.c_str());
    *cols = p->cols; *rows = p->rows;
    return 1;
}
static int rg_claim(void *u, const char *key, char *holder, size_t n) {
    Inst *me = (Inst *)u;
    auto it = W.claims.find(key);
    if (it == W.claims.end()) { W.claims[key] = me->me; return 0; }
    if (it->second == me->me) return 0;
    snprintf(holder, n, "%s", it->second.c_str());
    return 1;
}
static int rg_peek(void *u, const char *key, char *holder, size_t n) {
    Inst *me = (Inst *)u;
    auto it = W.claims.find(key);
    if (it == W.claims.end() || it->second == me->me) return 0;
    snprintf(holder, n, "%s", it->second.c_str());
    return 1;
}
static void rg_release(void *u, const char *key) {
    Inst *me = (Inst *)u;
    auto it = W.claims.find(key);
    if (it != W.claims.end() && it->second == me->me) W.claims.erase(it);
}

static vgrid_backend BE = {be_list, be_probe};
static vgrid_sink SK = {sk_add, sk_remove, sk_listed, sk_info};

static Inst *make(const char *me) {
    Inst *i = new Inst();
    i->me = me;
    creal_registry r = {rg_claim, rg_peek, rg_release, i, rg_off};
    i->m = creal_new(&BE, &SK, &r, me, "", "");
    return i;
}
static int scan(Inst *i, double now) { CUR = i; return creal_scan(i->m, now); }
static std::string status(Inst *i) { char b[800]; creal_status(i->m, b, sizeof b); return b; }
static std::string note(Inst *i, const char *name) { char b[300]; creal_note_for(i->m, name, b, sizeof b); return b; }
static std::string cands(Inst *i) { char b[800]; creal_candidates(i->m, b, sizeof b); return b; }
static bool has(const std::string &s, const char *x) { return s.find(x) != std::string::npos; }

int main() {
    cdev_reset_for_test();
    // COM6: the owner's 128 (the current id), COM4: the 256 (an FTDI port with a monome's serial)
    W.plug("COM6", "m1000128", 16, 8);
    W.plug("COM4", "m0000256", 16, 16, 0x0403, 0x6001);
    W.plug("COM3", "ABC123", 0, 0, 0x0403, 0x6001); // not a monome: never looked at
    I1 = make("instance 1");
    I2 = make("instance 2");

    // 1. nothing wanted: nothing is claimed, probed or opened (the list opens nothing)
    scan(I1, 0); scan(I2, 0);
    CHECK(W.total_probes() == 0, "no slot names a device: no port is probed (opened)");
    CHECK(W.claims.empty(), "no slot names a device: no claim");
    CHECK(I1->adds == 0 && I2->adds == 0, "no device added");
    CHECK(has(status(I1), "Real grid: none") && has(status(I1), "Real arc: none"), "status says none and none");
    std::string c1 = cands(I1);
    CHECK(has(c1, "monome m1000128\t") && has(c1, "monome m0000256\t"), "both grids are offered as free");
    CHECK(!has(c1, "ABC123"), "a port that is not a monome is not offered");

    // 2. the owner chooses the 128 in instance 1: claim, probe, add
    creal_set_wanted(I1->m, "grid", "monome m1000128\nnone\nnone\nnone");
    scan(I1, 1);
    CHECK(W.claims["m1000128"] == "instance 1", "instance 1 claimed the 128");
    CHECK(W.find("COM6")->probes == 1 && W.find("COM6")->open_by == "instance 1", "the 128 was probed once and is open in instance 1");
    CHECK(W.find("COM4")->probes == 0, "the 256 was not touched");
    scan(I1, 2);
    CHECK(has(status(I1), "Real grid: monome 128 m1000128 on COM6 (16x8, 128 keys)"), "status: name, port, size");
    cdev_stats cs; cdev_snapshot(&cs);
    CHECK(cs.real_grids == 1, "the window counts one real grid");
    CHECK(!has(cands(I1), "m1000128"), "an own device is not offered again");
    CHECK(!has(cands(I2), "m1000128"), "a device another instance holds is not offered to instance 2");
    CHECK(has(cands(I2), "m0000256"), "the free 256 is still offered to instance 2");

    // 3. instance 2 also wants the 128 (a second track): refused, clear message, no crash, no open
    creal_set_wanted(I2->m, "grid", "monome 128 m1000128\nnone\nnone\nnone");
    int p0 = W.find("COM6")->probes;
    scan(I2, 3);
    CHECK(I2->adds == 0, "instance 2 did not open the 128");
    CHECK(W.find("COM6")->probes == p0, "instance 2 did not even probe it");
    CHECK(has(status(I2), "in use by instance 1"), "the status of instance 2 says: in use by instance 1");
    CHECK(has(note(I2, "monome 128 m1000128"), "in use by instance 1"), "the DEVICES page note says it too");
    CHECK(note(I1, "monome 128 m1000128").empty(), "no note in instance 1 (it works)");
    CHECK(W.claims["m1000128"] == "instance 1", "the claim stays with instance 1");

    // 4. instance 2 uses the 256 in a second slot at the same time
    creal_set_wanted(I2->m, "grid", "monome 128 m1000128\nmonome m0000256\nnone\nnone");
    scan(I2, 4); scan(I2, 5);
    CHECK(W.find("COM4")->open_by == "instance 2", "instance 2 holds the 256");
    CHECK(has(status(I2), "monome 256 m0000256 on COM4 (16x16, 256 keys)"), "256 keys reported");
    CHECK(has(status(I2), "in use by instance 1"), "and still says why the 128 is not there");

    // 5. instance 1 gives the 128 up (slot set to none): released, closed; instance 2 reclaims it on its next scan
    OFFLOG.clear();
    creal_set_wanted(I1->m, "grid", "none\nnone\nnone\nnone");
    scan(I1, 6);
    CHECK(OFFLOG.size() == 2 && OFFLOG[0] == "off:COM6" && OFFLOG[1] == "remove:COM6", "P2c: slot cleared: the LEDs of that grid go off first, then the port is closed");
    CHECK(W.claims.count("m1000128") == 0, "released: the claim is gone");
    CHECK(W.find("COM6")->open_by.empty(), "released: the port is closed");
    CHECK(has(status(I1), "Real grid: none"), "instance 1 has no real grid");
    scan(I2, 7); scan(I2, 8);
    CHECK(W.find("COM6")->open_by == "instance 2", "instance 2 got the 128 as soon as it was free");
    if (has(status(I2), "in use")) printf("STATUS2:\n%s\n", status(I2).c_str());
    CHECK(!has(status(I2), "in use"), "no message left in instance 2");

    // 6. unplug and reclaim: the 128 is pulled out of instance 2: removed, claim kept; replugged on another port: back
    int removes = I2->removes;
    OFFLOG.clear();
    W.unplug("COM6");
    scan(I2, 9);
    { bool anyoff = false; for (auto &o : OFFLOG) if (o.compare(0, 4, "off:") == 0) anyoff = true; CHECK(!anyoff, "P2c: unplugged: no LED command is sent (the grid is gone)"); }
    CHECK(I2->removes == removes + 1, "unplugged: removed from the device list");
    CHECK(W.claims["m1000128"] == "instance 2", "unplugged: the claim is kept");
    CHECK(has(status(I2), "not plugged in"), "unplugged: the status says so");
    CHECK(has(cands(I1), "m0000256") == false, "the 256 is still held by instance 2");
    creal_set_wanted(I1->m, "grid", "monome 128 m1000128\nnone\nnone\nnone");
    scan(I1, 10);
    CHECK(has(note(I1, "monome 128 m1000128"), "in use by instance 2"), "while it is out, another instance cannot take it");
    W.plug("COM9", "m1000128", 16, 8); // the same grid, another USB socket
    scan(I2, 11); scan(I2, 12);
    CHECK(W.find("COM9")->open_by == "instance 2", "replugged on COM9: instance 2 has it again");
    CHECK(has(status(I2), "monome 128 m1000128 on COM9"), "the status shows the new port");

    // 7. another program (the standalone) has a port: a clear message, nothing opened, the instance keeps working; when it is let go, the grid is opened
    creal_set_wanted(I1->m, "grid", "none\nnone\nnone\nnone");
    scan(I1, 13);
    W.plug("COM7", "m1000777", 16, 8);
    W.find("COM7")->held_by_program = true;
    creal_set_wanted(I1->m, "grid", "monome m1000777\nnone\nnone\nnone");
    scan(I1, 14);
    CHECK(W.find("COM7")->open_by.empty(), "held by another program: not opened");
    CHECK(has(status(I1), "another program has this port open"), "held by another program: the status says so");
    scan(I1, 15); // less than 3 s later: no new probe
    int pr = W.find("COM7")->probes;
    scan(I1, 15.5);
    CHECK(W.find("COM7")->probes == pr, "no probe storm: tried again every 3 s");
    W.find("COM7")->held_by_program = false;
    scan(I1, 18);
    scan(I1, 19);
    CHECK(W.find("COM7")->open_by == "instance 1", "the program let go: the grid is opened");
    CHECK(!has(status(I1), "another program"), "and the message is gone");

    // 8. an arc
    W.plug("COM8", "m1000444", 0, 0);
    creal_set_wanted(I1->m, "arc", "monome m1000444\nnone\nnone\nnone");
    scan(I1, 20); scan(I1, 21);
    CHECK(has(status(I1), "Real arc: monome arc 4 m1000444 on COM8"), "an arc is told as an arc");
    cdev_snapshot(&cs);
    CHECK(cs.real_arcs == 1, "the window counts one real arc");

    // 9. virtual names and none are never claimed
    creal_set_wanted(I2->m, "arc", "virtual arc 4 m0000002\nnone\n\nnone");
    scan(I2, 22);
    CHECK(W.claims.count("m0000002") == 0, "a virtual device is not claimed");

    // 10. the instance ends: everything is closed and released, other instances can use the devices at once
    size_t nclaims = W.claims.size();
    CHECK(nclaims >= 3, "claims exist before the end");
    creal_release_all(I2->m);
    CHECK(W.find("COM9")->open_by.empty() && W.find("COM4")->open_by.empty(), "the instance ended: its ports are closed");
    CHECK(W.claims.count("m1000128") == 0 && W.claims.count("m0000256") == 0, "the instance ended: its claims are gone");
    creal_release_all(I1->m);
    CHECK(W.claims.empty(), "all instances ended: no claim is left");
    CHECK(has(status(I1), "Real grid: none"), "and the status says none");
    CHECK(has(cands(I1), "m0000256"), "the devices are offered again");

    // 11. the thread: set the slot, the device is opened within a few seconds, stop releases it
    CUR = I1;
    creal_set_wanted(I1->m, "grid", "monome m0000256\nnone\nnone\nnone");
    creal_start(I1->m);
    for (int i = 0; i < 40 && W.find("COM4")->open_by.empty(); i++) usleep(100000);
    CHECK(W.find("COM4")->open_by == "instance 1", "the thread opened the device after the slot was set");
    creal_stop(I1->m);
    CHECK(W.find("COM4")->open_by.empty() && W.claims.empty(), "stop released the device and the claim");

    // 12. P2z grid fix: a mod splits the real grid (kollektiv). The slots get the names of the mod's parts; the real 256 is named by no slot. The first split of the owner's log: slot 3 still held the old name, so the
    // grid stayed open; after the mod was turned off and on slot 3 was none and the plug-in closed the grid and opened it again, in a loop. Lua now adds the names of the devices it holds open to the text it sends
    // (lua/core/companion_devices.lua: held); this test feeds the manager the two texts.
    {
        Inst *I3 = make("instance 3");
        const char *real = "monome 256 m0000256";
        creal_set_wanted(I3->m, "grid", "monome m0000256\nnone\nnone\nnone");
        scan(I3, 100); scan(I3, 101);
        CHECK(W.find("COM4")->open_by == "instance 3", "the split case: the 256 is open in instance 3");
        int adds0 = I3->adds, removes0 = I3->removes;
        // the first split: slots 'kollektiv 1', 'kollektiv 2', the old name still in slot 3
        creal_set_wanted(I3->m, "grid", "kollektiv 1\nkollektiv 2\nmonome 256 m0000256\nnone");
        scan(I3, 102);
        CHECK(I3->adds == adds0 && I3->removes == removes0, "first split (slot 3 still names the serial): the grid stays open");
        // the split after the mod was turned off and on: no slot names the serial, the held name is in the text (the fix)
        creal_set_wanted(I3->m, "grid", std::string(std::string("kollektiv 1\nkollektiv 2\nnone\nnone\n") + real).c_str());
        scan(I3, 103); scan(I3, 104);
        CHECK(I3->adds == adds0 && I3->removes == removes0, "no slot names the serial but the plug-in holds the device: no close, no new open, the same grid");
        CHECK(W.find("COM4")->open_by == "instance 3" && W.claims["m0000256"] == "instance 3", "the port and the claim are kept");
        // what the plug-in did before the fix (the names of the slots only): closed and, when the mod gives the grid back, opened again with a new id
        creal_set_wanted(I3->m, "grid", "kollektiv 1\nkollektiv 2\nnone\nnone");
        scan(I3, 105);
        CHECK(I3->removes == removes0 + 1 && W.find("COM4")->open_by.empty(), "(before the fix) a text without the serial closes the grid");
        creal_set_wanted(I3->m, "grid", "monome 256 m0000256\nkollektiv 2\nnone\nnone");
        scan(I3, 106); scan(I3, 107);
        CHECK(I3->adds == adds0 + 1, "(before the fix) and the mod's give-back opens it again: the loop");
        creal_release_all(I3->m);
        creal_free(I3->m);
    }

    creal_free(I1->m); creal_free(I2->m);
    printf("comp_real_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
