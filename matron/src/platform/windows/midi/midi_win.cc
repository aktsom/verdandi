// midi_win.cc: the glue of the Windows MIDI layer to the rest of norns.exe: the device monitor (dev_monitor_*), audio.conf, the table for the DEVICES page, the route test, the log lines about the clock in.
#include "midi_win.h"

#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "device/device.h"
#include "device/device_list.h"
#include "device/device_monitor.h"
#include "midi_devices_conf.h"
#include "midi_measure.h"
#include "midi_monitor.h"
#include "midi_winmm.h"
#include "osc_in.h"
#ifdef VERDANDI_COMPANION
#include "../audio/companion_host.h"
#endif

static int OSC_PORT = 9201;

int vmidi_win_osc_port(void) { return OSC_PORT; }

using vmidi::devconf::conf_value_in;

// the value of key= in audio.conf (the folder norns runs in)
static std::string conf_value(const char *key, bool *found) {
    const char *home = getenv("HOME");
    *found = false;
    if (!home || !*home) return "";
    return conf_value_in(home, key, found);
}

// P2r: the user's Verdandi folder (%USERPROFILE%\Verdandi, or VERDANDI_HOME): the same for the standalone and every plug-in instance (an instance's own HOME is a working folder of its own).
static std::string user_dir(void) {
    const char *vh = getenv("VERDANDI_HOME");
    if (vh && *vh) return vh;
    const char *up = getenv("USERPROFILE");
    if (up && *up) return std::string(up) + "/Verdandi";
    const char *home = getenv("HOME");
    return home && *home ? home : "";
}

// P2r: which MIDI devices are off: midi_devices.conf in the user's folder. The first start with this build takes over the entries of midi_ignore= from audio.conf (once, audio.conf is not changed); from then on
// midi_ignore is not read. The environment variable VERDANDI_MIDI_IGNORE (a test hook of the CI) works as before.
static void devices_conf_init(void) {
    std::string dir = user_dir();
    if (dir.empty()) return;
    std::string path = dir + "/midi_devices.conf";
    bool hf = false;
    std::string home_ig = conf_value("midi_ignore", &hf);
    std::string taken;
    int r = vmidi::devconf::startup(dir, hf ? home_ig.c_str() : NULL, &taken);
    if (r == 1) {
        fprintf(stderr, "midi: midi_ignore from audio.conf (%s) taken over into %s (once, audio.conf is not changed); it is not read any more\n", taken.empty() ? "none" : taken.c_str(), path.c_str());
    } else if (r < 0) {
        fprintf(stderr, "midi: could not write %s: no MIDI device can be switched off until it can be written\n", path.c_str());
    }
    vmidi_monitor_set_devices_conf(path.c_str());
}

extern "C" int vmidi_win_port_off(const char *label) { return vmidi_monitor_port_off(label); }
extern "C" int vmidi_win_port_named(const char *label) { return vmidi_monitor_port_named(label); }
extern "C" int vmidi_win_port_out_only(const char *label) { return vmidi_monitor_port_out_only(label); }

// ---- the ports that are open, by device: for the route test and the clock log
struct Open { std::string key, name; vmidi_port *port; };
static std::vector<Open> OPEN;
static pthread_mutex_t OLK = PTHREAD_MUTEX_INITIALIZER;

extern "C" void vmidi_win_port_opened(const char *key, const char *name, void *port) {
    pthread_mutex_lock(&OLK);
    OPEN.push_back({key, name, (vmidi_port *)port});
    pthread_mutex_unlock(&OLK);
}
extern "C" void vmidi_win_port_closed(void *port) {
    pthread_mutex_lock(&OLK);
    for (size_t i = 0; i < OPEN.size(); i++) if (OPEN[i].port == port) { OPEN.erase(OPEN.begin() + i); break; }
    pthread_mutex_unlock(&OLK);
}

