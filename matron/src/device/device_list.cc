#include <search.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "device.h"
#include "device_list.h"
#ifdef NORNS_LINUX_DESKTOP
#include "../platform/common/vgrid_features.h" // VGRID_SWITCH (M50)
#endif
#include "device_midi.h"
#include "events.h"
#ifdef NORNS_LINUX_DESKTOP
#include "device_dedupe.h"
#endif
#ifdef VGRID_SHARE
#include "../platform/windows/osc_front/osc_front.h" // M71: SHARE for a real grid
#endif

static int id = 0;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

struct dev_node {
    struct dev_node *next;
    struct dev_node *prev;
    union dev *d;
};

struct dev_q {
    struct dev_node *head;
    struct dev_node *tail;
    size_t size;
};

struct dev_q dq;

static struct dev_node *dev_lookup_path(const char *path, struct dev_node *node_head) {
    const char *npath;

    if (path == NULL) {
        return NULL;
    }

    if (node_head == NULL) {
        node_head = dq.head;
    }

    while (node_head != NULL) {
        npath = node_head->d->base.path;
        if (npath != NULL && strcmp(path, npath) == 0) {
            return node_head;
        }
        node_head = node_head->next;
    }
    return NULL;
}

#ifdef NORNS_LINUX_DESKTOP
#include <unistd.h>

// ALSA rawmidi nodes (a USB MIDI device); the JACK "virtual" device and the keys window have other paths
static bool is_alsa_midi_path(const char *p) {
#ifdef NORNS_WINDOWS
    // Windows: the devices of the MIDI layer (platform/windows/midi): "winmm:<name>" and the OSC input "osc:..."; the list logic is the same as for the ALSA nodes
    return p != NULL && (strncmp(p, "winmm:", 6) == 0 || strncmp(p, "osc:", 4) == 0);
#else
    return p != NULL && strncmp(p, "/dev/snd/midiC", 14) == 0;
#endif
}
// is the device node there (Linux: the file; Windows: the last scan lists it)
static bool midi_node_present(const char *p) {
#ifdef NORNS_WINDOWS
    return dev_midi_node_present(p) != 0;
#else
    return access(p, F_OK) == 0;
#endif
}

// M37b: a line for a state is said ONCE, not at every retry. the periodic check (every 3 seconds) tries a card again and again while it is not whole (a port is held by another program, the card does not
// answer yet); each of these lines is kept in a set until the state ends (the card works, or goes), so a retry is silent. "could not add" is said once per node (before: one slot for all nodes, two failing
// cards said their line at every check), "port N is listed already" once per port
#include <set>
#include <string>
static std::set<std::string> said_lines;
static pthread_mutex_t said_lock = PTHREAD_MUTEX_INITIALIZER;
// true the first time this key is asked, until it is forgotten
static bool said_first(const std::string &key) {
    pthread_mutex_lock(&said_lock);
    bool first = said_lines.insert(key).second;
    pthread_mutex_unlock(&said_lock);
    return first;
}
static void said_forget_node(const char *node) {
    std::string n = node != NULL ? node : "";
    pthread_mutex_lock(&said_lock);
    for (auto it = said_lines.begin(); it != said_lines.end();) {
        if (it->compare(0, n.size() + 1, n + "#") == 0 || it->compare(0, n.size() + 1, n + "!") == 0) {
            it = said_lines.erase(it);
        } else {
            ++it;
        }
    }
    pthread_mutex_unlock(&said_lock);
}
static void midi_add_failed(const char *path, const char *why) {
    if (said_first(std::string(path) + "!failed")) {
        fprintf(stderr, "midi: could not add %s: %s; it is tried again every few seconds\n", path, why);
    }
}
static void midi_add_worked(const char *path) {
    pthread_mutex_lock(&said_lock);
    said_lines.erase(std::string(path) + "!failed");
    pthread_mutex_unlock(&said_lock);
}

#ifndef NORNS_WINDOWS
// M37 (docs/port/phase-m37.md): the ports that could not be opened (busy: another program has the raw port open, or an error), by node and port. a skip is said ONCE in the log (the check that
// runs every few seconds finds the port again and again and stays silent), it is shown on the DEVICES page, and when the port opens it is said once that it was added. a card that goes forgets its skips
#include <map>
#include <string>
struct midi_skip {
    std::string name, reason;
};
static std::map<std::string, midi_skip> skips;
static pthread_mutex_t skip_lock = PTHREAD_MUTEX_INITIALIZER;
// one add of a rawmidi port at a time: the check "is this port listed", the open and the insert are one step (two threads, the start-up scan and the periodic check, could open the same port; the
// second open of a port that Verdandi holds itself can never succeed)
static pthread_mutex_t add_lock = PTHREAD_MUTEX_INITIALIZER;

