// p2z_clock_phase_sim (phase P2z, measurement and analysis only): where does norns' beat clock stand against the host's timeline, and where does a note that a script makes "on the beat" land in Live?
// This runs the REAL code of the clock path on Linux: vcomp_clockgen.c (the host's tempo and position made into MIDI clock), clock_midi.cc (norns' MIDI clock source) and clock_host.cc (the direct source
// VERDANDI_COMPANION_CLOCK=host), with a fake system clock. What it assumes (and prints): the host calls the plug-in every n frames without jitter, the companion handles a block dp after the plug-in
// pushed it, the script thread notices a beat after `poll` and its note is sent out after `out`. The plug-in's placement of a note in the NEXT block (midiOutOffset, plugin/src/midi_out.h) is the
// real formula. It does not model Live. usage: p2z_clock_phase_sim [dp_ms poll_ms out_ms]; exit code 1 when an expectation of phase-p2z.md does not hold.
#include <clock.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <algorithm>

#include "clocks/clock_host.h"
#include "clocks/clock_midi.h"
extern "C" {
#include "platform/windows/audio/vcomp_clockgen.h"
}

static double fake_now;
static int c_starts, c_conts, c_stops;
extern "C" {
void clock_reference_init(clock_reference_t *r) { pthread_mutex_init(&r->lock, NULL); r->beat = 0; r->beat_duration = 0.5; r->last_beat_time = fake_now; }
double clock_get_system_time() { return fake_now; }
double clock_get_reference_beat(clock_reference_t *r) { return r->beat + (fake_now - r->last_beat_time) / r->beat_duration; } // as clock.cc
double clock_get_reference_tempo(clock_reference_t *r) { return 60.0 / r->beat_duration; }
void clock_update_source_reference(clock_reference_t *r, double beat, double bd) { r->beat = beat; r->beat_duration = bd; r->last_beat_time = fake_now; } // as clock.cc: the time is NOW
void clock_start_from_source(clock_source_t) { c_starts++; }
void clock_continue_from_source(clock_source_t) { c_conts++; }
void clock_stop_from_source(clock_source_t) { c_stops++; }
void clock_reschedule_sync_events_from_source(clock_source_t) {}
}

static const double RATE = 48000.0;
static double TEMPO = 70.0; // P2Z_TEMPO in the environment changes it (the checks of the 70 BPM run only hold for 70)
static double dp = 0.4e-3, poll = 1.0e-3, out_d = 1.0e-3; // assumptions, see phase-p2z.md
static int fails, spurious;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct Result { std::vector<double> err_ms, live_ms; };

