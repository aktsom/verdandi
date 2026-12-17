// comp_real.cc (plugin stage P2b): see comp_real.h and plugin/docs/phase-p2b.md
#include "comp_real.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "../grid/grid_core.h"
#include "comp_devices.h"

namespace {

const char *HELD_BY_PROGRAM = "another program has this port open (the standalone? serialosc? a serial terminal?). Close it there; the grid is opened here when the port is free";

// the last word of a slot's name is the device's serial: "monome 128 m1000123" -> "m1000123". "none" and "" are no device
std::string token_of(const std::string &name) {
    size_t e = name.find_last_not_of(" \t");
    if (e == std::string::npos) return "";
    size_t b = name.find_last_of(" \t", e);
    size_t start = b == std::string::npos ? 0 : b + 1;
    std::string t = name.substr(start, e + 1 - start);
    if (t == "none") return "";
    return t;
}

bool is_virtual_name(const std::string &n) { return n.compare(0, 12, "virtual grid") == 0 || n.compare(0, 11, "virtual arc") == 0; }

struct Cand {
    std::string token, key, port, friendly, serial;
};

struct Want {
    bool claimed = false;
    bool added = false;
    bool tried = false;
    double last_try = 0;
    std::string port;       // where it was added
    std::string key;        // the claim key
    std::string name;       // the name the device list gave it
    int cols = 0, rows = 0; // 0 0 = an arc
    std::string note;       // why it does not work (empty = it works or nothing to say)
    std::string told;       // the last note that went to the log
};

} // namespace

struct creal_manager {
    vgrid_backend be;
    vgrid_sink sink;
    creal_registry reg;
    std::string me;
    vgrid::Rules rules;
    pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_t scan_lk = PTHREAD_MUTEX_INITIALIZER; // one scan at a time (the thread, the stop)
    std::set<std::string> want_grid, want_arc;
    std::map<std::string, Want> st; // token -> state
    std::vector<Cand> cands;
    std::string last_status;
    creal_changed_fn changed = nullptr;
    void *changed_user = nullptr;
    // thread
    pthread_t th;
    bool running = false, poked = false, started = false;
    pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
};

namespace {

double mono() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

std::string status_locked(creal_manager *m) {
    std::string grids, arcs, notes;
    for (auto &kv : m->st) {
        const Want &w = kv.second;
        if (w.claimed && w.added && w.note.empty() && !w.name.empty()) {
            if (w.cols == 0 && w.rows == 0) arcs += (arcs.empty() ? "" : "; ") + w.name + " on " + w.port;
            else grids += (grids.empty() ? "" : "; ") + w.name + " on " + w.port + " (" + std::to_string(w.cols) + "x" + std::to_string(w.rows) + ", " + std::to_string(w.cols * w.rows) + " keys)";
        } else if (!w.note.empty()) {
            notes += "Real device " + kv.first + ": " + w.note + "\n";
        }
    }
    return "Real grid: " + (grids.empty() ? std::string("none") : grids) + "\nReal arc: " + (arcs.empty() ? std::string("none") : arcs) + "\n" + notes;
}

// a note is written to the log when it changes (not at every scan)
void tell(Want &w, const std::string &token, const std::string &note) {
    w.note = note;
    if (note != w.told) {
        w.told = note;
        if (!note.empty()) fprintf(stderr, "devices: %s: %s\n", token.c_str(), note.c_str());
    }
}

} // namespace

