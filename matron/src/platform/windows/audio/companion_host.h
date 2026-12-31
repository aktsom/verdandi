/*
 * companion_host.h (plugin stage P1): what the plug-in hands to a norns that runs as the companion (norns-companion.exe, build flag VERDANDI_COMPANION).
 * The plug-in's host blocks arrive through named shared memory (plugin/ipc/companion_ipc.h) in the pump thread of audio_backend_pump.c, which runs crone's callback once per host block
 * (it takes the place of the sound card's callback; norns never opens a card in this build). Everything the host also says (tempo, beat position, play state, MIDI) is kept here for the
 * clock source (clock_host.cc) and the MIDI hand-over (midi_win.cc). Nothing in this file is compiled into the standalone build.
 */
#ifndef VERDANDI_COMPANION_HOST_H
#define VERDANDI_COMPANION_HOST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VCOMP_F_PLAYING 1u
#define VCOMP_F_LOOPING 2u
#define VCOMP_F_JUMP 4u /* the host moved the play position (locate, loop) since the last block */
#define VCOMP_F_TEMPO 8u
#define VCOMP_F_POS 16u
#define VCOMP_F_RECORDING 32u

typedef struct {
    double tempo;          /* BPM, 0 = not known */
    double ppq;            /* quarter notes at the START of the last block */
    uint32_t flags;        /* VCOMP_F_* */
    uint64_t host_time_us; /* the plug-in's clock when the block started (the same clock as cipc_now_us) */
    uint32_t frames;       /* the size of that block */
    uint32_t rate;
    uint64_t blocks;       /* host blocks seen since the start */
    uint64_t block_no;     /* the plug-in's own counter of the last block (gaps = blocks the plug-in dropped) */
} vcomp_host_state;

/* the companion's settings from its command line (--companion <shm> --rate .. --max-block .. --instance .. --id .. --plugin-pid ..). returns 0 = ok */
int vcomp_parse_args(int argc, char **argv);
int vcomp_is_companion(void);
const char *vcomp_shm_name(void);
unsigned vcomp_rate(void);
unsigned vcomp_instance(void);
unsigned vcomp_id(void); /* P2c: the instance id (the plug-in saves it in the project; the settings folder is named by it) */
/* P2c: the project's snapshot of the settings (NULL when the plug-in handed none over), and the one this instance makes now (for the plug-in to keep in the project) */
const char *vcomp_snap_wanted(void);
void vcomp_snap_put(const char *text);
/* version 13 (LIVE MAP, the SINGLE plug-in): cap = this plug-in has it; wanted = the project's map text (NULL when the plug-in handed none); put = norns' map text, for the plug-in to keep in the project;
 * value = a mapped parameter changed in norns (slot 0..127, 0..1); poll = the values the host changed (up to max, returns how many); touch = ask the plug-in to touch these slots (bit n of lo = slot n+1, bit n of hi = slot n+65),
 * returns the request's number; touch_state = the plug-in's answer: the number of the last finished request, and the last pass (asked, answered OK, edit came back, blocked: 1 Live is recording, 2 no host handler) */
int vcomp_lmap_cap(void);
const char *vcomp_lmap_wanted(void);
void vcomp_lmap_put(const char *text);
int vcomp_lmap_value(unsigned slot, float value);
unsigned vcomp_lmap_poll(unsigned *slots, float *values, unsigned max);
unsigned long long vcomp_lmap_touch(unsigned long long lo, unsigned long long hi);
void vcomp_lmap_touch_state(unsigned long long *ack, unsigned long long *asked, unsigned long long *ok, unsigned long long *echo, unsigned long long *blocked);
unsigned vcomp_port_base(void); /* 0 = the usual fixed ports */

/* status the supervisor in the plug-in shows */
void vcomp_set_state(int state);               /* CIPC_ST_* */
void vcomp_set_text(const char *text);
void vcomp_panic_touch(void);              /* version 16: norns fired the panic itself: the plug-in touches its host parameter "MIDI panic" (so that Live lists it in Configure) */
uint64_t vcomp_panic_seq(void);             /* version 15: the plug-in's host parameter "MIDI panic": a counter (+1 per press) */
uint64_t vcomp_show_seq(void);              /* P2h: the plug-in's button "Show or hide the norns window": a counter */
void vcomp_set_window_hidden(int hidden);   /* P2h: 1 while the norns window is hidden (the plug-in's window shows it) */
void vcomp_set_engine_frames(unsigned frames);
/* the sound engine (SuperCollider), as the plug-in shows it: state is CIPC_EN_*; text is why (failed) or what (starting / up); ms is the time since the companion started (up) */
void vcomp_set_engine(int state, const char *text, unsigned ms);
int vcomp_get_engine(void);

/* P2b: real grids and arcs. wanted: the project's record of this instance's devices (1 = the plug-in handed one over; an empty record is "v1"). set_choice: the choice now, for the plug-in to save in the project.
 * set_status: the lines for the plug-in window. set_stop_hook: called once when the plug-in tells the companion to end, before the process ends */