static std::string skip_key(const char *node, unsigned port) {
    return std::string(node != NULL ? node : "") + "#" + std::to_string(port);
}
#if defined(NORNS_LINUX_DESKTOP) && defined(__linux__)
// M70: the program that has the port open, found by looking for the device node in the open files of the other processes of this user (/proc/<pid>/fd; a process of another user cannot be read: then
// there is no name and the page says "another program"). the name is the process name of /proc/<pid>/comm. "" when nothing is found
#include <dirent.h>
#include <unistd.h>
static std::string midi_holder_name(const char *node) {
    if (node == NULL || node[0] != '/') {
        return "";
    }
    DIR *proc = opendir("/proc");
    if (proc == NULL) {
        return "";
    }
    std::string found;
    int self = (int)getpid();
    while (found.empty()) {
        struct dirent *e = readdir(proc);
        if (e == NULL) {
            break;
        }
        int pid = atoi(e->d_name);
        if (pid <= 0 || pid == self) {
            continue;
        }
        std::string fdpath = std::string("/proc/") + e->d_name + "/fd";
        DIR *fds = opendir(fdpath.c_str());
        if (fds == NULL) {
            continue;
        }
        struct dirent *f;
        while ((f = readdir(fds)) != NULL) {
            char link[256];
            ssize_t n = readlink((fdpath + "/" + f->d_name).c_str(), link, sizeof link - 1);
            if (n <= 0) {
                continue;
            }
            link[n] = 0;
            if (strcmp(link, node) == 0) {
                char comm[64] = "";
                FILE *c = fopen((std::string("/proc/") + e->d_name + "/comm").c_str(), "r");
                if (c != NULL) {
                    if (fgets(comm, sizeof comm, c) != NULL) {
                        comm[strcspn(comm, "\n")] = 0;
                    }
                    fclose(c);
                }
                found = comm;
                break;
            }
        }
        closedir(fds);
    }
    closedir(proc);
    return found;
}
#endif
static void midi_skip_set(const char *node, unsigned port, const char *name, const char *reason_in) {
    std::string reason_s = reason_in != NULL ? reason_in : "";
#if defined(NORNS_LINUX_DESKTOP) && defined(__linux__)
    if (reason_s.compare(0, 4, "busy") == 0) {
        std::string who = midi_holder_name(node);
        if (!who.empty()) {
            reason_s += " [" + who + "]";
        }
    }
#endif
    const char *reason = reason_s.c_str();
    std::string key = skip_key(node, port);
    bool say = false;
    pthread_mutex_lock(&skip_lock);
    auto it = skips.find(key);
    if (it == skips.end() || it->second.reason != reason) {
        say = true;
    }
    skips[key] = midi_skip{name != NULL ? name : "?", reason};
    pthread_mutex_unlock(&skip_lock);
    if (say) {
        fprintf(stderr, "midi: skipped %s (%s port %u): %s; it is tried again every few seconds, and added when it is free\n", name != NULL ? name : "?", node, port, reason);
    }
}
// true when this port was skipped before
static bool midi_skip_clear(const char *node, unsigned port) {
    pthread_mutex_lock(&skip_lock);
    bool had = skips.erase(skip_key(node, port)) > 0;
    pthread_mutex_unlock(&skip_lock);
    return had;
}
static void midi_skip_clear_node(const char *node) {
    std::string prefix = std::string(node != NULL ? node : "") + "#";
    pthread_mutex_lock(&skip_lock);
    for (auto it = skips.begin(); it != skips.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0) {
            it = skips.erase(it);
        } else {
            ++it;
        }
    }
    pthread_mutex_unlock(&skip_lock);
}
extern "C" int dev_list_midi_skipped_text(char *buf, size_t n) {
    std::string out;
    int count = 0;
    pthread_mutex_lock(&skip_lock);
    for (auto &kv : skips) {
        out += kv.second.name + ": " + kv.second.reason + "\n";
        count++;
    }
    pthread_mutex_unlock(&skip_lock);
    if (buf != NULL && n > 0) {
        snprintf(buf, n, "%s", out.c_str());
    }
    return count;
}
#endif
#endif

void dev_list_init(void) {
    dq.size = 0;
    dq.head = NULL;
    dq.tail = NULL;
}