// ---- the sink: the monitor adds to and removes from norns' device list
static void sink_add(const char *key, const char *name) { dev_list_add(DEV_TYPE_MIDI, key, strdup(name), NULL); }
static void sink_remove(const char *key) { dev_list_remove(DEV_TYPE_MIDI, key); }
static int sink_listed(const char *key) { return dev_list_midi_ports_listed(key); }
static void sink_remove_port(const char *key, int port_index) { dev_list_midi_remove_port(key, (unsigned int)port_index); } // P2s

static bool STARTED;
static pthread_t LOGTH;
static volatile bool LOG_RUN;

// every 10 seconds: the clock in of each open port that has one (the tempo and how steady the ticks are). the numbers are about the callback thread of the system, the best place to measure the jitter
#ifdef VERDANDI_COMPANION
// P2o: what the gates of the Push ports dropped / gave on (shown in the plug-in's window), every second
static void push_counts_publish(void) {
    unsigned long long dr = 0, rp = 0;
    pthread_mutex_lock(&OLK);
    for (auto &o : OPEN) {
        unsigned long long d1 = 0, r1 = 0;
        vmidi_port_gate_counts(o.port, &d1, &r1);
        dr += d1;
        rp += r1;
    }
    pthread_mutex_unlock(&OLK);
    vcomp_push_counts(dr, rp);
}
static void *push_counts_run(void *) {
    for (;;) {
        struct timespec w = {1, 0};
        nanosleep(&w, NULL);
        push_counts_publish();
    }
    return NULL;
}
#endif
static void *log_run(void *) {
    while (LOG_RUN) {
        for (int i = 0; i < 100 && LOG_RUN; i++) {
            struct timespec w = {0, 100 * 1000000L};
            nanosleep(&w, NULL);
#ifdef VERDANDI_COMPANION
            if (i % 10 == 9) push_counts_publish();
#endif
        }
        pthread_mutex_lock(&OLK);
        for (auto &o : OPEN) {
            vmidi_stats st;
            vmidi_port_stats(o.port, &st);
            if (st.ticks > 0 && st.mean_us > 0) {
                fprintf(stderr, "midi: clock in '%s': %.1f bpm, tick interval mean %.0f us, jitter %.0f us, shortest %.0f, longest %.0f%s\n", o.name.c_str(), 60e6 / (st.mean_us * 24.0), st.mean_us, st.jitter_us, st.min_us, st.max_us,
                        st.dropped ? " (bytes were lost: norns was too slow to read)" : "");
            }
        }
        pthread_mutex_unlock(&OLK);
    }
    return NULL;
}

static void poke_all(void) {
    vmidi_monitor_poke();
    vgrid_win_poke();
}