int vcomp_dev_wanted(char *buf, size_t n);
void vcomp_dev_set_choice(const char *text);
void vcomp_dev_set_status(const char *text);
void vcomp_set_stop_hook(void (*fn)(void));

/* P2o: the "active instance" for the Push (plugin/src/push_active.h). push_pass: 1 = this instance may read the Push's own MIDI port (it is the active instance, or no instance is yet; also 1 when there is no plug-in).
 * push_readers: the number of Push ports this instance has open for reading (the plug-in only lets an instance with one take part). push_counts: what the gates of those ports dropped / gave to norns after a handover. */
int vcomp_push_pass(void);
void vcomp_push_readers(int delta);
void vcomp_push_counts(unsigned long long dropped, unsigned long long replayed);

/* the latest host facts (thread safe: a seqlock inside) */
void vcomp_get_host_state(vcomp_host_state *out);

/* MIDI from the host: the pump calls this (in its own thread) for every event of a block before it runs the audio. status byte + two data bytes (a controller, a note, pitch bend 14 bit in d1,d2,
 * program change, channel pressure); `len` is 1..3 */
typedef void (*vcomp_midi_fn)(const uint8_t *bytes, int len, void *user);
void vcomp_set_midi_callback(vcomp_midi_fn fn, void *user);

/* P2i: inside the midi callback only: microseconds the pump asks to wait before the message reaches norns (0 = at once). Controllers get the time they have inside the host's block timeline, so norns sees the real
 * spacing of an encoder's messages and not the burst the host's block makes of them. VERDANDI_HOST_CC_PACE_US=0 switches it off */
double vcomp_midi_event_delay_us(void);

/* P2v: MIDI out of the plug-in. vcomp_host_midi_out takes the bytes a script sent to the device "Verdandi host" (any number of channel messages, running status allowed) and queues them for the plug-in; real-time messages
 * (clock and the like) and system exclusive are not sent. Returns the bytes taken, or -1 (no plug-in memory, or the device is switched off). vcomp_host_midi_flush lets go of every note that is on and every sustain
 * pedal that is down (returns the number of messages made); vcomp_host_out_gate(1) does it and then ignores sends (the device is switched off), vcomp_host_out_gate(0) lets them through again. */
int vcomp_host_midi_out(const uint8_t *data, size_t n);
unsigned vcomp_host_midi_flush(void);
unsigned vcomp_handover(char *range, size_t n, int *sidechain_live); /* S3: the pump's hand-over chunk in frames (0 = not known), the delay range as text ("5-11 ms": the same function as the plug-in's window, cipc_handover_range_text), and 1 while the last block carried Sidechain input */
unsigned vcomp_host_block_frames(void); /* P2y: the host's last block size in frames, 0 = none yet */
void vcomp_host_out_gate(int off);
int vcomp_host_out_is_off(void);
void vcomp_host_out_counts(uint64_t *ignored_rt, uint64_t *ignored_other);

/* the same, but a callback is only removed if it is still the one `user` set (a device that is opened again sets the new one first and the old one's close must not take it away) */
void vcomp_clear_midi_callback(void *user);

/* MIDI clock made from the host's tempo and transport (vcomp_clockgen.h): kind is VCG_TICK / START / CONTINUE / STOP / SPP; spp is the song position (SPP only); time_us is the moment the event belongs to
 * on the plug-in's clock (cipc_now_us: QueryPerformanceCounter in microseconds) */
typedef void (*vcomp_clock_fn)(int kind, unsigned spp, uint64_t time_us, void *user);
void vcomp_set_clock_callback(vcomp_clock_fn fn, void *user);
void vcomp_clear_clock_callback(void *user);
uint64_t vcomp_now_us(void); /* that clock, now */

/* what the pump did with the host's MIDI and clock (the companion logs it every 10 s) */
typedef struct {
    uint64_t note_on, note_off, pressure, ctrl, other; /* host MIDI events by kind */
    uint64_t delivered, nodev;                          /* handed to the device / found no device */
    uint64_t ticks, starts, continues, stops, spps, resyncs, clock_nodev;
    int midi_cb, clock_cb;                              /* a device takes them now */
} vcomp_midi_stats;
void vcomp_get_midi_stats(vcomp_midi_stats *out);

/* called by the pump for every host block, before the audio runs (the clock source uses it) */
typedef void (*vcomp_block_fn)(const vcomp_host_state *hs, void *user);
void vcomp_set_block_callback(vcomp_block_fn fn, void *user);
/* what the pump calls when the plug-in stops it or is gone (the companion's own exit) */
void vcomp_set_exit(int (*fn)(int));

/* the pump runs in the card's place: the callback is the one crone runs (vaud_callback) */
struct vaud_backend_s;

#ifdef __cplusplus
}
#endif
#endif
