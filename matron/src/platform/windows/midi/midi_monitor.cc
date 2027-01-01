// midi_monitor.cc: see midi_monitor.h
#include "midi_monitor.h"

#include <pthread.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "midi_core.h"
#include "midi_devices_conf.h"
#include "midi_outputs_conf.h"

static const vmidi_backend *BE;
static vmidi_sink SINK;
static std::string IGNORE_LIST;
#ifdef VERDANDI_COMPANION
extern "C" void vcomp_host_out_gate(int off);
#endif
static bool IGNORE_ON;
static pthread_mutex_t LK = PTHREAD_MUTEX_INITIALIZER;
static std::vector<vmidi::Device> SCAN;                 // the last scan, without the ignored ones
static std::map<std::string, std::string> RAWNAMES;       // key -> the names WinMM gave, for midi_ignore
static std::vector<std::string> LISTED;                 // the keys that were added to the list
static std::map<std::string, double> LAST_TRY;
static std::map<std::string, std::string> EXTRA;        // key -> name
static std::map<std::string, std::string> NOTES;        // key -> "name: text"
static std::map<std::string, bool> IGNORE_TOLD;
static std::map<std::string, bool> OFF_TOLD;
static std::map<std::string, bool> RESTORE_TOLD; // MIDI PORTS step 1: the output rows said to be on from the project
static std::vector<std::string> VIRT;
static bool ALLOW_ALL;                                   // P2l: the list holds "*" (the plug-in's ANY): every port is opened, as in the standalone
static bool ALLOW_ON;                                    // P2k: only the ports named in ALLOW are opened (the companion)
static std::vector<std::string> ALLOW;                   // normalised names
static std::vector<std::string> ALLPORTS;                // every input port of the system, in the names norns shows
static std::map<std::string, std::string> PORTSIG;     // key -> the ports that were opened for it (a change means: take the device out and add it again)
static std::string DEVCONF_PATH;                         // P2r: midi_devices.conf ("" = none: nothing is off)
static vmidi::devconf::Store DEVCONF;
static long long DEVCONF_STAMP = -1;
static std::map<std::string, std::vector<vmidi::devconf::Seen>> PSEEN; // key -> one entry per port (index = port - 1): the names the system gave it (P2s)
static std::vector<std::string> KNOWNLABELS;             // P2s: normalised labels and names of every device and port of the last scan (a label that is not here is a port that is not connected)
static std::vector<std::string> OFFLABELS;               // normalised labels of the ports (and names) of the devices that are off
static std::string OUT_PATH;                             // MIDI PORTS step 1: midi_outputs.conf of this instance ("" = the output rows are not listed: the standalone and the tests)
static vmidi::outconf::Store OUTCONF;
static long long OUT_STAMP = -1;
static std::map<std::string, std::pair<std::string, int>> EXPLABEL; // normalised label of an output-only row -> (device key, port index)
static std::vector<std::string> NAMEDLABELS;             // fix round 5: normalised labels of the ports a mapping names by name (not ANY): the page shows `map` and E3 does nothing on them; a stray off= line for them is ignored
static std::map<std::string, bool> EXPOFF;               // MIDI PORTS step 1: normalised label of an output-only row -> is it off (this instance's own file); the page asks the monitor by label
static std::map<std::string, std::vector<std::string>> EXPNAME; // key -> per port: the exact output name of an output-only row ("" = not one)
static std::string PORTS_LOGGED;                         // the last list of the system's ports that was written to the log

