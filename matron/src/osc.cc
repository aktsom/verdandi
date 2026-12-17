/*
 * osc.c
 *
 * user OSC device, send/receive arbitrary OSC within lua scripts
 *
 */

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dns_sd.h>
#include <lo/lo.h>

#include "args.h"
#include "events.h"
#include "oracle.h"
#include "osc.h"

#define OSC_CRONE_HOST "127.0.0.1"
#define OSC_CRONE_PORT "57120"
static lo_address crone_addr;

static lo_server_thread st;
static DNSServiceRef dnssd_ref;

static int osc_receive(const char *path, const char *types, lo_arg **argv, int argc, lo_message msg, void *user_data);
static void lo_error_handler(int num, const char *m, const char *path);

void osc_init(void) {
    // receive
    st = lo_server_thread_new(args_remote_port(), lo_error_handler);
    lo_server_thread_add_method(st, NULL, NULL, osc_receive, NULL);
    lo_server_thread_start(st);

    DNSServiceRegister(&dnssd_ref, 0, 0, "norns", "_osc._udp", NULL, NULL, htons(lo_server_thread_get_port(st)), 0,
                       NULL, NULL, NULL);

    // (sclang's port: 57120, or what the plug-in companion's start-up set in VERDANDI_PORT_SC)
    const char *sc_port = getenv("VERDANDI_PORT_SC");
    crone_addr = lo_address_new(OSC_CRONE_HOST, sc_port && *sc_port ? sc_port : OSC_CRONE_PORT);
}

void osc_deinit(void) {
    DNSServiceRefDeallocate(dnssd_ref);
    lo_server_thread_free(st);
    lo_address_free(crone_addr);
}

// plugin fix round P2a-fix: scripts and mods send to sclang at the port every norns has: osc.send({"localhost", 57120}, "/nb_plyprc/trig", ...). The plug-in companion lives beside a standalone and beside other companions, so its
// own sclang listens elsewhere (VERDANDI_PORT_SC, see D-P1-5) and such a message would go to nothing (or to a standalone's sclang). In the companion a message to 57120 on this computer goes to this instance's sclang,
// as it does on a norns; VERDANDI_OSC_REMAP=0 switches that off. Without VERDANDI_PORT_SC (the standalone, every other build) nothing here does anything. What a script sends to sclang is logged (norns.log) so that
// "no sound" can be traced to a hop: the first five messages of every path, then every 200th.
static int osc_companion = -1;      // -1: not looked yet
static int osc_remap_on;
static const char *osc_sc_port;
struct osc_seen { char path[64]; unsigned long n; };
static osc_seen osc_paths[48];
static int osc_npaths;
static unsigned long osc_total, osc_remapped, osc_missed;

static void osc_companion_init(void) {
    osc_sc_port = getenv("VERDANDI_PORT_SC");
    osc_companion = osc_sc_port && *osc_sc_port ? 1 : 0;
    const char *r = getenv("VERDANDI_OSC_REMAP");
    osc_remap_on = osc_companion && !(r && !strcmp(r, "0"));
    if (osc_companion) fprintf(stderr, "osc: this is a plug-in companion: a script's OSC to port 57120 on this computer %s (sclang of this instance: port %s)\n", osc_remap_on ? "goes to this instance's sclang" : "is NOT redirected (VERDANDI_OSC_REMAP=0)", osc_sc_port);
}

static void osc_args_text(lo_message msg, char *out, size_t n) {
    out[0] = 0;
    const char *types = lo_message_get_types(msg);
    lo_arg **argv = lo_message_get_argv(msg);
    int argc = lo_message_get_argc(msg);
    size_t used = 0;
    for (int i = 0; i < argc && i < 4 && used + 40 < n; i++) {
        int w = 0;
        switch (types[i]) {
        case 'f': w = snprintf(out + used, n - used, "%s%g", i ? ", " : "", (double)argv[i]->f); break;
        case 'i': w = snprintf(out + used, n - used, "%s%d", i ? ", " : "", (int)argv[i]->i); break;
        case 'd': w = snprintf(out + used, n - used, "%s%g", i ? ", " : "", argv[i]->d); break;
        case 's': w = snprintf(out + used, n - used, "%s\"%.20s\"", i ? ", " : "", &argv[i]->s); break;
        default: w = snprintf(out + used, n - used, "%s?", i ? ", " : ""); break;
        }
        if (w > 0) used += (size_t)w;
    }
    if (argc > 4 && used + 8 < n) snprintf(out + used, n - used, ", ...");
}

static int osc_is_local(const char *host) {
    return host && (!strcmp(host, "localhost") || !strcmp(host, "127.0.0.1") || !strcmp(host, "::1") || !strcmp(host, "0.0.0.0"));
}

void osc_send(const char *host, const char *port, const char *path, lo_message msg) {
    if (osc_companion < 0) osc_companion_init();
    if (osc_companion && port && osc_is_local(host) && !strcmp(port, OSC_CRONE_PORT)) {
        osc_total++;
        osc_seen *e = NULL;
        for (int i = 0; i < osc_npaths; i++) if (!strcmp(osc_paths[i].path, path)) e = &osc_paths[i];
        if (!e && osc_npaths < (int)(sizeof osc_paths / sizeof osc_paths[0])) {
            e = &osc_paths[osc_npaths++];
            snprintf(e->path, sizeof e->path, "%s", path);
            e->n = 0;
        }
        unsigned long n = e ? ++e->n : 0;
        if (osc_remap_on) osc_remapped++; else osc_missed++;
        if (e && (n <= 5 || n % 200 == 0)) {
            char a[200];
            osc_args_text(msg, a, sizeof a);
            fprintf(stderr, "osc: a script sent %s (%s) to %s:%s, #%lu of this path: %s\n", path, a, host, port, n,
                    osc_remap_on ? "sent to this instance's sclang" : "NOT redirected: nothing of this instance listens there");
            fflush(stderr);
        }
        if (osc_remap_on) port = osc_sc_port;
    }
    lo_address address = lo_address_new(host, port);
    if (!address) {
        fprintf(stderr, "failed to create lo_address\n");
        return;
    }
    lo_send_message(address, path, msg);
    lo_address_free(address);
}

void osc_send_crone(const char *path, lo_message msg) {
    lo_send_message(crone_addr, path, msg);
}

int osc_receive(const char *path, const char *types, lo_arg **argv, int argc, lo_message msg, void *user_data) {
    (void)types;
    (void)argv;
    (void)argc;
    (void)user_data;

    union event_data *ev = event_data_new(EVENT_OSC);

    ev->osc_event.path = strdup(path != NULL ? path : "");
    ev->osc_event.msg = lo_message_clone(msg);

    lo_address source = lo_message_get_source(msg);
    const char *host = lo_address_get_hostname(source);
    const char *port = lo_address_get_port(source);

    ev->osc_event.from_host = strdup(host != NULL ? host : "");
    ev->osc_event.from_port = strdup(port != NULL ? port : "");

    event_post(ev);

    return 0;
}

void lo_error_handler(int num, const char *m, const char *path) {
    fprintf(stderr, "liblo error %d in path %s: %s\n", num, path, m);
}