extern "C" union event_data *post_add_event(union dev *d, event_t event_type) {
    if (d == NULL) {
        fprintf(stderr, "dev_list_add: error allocating device data\n");
        return NULL;
    }

    struct dev_node *dn = (dev_node *)calloc(1, sizeof(struct dev_node));

    if (dn == NULL) {
        fprintf(stderr, "dev_list_add: error allocating device queue node\n");
        free(d);
        return NULL;
    }

    d->base.id = id++;
    dn->d = d;

    pthread_mutex_lock(&lock);
    insque(dn, dq.tail);
    dq.tail = dn;
    if (dq.size == 0) {
        dq.head = dn;
    }
    dq.size++;
    pthread_mutex_unlock(&lock);

    union event_data *ev;
    ev = event_data_new(event_type);
    return ev;
}

#ifdef VGRID_SHARE
static bool is_real_grid(union dev *d);
static void remember_real(int slot, union dev *d);
static int real_take(union dev *d, int slot, bool tell_lua);
#endif

void dev_list_add(device_t type, const char *path, const char *name, lua_State *l) {
    if (type < 0) {
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    // a device node that is already listed is not added again (a repeated event, a rescan): one grid, one entry (device_dedupe.h, docs/port/KNOWN-ISSUES.md 31). MIDI keeps its several ports per path
    if (type == DEV_TYPE_MONOME || type == DEV_TYPE_HID || type == DEV_TYPE_CROW || type == DEV_TYPE_SERIAL) {
        pthread_mutex_lock(&lock);
        bool known = false;
        for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
            if (dn->d != NULL && dn->d->base.type == type && dev_same_node(path, dn->d->base.path)) {
                known = true;
                break;
            }
        }
        pthread_mutex_unlock(&lock);
        if (known) {
            fprintf(stderr, "dev_list_add: %s is listed already: not added again\n", path != NULL ? path : "?");
            return;
        }
    }
#endif

    union event_data *ev;
    union dev *d;
    unsigned int midi_port_count = 0;

    switch (type) {
    case DEV_TYPE_MIDI:
#ifdef NORNS_LINUX_DESKTOP
        if (is_alsa_midi_path(path)) {
            // a device of this node whose read thread found it gone (unplugged, powered off) is not coming back: it leaves the list first, so that Lua has removed it before the device that took its place is added
            dev_list_midi_sweep();
            midi_port_count = dev_midi_port_count(path);
            if (midi_port_count == 0) {
                midi_add_failed(path, "the card does not answer (yet)");
                free((void *)name);
                return;
            }
            bool name_used = false;
            int added = 0, failed = 0;
#ifndef NORNS_WINDOWS
            pthread_mutex_lock(&add_lock);
#endif
            for (unsigned int pidx = 0; pidx < midi_port_count; pidx++) {
                bool listed = false;
                pthread_mutex_lock(&lock);
                for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
                    if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MIDI && dn->d->base.path != NULL && strcmp(dn->d->base.path, path) == 0 && dn->d->midi.port_index == pidx) {
                        listed = true;
                        break;
                    }
                }
                pthread_mutex_unlock(&lock);
                if (listed) {
                    if (said_first(std::string(path) + "#listed" + std::to_string(pidx))) {
                        fprintf(stderr, "midi: %s port %u is listed already, not added again\n", path, pidx);
                    }
                    continue;
                }
                d = dev_new(type, path, name, midi_port_count > 1, pidx, NULL);
                if (d == NULL) {
                    failed++;
#ifndef NORNS_WINDOWS
                    {
                        // busy (another program has the raw port open) or another reason: skipped, said once, tried again by the periodic check
                        char why[160];
                        dev_midi_open_failure(why, sizeof why);
                        std::string shown = name != NULL ? name : "?";
                        if (midi_port_count > 1) {
                            shown += " " + std::to_string(pidx + 1);
                        }
                        midi_skip_set(path, pidx, shown.c_str(), why[0] ? why : "the port could not be opened");
                    }
#else
                    midi_add_failed(path, "the port could not be opened");
#endif
                    continue;
                }
                if (midi_port_count <= 1) {
                    name_used = true; // the device owns the name
                }
                ev = post_add_event(d, EVENT_MIDI_ADD);
                if (ev != NULL) {
                    fprintf(stderr, "midi: added %s (%s port %u)\n", d->base.name != NULL ? d->base.name : "?", path, pidx);
#ifndef NORNS_WINDOWS
                    if (midi_skip_clear(path, pidx)) {
                        fprintf(stderr, "midi: %s (%s port %u) is free now: added\n", d->base.name != NULL ? d->base.name : "?", path, pidx);
                    }
#endif
                    ev->midi_add.dev = d;
                    event_post(ev);
                    added++;
                }
            }
#ifndef NORNS_WINDOWS
            pthread_mutex_unlock(&add_lock);
#endif
            if (failed == 0) {
                midi_add_worked(path);
            }
            if (!name_used) {
                free((void *)name); // every port has a name of its own, or none was added
            }
            (void)added;
            return;
        }
