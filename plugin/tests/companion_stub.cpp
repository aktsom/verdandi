// A stand-in for norns-companion.exe (stage P1 tests): speaks the real protocol (ipc/companion_ipc.h), so the plug-in's supervisor, shared memory, audio path,
// MIDI, clock hand-over, crash handling and shutdown can be tested without norns. It renders a known sine and records what it received.
//   norns-companion --companion <shm name> --instance <n> --id <hex> --rate <r> --max-block <n> --port-base <p> --plugin-pid <pid>
// test switches (environment): STUB_START_MS (delay before ready, default 200), STUB_NEVER_READY=1, STUB_FAIL_TEXT=<text> (state failed), STUB_CRASH_AFTER=<blocks> (exit 3),
// STUB_CRASH_ONCE_FILE=<file> (crash on the first run only: the file is made), STUB_HANG_AFTER=<blocks> (stops answering), STUB_SINE_HZ (default 440),
// STUB_DEV_CHOICE=<text> (P2b: the choice of real grids and arcs this instance tells the plug-in to keep in the project; the window text always says what the project handed over),
// P2c: STUB_SNAPSHOT=<text> (the snapshot of settings this instance tells the plug-in to keep; the window text says what the project handed over), STUB_EXIT42_FILE=<file> + STUB_EXIT42_N=<n> (the first n runs
// end with exit code 42 after a moment, as SYSTEM > RESTART does: the file counts the runs),
// version 13 (LIVE MAP): STUB_LMAP_WANT_REPORT=<file> writes what the plug-in handed over as the project's map ("set=<0|1> text=<escaped>") when the program starts; STUB_LMAP_MAP_FILE=<file> is the map norns tells the plug-in (once, 300 ms after
// the first block); STUB_LMAP_OUT="<ms>:<slot 0..127>:<value>;..." gives norns' values to the plug-in; STUB_LMAP_IN_REPORT=<file> gets one line "slot value" per value that came from the host;
// STUB_LMAP_TOUCH="<ms>:<lo hex>:<hi hex>;..." asks for touches; STUB_LMAP_ACK_REPORT=<file> gets "ack=.. asked=.. ok=.. echo=.. blocked=.." whenever the plug-in has answered a request.
// P2v (MIDI out): STUB_MIDI_OUT="<ms>:<status hex>:<d1>:<d2>[:<dt us>];..." queues the messages in the plug-in's MIDI out ring <ms> after the first host block (the message is stamped now + dt),
// STUB_MIDI_OUT_BURST=<n> queues n note messages at once at the first block and writes "sent=<accepted> dropped=<refused>" into the file STUB_MIDI_OUT_REPORT,
// S3 (Sidechain): STUB_IN_REPORT=<file> takes the Sidechain input of the blocks that carry it (CIPC_F_INPUT) and writes "inblocks=<n> noin=<n> frames=<n> sumL=<x> sumR=<x> short=<n>" after every block,
// STUB_ENGINE=up|fail|never (the sound engine: up after STUB_ENGINE_MS (default 300) / failed with STUB_ENGINE_TEXT / starting for ever; default up)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "companion_ipc.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const char *envs(const char *k, const char *d) {
    const char *v = std::getenv(k);
    return v && *v ? v : d;
}