extern "C" {

creal_manager *creal_new(const vgrid_backend *be, const vgrid_sink *sink, const creal_registry *reg, const char *me, const char *monome_serial, const char *monome_ignore) {
    creal_manager *m = new creal_manager();
    m->be = *be;
    m->sink = *sink;
    m->reg = *reg;
    m->me = me ? me : "this instance";
    m->rules.extra_serials = vgrid::split_list(monome_serial ? monome_serial : "");
    m->rules.ignore = vgrid::split_list(monome_ignore ? monome_ignore : "");
    return m;
}

void creal_free(creal_manager *m) {
    if (!m) return;
    creal_stop(m);
    delete m;
}

void creal_set_changed(creal_manager *m, creal_changed_fn fn, void *user) {
    pthread_mutex_lock(&m->lk);
    m->changed = fn;
    m->changed_user = user;
    pthread_mutex_unlock(&m->lk);
}

void creal_set_wanted(creal_manager *m, const char *kind, const char *names) {
    std::set<std::string> s;
    std::string cur;
    for (const char *p = names ? names : ""; ; p++) {
        if (*p == '\n' || *p == '\0') {
            if (!cur.empty() && !is_virtual_name(cur)) {
                std::string t = token_of(cur);
                if (!t.empty()) s.insert(t);
            }
            cur.clear();
            if (*p == '\0') break;
        } else {
            cur += *p;
        }
    }
    pthread_mutex_lock(&m->lk);
    std::set<std::string> &dst = (kind && strcmp(kind, "arc") == 0) ? m->want_arc : m->want_grid;
    bool diff = dst != s;
    dst = s;
    pthread_mutex_unlock(&m->lk);
    if (diff) creal_poke(m);
}

int creal_scan(creal_manager *m, double now) {
    pthread_mutex_lock(&m->scan_lk);
    static thread_local vgrid_port_info ports[64];
    int n = m->be.list ? m->be.list(ports, 64) : 0;
    std::vector<Cand> cands;
    for (int i = 0; i < n; i++) {
        vgrid::Port p;
        p.name = ports[i].name;
        p.vid = ports[i].vid;
        p.pid = ports[i].pid;
        p.serial = ports[i].serial;
        p.friendly = ports[i].friendly;
        if (vgrid::classify(p, m->rules).v != vgrid::GRID) continue; // a port that is not a monome is never looked at again than this: it is not opened
        Cand c;
        c.token = vgrid::libmonome_serial(p);
        if (c.token.empty()) continue;
        c.key = p.serial.empty() ? c.token + "@" + p.name : c.token;
        c.port = p.name;
        c.friendly = p.friendly;
        c.serial = p.serial;
        cands.push_back(c);
    }
    std::set<std::string> wanted;
    pthread_mutex_lock(&m->lk);
    m->cands = cands;
    wanted = m->want_grid;
    wanted.insert(m->want_arc.begin(), m->want_arc.end());
    pthread_mutex_unlock(&m->lk);

    int changes = 0;
    for (const std::string &token : wanted) {
        const Cand *c = nullptr;
        for (const Cand &x : cands) if (x.token == token) { c = &x; break; }
        Want w;
        pthread_mutex_lock(&m->lk);
        w = m->st[token];
        pthread_mutex_unlock(&m->lk);
        std::string key = c ? c->key : (w.key.empty() ? token : w.key);
        if (!w.claimed) {
            char holder[160] = "";
            int r = m->reg.claim ? m->reg.claim(m->reg.user, key.c_str(), holder, sizeof holder) : 0;
            if (r == 0) {
                w.claimed = true;
                w.key = key;
                fprintf(stderr, "devices: %s is claimed for %s\n", token.c_str(), m->me.c_str());
            } else {
                tell(w, token, r == 1 ? std::string("in use by ") + holder : std::string("the claim failed: ") + holder);
                pthread_mutex_lock(&m->lk);
                m->st[token] = w;
                pthread_mutex_unlock(&m->lk);
                continue;
            }
        }
        if (!c) { // unplugged: the device leaves the list, the claim stays
            if (w.added) {
                if (m->sink.remove) m->sink.remove(w.port.c_str());
                cdev_remove(w.port.c_str());
                fprintf(stderr, "devices: %s on %s is unplugged; it is kept for %s and comes back when it is plugged in\n", token.c_str(), w.port.c_str(), m->me.c_str());
                w.added = false;
                w.name.clear();
                changes++;
            }
            tell(w, token, "not plugged in (kept for this instance)");
        } else {
            if (w.added && w.port != c->port) { // the same grid on another port
                if (m->sink.remove) m->sink.remove(w.port.c_str());
                cdev_remove(w.port.c_str());
                fprintf(stderr, "devices: %s moved from %s to %s\n", token.c_str(), w.port.c_str(), c->port.c_str());
                w.added = false;
                w.tried = false;
                changes++;
            }
            bool listed = w.added && m->sink.listed && m->sink.listed(w.port.c_str());
            if (listed) {
                if (w.name.empty() && m->sink.info) {
                    char nm[96] = "", sr[64] = "";
                    int cols = 0, rows = 0;
                    if (m->sink.info(w.port.c_str(), nm, sizeof nm, sr, sizeof sr, &cols, &rows)) {
                        w.name = std::string(nm) + " " + sr;
                        w.cols = cols;
                        w.rows = rows;
                        cdev_add(cols == 0 && rows == 0 ? CDEV_ARC : CDEV_GRID, CDEV_REAL, w.port.c_str(), w.name.c_str(), sr, cols == 0 && rows == 0 ? 4 : cols, rows);
                    }
                }
                tell(w, token, "");
            } else if (!w.tried || now - w.last_try >= 3.0) {
                if (w.added) tell(w, token, "a monome is on this port but did not answer. Unplug it and plug it in again; it is tried again every few seconds");
                char why[160] = "";
                w.tried = true;
                w.last_try = now;
                int pr = m->be.probe ? m->be.probe(c->port.c_str(), why, sizeof why) : 0;
                if (pr == 1) {
                    tell(w, token, HELD_BY_PROGRAM);
                } else if (pr != 0) {
                    tell(w, token, std::string("the port cannot be opened: ") + why);
                } else {
                    fprintf(stderr, "devices: %s on %s (%s) is opened for %s\n", token.c_str(), c->port.c_str(), c->friendly.c_str(), m->me.c_str());
                    w.added = true;
                    w.port = c->port;
                    if (m->sink.add) m->sink.add(c->port.c_str(), c->friendly.c_str());
                    changes++;
                    if (m->sink.listed && m->sink.listed(c->port.c_str())) {
                        if (m->sink.info) {
                            char nm[96] = "", sr[64] = "";
                            int cols = 0, rows = 0;
                            if (m->sink.info(c->port.c_str(), nm, sizeof nm, sr, sizeof sr, &cols, &rows)) {
                                w.name = std::string(nm) + " " + sr;
                                w.cols = cols;
                                w.rows = rows;
                                cdev_add(cols == 0 && rows == 0 ? CDEV_ARC : CDEV_GRID, CDEV_REAL, w.port.c_str(), w.name.c_str(), sr, cols == 0 && rows == 0 ? 4 : cols, rows);
                            }
                        }
                        tell(w, token, "");
                    }
                }
            }
        }
        pthread_mutex_lock(&m->lk);
        m->st[token] = w;
        pthread_mutex_unlock(&m->lk);
    }
    // claimed, but no slot names it any more: out of the list, released
    std::vector<std::pair<std::string, Want>> drop;
    pthread_mutex_lock(&m->lk);
    for (auto it = m->st.begin(); it != m->st.end();) {
        if (!wanted.count(it->first)) {
            drop.push_back(*it);
            it = m->st.erase(it);
        } else {
            ++it;
        }
    }
    pthread_mutex_unlock(&m->lk);
    for (auto &d : drop) {
        if (d.second.added) {
            if (m->reg.leds_off) m->reg.leds_off(d.second.port.c_str()); // P2c: a grid that is let go shows no old picture
            if (m->sink.remove) m->sink.remove(d.second.port.c_str());
            cdev_remove(d.second.port.c_str());
            changes++;
        }
        if (d.second.claimed) {
            if (m->reg.release) m->reg.release(m->reg.user, d.second.key.c_str());
            fprintf(stderr, "devices: %s is released (no slot of %s names it any more)\n", d.first.c_str(), m->me.c_str());
        }
    }
    std::string s;
    creal_changed_fn fn;
    void *u;
    pthread_mutex_lock(&m->lk);
    s = status_locked(m);
    bool differ = s != m->last_status;
    m->last_status = s;
    fn = m->changed;
    u = m->changed_user;
    pthread_mutex_unlock(&m->lk);
    pthread_mutex_unlock(&m->scan_lk);
    if (differ && fn) fn(s.c_str(), u);
    return changes;
}

static int put(const std::string &s, char *buf, size_t n) {
    if (n == 0) return 0;
    snprintf(buf, n, "%s", s.c_str());
    return (int)strlen(buf);
}

int creal_candidates(creal_manager *m, char *buf, size_t n) {
    std::vector<Cand> cands;
    std::set<std::string> mine;
    pthread_mutex_lock(&m->lk);
    cands = m->cands;
    for (auto &kv : m->st) if (kv.second.claimed) mine.insert(kv.first);
    pthread_mutex_unlock(&m->lk);
    std::string out;
    for (const Cand &c : cands) {
        if (mine.count(c.token)) continue; // it is this instance's: it is in the device list (or on its way)
        char holder[160] = "";
        if (m->reg.peek && m->reg.peek(m->reg.user, c.key.c_str(), holder, sizeof holder) == 1) continue; // held: not offered (the slot that names it says why)
        out += "monome " + c.token + "\t" + c.token + "\t" + c.port + "\t" + c.friendly + "\n";
    }
    return put(out, buf, n);
}

int creal_note_for(creal_manager *m, const char *slot_name, char *buf, size_t n) {
    std::string t = token_of(slot_name ? slot_name : "");
    std::string note;
    pthread_mutex_lock(&m->lk);
    auto it = m->st.find(t);
    if (it != m->st.end()) note = it->second.note;
    pthread_mutex_unlock(&m->lk);
    return put(note, buf, n);
}

int creal_status(creal_manager *m, char *buf, size_t n) {
    pthread_mutex_lock(&m->lk);
    std::string s = status_locked(m);
    pthread_mutex_unlock(&m->lk);
    return put(s, buf, n);
}

void creal_release_all(creal_manager *m) {
    pthread_mutex_lock(&m->scan_lk);
    std::map<std::string, Want> st;
    pthread_mutex_lock(&m->lk);
    st.swap(m->st);
    m->want_grid.clear();
    m->want_arc.clear();
    pthread_mutex_unlock(&m->lk);
    for (auto &kv : st) {
        if (kv.second.added) {
            if (m->sink.remove) m->sink.remove(kv.second.port.c_str());
            cdev_remove(kv.second.port.c_str());
        }
        if (kv.second.claimed) {
            if (m->reg.release) m->reg.release(m->reg.user, kv.second.key.c_str());
            fprintf(stderr, "devices: %s is released (this instance ends)\n", kv.first.c_str());
        }
    }
    pthread_mutex_unlock(&m->scan_lk);
}

void creal_poke(creal_manager *m) {
    pthread_mutex_lock(&m->lk);
    m->poked = true;
    pthread_cond_signal(&m->cv);
    pthread_mutex_unlock(&m->lk);
}

static void *run(void *arg) {
    creal_manager *m = (creal_manager *)arg;
    while (true) {
        creal_scan(m, mono());
        pthread_mutex_lock(&m->lk);
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 2;
        while (m->running && !m->poked) {
            if (pthread_cond_timedwait(&m->cv, &m->lk, &ts) != 0) break;
        }
        m->poked = false;
        bool go = m->running;
        pthread_mutex_unlock(&m->lk);
        if (!go) break;
    }
    return NULL;
}

int creal_start(creal_manager *m) {
    if (m->started) return 0;
    m->running = true;
    m->started = true;
    return pthread_create(&m->th, NULL, run, m);
}

void creal_stop(creal_manager *m) {
    if (m->started) {
        pthread_mutex_lock(&m->lk);
        m->running = false;
        pthread_cond_signal(&m->cv);
        pthread_mutex_unlock(&m->lk);
        pthread_join(m->th, NULL);
        m->started = false;
    }
    creal_release_all(m);
}

} // extern "C"