#endif
        midi_port_count = dev_midi_port_count(path);
        for (unsigned int pidx = 0; pidx < midi_port_count; pidx++) {
            d = dev_new(type, path, name, midi_port_count > 1, pidx, NULL);
            ev = post_add_event(d, EVENT_MIDI_ADD);
            if (ev != NULL) {
                ev->midi_add.dev = d;
                event_post(ev);
            }
        }
        return;
    case DEV_TYPE_MIDI_VIRTUAL:
        d = dev_new(DEV_TYPE_MIDI_VIRTUAL, NULL, name, false, 0, NULL);
        ev = post_add_event(d, EVENT_MIDI_ADD);
        if (ev != NULL) {
            ev->midi_add.dev = d;
            event_post(ev);
        }
        return;
    case DEV_TYPE_MONOME:
        d = dev_new(type, path, name, true, 0, NULL);
        ev = post_add_event(d, EVENT_MONOME_ADD);
#ifdef VGRID_SHARE
        // M71: a grid whose share is wanted (it was shared when it was unplugged, or SHARE was switched on before it was plugged in) goes straight to the other program: Lua never has it
        if (ev != NULL && d != NULL && is_real_grid(d)) {
            int slot = osc_front_slot_for(d->base.serial);
            if (slot >= 0 && osc_front_wanted(slot)) {
                remember_real(slot, d);
                if (real_take(d, slot, false)) {
                    event_data_free(ev);
                    return;
                }
            }
        }
#endif
        break;
    case DEV_TYPE_HID:
        d = dev_new(type, path, name, true, 0, NULL);
        ev = post_add_event(d, EVENT_HID_ADD);
        break;
    case DEV_TYPE_CROW:
        d = dev_new(type, path, name, true, 0, NULL);
        ev = post_add_event(d, EVENT_CROW_ADD);
        break;
    case DEV_TYPE_SERIAL:
        if (l == NULL) {
            fprintf(stderr, "dev_list_add(): serial device requires lua vm\n");
            return;
        }
        d = dev_new(type, path, name, true, 0, l);
        ev = post_add_event(d, EVENT_SERIAL_ADD);
        break;
    default:
        fprintf(stderr, "dev_list_add(): error posting event (unknown type)\n");
        return;
    }
    if (ev != NULL) {
        ev->monome_add.dev = d;
        event_post(ev);
    }
}

static void dev_list_remove_node(struct dev_node *dn, union event_data *event_remove) {
    event_post(event_remove);

    if (dq.head == dn) {
        dq.head = dn->next;
    }
    if (dq.tail == dn) {
        dq.tail = dn->prev;
    }
    remque(dn);
    dq.size--;

    dev_delete(dn->d);
    free(dn);
}

#ifdef VGRID_SHARE
// ---- M71: SHARE for a real grid (docs/port/phase-m71.md)
static char real_names[OSC_FRONT_MAX][96]; // the last name of the grid of a slot: the row of a shared grid that is unplugged still has its name
static int real_cols[OSC_FRONT_MAX], real_rows[OSC_FRONT_MAX];

// a real grid: a grid that is not one of the virtual devices of the window (their serials are m0000001 and m0000002; the fake grids of the CI have m100000n and count as real)
static bool is_real_grid(union dev *d) {
    if (d == NULL || d->base.type != DEV_TYPE_MONOME || d->monome.type != DEVICE_MONOME_TYPE_GRID || d->base.serial == NULL || d->base.serial[0] == 0) {
        return false;
    }
    return strcmp(d->base.serial, "m0000001") != 0 && strcmp(d->base.serial, "m0000002") != 0;
}

static struct dev_node *find_real(const char *serial) { // the lock is held
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (is_real_grid(dn->d) && strcmp(dn->d->base.serial, serial) == 0) {
            return dn;
        }
    }
    return NULL;
}

static void remember_real(int slot, union dev *d) {
    if (slot >= 0 && slot < OSC_FRONT_MAX) {
        snprintf(real_names[slot], sizeof real_names[slot], "%s", d->base.name != NULL ? d->base.name : "monome");
        real_cols[slot] = d->monome.cols;
        real_rows[slot] = d->monome.rows;
    }
}