// source 0 = "midi" (the default of the plug-in), 1 = "host" (VERDANDI_COMPANION_CLOCK=host). run = which start after the first one is measured (0 = the first start after boot)
static Result simulate(int n, int source, int run) {
    Result res;
    c_starts = c_conts = c_stops = 0;
    fake_now = 100.0;
    clock_midi_init();
    clock_host_init();
    vcg_t g;
    vcg_init(&g);
    const double blk = n / RATE;
    const double qn_per_s = TEMPO / 60.0;
    double t0 = 100.0; // wall time of block 0
    int k = 0;
    for (int r = 0; r <= run; r++) {
        // 1 s stopped (blocks that say "not playing"), then 4 s playing from ppq 0
        for (int i = 0; i < (int)(1.0 / blk); i++, k++) {
            double W = t0 + k * blk;
            fake_now = W + dp;
            vcg_event ev[64];
            int ne = vcg_block(&g, TEMPO, 0, 0, n, (uint32_t)RATE, ev, 64);
            for (int e = 0; e < ne; e++) if (ev[e].kind == VCG_STOP) clock_midi_handle_message_at(0xfc, fake_now);
            if (source == 1) clock_host_feed(TEMPO, 0, 0);
        }
        const int k0 = k;
        const double Wplay0 = t0 + k0 * blk;      // the wall time at which the timeline's position 0 is played (block k0, frame 0)
        const int nblocks = (int)(4.0 / blk);
        // the simulation of the beat clock: between two blocks the clock is read every 20 us
        for (int i = 0; i < nblocks; i++, k++) {
            const double W = t0 + k * blk, A = W + dp;
            const double ppq = (k - k0) * blk * qn_per_s;
            fake_now = A;
            vcg_event ev[64];
            int ne = vcg_block(&g, TEMPO, ppq, 1u | 16u, n, (uint32_t)RATE, ev, 64);
            for (int e = 0; e < ne; e++) {
                const double stamped = W + ev[e].frame / RATE;
                switch (ev[e].kind) {
                case VCG_TICK: clock_midi_handle_message_at(0xf8, stamped); break;
                case VCG_START: clock_midi_handle_message_at(0xfa, stamped); break;
                case VCG_CONTINUE: clock_midi_handle_message_at(0xfb, stamped); break;
                case VCG_STOP: clock_midi_handle_message_at(0xfc, stamped); break;
                case VCG_SPP: clock_midi_handle_song_position(ev[e].spp); break;
                }
            }
            if (source == 1) clock_host_feed(TEMPO, ppq, 1u | 16u);
            if (r != run) continue;
            // the targets: every sixteenth note whose time falls into the 20 us steps of this block's wall interval [A, A + blk)
            static double prev_beat; static bool have_prev;
            if (i == 0) have_prev = false; // a new run: the beat of the end of the run before is not the previous beat
            double next_target;
            for (double t = A; t < A + blk; t += 20e-6) {
                fake_now = t;
                double b = source == 0 ? clock_midi_get_beat() : clock_host_get_beat();
                if (have_prev && i > 0) {
                    // a target is crossed when floor(beat*4) goes up
                    double a = floor(prev_beat * 4.0 + 1e-9), c = floor(b * 4.0 + 1e-9);
                    if (c > a && c >= 8) { // from the third beat on: the clock has settled
                        next_target = c / 4.0;
                        const double true_t = Wplay0 + next_target / qn_per_s;
                        if (fabs(t - true_t) > 1.0) { spurious++; continue; } // the clock still ran on its OLD beat before the first ticks of the new run were counted: a sync event could fire in that window (counted, not measured)
                        const double fire = t + 0.5 * poll + out_d; // the poll finds it after poll/2 on average; the script's note is sent after out
                        res.err_ms.push_back((t - true_t) * 1e3);
                        // the plug-in puts an event made at wall time `fire` into the block after the one that holds it, at the same distance from the block's start (midiOutOffset)
                        const int j = (int)floor((fire - t0) / blk + 1e-12);
                        const double Wj = t0 + j * blk;
                        const double pos = (Wj - t0 + blk - (Wplay0 - t0)) + (fire - Wj); // the timeline position (s) of the event in Live: block j+1 starts at j+1, event at offset fire - Wj
                        res.live_ms.push_back((pos - next_target / qn_per_s) * 1e3);
                    }
                }
                prev_beat = b; have_prev = true;
            }
            have_prev = true;
        }
        // stop
        {
            double W = t0 + k * blk;
            fake_now = W + dp;
            vcg_event ev[64];
            int ne = vcg_block(&g, TEMPO, 0, 0, n, (uint32_t)RATE, ev, 64);
            for (int e = 0; e < ne; e++) if (ev[e].kind == VCG_STOP) clock_midi_handle_message_at(0xfc, fake_now);
            if (source == 1) clock_host_feed(TEMPO, 0, 0);
            k++;
        }
    }
    return res;
}

static void show(const char *what, const std::vector<double> &v) {
    if (v.empty()) { printf("  %-46s no values\n", what); return; }
    double mn = *std::min_element(v.begin(), v.end()), mx = *std::max_element(v.begin(), v.end()), s = 0;
    for (double x : v) s += x;
    printf("  %-46s n=%3d  min %7.2f  max %7.2f  average %7.2f  spread %6.2f ms\n", what, (int)v.size(), mn, mx, s / v.size(), mx - mn);
}
static double mean(const std::vector<double> &v) { double s = 0; for (double x : v) s += x; return v.empty() ? 0 : s / v.size(); }
static double spread(const std::vector<double> &v) { return v.empty() ? 0 : *std::max_element(v.begin(), v.end()) - *std::min_element(v.begin(), v.end()); }

