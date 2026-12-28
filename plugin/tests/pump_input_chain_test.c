/*
 * pump_input_chain_test.c (S3): the norns side from the plug-in's blocks to norns' audio input meter, with the REAL verdandi_audio_boot() of the companion (audio_win.c with VERDANDI_COMPANION), the real
 * audio_device.c and the pump. Checks that the input is switched on by itself (no MIC button), that it is silent while no block carries Sidechain input (the meter stays at the floor, no noise), that the
 * meter moves when blocks carry audio, and that it falls back when the track is removed. Linux only; no hardware, no norns.
 */
#define _GNU_SOURCE 1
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

extern void vcomp_set_exit(int (*fn)(int));
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void feed(cipc_t *host, unsigned blocks, int with_input, float amp, uint64_t *done) {
    static float tone_l[512], tone_r[512], tl[512], tr[512];
    for (unsigned i = 0; i < 512; i++) { tone_l[i] = amp * sinf(0.05f * (float)i); tone_r[i] = -amp * sinf(0.05f * (float)i); }
    for (unsigned b = 0; b < blocks; b++) {
        cipc_desc d;
        memset(&d, 0, sizeof d);
        d.frames = 512; d.flags = CIPC_F_PLAYING; d.tempo = 120; d.host_time_us = cipc_now_us();
        cipc_add(&host->sh->plug_heartbeat, 1);
        cipc_plugin_push_block_in(host, &d, NULL, 0, with_input ? tone_l : NULL, with_input ? tone_r : NULL, with_input ? 512 : 0);
        (*done)++;
        for (int w = 0; w < 4000 && cipc_load(&host->sh->comp_blocks) < *done; w++) usleep(500);
        cipc_plugin_pop_audio(host, tl, tr, 512);
    }
}

int main(void) {
    char name[64];
    snprintf(name, sizeof name, "vc-inchain-%d", (int)getpid());
    setenv("HOME", "/tmp", 1);
    cipc_t host;
    CHECK(cipc_host_create(&host, name, 1, 0x1234u, 48000, 1024, 512) == 0, "create shared memory");
    char *argv[] = {"norns-companion", "--companion", name, "--rate", "48000", "--instance", "1", "--id", "1234", "--port-base", "20148", NULL};
    vcomp_parse_args(11, argv);
    vcomp_set_exit(NULL);
    CHECK(verdandi_audio_boot() == 0, "verdandi_audio_boot of the companion");
    const vaud_state *s = vaud_get_state();
    CHECK(s->mode == VAUD_MODE_DEVICE, "the pump is the 'card' (mode %d)", (int)s->mode);
    CHECK(s->input == VAUD_IN_MIC, "the input is ON by itself (no MIC button): input %d", (int)s->input);
    uint64_t done = 0;
    feed(&host, 40, 0, 0.f, &done);
    CHECK(s->in_peak_db <= -100.0, "nothing chosen: the input meter is at the floor (%.1f dB), no noise", s->in_peak_db);
    feed(&host, 60, 1, 0.5f, &done);
    CHECK(s->in_peak_db > -12.0 && s->in_peak_db < -3.0, "a track on the Sidechain: the input meter moves (%.1f dB, a 0.5 tone is -6 dB)", s->in_peak_db);
    CHECK(cipc_load(&host.sh->comp_in_live) == 1, "the AUDIO page's state says the Sidechain is in use");
    /* the real start-up order: norns' Lua asks for the input OFF once it is up (menu.lua check_mic) and the MIC button / SYS are asked for: the plug-in keeps the Sidechain input on */
    CHECK(verdandi_audio_input(0, 0) == 0, "the start-up OFF request is answered");
    CHECK(s->input == VAUD_IN_MIC, "after the start-up OFF request the input is still ON: input %d", (int)s->input);
    CHECK(verdandi_audio_input(0, 1) == 0 && s->input == VAUD_IN_MIC, "a SYS request does not take the input away either: input %d", (int)s->input);
    feed(&host, 60, 1, 0.5f, &done);
    CHECK(s->in_peak_db > -12.0 && s->in_peak_db < -3.0, "after the OFF request a track on the Sidechain still moves the meter (%.1f dB)", s->in_peak_db);
    feed(&host, 250, 0, 0.f, &done);
    CHECK(s->in_peak_db < -30.0, "track removed: the input meter falls back (%.1f dB)", s->in_peak_db);
    CHECK(cipc_load(&host.sh->comp_in_live) == 0, "and the state says silent");
    cipc_store(&host.sh->plug_stop, 1);
    usleep(300000);
    verdandi_audio_shutdown();
    printf(fails ? "pump_input_chain_test: %d FAILED\n" : "pump_input_chain_test: all passed\n", fails);
    return fails ? 1 : 0;
}