// the grid goes to the front: its keys and LEDs belong to the other program. tell_lua: Lua is told the device is gone (a running script keeps running without it). 1 if shared now
static int real_take(union dev *d, int slot, bool tell_lua) {
    struct dev_monome *md = &d->monome;
    if (md->shared) {
        return 1;
    }
    if (!dev_monome_share_begin(md, slot)) {
        return 0;
    }
    remember_real(slot, d);
    if (osc_front_attach_real(slot, md->cols, md->rows, md, d->base.serial, d->base.name != NULL ? d->base.name : "monome", dev_monome_share_feed) <= 0) {
        dev_monome_share_end(md);
        return 0;
    }
    if (tell_lua) {
        union event_data *ev = event_data_new(EVENT_MONOME_REMOVE);
        ev->monome_remove.id = d->base.id;
        event_post(ev);
    }
    fprintf(stderr, "share: %s (%s) is shared with other programs\n", d->base.name != NULL ? d->base.name : "grid", d->base.serial);
    return 1;
}

// the grid goes back to norns: the other program is told, the LEDs go dark, Lua gets the device again (its slot is found by name, as after a plug-in)
static void real_give(union dev *d, int slot) {
    struct dev_monome *md = &d->monome;
    if (!md->shared) {
        return;
    }
    osc_front_detach(slot);
    dev_monome_share_end(md);
    union event_data *ev = event_data_new(EVENT_MONOME_ADD);
    ev->monome_add.dev = d;
    event_post(ev);
    fprintf(stderr, "share: %s (%s) is back in Verdandi\n", d->base.name != NULL ? d->base.name : "grid", d->base.serial);
}

extern "C" int dev_list_share_real(const char *serial, int on) {
    if (serial == NULL || serial[0] == 0) {
        return 0;
    }
    int slot = osc_front_slot_for(serial);
    if (slot < 0) {
        return 0;
    }
    int r = osc_front_set_share(slot, on ? 1 : 0);
    pthread_mutex_lock(&lock);
    struct dev_node *dn = find_real(serial);
    if (dn != NULL) {
        remember_real(slot, dn->d);
        if (on && r == 1) {
            if (!real_take(dn->d, slot, true)) {
                pthread_mutex_unlock(&lock);
                osc_front_set_share(slot, 0);
                return 0;
            }
        } else if (!on) {
            real_give(dn->d, slot);
        }
    }
    pthread_mutex_unlock(&lock);
    return r;
}

extern "C" int dev_list_share_real_text(char *buf, size_t n) {
    std::string out;
    int count = 0;
    bool seen[OSC_FRONT_MAX] = {false};
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (!is_real_grid(dn->d)) {
            continue;
        }
        int slot = osc_front_slot_for(dn->d->base.serial);
        if (slot < 0) {
            continue;
        }
        remember_real(slot, dn->d);
        seen[slot] = true;
        char st[160];
        osc_front_state(slot, st, sizeof st);
        out += std::string(dn->d->base.serial) + "\t" + real_names[slot] + "\t" + std::to_string(real_cols[slot]) + "\t" + std::to_string(real_rows[slot]) + "\t" + st + "\t1\t" + (dn->d->base.path != NULL ? dn->d->base.path : "") + "\n";
        count++;
    }
    pthread_mutex_unlock(&lock);
    for (int k = OSC_FRONT_KINDS; k < OSC_FRONT_MAX; k++) { // wanted, and not plugged in now
        if (!seen[k] && osc_front_slot_key(k)[0] != 0 && osc_front_wanted(k)) {
            char st[160];
            osc_front_state(k, st, sizeof st);
            out += std::string(osc_front_slot_key(k)) + "\t" + real_names[k] + "\t" + std::to_string(real_cols[k]) + "\t" + std::to_string(real_rows[k]) + "\t" + st + "\t0\t\n";
            count++;
        }
    }
    if (buf != NULL && n > 0) {
        snprintf(buf, n, "%s", out.c_str());
    }
    return count;
}

// a shared grid is unplugged: the other program is told it is gone, nothing goes to Lua (it did not have the device). the wish stays: the grid is shared again when it comes back
static void real_gone_quiet(struct dev_node *dn) {
    int slot = dn->d->monome.share_slot;
    osc_front_detach(slot);
    dev_monome_share_drop(&dn->d->monome);
    if (dq.head == dn) {
        dq.head = dn->next;
    }
    if (dq.tail == dn) {
        dq.tail = dn->prev;
    }
    remque(dn);
    dq.size--;
    dev_delete(dn->d);
    free(dn);
    fprintf(stderr, "share: a shared grid was unplugged; it is shared again when it is back\n");
}
#endif

