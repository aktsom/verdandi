#include "log.h"

#include <chrono>
#include <cstdarg>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#include "log_policy.h"
#include "version.h"
#include "shared_info.h"

namespace fs = std::filesystem;

namespace companion {
namespace {

struct Registered {
    Ring *ring;
    const InstanceTag *who;
};

struct State {
    std::mutex m;
    std::condition_variable cv;
    std::vector<Registered> rings;
    std::deque<std::string> texts;
    std::thread th;
    int refs = 0;
    bool stop = false;
    bool started = false;
    std::string host;
    std::string status;
    fs::path path;
    bool pathDone = false;
    bool announced = false;
    bool sessionRotated = false; // once per host process (the log thread stops and starts again when the last instance goes and a new one comes): the log of the sessions before is kept
};

State &S() {
    static State s;
    return s;
}

fs::path computePath() {
    if (const char *e = std::getenv("VERDANDI_COMPANION_LOG")) {
        if (*e) return fs::path(e);
    }
#ifdef _WIN32
    const wchar_t *u = _wgetenv(L"USERPROFILE");
    fs::path base = (u && *u) ? fs::path(u) : fs::temp_directory_path();
#else
    const char *h = std::getenv("HOME");
    fs::path base = (h && *h) ? fs::path(h) : fs::temp_directory_path();
#endif
    return base / "Verdandi" / "logs" / "companion-test.log";
}

std::string stamp() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    std::time_t t = system_clock::to_time_t(now);
    std::tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char b[48];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d.%03d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, (int)ms);
    return b;
}

std::string tag(const InstanceTag *w) {
    char b[40];
    if (!w) return "[-]";
    std::snprintf(b, sizeof b, "[#%u %08x]", w->no.load(), w->id.load());
    return b;
}

std::string fmt(const char *f, ...) {
    char b[400];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}

const char *modeName(int m) { return m == 0 ? "realtime" : m == 1 ? "prefetch" : m == 2 ? "OFFLINE" : "?"; }

std::string flagsText(uint32_t f) {
    std::string s;
    s += (f & (1u << 1)) ? "PLAYING" : "stopped";
    if (f & (1u << 3)) s += " recording";
    if (f & (1u << 2)) s += " loop";
    return s;
}

