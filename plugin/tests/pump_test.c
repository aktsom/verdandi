/*
 * pump_test.c (plugin stage P1): the norns side of the companion, on Linux, without norns. The plug-in's side of the protocol (plugin/ipc/companion_ipc.h) drives the real
 * audio_backend_pump.c: host blocks of changing sizes, MIDI, tempo and transport go in; crone's callback is a counter that makes a ramp, so every frame that comes back through the FIFO
 * can be checked. Run by the plugin workflow, not by linux/tests/run_all.sh (the standalone's tests stay as they are).
 */
#define _GNU_SOURCE 1
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio_device.h"
#include "companion_host.h"
#include "companion_ipc.h"

extern const vaud_backend vaud_backend_pump;
extern void vcomp_set_exit(int (*fn)(int));

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static unsigned long long counter; /* the "engine": a ramp, counted in frames */
static unsigned cb_calls, cb_sizes_bad;
static unsigned period_seen;
static void engine_cb(const float *in, float *out, unsigned frames, void *user) {
    (void)in; (void)user;
    cb_calls++;
    if (period_seen && frames != period_seen) cb_sizes_bad++;
    period_seen = frames;
    for (unsigned i = 0; i < frames; i++, counter++) {
        out[2 * i] = (float)(counter % 100000);
        out[2 * i + 1] = -(float)(counter % 100000);
    }
}

static int midi_n;
static uint8_t midi_b[16][3];
static int midi_len[16];
static void on_midi(const uint8_t *b, int len, void *u) {
    (void)u;
    if (midi_n < 16) {
        memcpy(midi_b[midi_n], b, 3);
        midi_len[midi_n] = len;
    }
    midi_n++;
}
static int clk_start, clk_spp, clk_tick, clk_bad;
static void on_clock(int kind, unsigned spp, uint64_t t, void *u) {
    (void)u; (void)spp;
    if (!t) clk_bad++;
    if (kind == 2) clk_start++;
    else if (kind == 5) clk_spp++;
    else if (kind == 1) clk_tick++;
}
static volatile int exited = -1;
static int on_exit_fn(int code) { exited = code; return 0; }