#ifdef NORNS_WINDOWS
// P2s: ONE port of a MIDI device leaves the list (a port that was switched off or on): the other ports of the device are not touched. Lua is told as for any removed device
void dev_list_midi_remove_port(const char *node, unsigned int port_index) {
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MIDI && dn->d->base.path != NULL && node != NULL && strcmp(dn->d->base.path, node) == 0 && dn->d->midi.port_index == port_index) {
            union event_data *ev = event_data_new(EVENT_MIDI_REMOVE);
            ev->midi_remove.id = dn->d->base.id;
            dev_list_remove_node(dn, ev);
            break;
        }
    }
    pthread_mutex_unlock(&lock);
}
#endif

void dev_list_remove(device_t type, const char *node) {
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    if (type == DEV_TYPE_MIDI && is_alsa_midi_path(node)) {
        midi_skip_clear_node(node); // a card that is gone has no skipped ports any more
        said_forget_node(node);     // and a card that comes back may say its lines again
    }
#elif defined(NORNS_WINDOWS)
    if (type == DEV_TYPE_MIDI) {
        said_forget_node(node); // a device that comes back may say its lines again
    }
#endif
    pthread_mutex_lock(&lock);
    struct dev_node *dn = dev_lookup_path(node, NULL);
    if (dn == NULL) {
        pthread_mutex_unlock(&lock);
        return;
    }
    union event_data *ev;

    switch (type) {
    case DEV_TYPE_MIDI:
#ifdef NORNS_LINUX_DESKTOP
        if (is_alsa_midi_path(node)) {
            // a remove that comes after the device was plugged in again (events are not always in order) must not take the new device away: the node is there and nothing has found the device gone.
            // if it really went, the read thread says so (-ENODEV) and the periodic check removes it
            bool gone = false;
            for (struct dev_node *x = dn; x != NULL; x = x->next) {
                if (x->d->base.type == DEV_TYPE_MIDI && x->d->base.path != NULL && strcmp(x->d->base.path, node) == 0 && x->d->midi.gone) {
                    gone = true;
                }
            }
#ifdef NORNS_WINDOWS
            gone = true; // the monitor removes a device only when the scan no longer lists it
#endif
            if (!gone && midi_node_present(node)) {
                fprintf(stderr, "midi: remove of %s ignored: the node is there and the device answers (a late event)\n", node);
                pthread_mutex_unlock(&lock);
                return;
            }
        }
#endif
        while (dn != NULL) {
            ev = event_data_new(EVENT_MIDI_REMOVE);
            ev->midi_remove.id = dn->d->base.id;
#ifdef NORNS_LINUX_DESKTOP
            fprintf(stderr, "midi: removed %s (%s): udev remove\n", dn->d->base.name != NULL ? dn->d->base.name : "?", node);
#endif
            dev_list_remove_node(dn, ev);
            dn = dev_lookup_path(node, NULL);
        }
        pthread_mutex_unlock(&lock);
        return;
    case DEV_TYPE_MONOME:
#ifdef VGRID_SHARE
        if (dn->d->base.type == DEV_TYPE_MONOME && dn->d->monome.shared) {
            real_gone_quiet(dn); // M71
            pthread_mutex_unlock(&lock);
            return;
        }
#endif
        ev = event_data_new(EVENT_MONOME_REMOVE);
        ev->monome_remove.id = dn->d->base.id;
        break;
    case DEV_TYPE_HID:
        ev = event_data_new(EVENT_HID_REMOVE);
        ev->hid_remove.id = dn->d->base.id;
        break;
    case DEV_TYPE_CROW:
        ev = event_data_new(EVENT_CROW_REMOVE);
        ev->crow_remove.id = dn->d->base.id;
        break;
    case DEV_TYPE_SERIAL:
        ev = event_data_new(EVENT_SERIAL_REMOVE);
        ev->serial_remove.id = dn->d->base.id;
        ev->serial_remove.handler_id = dn->d->serial.handler_id != NULL ? strdup(dn->d->serial.handler_id) : NULL;
        break;
    default:
        fprintf(stderr, "dev_list_remove(): error posting event (unknown type)\n");
        pthread_mutex_unlock(&lock);
        return;
    }
    dev_list_remove_node(dn, ev);
    pthread_mutex_unlock(&lock);
}

#ifdef NORNS_LINUX_DESKTOP
#include <errno.h>
#include <pthread.h>
#include <time.h>

// one grid or arc: its LEDs off and out. the job is heap memory that the thread owns after a time-out (the caller has gone on)
struct monome_off_job {
    struct dev_monome *md;
    volatile int done;
};