std::string describe(const LogRecord &r) {
    switch (r.type) {
    case LT_SETUP:
        return fmt("setup: sample rate %.0f Hz, max block %lld, process mode %s, %s", r.v[0], (long long)r.i, modeName(r.a), r.b == 0 ? "32 bit float" : "64 bit float");
    case LT_ACTIVE:
        return r.a ? "activated (audio is about to run)" : "deactivated";
    case LT_FIRSTBLOCK:
        return fmt("first block: %lld frames, %u output buses given by the host, %u with audio buffers", (long long)r.i, (unsigned)r.a, (unsigned)r.b);
    case LT_BLOCKSIZE:
        return fmt("block size is now %lld frames", (long long)r.i);
    case LT_TRANSPORT: {
        uint32_t f = (uint32_t)r.c | ((uint32_t)r.d << 16);
        std::string s = fmt("%s: %s, tempo %.3f bpm, beat position %.4f quarter notes, time signature %d/%d, project time %lld samples", r.a ? "POSITION JUMP" : "transport", flagsText(f).c_str(), r.v[0], r.v[1], (int)r.v[2], (int)r.v[3], (long long)r.i);
        if (!(f & (1u << 10))) s += " (host gave no tempo)";
        if (!(f & (1u << 9))) s += " (host gave no beat position)";
        if (!(f & (1u << 13))) s += " (host gave no time signature)";
        return s;
    }
    case LT_HEARTBEAT:
        return fmt("heartbeat: %s, tempo %.3f, beat %.4f, speed %.2fx real time, %.0f blocks so far, block size %u..%u, project time %lld", r.a ? "PLAYING" : "stopped", r.v[0], r.v[1], r.v[2], r.v[3], (unsigned)r.b, (unsigned)r.c, (long long)r.i);
    case LT_MIDI: {
        double val = r.d / 16383.0;
        switch (r.a) {
        case kNoteOn: return fmt("MIDI note on  channel %u note %u velocity %.2f (offset %lld in block)", r.b + 1u, (unsigned)r.c, val, (long long)r.i);
        case kNoteOff: return fmt("MIDI note off channel %u note %u velocity %.2f (offset %lld in block)", r.b + 1u, (unsigned)r.c, val, (long long)r.i);
        case kPolyPressure: return fmt("MIDI poly pressure channel %u note %u value %.2f", r.b + 1u, (unsigned)r.c, val);
        default: {
            unsigned n = r.c;
            const char *nm = n == 128 ? "after touch" : n == 129 ? "pitch bend" : n == 130 ? "program change" : "controller";
            if (n < 128) return fmt("MIDI controller %u value %.3f (%d of 127; the host does not tell the channel of controllers)", n, val, (int)(val * 127 + 0.5));
            return fmt("MIDI %s value %.3f (the host does not tell the channel)", nm, val);
        }
        }
    }
    case LT_SPIKE: {
        // v[0]: the variant (1 = a, 2 = b, 3 = d); b: the channel INDEX as sent (0..15, the VST3 rule), written here as index and as 1..16
        const char var = "?abd"[(unsigned)(r.v[0] + 0.5) & 3];
        switch (r.a) {
        case 5: return fmt("SPIKE variant %c sent controller %u value %u as a legacy CC event, channel index %u (= channel %u) (at sample %lld of the spike clock)", var, (unsigned)r.c, (unsigned)r.d, (unsigned)r.b, r.b + 1u, (long long)r.i);
        case 7: {
            // P2w map: b = channel index | kind << 8, c: note / controller, d: value (data 2), v[0]: round, v[1]: noteId (0 = none, -1 sent as the plain "no id")
            static const char *kn[] = {"?", "controller", "note on", "note off", "note on with its own note id", "note off with its own note id", "pitch bend", "channel pressure", "poly pressure", "program change"};
            const unsigned kind = (r.b >> 8) & 15u, ch = r.b & 15u;
            const char *noun = kind == 1 ? "controller" : ((kind >= 2 && kind <= 5) || kind == 8) ? "note" : "data";
            const std::string idtxt = r.v[1] != 0 ? ", note id " + std::to_string((long long)r.v[1]) : std::string();
            return fmt("SPIKE map round %.0f: %s, channel index %u (= channel %u), %s %u, value %u%s (at sample %lld of the spike clock)", r.v[0], kn[kind < 10 ? kind : 0], ch, ch + 1u, noun, (unsigned)r.c, (unsigned)r.d, idtxt.c_str(), (long long)r.i);
        }
        case 8: {
            // P2y part C ccblock: b = channel index | 0x10 (a note) | 0x20 (a note off) | case << 8, c: controller / pitch, d: value, v[0]: round, v[1]: step (case 4: block 1..5; case 5: 1 = on, 2 = off)
            const unsigned cs = (r.b >> 8) & 15u, ch = r.b & 15u;
            if (r.b & 0x10u) return fmt("SPIKE ccblock round %.0f case %u step %.0f: note %s, channel index %u (= channel %u), pitch %u (at sample %lld of the spike clock)", r.v[0], cs, r.v[1], (r.b & 0x20u) ? "off" : "on", ch, ch + 1u, (unsigned)r.c, (long long)r.i);
            return fmt("SPIKE ccblock round %.0f case %u step %.0f: controller %u value %u, channel index %u (= channel %u) (at sample %lld of the spike clock)", r.v[0], cs, r.v[1], (unsigned)r.c, (unsigned)r.d, ch, ch + 1u, (long long)r.i);
        }
        case 6: return fmt("SPIKE variant %c sent the three bytes %02X %02X %02X of controller %u value %u as a data event (outside the VST3 specification), channel index %u (= channel %u) (at sample %lld of the spike clock)", var, 0xB0u | (unsigned)r.b, (unsigned)r.c, (unsigned)r.d, (unsigned)r.c, (unsigned)r.d, (unsigned)r.b, r.b + 1u, (long long)r.i);
        default: return fmt("SPIKE the host gave no output event list in this block: nothing could be sent");
        }
    }
    case LT_MIDIEVT: {
        static const char *kn[] = {"?", "note on", "note off", "poly pressure", "controller (legacy CC out event)", "program change (legacy CC out event, controller 130)", "channel pressure (legacy CC out event, controller 128)", "pitch bend (legacy CC out event, controller 129, data 1 = low, data 2 = high)"};
        return fmt("MIDI event written: %s, channel index %u (= channel %u), data %u %u, bus 0, sample offset %.0f of %.0f (block %lld)", kn[r.a < 8 ? r.a : 0], (unsigned)r.b, (unsigned)r.b + 1u, (unsigned)r.c, (unsigned)r.d, r.v[0], r.v[1], (long long)r.i);
    }
    case LT_MIDIOUT:
        if (r.a == 0) return fmt("MIDI out: the first message left through the event output bus: status %02X data %u %u (channel index %u)", (unsigned)r.b, (unsigned)r.c, (unsigned)r.d, (unsigned)r.b & 15u);
        if (r.a == 1) return fmt("MIDI out: %.0f hanging note off / sustain release messages made by the plug-in (%s)", r.v[0], r.v[1] < 1.5 ? "the host deactivated or ended the plug-in" : "the companion restarted or ended");
        return fmt("MIDI out: the host's event list refused %.0f events in one block (counted as dropped)", r.v[0]);
    case LT_CTLTRACE:
        return fmt("push-trace (plug-in): controller %u value %d of 127 (point %u of %u in this block's queue, sample offset %lld, plug-in block %.0f)", (unsigned)r.c, (int)(r.v[0] * 127 + 0.5), (unsigned)r.b + 1u, (unsigned)r.a, (long long)r.i, r.v[1]);
    case LT_OFFLINE:
        if (r.a == 2) return "OFFLINE (Freeze or bounce): Verdandi is real-time only, so the output is silent. Record the output to an audio track, then freeze that.";
        if (r.a == 4) return fmt("the offline pass is over: back in real-time, Verdandi plays again (%.0f MIDI events during the pass were not played)", r.v[0]);
        if (r.a == 3) return fmt("the host runs %.1fx faster than real time (a render that says it is real-time): Verdandi is real-time only, so the output is silent and nothing is sent to the companion until the host is back to real-time", r.v[0]);
        return r.a == 0 ? "OFFLINE RENDERING: the host says process mode offline. This plug-in is real-time only (version 1 idea of the project)"
                        : fmt("OFFLINE or freeze suspected: audio runs %.1fx faster than real time", r.v[0]);
    case LT_PARAM:
        return fmt("parameter %u = %.4f (normalised)", (unsigned)r.a + 0u, r.v[0]);
    default:
        return fmt("record type %u", (unsigned)r.type);
    }
}

