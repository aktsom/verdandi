/*
 * pump_voice_test.c (version 11, voice outputs of the SINGLE plug-in): the norns side from softcut's voice tap to the plug-in's FIFO, with the REAL pump (audio_backend_pump.c), the real card path
 * (audio_device.c, jack_null.c) and the real verdandi_audio_boot(). A JACK client stands in for crone: in every block it writes the main pair and fills g_vtap the way SoftcutClient::voiceTap does
 * (the real SoftcutClient is tested separately: crone_voice_test.cc). Checks: voice v arrives on the plug-in's side in step with the main pair, sample by sample, for host blocks that are not
 * a multiple of the engine chunk (the carry); the mask of voice outputs in use reaches crone (g_vtap.inuse); what crone says is taken out of the main mix is visible to the plug-in (comp_voice_out);
 * the mode and pre/post reach the shared memory; and a plug-in WITHOUT voice outputs (the two older ones: plug_voice_cap 0) gets exactly the old path (no voice data, g_vtap untouched). Linux only.
 */
#define _GNU_SOURCE 1
#include <jack/jack.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio_device.h"
#include "audio_win.h"
#include "companion_host.h"
#include "companion_ipc.h"
#include "../../crone/src/voice_tap.h"

extern void vcomp_set_exit(int (*fn)(int));
void vcomp_voice_set(int mode, int post);
int vcomp_voice_status(unsigned *inuse, unsigned *taken, int *mode);
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static jack_port_t *po1, *po2;
static volatile unsigned long long ctr; /* frames the stand-in crone has made */
static volatile unsigned seen_inuse, seen_active;
static volatile unsigned writes_tap = 1;
static volatile unsigned take_mask = 0x05;

static int process(jack_nframes_t n, void *arg) {
    (void)arg;
    float *l = jack_port_get_buffer(po1, n), *r = jack_port_get_buffer(po2, n);
    seen_inuse = g_vtap.inuse;
    seen_active = (unsigned)g_vtap.active;
    for (jack_nframes_t i = 0; i < n; i++) { l[i] = (float)(((ctr + i) % 100000) * 1e-5); r[i] = -l[i]; }
    if (g_vtap.active && writes_tap && n <= VTAP_MAX) {
        for (int v = 0; v < VTAP_VOICES; v++)
            for (jack_nframes_t i = 0; i < n; i++) g_vtap.buf[v][i] = (float)(((ctr + i) % 100000) * 1e-5) + 0.1f * (float)(v + 1) - 0.0f;
        g_vtap.taken = take_mask;
        g_vtap.frames = n;
    }
    ctr += n;
    return 0;
}

static int bad_alignment, compared;
/* the host side: one block of `n` frames; pops main and voices and compares them */
static void host_block(cipc_t *host, unsigned n, uint64_t *done, int check_voices) {
    static float L[CIPC_MAX_BLOCK], R[CIPC_MAX_BLOCK], V[CIPC_VOICES][CIPC_MAX_BLOCK];
    float *vp[CIPC_VOICES];
    for (int v = 0; v < CIPC_VOICES; v++) vp[v] = V[v];
    cipc_desc d;
    memset(&d, 0, sizeof d);
    d.frames = n; d.flags = CIPC_F_PLAYING; d.tempo = 120; d.host_time_us = cipc_now_us();
    cipc_add(&host->sh->plug_heartbeat, 1);
    cipc_plugin_push_block_in(host, &d, NULL, 0, NULL, NULL, 0);
    (*done)++;
    for (int w = 0; w < 4000 && cipc_load(&host->sh->comp_blocks) < *done; w++) usleep(500);
    uint32_t got = cipc_plugin_pop_audio_v(host, L, R, vp, n);
    if (!check_voices || got < n) return;
    for (unsigned i = 0; i < n; i++) {
        if (L[i] == 0.f && R[i] == 0.f && V[0][i] == 0.f) continue; /* (the first chunk is silence in front) */
        for (int v = 0; v < VTAP_VOICES; v++) {
            compared++;
            if (fabsf(V[v][i] - (L[i] + 0.1f * (float)(v + 1))) > 1e-5f) bad_alignment++;
        }
    }
}