static void *monome_off_thread(void *arg) {
    struct monome_off_job *job = (struct monome_off_job *)arg;
    dev_monome_leds_off(job->md);
    job->done = 1;
    return NULL;
}

int dev_list_midi_sweep(void) {
    int removed = 0;
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL;) {
        struct dev_node *next = dn->next;
        if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MIDI && is_alsa_midi_path(dn->d->base.path)) {
            bool node_missing = !midi_node_present(dn->d->base.path);
            if (dn->d->midi.gone || node_missing) {
                union event_data *ev = event_data_new(EVENT_MIDI_REMOVE);
                ev->midi_remove.id = dn->d->base.id;
                fprintf(stderr, "midi: removed %s (%s): %s, no udev remove came\n", dn->d->base.name != NULL ? dn->d->base.name : "?", dn->d->base.path,
                        dn->d->midi.gone ? "the device vanished" : "the node is gone");
                said_forget_node(dn->d->base.path);
                dev_list_remove_node(dn, ev);
                removed++;
            }
        }
        dn = next;
    }
    pthread_mutex_unlock(&lock);
    return removed;
}

int dev_list_midi_release(const char *node) {
    int n = 0;
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dev_lookup_path(node, NULL); dn != NULL; dn = dev_lookup_path(node, NULL)) {
        union event_data *ev = event_data_new(EVENT_MIDI_REMOVE);
        ev->midi_remove.id = dn->d->base.id;
        fprintf(stderr, "midi: released %s (%s)\n", dn->d->base.name != NULL ? dn->d->base.name : "?", node);
        said_forget_node(node);
        dev_list_remove_node(dn, ev);
        n++;
    }
    pthread_mutex_unlock(&lock);
    return n;
}

int dev_list_midi_ports_listed(const char *node) {
    int n = 0;
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MIDI && dn->d->base.path != NULL && node != NULL && strcmp(dn->d->base.path, node) == 0) {
            n++;
        }
    }
    pthread_mutex_unlock(&lock);
    return n;
}

#ifdef NORNS_WINDOWS
int dev_list_path_listed(device_t type, const char *path) {
    int n = 0;
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (dn->d != NULL && dn->d->base.type == type && dn->d->base.path != NULL && path != NULL && strcmp(dn->d->base.path, path) == 0) {
            n++;
        }
    }
    pthread_mutex_unlock(&lock);
    return n;
}

int dev_list_monome_info(const char *path, char *name, size_t namen, char *serial, size_t serialn, int *cols, int *rows) {
    int found = 0;
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MONOME && dn->d->base.path != NULL && path != NULL && strcmp(dn->d->base.path, path) == 0) {
            snprintf(name, namen, "%s", dn->d->base.name != NULL ? dn->d->base.name : "monome");
            snprintf(serial, serialn, "%s", dn->d->base.serial != NULL ? dn->d->base.serial : "");
            *cols = dn->d->monome.type == DEVICE_MONOME_TYPE_ARC ? 0 : dn->d->monome.cols;
            *rows = dn->d->monome.type == DEVICE_MONOME_TYPE_ARC ? 0 : dn->d->monome.rows;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&lock);
    return found;
}
#endif

bool dev_list_has_monome(struct dev_monome *md) {
    pthread_mutex_lock(&lock);
    bool found = false;
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (dn->d != NULL && &dn->d->monome == md) {
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&lock);
    return found;
}

#ifdef VGRID_SWITCH
// M45: the real grid that Lua says takes part in the copy of the LEDs (core/grid.lua publish_peer): the one that is in slot 1, or, while the virtual grid is on, the one it pushed out of slot 1. none: no copy
static char grid_peer_path[512];
void dev_list_grid_peer_set(const char *path) {
    pthread_mutex_lock(&lock);
    snprintf(grid_peer_path, sizeof grid_peer_path, "%s", path != NULL ? path : "");
    pthread_mutex_unlock(&lock);
}

int dev_list_grid_peer(char *out, size_t n) {
    int found = 0;
    pthread_mutex_lock(&lock);
    if (grid_peer_path[0] != 0 && dev_lookup_path(grid_peer_path, NULL) != NULL) {
        snprintf(out, n, "%s", grid_peer_path);
        found = 1;
    }
    pthread_mutex_unlock(&lock);
    return found;
}

