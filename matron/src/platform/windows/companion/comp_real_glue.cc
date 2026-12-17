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

extern "C" const vgrid_backend *vgrid_win_backend(void);
extern "C" const vgrid_sink *vgrid_win_sink(void);
extern "C" void vgrid_win_leds_off(void);
extern "C" void vgrid_win_conf(const char *key, char *buf, size_t n);

static creal_manager *M;

// the window's lines go to the plug-in; a change of them is also a line in norns.log (the log has "devices: ..." lines from the manager for every step, this is the picture)
static void published(const char *status, void *) {
    vcomp_dev_set_status(status);
}

extern "C" void ccg_stop(void) {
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
    creal_registry reg = {ccl_claim, ccl_peek, ccl_release, nullptr};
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
}

extern "C" void ccg_set_wanted(const char *kind, const char *names) {
    if (M) creal_set_wanted(M, kind, names);
}
extern "C" int ccg_candidates(char *buf, size_t n) { return M ? creal_candidates(M, buf, n) : 0; }
extern "C" int ccg_note_for(const char *name, char *buf, size_t n) { return M ? creal_note_for(M, name, buf, n) : 0; }
extern "C" int ccg_status(char *buf, size_t n) { return M ? creal_status(M, buf, n) : 0; }