#ifdef VERDANDI_COMPANION
// P2k: the companion lists the system's MIDI ports but opens none of them until a mapping names it (lua/core/midimap_settings.lua: _norns.host_midi_allow); the device 'Verdandi host' carries the host's notes and
// controllers as before (device_midi_win.inc). The standalone's backend (WinMM) is the same code.
extern "C" void vmidi_win_host_allow(const char *names) {
    vmidi_monitor_set_allow(names ? names : "");
    vmidi_monitor_poke();
}
extern "C" int vmidi_win_host_ports(char *buf, size_t n) { return vmidi_monitor_all_ports(buf, n); }
// MIDI PORTS step 1: one line to the plug-in's log file (companion-test.log, the same file and place the plug-in uses: VERDANDI_COMPANION_LOG, else %USERPROFILE%\\Verdandi\\logs), with the time, and to stderr (norns.log).
// Written by appending (the plug-in's own log thread has the file open too); when it cannot be written, the line is only in norns.log
extern "C" void vmidi_win_log(const char *line) {
    if (!line) return;
    fprintf(stderr, "midi: %s\n", line);
    std::string path;
    if (const char *e = getenv("VERDANDI_COMPANION_LOG")) path = e;
    if (path.empty()) {
        const char *up = getenv("USERPROFILE");
        if (!up || !*up) up = getenv("HOME");
        if (up && *up) path = std::string(up) + "/Verdandi/logs/companion-test.log";
    }
    if (path.empty()) return;
    time_t t = time(NULL);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char ts[48];
    snprintf(ts, sizeof ts, "%04d-%02d-%02d %02d:%02d:%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    FILE *f = fopen(path.c_str(), "ab");
    for (int tries = 0; !f && tries < 5; tries++) {   // the plug-in's log thread may have the file open for a moment
        struct timespec w = {0, 20 * 1000000L};
        nanosleep(&w, NULL);
        f = fopen(path.c_str(), "ab");
    }
    if (!f) return;
    fprintf(f, "%s.000 [companion %s] %s\n", ts, "midi", line);
    fclose(f);
}
// ---- MIDI PANIC (the plug-in only). Silences everything that has left Verdandi: on EVERY MIDI output that is enabled now (each port that is open for output, and the "Verdandi host" output unless it is switched off), on all 16 channels:
// CC 120 (all sound off), CC 123 (all notes off), and a note off for each of the 128 notes. Two ways in: the system param MIDI PANIC of the PARAMS menu (_norns.midi_panic) and the plug-in's host parameter "MIDI panic" (the shared memory counter
// plug_panic_seq). A thread does the work, one channel at a time with a short pause (the host's event list and a driver's buffer are not flooded with 2000 messages at once). A press while one runs is not stacked.
// A script's own idea of held notes is not touched. Nothing else about any output changes.
static volatile int PANIC_REQ;
static volatile int PANIC_BUSY;
static pthread_t PANIC_TH;
static bool PANIC_STARTED;
static volatile int PANIC_STOP;

static void panic_do(const char *why) {
    struct Tgt { std::string name; vmidi_port *port; };
    std::vector<Tgt> tg;
    pthread_mutex_lock(&OLK);
    for (auto &o : OPEN) {
        if (vmidi_port_has_output(o.port)) {
            vmidi_port_ref(o.port);
            tg.push_back({o.name, o.port});
        }
    }
    pthread_mutex_unlock(&OLK);
    const bool host = !vcomp_host_out_is_off();
    std::string names;
    for (auto &t : tg) names += (names.empty() ? "" : ", ") + std::string("'") + t.name + "'";
    char head[700];
    snprintf(head, sizeof head, "MIDI PANIC (%s): CC 120, CC 123 and 128 note-offs on 16 channels to %u output port(s)%s%s; the 'Verdandi host' output: %s", why, (unsigned)tg.size(), names.empty() ? "" : ": ", names.c_str(), host ? "yes" : "no (it is switched off)");
    vmidi_win_log(head);
    uint8_t buf[130 * 3];
    unsigned sent_ports = 0, host_fail = 0;
#ifdef _WIN32
    const unsigned long ref0 = vmidi_winmm_refused(), ret0 = vmidi_winmm_retried();
#endif
    for (unsigned ch = 0; ch < 16; ch++) {
        size_t n = 0;
        buf[n++] = (uint8_t)(0xb0 | ch); buf[n++] = 120; buf[n++] = 0;
        buf[n++] = (uint8_t)(0xb0 | ch); buf[n++] = 123; buf[n++] = 0;
        for (unsigned k = 0; k < 128; k++) { buf[n++] = (uint8_t)(0x80 | ch); buf[n++] = (uint8_t)k; buf[n++] = 0; }
        // 26 messages at a time with 1 ms between (a virtual port's buffer takes a burst of 130 badly, and a script's note off that arrives meanwhile must not be the one that is lost)
        for (size_t at = 0; at < n; at += 78) {
            const size_t len = (n - at) < 78 ? (n - at) : 78;
            for (auto &t : tg) if (vmidi_port_send(t.port, buf + at, len) >= 0 && ch == 0 && at == 0) sent_ports++;
            if (host && vcomp_host_midi_out(buf + at, len) < 0) host_fail++;
            struct timespec c = {0, 1 * 1000000L};
            nanosleep(&c, NULL);
        }
        struct timespec w = {0, 3 * 1000000L};
        nanosleep(&w, NULL);
    }
    for (auto &t : tg) vmidi_port_unref(t.port);
    char drv[160] = "";
#ifdef _WIN32
    snprintf(drv, sizeof drv, "; the system's MIDI driver refused %lu message(s) for good and %lu were tried again", vmidi_winmm_refused() - ref0, vmidi_winmm_retried() - ret0);
#endif
    snprintf(head, sizeof head, "MIDI PANIC done: sent to %u port(s) (%u of %u accepted the messages)%s%s", (unsigned)tg.size(), sent_ports, (unsigned)tg.size(), host_fail ? "; the 'Verdandi host' output refused some (it was switched off meanwhile)" : "", drv);
    vmidi_win_log(head);
}

static void *panic_run(void *) {
    uint64_t seen = vcomp_panic_seq(); // a count left over from an earlier companion of this plug-in is not a press
    while (!PANIC_STOP) {
        struct timespec w = {0, 10 * 1000000L};
        nanosleep(&w, NULL);
        const char *why = NULL;
        uint64_t now = vcomp_panic_seq();
        if (now != seen) { seen = now; why = "the host parameter 'MIDI panic'"; }
        if (__atomic_exchange_n(&PANIC_REQ, 0, __ATOMIC_ACQ_REL)) why = "PARAMS > MIDI PANIC (K3 or a mapped controller)";
        if (why) panic_do(why);
    }
    return NULL;
}
extern "C" void vmidi_win_panic(void) {   // norns fired it (PARAMS > MIDI PANIC): the plug-in also touches its host parameter so that Live lists it in Configure
    __atomic_store_n(&PANIC_REQ, 1, __ATOMIC_RELEASE);
    vcomp_panic_touch();
}
static void panic_start(void) {
    if (PANIC_STARTED) return;
    PANIC_STARTED = true;
    PANIC_STOP = 0;
    pthread_create(&PANIC_TH, NULL, panic_run, NULL);
}
static void panic_stop(void) {
    if (!PANIC_STARTED) return;
    PANIC_STOP = 1;
    pthread_join(PANIC_TH, NULL);
    PANIC_STARTED = false;
}

// MIDI PORTS step 1: a script stopped (or another one is loaded): the notes and pedals it left on any output port of this instance are let go. returns how many messages were written
extern "C" unsigned vmidi_win_flush_outputs(void) {
    unsigned n = 0;
    pthread_mutex_lock(&OLK);
    for (auto &o : OPEN) n += (unsigned)vmidi_port_flush(o.port);
    pthread_mutex_unlock(&OLK);
    if (n) fprintf(stderr, "midi: a script stopped: %u note-off / pedal-up / all-notes-off messages sent to the output ports that had notes on\n", n);
    return n;
}
#endif
extern "C" int vmidi_win_set_off_label(const char *label, int off) { return vmidi_monitor_label_set_off(label, off); }

void vmidi_win_monitor_init(void) {
#ifdef VERDANDI_COMPANION
    if (vcomp_is_companion()) {
        static vmidi_sink csink = {sink_add, sink_remove, sink_listed, sink_remove_port};
        std::string cig;
        if (const char *cenv = getenv("VERDANDI_MIDI_IGNORE")) cig = cenv; // (a test hook of the CI; the devices that are off come from midi_devices.conf, P2r)
        vmidi_monitor_init(&vmidi_winmm_backend, &csink, cig.empty() && !getenv("VERDANDI_MIDI_IGNORE") ? NULL : cig.c_str());
        devices_conf_init(); // P2l/P2r: ANY opens every port of the devices that are on, as in the standalone; the ones that are off are in their slots with no port open
        vmidi_monitor_set_allow(""); // nothing is opened until a mapping names a port
        {   // MIDI PORTS step 1: every output port of the system is listed too (off until switched on); the choice is this instance's own file, kept with the project
            const char *h = getenv("HOME");
            if (h && *h) {
                std::string op = std::string(h) + "/midi_outputs.conf";
                vmidi_monitor_set_outputs(op.c_str());
                fprintf(stderr, "midi: output ports: every output port of the system is a row in SYSTEM > DEVICES > MIDI, off until it is switched on (kept in %s with the project)\n", op.c_str());
            }
        }
        vmidi_monitor_set_log(vmidi_win_log);
#ifdef _WIN32
        vmidi_winmm_set_retry(1);   // the plug-in only: a message that the driver refuses is tried again (the standalone never calls this)
#endif
        panic_start();
        vmidi_win_log("MIDI ports: the log of the output rows is on (every switch, every open with the code WinMM answers)");
        vmidi_monitor_set_extra("host:plugin", "Verdandi host");
        fprintf(stderr, "midi: plug-in companion: no MIDI port is opened until a mapping names it (SYSTEM > CONTROLS > MIDI MAP > DEVICE); the device 'Verdandi host' carries the host's notes and controllers\n");
        return;
    }
#endif
    bool found;
    std::string ig;
    const char *env = getenv("VERDANDI_MIDI_IGNORE"); // (a test hook of the CI; the devices that are off come from midi_devices.conf, P2r: midi_ignore= of audio.conf is taken over once)
    if (env) {
        ig = env;
        found = true;
    }
    std::string op = conf_value("osc_in_port", &found);
    if (found && !op.empty()) OSC_PORT = atoi(op.c_str());
    static vmidi_sink sink = {sink_add, sink_remove, sink_listed, sink_remove_port};
    vmidi_monitor_init(&vmidi_winmm_backend, &sink, ig.empty() && !getenv("VERDANDI_MIDI_IGNORE") ? NULL : ig.c_str());
    devices_conf_init();
    if (OSC_PORT > 0 && OSC_PORT < 65536) {
        char key[64];
        snprintf(key, sizeof key, "osc:127.0.0.1:%d", OSC_PORT);
        vmidi_monitor_set_extra(key, "osc");
    }
    vmidi_winmm_watch(poke_all);
    static char tmp[64][64];
    fprintf(stderr, "midi: WinMM (midiIn / midiOut): %d input and %d output ports now; a change of devices is noticed at once and every 2 seconds%s; OSC input on 127.0.0.1:%d\n", vmidi_winmm_backend.list(1, tmp, 64), vmidi_winmm_backend.list(0, tmp, 64), ig.empty() ? "" : "; midi_ignore is set", OSC_PORT);
}

void vmidi_win_monitor_deinit(void) {
#ifdef VERDANDI_COMPANION
    if (vcomp_is_companion()) {
        panic_stop();
        vmidi_win_flush_outputs(); // MIDI PORTS step 1: the instance ends in an orderly way: what hangs on the output ports is let go first
        vmidi_monitor_stop();
        return;
    }
#endif
    LOG_RUN = false;
    vmidi_monitor_stop();
    vmidi_winmm_watch_stop();
    vmidi_osc_stop();
    if (STARTED) pthread_join(LOGTH, NULL);
    STARTED = false;
}

// nothing is added before the scan (as on the other platforms): the scan starts the thread that looks again
void vmidi_win_monitor_start(void) {
#ifdef VERDANDI_COMPANION
    if (vcomp_is_companion()) {
        vmidi_monitor_start();
        static bool counts_started;
        if (!counts_started) { // P2o: the plug-in shows what the gates of the Push ports did
            counts_started = true;
            pthread_t t;
            if (pthread_create(&t, NULL, push_counts_run, NULL) == 0) pthread_detach(t);
        }
        return;
    }
#endif
    if (STARTED) return;
    STARTED = true;
    LOG_RUN = true;
    pthread_create(&LOGTH, NULL, log_run, NULL);
    vmidi_monitor_start();
}

// ---- the table for the DEVICES page
int vmidi_win_status(char *buf, size_t n) {
    std::string s;
    int dev = 0, cab = 0;
    vmidi_monitor_counts(&dev, &cab);
    char t[1024];
    s += "backend=WinMM\n";
    snprintf(t, sizeof t, "devices=%d\ncables=%d\nosc_port=%d\n", dev, cab, OSC_PORT);
    s += t;
    char names[1024];
    vmidi_monitor_virtual_names(names, sizeof names);
    for (char *p = strtok(names, "\n"); p; p = strtok(NULL, "\n")) s += std::string("cable=") + p + "\n";
    char notes[2048];
    vmidi_notes_text(notes, sizeof notes);
    std::string nn = notes;
    size_t pos = 0;
    while (pos < nn.size()) {
        size_t e = nn.find('\n', pos);
        if (e == std::string::npos) e = nn.size();
        s += "note=" + nn.substr(pos, e - pos) + "\n";
        pos = e + 1;
    }
    unsigned long long used = 0, ign = 0;
    vmidi_osc_counts(&used, &ign);
    snprintf(t, sizeof t, "osc_used=%llu\nosc_ignored=%llu\n", used, ign);
    s += t;
    pthread_mutex_lock(&OLK);
    for (auto &o : OPEN) {
        s += "open=" + o.name + "\n";
        double age = vmidi_port_tick_age_us(o.port);
        if (age >= 0 && age < 1.5e6) s += "clock_in=" + o.name + "\n"; // ticks came in within the last 1.5 s: this device drives (or could drive) the MIDI clock
    }
    pthread_mutex_unlock(&OLK);
    extern std::string vmidi_route_state_text();
    s += vmidi_route_state_text();
    snprintf(buf, n, "%s", s.c_str());
    return (int)s.size();
}

// ---- the route test
static pthread_mutex_t RLK = PTHREAD_MUTEX_INITIALIZER;
static std::string ROUTE_STATE = "route_state=idle\n";
static bool ROUTE_BUSY;
struct RouteArg { std::string kind, device; };

std::string vmidi_route_state_text() {
    pthread_mutex_lock(&RLK);
    std::string s = ROUTE_STATE;
    pthread_mutex_unlock(&RLK);
    return s;
}

static void route_set(const std::string &st, const std::string &line) {
    pthread_mutex_lock(&RLK);
    ROUTE_STATE = "route_state=" + st + "\nroute=" + line + "\n";
    pthread_mutex_unlock(&RLK);
}

static void *route_run(void *a) {
    RouteArg *ra = (RouteArg *)a;
    vmidi_route_result r;
    char err[200] = "", line[300];
    int rc;
    std::string label;
    if (ra->kind == "osc") {
        label = "OSC (127.0.0.1)";
        rc = vmidi_measure_udp(200, 10, &r, err, sizeof err);
    } else {
        label = ra->device;
        vmidi_port *p = NULL;
        pthread_mutex_lock(&OLK);
        for (auto &o : OPEN) {
            if (o.name == ra->device || o.key.find(ra->device) != std::string::npos) {
                if (vmidi_port_has_input(o.port) && vmidi_port_has_output(o.port)) { p = o.port; break; }
            }
        }
        pthread_mutex_unlock(&OLK);
        if (!p) {
            route_set("failed", ra->device + ": not open here with an input and an output (is it switched off on the MIDI page, held by another program, or not a cable?)");
            rc = -2;
        } else {
            rc = vmidi_measure_port(p, 200, 10, &r, err, sizeof err);
        }
    }
    if (rc == 0) {
        vmidi_route_format(&r, label.c_str(), line, sizeof line);
        fprintf(stderr, "midi: route test: %s\n", line);
        route_set("done", line);
    } else if (rc == -1) {
        route_set("failed", label + ": " + err);
        fprintf(stderr, "midi: route test: %s: %s\n", label.c_str(), err);
    }
    pthread_mutex_lock(&RLK);
    ROUTE_BUSY = false;
    pthread_mutex_unlock(&RLK);
    delete ra;
    return NULL;
}

int vmidi_win_route_test(const char *kind, const char *device, char *msg, size_t n) {
    pthread_mutex_lock(&RLK);
    if (ROUTE_BUSY) {
        pthread_mutex_unlock(&RLK);
        snprintf(msg, n, "a test is running");
        return 1;
    }
    ROUTE_BUSY = true;
    pthread_mutex_unlock(&RLK);
    route_set("running", "");
    pthread_t th;
    if (pthread_create(&th, NULL, route_run, new RouteArg{kind ? kind : "midi", device ? device : ""}) != 0) {
        ROUTE_BUSY = false;
        snprintf(msg, n, "no thread");
        return -1;
    }
    pthread_detach(th);
    msg[0] = 0;
    return 0;
}