std::uintmax_t capBytes() {
    static const std::uintmax_t cap = [] {
        std::uintmax_t c = 2u << 20; // per file; at most five files (this session, its older half, three sessions before): about 10 MB in all
        if (const char *e = std::getenv("VERDANDI_LOG_CAP_BYTES")) {
            char *end = nullptr;
            unsigned long long v = std::strtoull(e, &end, 10);
            if (end != e && v >= 1000) c = v;
        }
        return c;
    }();
    return cap;
}

// true: written (or nothing to write). false: the file could not be opened (a virus scanner or another reader can hold it for a moment on Windows): the caller keeps the lines and tries again at the next drain
bool writeLines(State &st, std::vector<std::string> &lines) {
    if (lines.empty()) return true;
    if (!st.pathDone) {
        st.path = computePath();
        st.pathDone = true;
    }
    std::error_code ec;
    fs::create_directories(st.path.parent_path(), ec);
    if (!st.sessionRotated) { // the first line of this host session: the log of the session before is kept as .previous (and the ones before it as .previous2, .previous3)
        st.sessionRotated = true;
        rotateForNewSession(st.path);
    }
    // a log that grew past the cap (2 MB; VERDANDI_LOG_CAP_BYTES for the CI test) is kept as .1 (the older .1 is replaced) and a new one is started
    if (fs::exists(st.path, ec) && fs::file_size(st.path, ec) > capBytes()) {
        fs::path old = st.path;
        old += ".1";
        fs::remove(old, ec);
        fs::rename(st.path, old, ec);
    }
    std::ofstream f;
    int tries = 0;
    for (; tries < 5; tries++) {
        f.open(st.path, std::ios::app | std::ios::binary);
        if (f) break;
        f.clear();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!f) {
        st.status = "cannot write " + st.path.string();
        return false;
    }
    st.status.clear();
    if (tries > 0) f << stamp() << " (the log file was busy: it was opened after " << tries << " failed tries)\r\n"; // so that the next flaky log says it
    for (auto &l : lines) f << l << "\r\n";
    f.flush();
    return true;
}