static double mono(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

void vmidi_monitor_init(const vmidi_backend *be, const vmidi_sink *sink, const char *ignore_setting) {
    BE = be;
    SINK = *sink;
    IGNORE_LIST = ignore_setting ? ignore_setting : "";
    IGNORE_ON = ignore_setting != NULL;
}

void vmidi_monitor_set_devices_conf(const char *path) {
    pthread_mutex_lock(&LK);
    DEVCONF_PATH = path ? path : "";
    DEVCONF = vmidi::devconf::Store();
    DEVCONF_STAMP = -1;
    pthread_mutex_unlock(&LK);
}

// (LK held) the file again when it changed: a switch made in another program is seen at the next scan
static void devconf_refresh(void) {
    if (DEVCONF_PATH.empty()) return;
    long long st = vmidi::devconf::stamp(DEVCONF_PATH);
    if (st == DEVCONF_STAMP) return;
    DEVCONF_STAMP = st;
    vmidi::devconf::load(DEVCONF_PATH, &DEVCONF);
}

static void (*LOGFN)(const char *) = NULL;
void vmidi_monitor_set_log(void (*fn)(const char *line)) { LOGFN = fn; }
static void mlog(const char *fmt, ...) {
    if (!LOGFN) return;
    char b[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    LOGFN(b);
}

void vmidi_monitor_set_outputs(const char *path) {
    pthread_mutex_lock(&LK);
    OUT_PATH = path ? path : "";
    OUTCONF = vmidi::outconf::Store();
    OUT_STAMP = -1;
    pthread_mutex_unlock(&LK);
}

// (LK held) the instance's file again when it changed
static void outconf_refresh(void) {
    if (OUT_PATH.empty()) return;
    long long st = vmidi::devconf::stamp(OUT_PATH);
    if (st == OUT_STAMP) return;
    OUT_STAMP = st;
    bool found = vmidi::outconf::load(OUT_PATH, &OUTCONF);
    std::string l;
    for (auto &n : OUTCONF.on) l += (l.empty() ? "" : ", ") + std::string("'") + n + "'";
    if (found) mlog("midi_outputs.conf found at %s: %u port(s) are on in this project: %s", OUT_PATH.c_str(), (unsigned)OUTCONF.on.size(), l.empty() ? "none" : l.c_str());
    else mlog("midi_outputs.conf not found at %s: no output port is on (a new project, or the project had none on)", OUT_PATH.c_str());
}

void vmidi_monitor_set_extra(const char *key, const char *name) {
    pthread_mutex_lock(&LK);
    EXTRA[key] = name;
    pthread_mutex_unlock(&LK);
}


static std::string norm(const std::string &s) {
    std::string t = vmidi::trim(s), o;
    bool sp = false;
    for (char c : t) {
        if (isspace((unsigned char)c)) { sp = true; continue; }
        if (sp && !o.empty()) o += ' ';
        sp = false;
        o += (char)tolower((unsigned char)c);
    }
    return o;
}

// MIDI PORTS fix round 3: a Push's own ports are the ones Live needs for the Push in user mode. An output-only row that is switched on holds the output of the port; the first program to open it holds the other out (WinMM)
static const char *push_warn(const vmidi::Device &d) {
    std::string n = d.name;
    for (auto &c : n) c = (char)tolower((unsigned char)c);
    return n.find("push") == std::string::npos ? "" : " WARNING: this is a port of an Ableton Push. Live needs the Push's outputs for the Push in user mode, and WinMM lets only one program hold an output: if the Push shows as not connected in Live, switch this row off";
}
static std::string port_label(const vmidi::Device &d, int k) { return d.nports > 1 ? d.name + " " + std::to_string(k + 1) : d.name; }

// P2s: one port as the file's rules see it: the exact name Windows gives it (the input's, else the output's), the device's base name, the raw names of this port
static vmidi::devconf::Seen seen_of(const vmidi::Device &d, int k, const std::vector<std::string> &vi, const std::vector<std::string> &vo) {
    vmidi::devconf::Seen s;
    s.base = d.base;
    if (d.in_idx[k] >= 0) s.ids.push_back(vi[d.in_idx[k]]);
    if (d.out_idx[k] >= 0) s.ids.push_back(vo[d.out_idx[k]]);
    s.name = !s.ids.empty() ? s.ids[0] : d.name;
    return s;
}

void vmidi_monitor_set_allow(const char *names) {
    pthread_mutex_lock(&LK);
    ALLOW_ON = names != NULL;
    ALLOW_ALL = false;
    ALLOW.clear();
    if (names) {
        std::string all = names;
        size_t pos = 0;
        while (pos <= all.size()) {
            size_t e = all.find('\n', pos);
            if (e == std::string::npos) e = all.size();
            std::string one = norm(all.substr(pos, e - pos));
            if (one == "*") ALLOW_ALL = true;
            else if (!one.empty()) ALLOW.push_back(one);
            pos = e + 1;
        }
    }
    pthread_mutex_unlock(&LK);
}

int vmidi_monitor_all_ports(char *buf, size_t n) {
    std::string s;
    pthread_mutex_lock(&LK);
    for (size_t i = 0; i < ALLPORTS.size(); i++) s += (i ? "\n" : "") + ALLPORTS[i];
    int c = (int)ALLPORTS.size();
    pthread_mutex_unlock(&LK);
    snprintf(buf, n, "%s", s.c_str());
    return c;
}

int vmidi_monitor_scan(void) {
    if (!BE) return 0;
    static char ins[64][64], outs[64][64];
    int ni = BE->list(1, ins, 64), no = BE->list(0, outs, 64);
    std::vector<std::string> vi, vo;
    for (int i = 0; i < ni; i++) vi.push_back(ins[i]);
    for (int i = 0; i < no; i++) vo.push_back(outs[i]);
    std::vector<vmidi::Device> all = vmidi::group(vi, vo);
    std::vector<vmidi::Device> scan;
    std::map<std::string, std::string> raw;
    std::vector<std::string> virt;
    {   // P2k: every input port of the system (opened or not) in the names norns shows; and, when it changes, one log line with the names and numbers the system gave (the Push's two ports are named by Windows, and the numbers depend on what is open)
        std::vector<std::string> ap;
        for (auto &d : all) for (int k = 0; k < d.nports; k++) if (d.in_idx[k] >= 0) ap.push_back(port_label(d, k));
        std::string logline;
        for (int i = 0; i < ni; i++) logline += (i ? ", " : "") + std::string("in") + std::to_string(i) + "='" + ins[i] + "'";
        pthread_mutex_lock(&LK);
        ALLPORTS = ap;
        bool changed = logline != PORTS_LOGGED;
        PORTS_LOGGED = logline;
        bool log_it = ALLOW_ON;
        pthread_mutex_unlock(&LK);
        if (changed && log_it) fprintf(stderr, "midi: the system's input ports (WinMM index, name as Windows gives it): %s\n", logline.empty() ? "none" : logline.c_str());
    }
    if (LOGFN) {   // the system's output ports, with the numbers WinMM gives them, once and again when they change
        std::string ol;
        for (int i = 0; i < no; i++) ol += (i ? ", " : "") + std::string("out") + std::to_string(i) + "='" + outs[i] + "'";
        static std::string LAST_OUTS = "-";
        if (ol != LAST_OUTS) {
            LAST_OUTS = ol;
            mlog("the system's MIDI output ports (WinMM index, name as Windows gives it): %s", ol.empty() ? "none" : ol.c_str());
        }
    }
    {   // P2r: the file (when it changed) and which ports belong to a device that is off, before the allow list or anything else leaves devices out
        std::vector<std::string> offl, known;
        pthread_mutex_lock(&LK);
        devconf_refresh();
        vmidi::devconf::Store st = DEVCONF;
        bool have = !DEVCONF_PATH.empty();
        pthread_mutex_unlock(&LK);
        if (have) {
            for (auto &d : all) {
                known.push_back(norm(d.name));
                known.push_back(norm(d.base));
                for (int k = 0; k < d.nports; k++) known.push_back(norm(port_label(d, k)));
                int on_ports = 0, off_ports = 0;
                for (int k = 0; k < d.nports; k++) {
                    if (d.in_idx[k] < 0 && d.out_idx[k] < 0) continue;
                    if (vmidi::devconf::is_off(st, seen_of(d, k, vi, vo))) {
                        offl.push_back(norm(port_label(d, k)));
                        off_ports++;
                    } else {
                        on_ports++;
                    }
                }
                if (off_ports > 0 && on_ports == 0) {   // the device as a whole (the DEVICE row's "all ports" entry) is off only when every port is
                    offl.push_back(norm(d.name));
                    offl.push_back(norm(d.base));
                }
            }
        }
        pthread_mutex_lock(&LK);
        OFFLABELS = offl;
        KNOWNLABELS = known;
        pthread_mutex_unlock(&LK);
#ifdef VERDANDI_COMPANION
        if (have) {   // P2v: the plug-in's own device "Verdandi host" is switched by the same file (its exact name): a switch made in another instance is seen here; going off lets go of the notes that hang
            vmidi::devconf::Seen hs;
            hs.name = hs.base = "Verdandi host";
            hs.ids.push_back(hs.name);
            vcomp_host_out_gate(vmidi::devconf::is_off(st, hs) ? 1 : 0);
        }
#endif
    }
    pthread_mutex_lock(&LK);
    bool track = ALLOW_ON;                 // the plug-in's companion: the ports that are open for a device are watched
    bool allow_on = ALLOW_ON && !ALLOW_ALL; // and only the named ones are opened (not with ANY)
    std::vector<std::string> allow = ALLOW;
    bool out_rows = allow_on && !OUT_PATH.empty(); // MIDI PORTS step 1: every output port is listed too, for its output only
    outconf_refresh();
    vmidi::outconf::Store outst = OUTCONF;
    pthread_mutex_unlock(&LK);
    if (out_rows && LOGFN) {   // a port the project has on that is not in the system now (unplugged, a loopMIDI port that was deleted): said once; the line stays in the file, and the row comes back when the port does
        static std::map<std::string, bool> ABSENT_TOLD;
        for (auto &n : outst.on) {
            bool here = false;
            for (auto &o : vo) here = here || vmidi::devconf::exact(n, o);
            if (!here && !ABSENT_TOLD[n]) { ABSENT_TOLD[n] = true; mlog("project port '%s' is on in midi_outputs.conf but is not in the system now: no row, nothing opened, the project still keeps it (it comes back when the port does)", n.c_str()); }
            if (here && ABSENT_TOLD[n]) { ABSENT_TOLD[n] = false; mlog("project port '%s' is back in the system: its row follows the file again", n.c_str()); }
        }
    }
    std::vector<std::string> namedl, stray_log;
    std::map<std::string, std::vector<char>> namedk;   // device key -> per port: named by a mapping (plug-in with a name list only)
    std::map<std::string, std::vector<std::string>> expname;
    std::map<std::string, bool> expoff;
    std::map<std::string, std::pair<std::string, int>> explabel;
    for (auto &dd : all) {
        vmidi::Device &d = dd;
        if (allow_on) {
            // only the ports that are named: the others stay closed (index -1: the device layer does not open them and does not count them)
            bool any = false;
            bool whole = std::find(allow.begin(), allow.end(), norm(d.name)) != allow.end();
            for (int k = 0; k < d.nports; k++) {
                bool ok = whole || std::find(allow.begin(), allow.end(), norm(port_label(d, k))) != allow.end();
                if (!ok) {
                    d.in_idx[k] = -1; // nobody named it as an input: the input stays closed
                    if (out_rows && d.out_idx[k] >= 0) { d.exposed[k] = true; any = true; } // but its output is a row of its own (off until switched on)
                    else d.out_idx[k] = -1;
                } else {
                    if (d.in_idx[k] >= 0 || d.out_idx[k] >= 0) any = true;
                    namedk[d.key].resize(d.nports);
                    namedk[d.key][k] = 1;
                    namedl.push_back(norm(port_label(d, k)));
                }
            }
            if (!any) continue;
        }
        std::vector<std::string> names;
        for (int k = 0; k < d.nports; k++) {
            if (d.in_idx[k] >= 0) names.push_back(vi[d.in_idx[k]]);
            if (d.out_idx[k] >= 0) names.push_back(vo[d.out_idx[k]]);
        }
        if (IGNORE_ON && vmidi::ignored(IGNORE_LIST.c_str(), d, names)) {
            if (!IGNORE_TOLD[d.key]) {
                IGNORE_TOLD[d.key] = true;
                fprintf(stderr, "midi: skipped %s: not opened (midi_ignore in audio.conf)\n", d.name.c_str());
            }
            continue;
        }
        {   // P2s: a port that is off stays in the list (its slot) but nothing of it is opened. Each port has its own switch
            pthread_mutex_lock(&LK);
            bool have = !DEVCONF_PATH.empty();
            int offn = 0, usedn = 0;
            std::vector<vmidi::devconf::Seen> ps(d.nports);
            for (int k = 0; k < d.nports; k++) {
                d.port_off[k] = false;
                if (d.in_idx[k] < 0 && d.out_idx[k] < 0) continue;
                ps[k] = seen_of(d, k, vi, vo);
                usedn++;
                if (d.exposed[k]) {   // an output-only row: on only when this instance's own file says so (the user-wide file does not govern it)
                    d.port_off[k] = !vmidi::outconf::is_on(outst, ps[k].name);
                    if (d.port_off[k]) offn++;
                    expname[d.key].resize(d.nports);
                    expname[d.key][k] = ps[k].name;
                    expoff[norm(port_label(d, k))] = d.port_off[k];
                    explabel[norm(port_label(d, k))] = std::make_pair(d.key, k);
                } else if (have && vmidi::devconf::is_off(DEVCONF, ps[k])) {
                    auto nk = namedk.find(d.key);
                    if (OUT_PATH.size() && nk != namedk.end() && k < (int)nk->second.size() && nk->second[k]) {   // fix round 5 (plug-in): a port a mapping names cannot be off by the shared file; the line is ignored (said once per port and state)
                        static std::map<std::string, bool> STRAY_TOLD;
                        if (!STRAY_TOLD[ps[k].name]) { STRAY_TOLD[ps[k].name] = true; stray_log.push_back(ps[k].name); }
                    } else {
                        d.port_off[k] = true;
                        offn++;
                    }
                }
            }
            d.off = usedn > 0 && offn == usedn;
            if (have) PSEEN[d.key] = ps;
            pthread_mutex_unlock(&LK);
            for (int k = 0; k < d.nports; k++) {
                std::string tk = d.key + "|" + std::to_string(k);
                if (d.port_off[k] && !OFF_TOLD[tk]) {
                    OFF_TOLD[tk] = true;
                    RESTORE_TOLD[tk] = false;
                    fprintf(stderr, "midi: %s is switched off (SYSTEM > DEVICES > MIDI): listed in its slot, nothing of it is opened\n", port_label(d, k).c_str());
                    mlog("MIDI row '%s': OFF (nothing opened)%s", port_label(d, k).c_str(), d.exposed[k] ? " [output-only row of this instance]" : " [switched off in midi_devices.conf, the file the standalone and every instance share: it stays off in all of them until it is switched on again on this page]");
                } else if (d.exposed[k] && !d.port_off[k] && !OFF_TOLD[tk] && !RESTORE_TOLD[tk]) {
                    RESTORE_TOLD[tk] = true;   // on from the first scan: it comes from the project's file (this instance's midi_outputs.conf)
                    mlog("MIDI row '%s': ON, restored from the project (midi_outputs.conf): its output will be opened now [output-only row of this instance]%s", port_label(d, k).c_str(), push_warn(d));
                } else if (!d.port_off[k] && OFF_TOLD[tk]) {
                    OFF_TOLD[tk] = false;
                    RESTORE_TOLD[tk] = true; // (said as "switched on": not a restore from the project)
                    fprintf(stderr, "midi: %s is switched on\n", port_label(d, k).c_str());
                    mlog("MIDI row '%s': ON (the output will be opened now)%s%s", port_label(d, k).c_str(), d.exposed[k] ? " [output-only row of this instance]" : "", d.exposed[k] ? push_warn(d) : "");
                }
            }
        }
        if (vmidi::looks_virtual(d.name)) virt.push_back(d.name);
        raw[d.key] = names.empty() ? d.name : names[0];
        scan.push_back(d);
    }
    for (auto &n : stray_log) mlog("MIDI port '%s': midi_devices.conf has an off line for it, but a MIDI MAP mapping names this port: the line is IGNORED here (the port stays open; the standalone still obeys the file). To turn the port off change the DEVICE row in MIDI MAP", n.c_str());
    int changes = 0;
    std::vector<vmidi::Device> to_add;
    std::vector<std::string> to_remove;
    std::vector<std::pair<std::string, std::string>> extras;
    std::vector<std::string> retry;
    pthread_mutex_lock(&LK);
    SCAN = scan;
    EXPNAME = expname;
    EXPOFF = expoff;
    NAMEDLABELS = namedl;
    EXPLABEL = explabel;
    RAWNAMES = raw;
    VIRT = virt;
    std::vector<std::string> resync;
    std::vector<std::pair<std::string, int>> port_resync;
    {   // P2k: the ports that are opened for a device changed (the list of names was changed): the device is taken out of norns' list and added again with the new ports.
        // P2s: a port that was switched on or off leaves norns' list alone and comes back in the same slot with its port opened or closed (the other ports of the device are not touched).
        // The standalone watches only the off state of each port (nothing else changes for it)
        for (auto &d : scan) {
            std::string sig;
            if (track) {
                // MIDI PORTS fix round 3 (the Push): a port is '1' (opened for what a mapping names: input and output), 'x' (an output-only row of the MIDI page: no input) or '0'. Before, 'x' and '1' were the same letter: a port that
                // had been switched on as an output row and was named by the mapping afterwards (the PUSH 2 preset adopts the Push's port a moment after the instance starts) stayed output-only for good, and the Push never connected
                for (int k = 0; k < d.nports; k++) sig += (d.in_idx[k] >= 0 || d.out_idx[k] >= 0) ? (d.exposed[k] ? 'x' : '1') : '0';
            }
            std::string offsig;
            for (int k = 0; k < d.nports; k++) offsig += d.port_off[k] ? 'o' : '-';
            auto f = PORTSIG.find(d.key);
            bool listed = std::find(LISTED.begin(), LISTED.end(), d.key) != LISTED.end();
            if (f != PORTSIG.end() && listed) {
                const std::string &was = f->second;           // ports signature + "|" + off signature
                size_t bar = was.find('|');
                std::string was_ports = bar == std::string::npos ? was : was.substr(0, bar);
                std::string was_off = bar == std::string::npos ? "" : was.substr(bar + 1);
                if (was_ports != sig) {
                    LISTED.erase(std::find(LISTED.begin(), LISTED.end(), d.key));
                    resync.push_back(d.key);
                    if (LOGFN) {
                        std::string al;
                        for (auto &a : allow) al += (al.empty() ? "" : ", ") + std::string("'") + a + "'";
                        mlog("device '%s': what is opened for its ports changed (%s -> %s; 1 = input and output as a mapping names it, x = output only as a MIDI page row, 0 = nothing): the device is taken out and put in again with the new ports. The ports the mappings name now: %s%s", d.name.c_str(), was_ports.c_str(), sig.c_str(), ALLOW_ALL ? "every port (ANY)" : (al.empty() ? "none" : al.c_str()), "");
                    }
                } else if (was_off != offsig) {
                    for (int k = 0; k < d.nports && k < (int)was_off.size(); k++)
                        if (was_off[k] != offsig[k]) port_resync.push_back({d.key, k});
                    for (int k = (int)was_off.size(); k < d.nports; k++) port_resync.push_back({d.key, k});
                }
            }
            PORTSIG[d.key] = sig + "|" + offsig;
        }
    }
    std::vector<vmidi::Device> extra_devs;
    for (auto &kv : EXTRA) {
        vmidi::Device d;
        d.key = kv.first;
        d.name = kv.second;
        d.nports = 1;
        extra_devs.push_back(d);
    }
    // MIDI PORTS step 1: with every output port listed, "Verdandi host" is added FIRST, so that it keeps the first free slot on a new instance, as it had when it was the only device
    if (out_rows) scan.insert(scan.begin(), extra_devs.begin(), extra_devs.end());
    else scan.insert(scan.end(), extra_devs.begin(), extra_devs.end());
    vmidi::Diff df = vmidi::diff(LISTED, scan);
    for (auto &k : df.remove) LISTED.erase(std::find(LISTED.begin(), LISTED.end(), k));
    for (auto &d : df.add) LISTED.push_back(d.key);
    to_add = df.add;
    to_remove = df.remove;
    double now = mono();
    for (auto &d : scan) {
        bool fresh = false;
        for (auto &a : df.add) fresh = fresh || a.key == d.key;
        if (fresh) {
            LAST_TRY[d.key] = now;
        } else if (LAST_TRY.count(d.key) && now - LAST_TRY[d.key] >= 3.0) {
            LAST_TRY[d.key] = now;
            retry.push_back(d.key);
        }
    }
    pthread_mutex_unlock(&LK);
    for (auto &pr : port_resync) {   // P2s: one port of a device that stays listed: out of the list and back in the same slot, by the add below (it adds what is missing)
        fprintf(stderr, "midi: %s port %d: switched, taken out and added again\n", pr.first.c_str(), pr.second + 1);
        if (SINK.remove_port) {
            SINK.remove_port(pr.first.c_str(), pr.second);
            if (SINK.add) { std::string nm; for (auto &d : scan) if (d.key == pr.first) nm = d.name; SINK.add(pr.first.c_str(), nm.c_str()); }
        } else {
            LAST_TRY.erase(pr.first);
            if (SINK.remove) SINK.remove(pr.first.c_str());
            if (SINK.add) { std::string nm; for (auto &d : scan) if (d.key == pr.first) nm = d.name; SINK.add(pr.first.c_str(), nm.c_str()); }
        }
        changes++;
    }
    for (auto &k : resync) {
        fprintf(stderr, "midi: %s: the ports that are opened changed: taken out and added again\n", k.c_str());
        LAST_TRY.erase(k);
        if (SINK.remove) SINK.remove(k.c_str());
        changes++;
    }
    for (auto &k : to_remove) {
        fprintf(stderr, "midi: removed %s: it is gone\n", k.c_str());
        vmidi_note_clear(k.c_str());
        LAST_TRY.erase(k);
        if (SINK.remove) SINK.remove(k.c_str());
        changes++;
    }
    for (auto &d : to_add) {
        fprintf(stderr, "midi: found %s (%d port%s%s)\n", d.name.c_str(), d.nports, d.nports == 1 ? "" : "s", vmidi::looks_virtual(d.name) ? ", a virtual cable" : "");
        if (SINK.add) SINK.add(d.key.c_str(), d.name.c_str());
        changes++;
    }
    for (auto &k : retry) {
        // a device whose ports are not all in the list (one was held by another program, one did not answer): tried again
        int want = 1;
        std::string name;
        for (auto &d : scan) if (d.key == k) {
            want = d.nports;
            name = d.name;
            if (allow_on) { // the ports that are not opened are not wanted
                want = 0;
                for (int q = 0; q < d.nports; q++) if (d.in_idx[q] >= 0 || d.out_idx[q] >= 0) want++;
            }
        }
        if (SINK.ports_listed && SINK.ports_listed(k.c_str()) < want && SINK.add) {
            SINK.add(k.c_str(), name.c_str());
        }
    }
    return changes;
}

int vmidi_monitor_find(const char *key, vmidi_found *out) {
    int ok = 0;
    pthread_mutex_lock(&LK);
    for (auto &d : SCAN) {
        if (d.key == key) {
            memset(out, 0, sizeof *out);
            snprintf(out->name, sizeof out->name, "%s", d.name.c_str());
            snprintf(out->base, sizeof out->base, "%s", d.base.c_str());
            out->off = d.off ? 1 : 0;
            for (int i = 0; i < 32; i++) out->port_off[i] = d.port_off[i] ? 1 : 0;
            for (int i = 0; i < 32; i++) out->port_out_only[i] = d.exposed[i] ? 1 : 0;
            out->nports = d.nports;
            for (int i = 0; i < 32; i++) { out->in_idx[i] = d.in_idx[i]; out->out_idx[i] = d.out_idx[i]; }
            ok = 1;
        }
    }
    if (!ok && EXTRA.count(key)) {
        memset(out, 0, sizeof *out);
        snprintf(out->name, sizeof out->name, "%s", EXTRA[key].c_str());
        out->nports = 1;
        out->extra = 1;
        for (int i = 0; i < 32; i++) out->in_idx[i] = out->out_idx[i] = -1;
        ok = 1;
    }
    pthread_mutex_unlock(&LK);
    return ok;
}

int vmidi_monitor_key_off(const char *key) {
    vmidi_found f;
    return vmidi_monitor_find(key, &f) && f.off;
}

int vmidi_monitor_port_off(const char *label) {
    if (!label || !*label) return 0;
    std::string n = norm(label);
    int r = 0;
    pthread_mutex_lock(&LK);
    devconf_refresh();
    {   // MIDI PORTS step 1: an output-only row is answered by this instance's own file; the user-wide file does not govern it (the page used to ask only the user-wide list, which does not know these rows)
        auto eo = EXPOFF.find(n);
        if (eo != EXPOFF.end()) {
            r = eo->second ? 1 : 0;
            pthread_mutex_unlock(&LK);
            return r;
        }
    }
    if (!OUT_PATH.empty() && std::find(NAMEDLABELS.begin(), NAMEDLABELS.end(), n) != NAMEDLABELS.end()) { pthread_mutex_unlock(&LK); return 0; }   // fix round 5: a port a mapping names is never off (plug-in)
    if (std::find(OFFLABELS.begin(), OFFLABELS.end(), n) != OFFLABELS.end()) r = 1;
    if (!r && !DEVCONF_PATH.empty() && std::find(KNOWNLABELS.begin(), KNOWNLABELS.end(), n) == KNOWNLABELS.end()) {   // a port that is not connected: by the saved name (the exact name Windows gave it is what the file holds, so only an exact name, or a whole-device or "contains" line, can match a label)
        vmidi::devconf::Seen s;
        s.name = label;
        s.base = label;
        s.ids.push_back(label);
        size_t sp = std::string(label).find_last_of(' ');
        bool digits = sp != std::string::npos && sp + 1 < strlen(label);
        if (digits) for (const char *c = label + sp + 1; *c; c++) digits = digits && isdigit((unsigned char)*c);
        if (digits) s.base = std::string(label).substr(0, sp);
        if (vmidi::devconf::is_off(DEVCONF, s)) r = 1;
    }
    pthread_mutex_unlock(&LK);
    return r;
}

// fix round 4 (the Push): is this port (by its label) an output-only row now? (it has no input in this instance: a mapping does not name it). The MIDI MAP's Push choice must not take such a row for a Push port that works.
// fix round 5: is this port (by its label) named by a MIDI MAP mapping (its DEVICE rows, by name)? The plug-in only (with no output file there is no such state)
int vmidi_monitor_port_named(const char *label) {
    if (!label || !*label) return 0;
    pthread_mutex_lock(&LK);
    int r = !OUT_PATH.empty() && std::find(NAMEDLABELS.begin(), NAMEDLABELS.end(), norm(label)) != NAMEDLABELS.end() ? 1 : 0;
    pthread_mutex_unlock(&LK);
    return r;
}

int vmidi_monitor_port_out_only(const char *label) {
    if (!label || !*label) return 0;
    pthread_mutex_lock(&LK);
    int r = EXPOFF.find(norm(label)) != EXPOFF.end() ? 1 : 0;
    pthread_mutex_unlock(&LK);
    return r;
}

int vmidi_monitor_set_off(const char *key, int port_index, int off) {
    std::vector<vmidi::devconf::Seen> seen;
    vmidi::devconf::Seen me;
    bool found = false;
    pthread_mutex_lock(&LK);
    {   // MIDI PORTS step 1: an output-only row is switched in this instance's own file
        auto en = EXPNAME.find(key);
        if (!OUT_PATH.empty() && en != EXPNAME.end() && port_index >= 0 && port_index < (int)en->second.size() && !en->second[port_index].empty()) {
            std::string nm = en->second[port_index];
            {   // fix round 4: the mapping's open wins. The row says "output only" because of the last scan; when a mapping (the DEVICE rows of MIDI MAP) names this port NOW, it is open as input and output (or about to be):
                // the row switch is ignored, nothing is written, and the log says so. (A port that is not named is an output row as before.)
                std::string lab = norm(nm);
                bool named = false;
                if (ALLOW_ON && ALLOW_ALL) named = true;
                for (auto &d : SCAN) if (d.key == key && port_index < d.nports) {
                    const std::string pl = norm(port_label(d, port_index));
                    named = named || std::find(ALLOW.begin(), ALLOW.end(), pl) != ALLOW.end() || std::find(ALLOW.begin(), ALLOW.end(), norm(d.name)) != ALLOW.end();
                }
                named = named || std::find(ALLOW.begin(), ALLOW.end(), lab) != ALLOW.end();
                if (named) {
                    pthread_mutex_unlock(&LK);
                    fprintf(stderr, "midi: the row switch for '%s' is ignored: a MIDI MAP mapping names this port\n", nm.c_str());
                    mlog("MIDI port '%s' (key %s port %d): the row switch (%s) is IGNORED: a MIDI MAP mapping names this port, so it is open as input and output for the mapping, and the mapping's open wins. Nothing was written and nothing was closed", nm.c_str(), key, port_index + 1, off ? "OFF" : "ON");
                    vmidi_monitor_poke_now();
                    return 0;
                }
            }
            vmidi::outconf::Store st;
            vmidi::outconf::load(OUT_PATH, &st);
            vmidi::outconf::set_on(&st, nm, off == 0);
            bool ok = vmidi::outconf::save(OUT_PATH, st);
            if (ok) {
                OUTCONF = st;
                OUT_STAMP = vmidi::devconf::stamp(OUT_PATH);
            }
            pthread_mutex_unlock(&LK);
            if (!ok) {
                fprintf(stderr, "midi: could not write %s: the switch is not kept\n", OUT_PATH.c_str());
                mlog("MIDI port '%s': the switch could NOT be written to %s (the file system refused): not kept", nm.c_str(), OUT_PATH.c_str());
                return -1;
            }
            fprintf(stderr, "midi: output port '%s' switched %s by the page (this instance only; kept with the project)\n", nm.c_str(), off ? "off" : "on");
            mlog("MIDI port '%s' (row of this instance, key %s port %d): switched %s by the page; written to %s", nm.c_str(), key, port_index + 1, off ? "OFF" : "ON", OUT_PATH.c_str());
            vmidi_monitor_poke_now();
            return 1;
        }
    }
    if (DEVCONF_PATH.empty()) { pthread_mutex_unlock(&LK); mlog("MIDI switch for %s port %d: no row of this instance and no user file: nothing switched", key, port_index + 1); return 0; }
    for (auto &d : SCAN) {
        auto ps = PSEEN.find(d.key);
        if (ps == PSEEN.end()) continue;
        for (int k = 0; k < d.nports && k < (int)ps->second.size(); k++) {
            if (d.in_idx[k] < 0 && d.out_idx[k] < 0) continue;
            seen.push_back(ps->second[k]);
            if (d.key == key && k == port_index) { me = ps->second[k]; found = true; }
        }
    }
    if (!found) { pthread_mutex_unlock(&LK); mlog("MIDI switch for %s port %d: not a port the monitor knows (not in its last scan): nothing switched", key, port_index + 1); return 0; }
    vmidi::devconf::Store st;
    vmidi::devconf::load(DEVCONF_PATH, &st);   // what another program wrote a moment ago is kept
    vmidi::devconf::set_off(&st, me, off != 0, seen);
    bool ok = vmidi::devconf::save(DEVCONF_PATH, st);
    if (ok) {
        DEVCONF = st;
        DEVCONF_STAMP = vmidi::devconf::stamp(DEVCONF_PATH);
    }
    pthread_mutex_unlock(&LK);
    if (!ok) {
        fprintf(stderr, "midi: could not write %s: the switch is not kept\n", DEVCONF_PATH.c_str());
        return -1;
    }
    fprintf(stderr, "midi: port '%s' switched %s by the page\n", me.name.c_str(), off ? "off" : "on");
    vmidi_monitor_poke_now();
    return 1;
}

int vmidi_monitor_label_set_off(const char *label, int off) {
    if (!label || !*label) return 0;
    std::string key;
    int k = -1;
    pthread_mutex_lock(&LK);
    auto it = EXPLABEL.find(norm(label));
    if (it != EXPLABEL.end()) { key = it->second.first; k = it->second.second; }
    pthread_mutex_unlock(&LK);
    if (k < 0) return 0;
    return vmidi_monitor_set_off(key.c_str(), k, off);
}

// P2v: the device "Verdandi host" (the plug-in's own, it has no port of the system) is switched by name: the exact name is what the file holds
int vmidi_monitor_name_set_off(const char *name, int off) {
    pthread_mutex_lock(&LK);
    if (DEVCONF_PATH.empty()) { pthread_mutex_unlock(&LK); return 0; }
    vmidi::devconf::Seen me;
    me.name = me.base = name;
    me.ids.push_back(me.name);
    vmidi::devconf::Store st;
    vmidi::devconf::load(DEVCONF_PATH, &st);   // what another program wrote a moment ago is kept
    std::vector<vmidi::devconf::Seen> seen;
    seen.push_back(me);
    vmidi::devconf::set_off(&st, me, off != 0, seen);
    bool ok = vmidi::devconf::save(DEVCONF_PATH, st);
    if (ok) {
        DEVCONF = st;
        DEVCONF_STAMP = vmidi::devconf::stamp(DEVCONF_PATH);
    }
    pthread_mutex_unlock(&LK);
    if (!ok) {
        fprintf(stderr, "midi: could not write %s: the switch is not kept\n", DEVCONF_PATH.c_str());
        return -1;
    }
    fprintf(stderr, "midi: device '%s' switched %s by the page\n", name, off ? "off" : "on");
    return 1;
}

int vmidi_monitor_present(const char *key) {
    vmidi_found f;
    return vmidi_monitor_find(key, &f);
}

void vmidi_note_set(const char *key, const char *name, const char *text) {
    pthread_mutex_lock(&LK);
    std::string line = std::string(name) + ": " + text;
    bool changed = NOTES[key] != line;
    NOTES[key] = line;
    pthread_mutex_unlock(&LK);
    if (changed) fprintf(stderr, "midi: %s\n", line.c_str());
}

void vmidi_note_clear(const char *key) {
    pthread_mutex_lock(&LK);
    NOTES.erase(key);
    pthread_mutex_unlock(&LK);
}

int vmidi_notes_text(char *buf, size_t n) {
    std::string s;
    int lines = 0;
    pthread_mutex_lock(&LK);
    for (auto &kv : NOTES) {
        if (lines++) s += "\n";
        s += kv.second;
    }
    pthread_mutex_unlock(&LK);
    snprintf(buf, n, "%s", s.c_str());
    return lines;
}

void vmidi_monitor_counts(int *devices, int *cables) {
    pthread_mutex_lock(&LK);
    if (devices) *devices = (int)SCAN.size();
    if (cables) *cables = (int)VIRT.size();
    pthread_mutex_unlock(&LK);
}

int vmidi_monitor_virtual_names(char *buf, size_t n) {
    std::string s;
    pthread_mutex_lock(&LK);
    for (size_t i = 0; i < VIRT.size(); i++) s += (i ? "\n" : "") + VIRT[i];
    int c = (int)VIRT.size();
    pthread_mutex_unlock(&LK);
    snprintf(buf, n, "%s", s.c_str());
    return c;
}

// ---- the thread
static pthread_t TH;
static bool RUNNING;
static bool POKED;
static bool POKE_NOW;
static pthread_cond_t CV = PTHREAD_COND_INITIALIZER;

void vmidi_monitor_poke_now(void) {
    pthread_mutex_lock(&LK);
    POKED = true;
    POKE_NOW = true;
    pthread_cond_signal(&CV);
    pthread_mutex_unlock(&LK);
}

void vmidi_monitor_poke(void) {
    pthread_mutex_lock(&LK);
    POKED = true;
    pthread_cond_signal(&CV);
    pthread_mutex_unlock(&LK);
}

static void *run(void *) {
    while (true) {
        vmidi_monitor_scan();
        pthread_mutex_lock(&LK);
        if (!RUNNING) { pthread_mutex_unlock(&LK); break; }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        // a device-change notice comes before the system lists the new port: wait a moment, then look (and once more at the next round)
        ts.tv_sec += 2;
        while (RUNNING && !POKED) {
            if (pthread_cond_timedwait(&CV, &LK, &ts) != 0) break;
        }
        bool poked = POKED && !POKE_NOW;
        POKED = false;
        POKE_NOW = false;
        bool run_on = RUNNING;
        pthread_mutex_unlock(&LK);
        if (!run_on) break;
        if (poked) {
            struct timespec w = {0, 400 * 1000000L};
            nanosleep(&w, NULL);
        }
    }
    return NULL;
}

int vmidi_monitor_start(void) {
    if (RUNNING) return 0;
    RUNNING = true;
    return pthread_create(&TH, NULL, run, NULL);
}

void vmidi_monitor_stop(void) {
    if (!RUNNING) return;
    pthread_mutex_lock(&LK);
    RUNNING = false;
    pthread_cond_signal(&CV);
    pthread_mutex_unlock(&LK);
    pthread_join(TH, NULL);
}