int dev_list_grid_copy_leds(const char *from_path, const char *to_path) {
    int done = 0;
    pthread_mutex_lock(&lock);
    struct dev_node *a = dev_lookup_path(from_path, NULL), *b = dev_lookup_path(to_path, NULL);
    if (a != NULL && b != NULL && a->d->base.type == DEV_TYPE_MONOME && b->d->base.type == DEV_TYPE_MONOME) {
        done = dev_monome_copy_leds(&a->d->monome, &b->d->monome);
    }
    pthread_mutex_unlock(&lock);
    return done;
}
#endif

#ifdef NORNS_WINDOWS
// CI only (VERDANDI_TEST_HOOKS=1, platform/windows/vgrid_device_win.c): a grid whose port is busy. a thread takes the device's write lock and writes until the port does not take any more (the fake grid has stopped reading): it
// never lets go, so the "all off" of that grid waits for ever and only the time-out of the quit gets past it
static void *wedge_thread(void *arg) {
    struct dev_monome *md = (struct dev_monome *)arg;
    pthread_mutex_lock(&md->io);
    for (;;) {
        monome_led_all(md->m, 15);
    }
    return NULL;
}

extern "C" int dev_list_test_wedge(const char *path) {
    int found = 0;
    pthread_mutex_lock(&lock);
    for (struct dev_node *dn = dq.head; dn != NULL; dn = dn->next) {
        if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MONOME && dn->d->base.path != NULL && strcmp(dn->d->base.path, path) == 0 && dn->d->monome.m != NULL) {
            pthread_t th;
            if (pthread_create(&th, NULL, wedge_thread, &dn->d->monome) == 0) {
                pthread_detach(th);
                found = 1;
            }
            break;
        }
    }
    pthread_mutex_unlock(&lock);
    return found;
}
#endif

// P2c: one grid or arc (by its path): LEDs off, waiting at most timeout_ms. 1 = done, 0 = not in the list or no answer in time. The plug-in's norns lets a grid go this way when its slot is cleared
int dev_list_monome_off_path(const char *path, int timeout_ms) {
    struct monome_off_job *job = NULL;
    pthread_mutex_lock(&lock);
    struct dev_node *dn = dev_lookup_path(path, NULL);
    if (dn != NULL && dn->d != NULL && dn->d->base.type == DEV_TYPE_MONOME && dn->d->monome.m != NULL) {
        job = (struct monome_off_job *)calloc(1, sizeof *job);
        if (job != NULL) {
            pthread_t th;
            job->md = &dn->d->monome;
            if (pthread_create(&th, NULL, monome_off_thread, job) == 0) {
                pthread_detach(th);
            } else {
                free(job);
                job = NULL;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    if (job == NULL) {
        return 0;
    }
    for (int ms = 0; ms < timeout_ms; ms += 5) {
        if (job->done) {
            return 1;
        }
        struct timespec nap = {0, 5 * 1000000L};
        nanosleep(&nap, NULL);
    }
    return job->done ? 1 : 0;
}

void dev_list_monome_all_off(int timeout_ms) {
    // first: from now on no script and no mod can light anything again (a metro that keeps drawing would undo the "all off" a moment later)
    dev_monome_freeze();
    struct monome_off_job *jobs[16];
    int n = 0;
    // (a crash report can come here while the list is locked: then the list is read without the lock, as before)
    bool locked = pthread_mutex_trylock(&lock) == 0;
    for (struct dev_node *dn = dq.head; dn != NULL && n < 16; dn = dn->next) {
        if (dn->d != NULL && dn->d->base.type == DEV_TYPE_MONOME && dn->d->monome.m != NULL) {
            struct monome_off_job *job = (struct monome_off_job *)calloc(1, sizeof *job);
            pthread_t th;
            if (job != NULL) {
                job->md = &dn->d->monome;
                if (pthread_create(&th, NULL, monome_off_thread, job) == 0) {
                    pthread_detach(th); // never joined: a join has no time-out on Windows, and a device that does not answer must not hold the quit
                    jobs[n++] = job;
                } else {
                    free(job);
                }
            }
        }
    }
    if (locked) {
        pthread_mutex_unlock(&lock);
    }
    // each device has its own thread; wait for all of them, at most timeout_ms in total
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        int pending = 0;
        for (int i = 0; i < n; i++) {
            if (!jobs[i]->done) {
                pending++;
            }
        }
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long ms = (long)(now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000L;
        if (pending == 0) {
            break;
        }
        if (ms >= timeout_ms) {
            fprintf(stderr, "grids: %d of %d did not answer within %d ms: leaving them as they are\n", pending, n, timeout_ms);
            break;
        }
        struct timespec nap = {0, 5 * 1000000L};
        nanosleep(&nap, NULL);
    }
    // (a job that finished is not freed here: a late thread may still write its flag; a few bytes at the end of a process)
}
#endif