int main(int argc, char **argv) {
    std::string shm;
    unsigned rate = 48000;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--companion" && i + 1 < argc) shm = argv[++i];
        else if (a == "--rate" && i + 1 < argc) rate = (unsigned)std::atoi(argv[++i]);
        else if (i + 1 < argc && a.rfind("--", 0) == 0) i++; // the other options are read by the real program
    }
    if (shm.empty()) {
        std::fprintf(stderr, "no --companion <name>\n");
        return 2;
    }
    cipc_t c;
    if (cipc_guest_open(&c, shm.c_str(), 5000) != 0) {
        std::fprintf(stderr, "cannot open the shared memory %s\n", shm.c_str());
        return 2;
    }
    cipc_shared *s = c.sh;
    rate = s->rate ? s->rate : rate;
    cipc_store(&s->comp_pid, 12345);
    cipc_store(&s->comp_state, CIPC_ST_STARTING);
    cipc_set_text(&c, "stub: starting");
    long startMs = std::atol(envs("STUB_START_MS", "200"));
    unsigned long long crashAfter = (unsigned long long)std::atoll(envs("STUB_CRASH_AFTER", "0"));
    unsigned long long hangAfter = (unsigned long long)std::atoll(envs("STUB_HANG_AFTER", "0"));
    const char *onceFile = std::getenv("STUB_CRASH_ONCE_FILE");
    bool crashThisRun = false;
    if (onceFile && *onceFile) {
        FILE *f = std::fopen(onceFile, "rb");
        if (f) std::fclose(f);
        else {
            f = std::fopen(onceFile, "wb");
            if (f) std::fclose(f);
            crashThisRun = true;
            if (!crashAfter) crashAfter = 20;
        }
    }
    double hz = std::atof(envs("STUB_SINE_HZ", "440"));
    // start-up
    auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < (double)startMs) {
        cipc_add(&s->comp_heartbeat, 1);
        if (cipc_load(&s->plug_stop)) return 0;
        cipc_sleep_ms(20);
    }
    if (const char *ft = std::getenv("STUB_FAIL_TEXT")) {
        cipc_set_text(&c, ft);
        cipc_store(&s->comp_state, CIPC_ST_FAILED);
        cipc_sleep_ms(500);
        return 4;
    }
    if (std::getenv("STUB_NEVER_READY")) {
        for (;;) {
            cipc_add(&s->comp_heartbeat, 1);
            if (cipc_load(&s->plug_stop)) return 0;
            cipc_sleep_ms(50);
        }
    }
    cipc_store(&s->comp_engine_frames, 256);
    {   // P2b: say what the project handed over (the plug-in logs the window's lines), and the choice to keep
        std::string one = cipc_load(&s->want_dev_set) ? s->want_dev : "(nothing handed over)";
        for (auto &ch : one) if (ch == '\n') ch = ';';
        std::string sn = cipc_load(&s->want_snap_set) ? s->want_snap : "(nothing handed over)";
        std::string tx = "Real grid: stub got " + one + "\nReal arc: none\nSnapshot: stub got " + std::to_string(sn.size()) + " bytes: " + sn.substr(0, 60) + "\n";
        if (const char *snp = std::getenv("STUB_SNAPSHOT")) cipc_text_put(&s->have_snap_seq, s->have_snap, CIPC_SNAP, snp);
        cipc_text_put(&s->comp_dev_text_seq, s->comp_dev_text, CIPC_DEVTEXT, tx.c_str());
        if (const char *choice = std::getenv("STUB_DEV_CHOICE")) cipc_text_put(&s->have_dev_seq, s->have_dev, CIPC_DEVTEXT, choice);
    }
    // P2o: this stand-in reads a Push port (STUB_PUSH_READER=1), and tells every change of the flag "may read the Push" (plug_push_pass) in STUB_PUSH_FILE: a line "inst=<number> pass=<0|1>"
    const bool pushReader = std::getenv("STUB_PUSH_READER") != nullptr;
    const char *pushFile = std::getenv("STUB_PUSH_FILE");
    uint64_t pushSeen = 2;
    if (pushReader) cipc_store(&s->comp_push_reader, 1);
    cipc_set_text(&c, "stub: ready");
    cipc_store(&s->comp_state, CIPC_ST_READY);
    if (const char *ef = std::getenv("STUB_EXIT42_FILE")) { // P2c: norns asks for a restart (exit code 42) for the first n runs
        int runs = 0;
        if (FILE *f = std::fopen(ef, "rb")) { if (std::fscanf(f, "%d", &runs) != 1) runs = 0; std::fclose(f); }
        if (FILE *f = std::fopen(ef, "wb")) { std::fprintf(f, "%d", runs + 1); std::fclose(f); }
        if (runs < std::atoi(envs("STUB_EXIT42_N", "0"))) {
            cipc_sleep_ms(300);
            return 42;
        }
    }
    cipc_set_engine_text(&c, "stub: the sound engine is starting");
    cipc_store(&s->comp_engine, CIPC_EN_STARTING);
    const std::string engineMode = envs("STUB_ENGINE", "up");
    const double engineMs = std::atof(envs("STUB_ENGINE_MS", "300"));
    bool engineDone = false;
    auto readyAt = std::chrono::steady_clock::now();

    // version 13: LIVE MAP
    if (const char *wr = std::getenv("STUB_LMAP_WANT_REPORT")) {
        if (FILE *f = std::fopen(wr, "wb")) {
            std::string t = s->want_lmap;
            for (char &ch : t) if (ch == '\n') ch = '|'; else if (ch == '\t') ch = '~';
            std::fprintf(f, "set=%llu cap=%llu text=%s\n", (unsigned long long)cipc_load(&s->want_lmap_set), (unsigned long long)cipc_load(&s->plug_lmap_cap), t.c_str());
            std::fclose(f);
        }
    }
    std::string lmMapText;
    bool lmMapDone = false;
    if (const char *mf = std::getenv("STUB_LMAP_MAP_FILE")) {
        if (FILE *f = std::fopen(mf, "rb")) { char b[4096]; size_t k; while ((k = std::fread(b, 1, sizeof b, f)) > 0) lmMapText.append(b, k); std::fclose(f); }
    }
    struct LmOut { long ms; unsigned slot; float v; bool done; };
    struct LmTouch { long ms; unsigned long long lo, hi; bool done; };
    std::vector<LmOut> lmOut;
    std::vector<LmTouch> lmTouch;
    if (const char *e = std::getenv("STUB_LMAP_OUT")) {
        std::string all = e;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t x = all.find(';', pos);
            if (x == std::string::npos) x = all.size();
            long ms = 0; unsigned sl = 0; float v = 0;
            if (std::sscanf(all.substr(pos, x - pos).c_str(), "%ld:%u:%f", &ms, &sl, &v) == 3) lmOut.push_back({ms, sl, v, false});
            pos = x + 1;
        }
    }
    if (const char *e = std::getenv("STUB_LMAP_TOUCH")) {
        std::string all = e;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t x = all.find(';', pos);
            if (x == std::string::npos) x = all.size();
            long ms = 0; unsigned long long lo = 0, hi = 0;
            if (std::sscanf(all.substr(pos, x - pos).c_str(), "%ld:%llx:%llx", &ms, &lo, &hi) == 3) lmTouch.push_back({ms, lo, hi, false});
            pos = x + 1;
        }
    }
    long panicTouchMs = -1; bool panicTouchDone = false;   // version 16: STUB_PANIC_TOUCH=<ms>: norns "fires the panic itself" (comp_panic_seq + 1) that many ms after the first block
    if (const char *e = std::getenv("STUB_PANIC_TOUCH")) panicTouchMs = std::atol(e);
    const char *lmInReport = std::getenv("STUB_LMAP_IN_REPORT"), *lmAckReport = std::getenv("STUB_LMAP_ACK_REPORT");
    uint64_t lmAckSeen = 0;

    static float L[CIPC_MAX_BLOCK], R[CIPC_MAX_BLOCK];
    static cipc_midi ev[256];
    // P2v: the scripted MIDI out
    struct OutMsg { long ms; uint8_t st, d1, d2; long dtUs; bool done; };
    std::vector<OutMsg> outScript;
    if (const char *sc = std::getenv("STUB_MIDI_OUT")) {
        std::string all = sc;
        size_t pos = 0;
        while (pos < all.size()) {
            size_t e = all.find(';', pos);
            if (e == std::string::npos) e = all.size();
            std::string one = all.substr(pos, e - pos);
            pos = e + 1;
            long ms = 0, dt = 0;
            unsigned st = 0, d1 = 0, d2 = 0;
            if (std::sscanf(one.c_str(), "%ld:%x:%u:%u:%ld", &ms, &st, &d1, &d2, &dt) >= 4) outScript.push_back({ms, (uint8_t)st, (uint8_t)d1, (uint8_t)d2, dt, false});
        }
    }
    const long burstN = std::atol(envs("STUB_MIDI_OUT_BURST", "0"));
    bool burstDone = false;
    auto tRun = std::chrono::steady_clock::time_point{};
    double phase = 0;
    uint64_t lastHb = cipc_load(&s->plug_heartbeat);
    auto lastHbAt = std::chrono::steady_clock::now();
    auto lastBeat = lastHbAt;
    uint64_t lastBeatTick = 0;
    double expectPpq = -1;
    unsigned long long blocks = 0;
    const char *inReport = std::getenv("STUB_IN_REPORT");
    unsigned long long inBlocks = 0, noIn = 0, inFrames = 0, inShort = 0;
    double inSumL = 0, inSumR = 0;
    static float inL[CIPC_MAX_BLOCK], inR[CIPC_MAX_BLOCK];
    for (;;) {
        cipc_desc d;
        int r = cipc_comp_next(&c, 50, &d, ev, 256);
        auto now = std::chrono::steady_clock::now();
        if (!engineDone && engineMode != "never" && std::chrono::duration<double, std::milli>(now - readyAt).count() >= engineMs) {
            engineDone = true;
            if (engineMode == "fail") {
                cipc_set_engine_text(&c, envs("STUB_ENGINE_TEXT", "stub: sclang printed nothing"));
                cipc_store(&s->comp_engine, CIPC_EN_FAILED);
            } else {
                cipc_set_engine_text(&c, "stub: the sound engine is up");
                cipc_store(&s->comp_engine_ms, (uint64_t)engineMs + 200);
                cipc_store(&s->comp_engine, CIPC_EN_UP);
            }
        }
        if (hangAfter && blocks >= hangAfter) { // stops answering: no heartbeat, no audio
            cipc_sleep_ms(50);
            if (cipc_load(&s->plug_stop)) return 0;
            continue;
        }
        if (now - lastBeat > std::chrono::milliseconds(100)) {
            cipc_add(&s->comp_heartbeat, 1);
            lastBeat = now;
            lastBeatTick++;
        }
        if (pushFile) {
            uint64_t pp = cipc_load(&s->plug_push_pass) ? 1 : 0;
            if (pp != pushSeen) {
                pushSeen = pp;
                // (one file per instance: two programs appending to one file overwrite each other on Windows)
                std::string fn = std::string(pushFile) + "." + std::to_string((unsigned)s->instance_no);
                if (FILE *pf = std::fopen(fn.c_str(), "ab")) { std::fprintf(pf, "inst=%u pass=%d\n", (unsigned)s->instance_no, (int)pp); std::fclose(pf); }
            }
        }
        uint64_t hb = cipc_load(&s->plug_heartbeat);
        if (hb != lastHb) {
            lastHb = hb;
            lastHbAt = now;
        } else if (now - lastHbAt > std::chrono::seconds(4)) {
            return 0; // the plug-in (the DAW) is gone: end, as the real program does
        }
        if (r < 0) {
            cipc_store(&s->comp_state, CIPC_ST_STOPPED);
            return 0;
        }
        if (r > 0 && tRun == std::chrono::steady_clock::time_point{}) tRun = now;
        { // version 13: LIVE MAP (the program's side: values from the host, a map, touches)
            cipc_lm_ev lv[64];
            uint32_t got;
            while ((got = cipc_lm_pop_in(&c, lv, 64)) > 0) {
                if (lmInReport) if (FILE *f = std::fopen(lmInReport, "ab")) { for (uint32_t i = 0; i < got; i++) std::fprintf(f, "%u %.4f\n", (unsigned)lv[i].slot, lv[i].value); std::fclose(f); }
            }
            if (lmAckReport) {
                const uint64_t ack = cipc_load(&s->plug_lm_ack);
                if (ack && ack != lmAckSeen) {
                    lmAckSeen = ack;
                    if (FILE *f = std::fopen(lmAckReport, "ab")) {
                        std::fprintf(f, "ack=%llu asked=%llu ok=%llu echo=%llu blocked=%llu\n", (unsigned long long)ack, (unsigned long long)cipc_load(&s->plug_lm_asked), (unsigned long long)cipc_load(&s->plug_lm_ok), (unsigned long long)cipc_load(&s->plug_lm_echo), (unsigned long long)cipc_load(&s->plug_lm_blocked));
                        std::fclose(f);
                    }
                }
            }
            if (tRun != std::chrono::steady_clock::time_point{}) {
                const double sinceRun = std::chrono::duration<double, std::milli>(now - tRun).count();
                if (!lmMapDone && !lmMapText.empty() && sinceRun >= 300) { lmMapDone = true; cipc_text_put(&s->have_lmap_seq, s->have_lmap, CIPC_LMAP, lmMapText.c_str()); }
                for (auto &o : lmOut) if (!o.done && sinceRun >= (double)o.ms) { o.done = true; cipc_lm_push_out(&c, o.slot, o.v); }
                if (!panicTouchDone && panicTouchMs >= 0 && sinceRun >= (double)panicTouchMs) { panicTouchDone = true; cipc_add(&s->comp_panic_seq, 1); }
                for (auto &t : lmTouch) if (!t.done && sinceRun >= (double)t.ms) { t.done = true; cipc_store(&s->lm_touch_mask[0], t.lo); cipc_store(&s->lm_touch_mask[1], t.hi); cipc_add(&s->lm_touch_seq, 1); }
            }
        }
        if (tRun != std::chrono::steady_clock::time_point{}) {
            const double since = std::chrono::duration<double, std::milli>(now - tRun).count();
            for (auto &m : outScript)
                if (!m.done && since >= (double)m.ms) {
                    m.done = true;
                    cipc_comp_push_out(&c, m.st, m.d1, m.d2, cipc_now_us() + (uint64_t)m.dtUs);
                }
            if (burstN > 0 && !burstDone) {
                burstDone = true;
                for (long i = 0; i < burstN; i++) cipc_comp_push_out(&c, (uint8_t)((i & 1) ? 0x80 : 0x90), (uint8_t)(24 + ((i >> 1) % 80)), (uint8_t)((i & 1) ? 0 : 100), cipc_now_us());
                if (const char *rf = std::getenv("STUB_MIDI_OUT_REPORT")) {
                    if (FILE *f = std::fopen(rf, "wb")) {
                        std::fprintf(f, "sent=%llu dropped=%llu\n", (unsigned long long)cipc_load(&s->comp_out_sent), (unsigned long long)cipc_load(&s->comp_out_dropped));
                        std::fclose(f);
                    }
                }
            }
        }
        if (r == 0) continue;
        cipc_store(&s->comp_state, CIPC_ST_RUNNING);
        unsigned n = d.frames > CIPC_MAX_BLOCK ? CIPC_MAX_BLOCK : d.frames;
        if (inReport) {
            if (d.flags & CIPC_F_INPUT) {
                const uint32_t got = cipc_comp_pop_input(&c, inL, inR, n);
                if (got < n) inShort++;
                for (unsigned i = 0; i < n; i++) { inSumL += inL[i]; inSumR += inR[i]; }
                inFrames += n;
                inBlocks++;
            } else {
                noIn++;
            }
            if (FILE *f = std::fopen(inReport, "wb")) {
                std::fprintf(f, "inblocks=%llu noin=%llu frames=%llu sumL=%.4f sumR=%.4f short=%llu\n", inBlocks, noIn, inFrames, inSumL, inSumR, inShort);
                std::fclose(f);
            }
        } else if (d.flags & CIPC_F_INPUT) {
            cipc_comp_pop_input(&c, inL, inR, n); // (taken and thrown away, as the real companion takes it)
        }
        const double inc = 2.0 * M_PI * hz / rate;
        for (unsigned i = 0; i < n; i++) {
            L[i] = (float)(0.5 * std::sin(phase));
            R[i] = (float)(0.25 * std::sin(phase * 2.0));
            phase += inc;
        }
        if (phase > 2 * M_PI) phase = std::fmod(phase, 2 * M_PI);
        if (cipc_load(&s->plug_voice_cap)) { // version 11 (the SINGLE plug-in): the six voices, each its own tone: voice v = (150 + 110 v) Hz at amplitude 0.10 + 0.05 v (the test host finds a voice by its pitch and level)
            static double vph[CIPC_VOICES];
            static float vb[CIPC_VOICES][CIPC_MAX_BLOCK];
            const float *vp[CIPC_VOICES];
            for (int v = 0; v < CIPC_VOICES; v++) {
                const double vinc = 2.0 * M_PI * (150.0 + 110.0 * v) / rate;
                for (unsigned i = 0; i < n; i++) { vb[v][i] = (float)((0.10 + 0.05 * v) * std::sin(vph[v])); vph[v] += vinc; }
                if (vph[v] > 2 * M_PI) vph[v] = std::fmod(vph[v], 2 * M_PI);
                vp[v] = vb[v];
            }
            const uint64_t mask = cipc_load(&s->plug_voice_mask);
            cipc_store(&s->comp_voice_mode, 1);   // as if norns were on "separate": the window shows what the plug-in reads back
            cipc_store(&s->comp_voice_out, mask);
            if (const char *vr = std::getenv("STUB_VOICE_REPORT")) {
                if (FILE *f = std::fopen(vr, "wb")) { std::fprintf(f, "mask=%llu\n", (unsigned long long)mask); std::fclose(f); }
            }
            cipc_comp_push_audio_v(&c, L, R, vp, n);
        } else {
            cipc_comp_push_audio(&c, L, R, n);
        }
        s->obs_tempo = d.tempo;
        s->obs_ppq = d.ppq;
        cipc_store(&s->obs_flags, d.flags);
        if ((d.flags & CIPC_F_JUMP)) cipc_add(&s->obs_jumps, 1);
        (void)expectPpq;
        for (uint32_t i = 0; i < d.midi_count; i++) {
            cipc_store(&s->obs_last_midi, (uint64_t)ev[i].status | ((uint64_t)ev[i].d1 << 8) | ((uint64_t)ev[i].d2 << 16));
            cipc_add(&s->comp_midi_in, 1);
        }
        cipc_add(&s->comp_blocks, 1);
        blocks++;
        if (crashAfter && blocks >= crashAfter) {
            cipc_set_text(&c, crashThisRun ? "stub: crashing on purpose (first run)" : "stub: crashing on purpose");
            return 3;
        }
    }
}