void drainOnce(State &st) {
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lk(st.m);
        if (!st.announced && (!st.rings.empty() || !st.texts.empty())) {
            st.announced = true;
            lines.push_back(stamp() + " ---- " + std::string(kPluginTitle) + " build " + kBuild + " (VST3 SDK " + kSdk + ") in " + (st.host.empty() ? "an unknown host" : st.host));
        }
        for (auto &r : st.rings) {
            LogRecord rec;
            while (r.ring->pop(rec)) lines.push_back(stamp() + " " + tag(r.who) + " " + describe(rec));
            uint32_t d = r.ring->takeDropped();
            if (d) lines.push_back(stamp() + " " + tag(r.who) + " (" + std::to_string(d) + " log records were dropped because the log thread was slow)");
        }
        while (!st.texts.empty()) {
            lines.push_back(st.texts.front());
            st.texts.pop_front();
        }
    }
    if (!writeLines(st, lines)) { // not lost: they go back in front of the queue (in their order) and are written at the next drain
        std::lock_guard<std::mutex> lk(st.m);
        for (size_t i = lines.size(); i-- > 0;) st.texts.push_front(lines[i]);
        while (st.texts.size() > 500) st.texts.pop_front();
    }
}

void threadMain() {
    State &st = S();
    for (;;) {
        drainOnce(st);
        std::unique_lock<std::mutex> lk(st.m);
        if (st.stop) break;
        st.cv.wait_for(lk, std::chrono::milliseconds(100));
        if (st.stop) break;
    }
    drainOnce(st);
}

} // namespace

void logText(const InstanceTag *who, const std::string &line) {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    st.texts.push_back(stamp() + " " + tag(who) + " " + line);
    if (st.texts.size() > 500) st.texts.pop_front();
    st.cv.notify_one();
}

void logAcquire() {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    if (st.refs++ == 0) {
        st.stop = false;
        st.th = std::thread(threadMain);
        st.started = true;
    }
}

void logRelease() {
    State &st = S();
    std::thread th;
    {
        std::lock_guard<std::mutex> lk(st.m);
        if (st.refs == 0) return;
        if (--st.refs == 0) {
            st.stop = true;
            st.cv.notify_all();
            th = std::move(st.th);
            st.announced = false; // the next start says where it is again
        }
    }
    if (th.joinable()) th.join();
}

void logRegister(Ring *ring, const InstanceTag *who) {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    st.rings.push_back({ring, who});
}

void logUnregister(Ring *ring) {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    for (size_t i = 0; i < st.rings.size(); i++) {
        if (st.rings[i].ring == ring) {
            st.rings.erase(st.rings.begin() + (long)i);
            break;
        }
    }
}

std::string logPath() {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    if (!st.pathDone) {
        st.path = computePath();
        st.pathDone = true;
    }
    return st.path.string();
}

std::string logStatus() {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    return st.status;
}

void setHostName(const std::string &name) {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    st.host = name;
}

std::string hostName() {
    State &st = S();
    std::lock_guard<std::mutex> lk(st.m);
    return st.host;
}

} // namespace companion