int main(void) {
    char name[64];
    snprintf(name, sizeof name, "vc-pumptest-%d", (int)getpid());
    cipc_t host;
    CHECK(cipc_host_create(&host, name, 3, 0xabcd1234u, 48000, 1024, 512) == 0, "create shared memory");
    char *argv[] = {"norns-companion", "--companion", name, "--rate", "48000", "--instance", "3", "--id", "abcd1234", "--port-base", "20048", NULL};
    vcomp_parse_args(11, argv);
    CHECK(vcomp_is_companion(), "is companion");
    CHECK(vcomp_rate() == 48000 && vcomp_instance() == 3 && vcomp_port_base() == 20048, "args: rate %u instance %u base %u", vcomp_rate(), vcomp_instance(), vcomp_port_base());

    vaud_device dev[2];
    CHECK(vaud_backend_pump.list(dev, 2) == 1 && !strcmp(dev[0].uid, "pump:host"), "one device, the pump");
    vaud_open_req rq;
    memset(&rq, 0, sizeof rq);
    snprintf(rq.out_uid, sizeof rq.out_uid, "pump:host");
    rq.rate = 48000;
    rq.frames = 256;
    vaud_opened res;
    char err[200] = "";
    CHECK(vaud_backend_pump.open(&rq, engine_cb, NULL, &res, err, sizeof err) == VAUD_OK, "open: %s", err);
    CHECK(res.frames == 256 && res.rate == 48000, "opened %u at %u", res.frames, res.rate);
    vcomp_set_midi_callback(on_midi, NULL);
    vcomp_set_clock_callback(on_clock, NULL);
    vcomp_set_exit(on_exit_fn);
    CHECK(vaud_backend_pump.start(err, sizeof err) == 0, "start: %s", err);

    /* host blocks of changing sizes; the plug-in keeps its heartbeat going */
    static const unsigned sizes[] = {64, 512, 63, 1000, 256, 37, 2048, 128, 480};
    unsigned long long sent = 0, got = 0, next_expect = 0;
    static float L[8192], R[8192];
    cipc_midi ev[2];
    memset(ev, 0, sizeof ev);
    for (int round = 0; round < 90; round++) {
        unsigned n = sizes[round % 9];
        cipc_desc d;
        memset(&d, 0, sizeof d);
        d.frames = n;
        d.flags = CIPC_F_PLAYING | CIPC_F_TEMPO | CIPC_F_POS | (round == 50 ? CIPC_F_JUMP : 0);
        d.tempo = 100.0 + round;
        d.ppq = 4.0 * round;
        d.block_no = (uint64_t)round;
        d.host_time_us = cipc_now_us();
        uint32_t nev = 0;
        if (round == 5) {
            ev[0].status = 0x92; ev[0].d1 = 61; ev[0].d2 = 100; ev[0].offset = 10;
            ev[1].status = 0xC1; ev[1].d1 = 7; ev[1].d2 = 0; ev[1].offset = 20;
            nev = 2;
        }
        cipc_add(&host.sh->plug_heartbeat, 1);
        CHECK(cipc_plugin_push_block(&host, &d, ev, nev) == 0, "push block %d", round);
        sent += n;
        /* the pump answers: wait for the audio, then take it */
        for (int w = 0; w < 2000 && cipc_load(&host.sh->comp_blocks) < (uint64_t)round + 1; w++) usleep(500);
        uint32_t lv = cipc_plugin_fifo_level(&host);
        CHECK(lv >= n, "block %d (%u frames): the pump gave %u", round, n, lv);
        if (lv < n) break;
        uint32_t k = cipc_plugin_pop_audio(&host, L, R, n);
        CHECK(k == n, "popped %u of %u", k, n);
        for (unsigned i = 0; i < n; i++, next_expect++, got++) {
            /* the FIFO starts with the plug-in's prime (512 frames of silence): the latency */
            float want = next_expect < 512 ? 0.f : (float)((next_expect - 512) % 100000);
            if (L[i] != want || R[i] != -want) {
                CHECK(0, "frame %llu: got %g/%g want %g", next_expect, L[i], R[i], want);
                goto done;
            }
        }
    }
done:
    CHECK(got == sent, "all %llu frames came back in order (%llu)", sent, got);
    CHECK(cb_sizes_bad == 0 && period_seen == 256, "crone always runs in engine blocks of 256 (last %u, off %u)", period_seen, cb_sizes_bad);
    CHECK(midi_n == 2 && midi_b[0][0] == 0x92 && midi_b[0][1] == 61 && midi_b[0][2] == 100 && midi_len[0] == 3, "note on reaches the MIDI callback (%d events)", midi_n);
    CHECK(midi_b[1][0] == 0xC1 && midi_b[1][1] == 7 && midi_len[1] == 2, "program change has two bytes");
    vcomp_host_state hs;
    vcomp_get_host_state(&hs);
    CHECK(hs.blocks == 90 && fabs(hs.tempo - 189.0) < 1e-9 && fabs(hs.ppq - 356.0) < 1e-9 && (hs.flags & VCOMP_F_PLAYING), "host state: blocks %llu tempo %g ppq %g", (unsigned long long)hs.blocks, hs.tempo, hs.ppq);
    CHECK(cipc_load(&host.sh->obs_jumps) == 1, "the jump was seen once");
    CHECK(cipc_load(&host.sh->comp_midi_in) == 2, "MIDI counted");
    CHECK(cipc_load(&host.sh->comp_engine_frames) == 512, "engine delay reported: %llu", (unsigned long long)cipc_load(&host.sh->comp_engine_frames));
    CHECK(cipc_load(&host.sh->comp_blocks) == 90, "blocks counted");
    CHECK(clk_start >= 1 && clk_spp >= 1 && clk_bad == 0, "the host transport reached the clock callback: start %d, song positions %d, ticks %d, no event without a time (%d)", clk_start, clk_spp, clk_tick, clk_bad);
    vcomp_midi_stats ms;
    vcomp_get_midi_stats(&ms);
    CHECK(ms.note_on == 1 && ms.delivered == 2 && ms.nodev == 0 && ms.midi_cb && ms.clock_cb, "midi counters: on %llu delivered %llu nodev %llu", (unsigned long long)ms.note_on, (unsigned long long)ms.delivered, (unsigned long long)ms.nodev);
    vcomp_clear_midi_callback((void *)1); /* another owner: the callback stays */
    vcomp_get_midi_stats(&ms);
    CHECK(ms.midi_cb == 1, "a callback is only cleared by its own owner");
    vcomp_clear_midi_callback(NULL);
    vcomp_get_midi_stats(&ms);
    CHECK(ms.midi_cb == 0, "cleared by its owner");

    /* stop: the pump ends, calls the exit function, says stopped */
    cipc_store(&host.sh->plug_stop, 1);
    for (int i = 0; i < 200 && exited < 0; i++) usleep(10000);
    CHECK(exited == 0, "exit function called on stop (%d)", exited);
    CHECK(cipc_load(&host.sh->comp_state) == CIPC_ST_STOPPED, "state stopped");
    vaud_backend_pump.close();
    printf(fails ? "pump_test: %d FAILED\n" : "pump_test: all passed\n", fails);
    return fails ? 1 : 0;
}
