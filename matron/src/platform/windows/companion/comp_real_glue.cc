// comp_real_glue.cc (plugin stage P2b): the companion's one device manager (comp_real.cc) with the real port list, the real device list and the Windows claim object, and the calls Lua makes (weaver.cc).
// Only compiled into norns-companion.exe.
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include "../audio/companion_host.h"
#include "../grid/grid_monitor.h"
#include "comp_claim.h"
#include "comp_real.h"
#include "../../../events.h"
#include <atomic>
#include <chrono>
#include <thread>

extern "C" const vgrid_backend *vgrid_win_backend(void);
extern "C" const vgrid_sink *vgrid_win_sink(void);
extern "C" void vgrid_win_leds_off(void);
extern "C" void vgrid_win_leds_off_path(const char *path);
extern "C" void vgrid_win_conf(const char *key, char *buf, size_t n);

static creal_manager *M;

// P2c: the snapshot of the settings is made by Lua (lua/core/companion_snapshot.lua) when this tick comes: a metro event with the id 97 (norns' own metros are 1..36) every 1 s (P2d: the saved params wait for the script with this tick; the snapshot is made on every third). A thread of the script cannot be used: metros and clocks of a script end with it.
static std::thread tick_th;
static std::atomic<bool> tick_stop{false};
static void lm_start();
static void tick_start() {
    if (tick_th.joinable()) return;
    tick_stop.store(false);
    lm_start();
    tick_th = std::thread([] {
        int waited = 0;
        while (!tick_stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            waited += 100;
            if (waited >= 1000 && !tick_stop.load()) {
                waited = 0;
                union event_data *ev = event_data_new(EVENT_METRO);
                ev->metro.id = 97;
                ev->metro.stage = 0;
                event_post(ev);
            }
        }
    });
}
// version 13 (LIVE MAP, the SINGLE plug-in only): a metro event with the id 95 (Lua 96) every 40 ms; lua/core/livemap.lua takes the values Live changed and gives norns' values to the plug-in. It is posted only when the plug-in has LIVE MAP (vcomp_lmap_cap), so the other plug-ins get no event they did not have before.
static std::thread lm_th;
static void lm_start() {
    if (lm_th.joinable()) return;
    lm_th = std::thread([] {
        while (!tick_stop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            if (!tick_stop.load() && vcomp_lmap_cap()) {
                union event_data *ev = event_data_new(EVENT_METRO);
                ev->metro.id = 95;
                ev->metro.stage = 0;
                event_post(ev);
            }
        }
    });
}
static void tick_end() {
    tick_stop.store(true);
    if (tick_th.joinable()) tick_th.join();
    if (lm_th.joinable()) lm_th.join();
}

// the window's lines go to the plug-in; a change of them is also a line in norns.log (the log has "devices: ..." lines from the manager for every step, this is the picture)
static void published(const char *status, void *) {
    vcomp_dev_set_status(status);
}

extern "C" void ccg_stop(void) {
    tick_end();
    if (!M) return;
    creal_manager *m = M;
    vgrid_win_leds_off(); // the LEDs of the open grids go dark (bounded, best effort), then they are closed and the claims given up
    creal_stop(m);
    vcomp_dev_set_status("Real grid: none\nReal arc: none\n");
    fprintf(stderr, "devices: the real grids and arcs of this instance are let go\n");
    fflush(stderr);
}

extern "C" void ccg_init(void) {
    if (M) return;
    char me[32];
    snprintf(me, sizeof me, "instance %u", vcomp_instance());
    ccl_init(vcomp_instance(), (unsigned)
#ifdef _WIN32
        GetCurrentProcessId()
#else
        0
#endif
    );
    creal_registry reg = {ccl_claim, ccl_peek, ccl_release, nullptr, vgrid_win_leds_off_path};
    char ser[256] = "", ign[256] = "";
    vgrid_win_conf("monome_serial", ser, sizeof ser);
    vgrid_win_conf("monome_ignore", ign, sizeof ign);
    M = creal_new(vgrid_win_backend(), vgrid_win_sink(), &reg, me, ser, ign);
    creal_set_changed(M, published, nullptr);
    vcomp_dev_set_status("Real grid: none\nReal arc: none\n");
    vcomp_set_stop_hook(ccg_stop);
}

extern "C" void ccg_start(void) {
    if (M) creal_start(M);
    tick_start();
}

extern "C" void ccg_set_wanted(const char *kind, const char *names) {
    if (M) creal_set_wanted(M, kind, names);
}
extern "C" int ccg_candidates(char *buf, size_t n) { return M ? creal_candidates(M, buf, n) : 0; }
extern "C" int ccg_note_for(const char *name, char *buf, size_t n) { return M ? creal_note_for(M, name, buf, n) : 0; }
extern "C" int ccg_status(char *buf, size_t n) { return M ? creal_status(M, buf, n) : 0; }