int main(int argc, char **argv) {
    if (getenv("P2Z_TEMPO")) TEMPO = atof(getenv("P2Z_TEMPO"));
    const bool counting = getenv("P2Z_COUNT") && getenv("P2Z_COUNT")[0] == '1'; // options A and B: the first tick of a run is counted (the companion's setting)
    clock_midi_set_count_first_tick(counting);
    printf("%s\n", counting ? "FIRST TICK COUNTED (options A and B, the plug-in's norns)" : "first tick of a run NOT counted (the code of every other build, and of the plug-in before A+B)");
    if (argc >= 4) { dp = atof(argv[1]) * 1e-3; poll = atof(argv[2]) * 1e-3; out_d = atof(argv[3]) * 1e-3; }
    printf("clock phase simulation: %.0f BPM, %.0f Hz, the companion handles a block %.2f ms after the plug-in pushed it (assumption), the script thread polls every %.2f ms, the note leaves %.2f ms after (assumption)\n", TEMPO, RATE, dp * 1e3, poll * 1e3, out_d * 1e3);
    printf("'clock error' = when norns' beat clock reaches a sixteenth note, minus when the host plays it (positive = norns is late). 'in Live' = where the note lands in Live's timeline, minus the sixteenth (positive = late)\n");
    const int sizes[3] = {128, 512, 1024};
    for (int s = 0; s < 3; s++) {
        const int n = sizes[s];
        printf("\nbuffer %d frames (%.2f ms):\n", n, n / RATE * 1e3);
        Result m1 = simulate(n, 0, 0), m2 = simulate(n, 0, 1), h = simulate(n, 1, 1);
        show("midi clock source, first start after boot: clock error", m1.err_ms);
        show("midi clock source, second start: clock error", m2.err_ms);
        show("midi clock source, second start: in Live", m2.live_ms);
        show("host source (VERDANDI_COMPANION_CLOCK=host): clock error", h.err_ms);
        show("host source: in Live", h.live_ms);
        const double blkms = n / RATE * 1e3, tick_ms = 60000.0 / TEMPO / 24.0;
        // the expectations written in phase-p2z.md
        CHECK(!m2.err_ms.empty() && !h.err_ms.empty(), "values for %d", n);
        CHECK(fabs(mean(h.err_ms) - dp * 1e3 - blkms * 0.0) < 0.25 + 0.0 * blkms, "host source: the clock is late by about the handling delay (%.2f ms), not by a tick (got %.2f)", dp * 1e3, mean(h.err_ms));
        CHECK(spread(h.err_ms) < 0.1 + 2.0 * poll * 1e3, "host source: a steady clock (spread %.2f ms)", spread(h.err_ms));
        CHECK(fabs(mean(h.live_ms) - (blkms + dp * 1e3 + 0.5 * poll * 1e3 + out_d * 1e3)) < 0.6, "host source: in Live = one block + handling + poll + out (%.2f vs %.2f)", mean(h.live_ms), blkms + dp * 1e3 + 0.5 * poll * 1e3 + out_d * 1e3);
        // the midi source: norns' beat clock is late by roughly one tick (35.7 ms at 70 BPM) because clock_midi.cc leaves the first tick of a run uncounted (dt after a stop is long); how the rest depends on the block size is NOT explained by this test
        if (counting) {
            CHECK(fabs(mean(m2.err_ms) - mean(m1.err_ms)) < 1.0, "counting: first and second start agree (%.2f, %.2f)", mean(m1.err_ms), mean(m2.err_ms));
            CHECK(mean(m2.err_ms) < 0.3 * tick_ms + dp * 1e3 + 1.0 && mean(m2.err_ms) > -blkms - 1.0, "counting: no tick lost, the clock is within about a block of the host (%.2f ms, tick %.2f ms)", mean(m2.err_ms), tick_ms);
            continue;
        }
        CHECK(mean(m2.err_ms) > 0.3 * tick_ms && mean(m2.err_ms) < 1.05 * tick_ms, "midi source: late by up to about one tick (%.2f ms, tick %.2f ms)", mean(m2.err_ms), tick_ms);
        CHECK(mean(m2.err_ms) - mean(h.err_ms) > 0.25 * tick_ms, "midi source is later than the host source by more than a quarter tick (%.2f ms)", mean(m2.err_ms) - mean(h.err_ms));
    }
    if (fails) { printf("\n%d failed\n", fails); return 1; }
    printf("\nsync targets that fired from the OLD free-running beat before the new run was counted (all runs, all buffers): %d\n", spurious);
    printf("clock phase simulation: expectations hold\n");
    return 0;
}