int main(void) {
    char name[64];
    snprintf(name, sizeof name, "vc-voice-%d", (int)getpid());
    setenv("HOME", "/tmp", 1);
    cipc_t host;
    CHECK(cipc_host_create(&host, name, 1, 0x1234u, 48000, 1024, 512) == 0, "create shared memory");
    cipc_store(&host.sh->plug_voice_cap, 1);
    cipc_store(&host.sh->plug_voice_mask, 0x2D); /* voices 1, 3, 4, 6 in use */
    char *argv[] = {"norns-companion", "--companion", name, "--rate", "48000", "--instance", "1", "--id", "1234", "--port-base", "20248", NULL};
    vcomp_parse_args(11, argv);
    vcomp_set_exit(NULL);
    CHECK(verdandi_audio_boot() == 0, "verdandi_audio_boot of the companion");
    unsigned inuse = 0, taken = 0;
    int mode = -1;
    CHECK(vcomp_voice_status(&inuse, &taken, &mode) == 1, "the companion knows the plug-in has voice outputs (plug_voice_cap) before Lua loads");

    jack_client_t *cl = jack_client_open("fakecrone", JackNullOption, NULL);
    CHECK(cl != NULL, "stand-in client");
    po1 = jack_port_register(cl, "out_1", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    po2 = jack_port_register(cl, "out_2", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
    jack_set_process_callback(cl, process, NULL);
    jack_activate(cl);
    CHECK(jack_connect(cl, "fakecrone:out_1", "system:playback_1") == 0 && jack_connect(cl, "fakecrone:out_2", "system:playback_2") == 0, "connected to the card's outputs");

    uint64_t done = 0;
    for (int i = 0; i < 12; i++) host_block(&host, 512, &done, 0); /* settle */
    bad_alignment = compared = 0;
    for (int i = 0; i < 80; i++) host_block(&host, 512, &done, 1);
    CHECK(compared > 200000 && bad_alignment == 0, "voices arrive in step with the main pair: %d of %d samples out of step (host block 512)", bad_alignment, compared);
    bad_alignment = compared = 0;
    for (int i = 0; i < 80; i++) host_block(&host, 300, &done, 1); /* not a multiple of the engine chunk: the carry is exercised */
    CHECK(compared > 100000 && bad_alignment == 0, "... also for host blocks of 300 frames: %d of %d samples out of step", bad_alignment, compared);
    bad_alignment = compared = 0;
    for (int i = 0; i < 60; i++) host_block(&host, 97, &done, 1);
    CHECK(compared > 20000 && bad_alignment == 0, "... and 97 frames: %d of %d samples out of step", bad_alignment, compared);
    CHECK(seen_inuse == 0x2D && seen_active == 1, "crone sees the plug-in's mask of outputs in use (0x%x) and that voice outputs exist (%u)", seen_inuse, seen_active);
    CHECK(cipc_load(&host.sh->comp_voice_out) == 0x05, "the plug-in is told which voices are out of the main mix (0x%llx)", (unsigned long long)cipc_load(&host.sh->comp_voice_out));
    vcomp_voice_set(1, 1); /* separate, post */
    CHECK(g_vtap.mode == 1 && g_vtap.post == 1 && cipc_load(&host.sh->comp_voice_mode) == 1 && cipc_load(&host.sh->comp_voice_post) == 1, "mode and post reach crone and the shared memory");
    vcomp_voice_set(2, 0); /* main + out, pre */
    CHECK(g_vtap.mode == 2 && g_vtap.post == 0 && cipc_load(&host.sh->comp_voice_mode) == 2 && cipc_load(&host.sh->comp_voice_post) == 0, "main + out, pre: the same");
    vcomp_voice_set(7, 1);
    CHECK(g_vtap.mode == 0, "a mode out of range means main mix");
    /* a plug-in without voice outputs (the two older ones): no voice data, crone's tap is switched off, the main pair is as before */
    cipc_store(&host.sh->plug_voice_cap, 0);
    for (int i = 0; i < 20; i++) host_block(&host, 512, &done, 0);
    CHECK(seen_active == 0, "plug_voice_cap 0: crone is told the tap is off (active %u)", seen_active);
    {
        float L[512], R[512], V[CIPC_VOICES][512];
        float *vp[CIPC_VOICES];
        for (int v = 0; v < CIPC_VOICES; v++) { vp[v] = V[v]; for (int i = 0; i < 512; i++) V[v][i] = 7.f; }
        cipc_desc d;
        memset(&d, 0, sizeof d);
        d.frames = 512; d.flags = CIPC_F_PLAYING; d.tempo = 120; d.host_time_us = cipc_now_us();
        cipc_plugin_push_block_in(&host, &d, NULL, 0, NULL, NULL, 0);
        done++;
        for (int w = 0; w < 4000 && cipc_load(&host.sh->comp_blocks) < done; w++) usleep(500);
        float peak = 0;
        for (int i = 0; i < 4096; i++) host.sh->vfifo[0][i] = 0.f; /* (nothing is written there any more: it would stay as we leave it) */
        cipc_plugin_pop_audio_v(&host, L, R, vp, 512);
        for (int i = 0; i < 512; i++) peak = fmaxf(peak, fabsf(L[i]));
        CHECK(peak > 0.f, "the main pair still arrives without voice outputs (peak %.4f)", peak);
        int clean = 1;
        for (int i = 0; i < 512; i++) if (V[0][i] > 1e-6f || V[0][i] < -1e-6f) clean = 0;
        CHECK(clean, "and the voice FIFO is not written (it holds what it held)");
    }
    cipc_store(&host.sh->plug_stop, 1);
    usleep(300000);
    verdandi_audio_shutdown();
    printf(fails ? "pump_voice_test: %d FAILED\n" : "pump_voice_test: all passed\n", fails);
    return fails ? 1 : 0;
}
