/***
 * weaver
 * c->lua and lua->c interface
 * @module system
 */

// standard
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// linux / posix
#include <glob.h>
#ifdef NORNS_LINUX_DESKTOP
#include "platform/common/extfolders.h"
#include <string>
#endif
#ifdef NORNS_WINDOWS
#include <algorithm>
#include <string>
#include <vector>
#if defined(VERDANDI_COMPANION) && defined(_WIN32)
#include <windows.h> // P2e: the plug-in's shared-folder helpers (companion_claim, companion_replace, companion_running)
#endif
#endif
#include <pthread.h>
#include <sys/time.h>
#include <unistd.h>

// lua
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>

// norns
#include "clock.h"
#include "clocks/clock_crow.h"
#include "clocks/clock_internal.h"
#include "clocks/clock_link.h"
#include "clocks/clock_scheduler.h"
#include "device.h"
#include "device_crow.h"
#include "device_hid.h"
#include "device_list.h"
#include "device_midi.h"
#include "device_monome.h"
#include "device_serial.h"
#include "event_custom.h"
#include "events.h"
#include "hello.h"
#include "i2c.h"
#include "jack_client.h"
#include "lua_eval.h"
#include "lua_shell.h"
#include "metro.h"
#include "oracle.h"
#include "osc.h"
#include "platform.h"
#include "screen.h"
#include "screen_events.h"
#include "screen_results.h"
#include "snd_file.h"
#include "system_cmd.h"
#include "time_since.h"
#include "weaver.h"

#include "platform/common/desktop_platform.h"
#ifdef NORNS_SDL_BRIDGE
#include "platform/macos/open_url.h"
#include "platform/macos/sdl_bridge.h"
#ifdef NORNS_LINUX_DESKTOP
#include "platform/common/vgrid_features.h" // VGRID_SWITCH (M50)
#ifdef VGRID_SHARE
static int _share_set(lua_State *l);
static int _share_status(lua_State *l);
static int _share_real_set(lua_State *l);
static int _share_real_list(lua_State *l);
static int _fake_grid(lua_State *l);
static int _fake_grid_key(lua_State *l);
static int _fake_grid_plug(lua_State *l);
static int _fake_grid_leds(lua_State *l);
#endif
#include "crone_main.h"
#include "platform/linux/aseq_out.h"
#include "platform/linux/input_route.h"
#include "platform/linux/jack_midi_in.h"
#include "platform/linux/mi_foreign_note.h"
#include "platform/linux/plugin_arch_note.h"
#include "platform/linux/serialosc_check.h"
#include "platform/macos/app_audio.h"
#endif
#endif

extern "C" {
#if HAVE_LUA_CJSON
int luaopen_cjson(lua_State *l);
#endif
};

// registered lua functions require the LVM state as a parameter.
// but often we don't need it.
// use pragma instead of casting to void as a workaround.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"

//------
//---- global lua state!
static lua_State *lvm;

void w_run_code(const char *code) {
    l_dostring(lvm, code, "w_run_code");
    fflush(stdout);
}

void w_handle_exec_code_line(char *line) {
    l_handle_line(lvm, line);
}

//-------------
//--- declare lua->c glue

// NB these static functions are prefixed  with '_'
// to avoid shadowing similar-named extern functions in other modules (like
// screen)
// and also to distinguish from extern 'w_' functions.

// grid
static int _grid_set_led(lua_State *l);
static int _grid_all_led(lua_State *l);
static int _grid_rows(lua_State *l);
static int _grid_cols(lua_State *l);
static int _grid_set_rotation(lua_State *l);
static int _grid_tilt_enable(lua_State *l);
static int _grid_tilt_disable(lua_State *l);

static int _arc_set_led(lua_State *l);
static int _arc_all_led(lua_State *l);
static int _monome_refresh(lua_State *l);
static int _monome_intensity(lua_State *l);

// screen
static int _screen_update(lua_State *l);
static int _screen_save(lua_State *l);
static int _screen_restore(lua_State *l);
static int _screen_font_face(lua_State *l);
static int _screen_font_size(lua_State *l);
static int _screen_aa(lua_State *l);
static int _screen_gamma(lua_State *l);
static int _screen_brightness(lua_State *l);
static int _screen_contrast(lua_State *l);
static int _screen_invert(lua_State *l);
static int _screen_level(lua_State *l);
static int _screen_line_width(lua_State *l);
static int _screen_line_cap(lua_State *l);
static int _screen_line_join(lua_State *l);
static int _screen_miter_limit(lua_State *l);
static int _screen_move(lua_State *l);
static int _screen_line(lua_State *l);
static int _screen_move_rel(lua_State *l);
static int _screen_line_rel(lua_State *l);
static int _screen_curve(lua_State *l);
static int _screen_curve_rel(lua_State *l);
static int _screen_arc(lua_State *l);
static int _screen_rect(lua_State *l);
static int _screen_stroke(lua_State *l);
static int _screen_fill(lua_State *l);
static int _screen_text(lua_State *l);
static int _screen_text_right(lua_State *l);
static int _screen_text_center(lua_State *l);
static int _screen_text_extents(lua_State *l);
static int _screen_text_trim(lua_State *l);
static int _screen_clear(lua_State *l);
static int _screen_close(lua_State *l);
static int _screen_export_png(lua_State *l);
static int _screen_export_screenshot(lua_State *l);
static int _screen_display_png(lua_State *l);
static int _screen_peek(lua_State *l);
static int _screen_poke(lua_State *l);
static int _screen_rotate(lua_State *l);
static int _screen_translate(lua_State *l);
static int _screen_set_operator(lua_State *l);

// image
typedef struct {
    screen_surface_t *surface;
    screen_context_t *context;
    const screen_context_t *previous_context;
    char *name;
} _image_t;

#define WEAVER_NUM_IMAGE_METHODS 7
#define WEAVER_NUM_IMAGE_FUNCTIONS 4

static const char *_image_class_name = "norns.image";

static int _image_new(lua_State *l, screen_surface_t *surface, const char *name);
static _image_t *_image_check(lua_State *l, int arg);
static int _image_context_focus(lua_State *l);
static int _image_context_defocus(lua_State *l);
static int _image_free(lua_State *l);
static int _image_equals(lua_State *l);
static int _image_tostring(lua_State *l);
static int _image_extents(lua_State *l);
static int _image_name(lua_State *l);
static int _screen_load_png(lua_State *l);
static int _screen_create_image(lua_State *l);
static int _screen_current_point(lua_State *l);
static int _screen_display_image(lua_State *l);
static int _screen_display_image_region(lua_State *l);

// i2c
static int _gain_hp(lua_State *l);
static int _adc_rev(lua_State *l);

// osc
static int _osc_send(lua_State *l);
#ifdef VERDANDI_COMPANION
static int _companion_note(lua_State *l);
static int _midi_panic(lua_State *l);
static int _companion_midi_log(lua_State *l);
static int _companion_claim(lua_State *l);
static int _companion_claim_tape(lua_State *l);
static int _companion_mkdir(lua_State *l);
static int _companion_replace(lua_State *l);
static int _companion_running(lua_State *l);
static int _companion_status(lua_State *l);
static int _companion_dev_wanted(lua_State *l);
static int _companion_dev_choice(lua_State *l);
static int _companion_snapshot_put(lua_State *l);
static int _host_midi_ports(lua_State *l);
static int _host_midi_allow(lua_State *l);
static int _host_midi_flush(lua_State *l);
static int _companion_audio_host(lua_State *l);
static int _companion_handover(lua_State *l);
static int _companion_voice_outputs(lua_State *l);
static int _companion_voice_status(lua_State *l);
static int _companion_lmap_cap(lua_State *l);
static int _companion_lmap_wanted(lua_State *l);
static int _companion_lmap_put(lua_State *l);
static int _companion_lmap_value(lua_State *l);
static int _companion_lmap_poll(lua_State *l);
static int _companion_lmap_touch(lua_State *l);
static int _companion_lmap_touch_state(lua_State *l);
static int _window_pin_get(lua_State *l);
static int _companion_dev_slots(lua_State *l);
static int _companion_dev_candidates(lua_State *l);
static int _companion_dev_note(lua_State *l);
static int _companion_dev_status(lua_State *l);
#endif
static int _osc_send_crone(lua_State *l);

// midi
static int _midi_send(lua_State *l);
static int _midi_clock_receive(lua_State *l);

// crow
static int _crow_send(lua_State *l);

// serial
static int _serial_send(lua_State *l);

// crone
/// engines
static int _request_engine_report(lua_State *l);
static int _load_engine(lua_State *l);
static int _free_engine(lua_State *l);
/// commands
static int _send_command(lua_State *l);
static int _start_poll(lua_State *l);
static int _stop_poll(lua_State *l);
static int _set_poll_time(lua_State *l);
static int _request_poll_value(lua_State *l);

// timing
static int _metro_start(lua_State *l);
static int _metro_stop(lua_State *l);
static int _metro_set_time(lua_State *l);
// get the current system time
static int _get_time(lua_State *l);
// usleep!
static int _micro_sleep(lua_State *l);

// audio context control
static int _set_level_dac(lua_State *l);
static int _set_level_adc(lua_State *l);
static int _set_level_ext(lua_State *l);
static int _set_level_tape(lua_State *l);
static int _set_level_monitor(lua_State *l);
static int _set_monitor_mix_mono(lua_State *l);
static int _set_monitor_mix_stereo(lua_State *l);

static int _set_audio_pitch_on(lua_State *l);
static int _set_audio_pitch_off(lua_State *l);

static int _poll_start_vu(lua_State *l);
static int _poll_stop_vu(lua_State *l);
static int _poll_start_cut_phase(lua_State *l);
static int _poll_stop_cut_phase(lua_State *l);
static int _poll_start_tape(lua_State *l);
static int _poll_stop_tape(lua_State *l);

// tape control
static int _tape_rec_open(lua_State *l);
static int _tape_rec_start(lua_State *l);
static int _tape_rec_pause(lua_State *l);
static int _tape_rec_stop(lua_State *l);
static int _tape_play_open(lua_State *l);
static int _tape_play_start(lua_State *l);
static int _tape_play_pause(lua_State *l);
static int _tape_play_stop(lua_State *l);
static int _tape_play_loop(lua_State *l);
static int _tape_pause(lua_State *l);
static int _tape_resume(lua_State *l);
static int _tape_loop(lua_State *l);

// cut
static int _set_level_adc_cut(lua_State *l);
static int _set_level_ext_cut(lua_State *l);
static int _set_level_tape_cut(lua_State *l);
static int _set_level_cut_rev(lua_State *l);
static int _set_level_cut_master(lua_State *l);
static int _set_level_cut(lua_State *l);
static int _set_level_cut_cut(lua_State *l);
static int _set_pan_cut(lua_State *l);
static int _cut_enable(lua_State *l);
static int _cut_buffer_clear(lua_State *l);
static int _cut_buffer_clear_channel(lua_State *l);
static int _cut_buffer_clear_region(lua_State *l);
static int _cut_buffer_clear_region_channel(lua_State *l);
static int _cut_buffer_copy_mono(lua_State *l);
static int _cut_buffer_copy_stereo(lua_State *l);
static int _cut_buffer_read_mono(lua_State *l);
static int _cut_buffer_read_stereo(lua_State *l);
static int _cut_buffer_write_mono(lua_State *l);
static int _cut_buffer_write_stereo(lua_State *l);
static int _cut_buffer_render(lua_State *l);
static int _cut_query_position(lua_State *l);
static int _cut_reset(lua_State *l);
static int _set_cut_param(lua_State *l);
static int _set_cut_param_ii(lua_State *l);
static int _set_cut_param_iif(lua_State *l);
static int _set_level_input_cut(lua_State *l);

// rev effects controls
static int _set_rev_on(lua_State *l);
static int _set_rev_off(lua_State *l);
static int _set_level_monitor_rev(lua_State *l);
static int _set_level_ext_rev(lua_State *l);
static int _set_level_tape_rev(lua_State *l);
static int _set_level_rev_dac(lua_State *l);
static int _set_rev_param(lua_State *l);

// comp effects controls
static int _set_comp_on(lua_State *l);
static int _set_comp_off(lua_State *l);
static int _set_comp_mix(lua_State *l);
static int _set_comp_param(lua_State *l);

// start audio (sync with sclang startup)
static int _start_audio(lua_State *l);
// restart audio (recompile sclang)
static int _restart_audio(lua_State *l);

// soundfile inspection
static int _sound_file_inspect(lua_State *l);

// util
/// run command in child process asynchronously (with callback)
static int _system_cmd(lua_State *l);
/// launch a named system action detached in a transient systemd unit
static int _system_action(lua_State *l);
static int _system_glob(lua_State *l);
#ifdef NORNS_WINDOWS
static int _listdir(lua_State *l);
static int _path_is_dir(lua_State *l);
#endif
#ifdef NORNS_LINUX_DESKTOP
static int _ext_list(lua_State *l);
static int _ext_add(lua_State *l);
static int _ext_remove(lua_State *l);
static int _ext_pick(lua_State *l);
static int _ext_sync(lua_State *l);
static int _ext_legacy_list(lua_State *l);
static int _ext_legacy_remove(lua_State *l);
static int _ext_test_drop(lua_State *l);
#ifdef VGRID_SWITCH
#ifdef VGRID_SWITCH
static int _grid_peer(lua_State *l);
#endif
static int _test_fake_grid(lua_State *l);
static int _test_fake_grid_key(lua_State *l);
static int _test_fake_grid_leds(lua_State *l);
static int _test_vgrid_leds(lua_State *l);
#endif
#endif
#ifdef NORNS_WINDOWS
static int _audio_devices(lua_State *l);
static int _audio_info(lua_State *l);
static int _audio_measure(lua_State *l);
static int _audio_apply(lua_State *l);
static int _audio_selftest_start(lua_State *l);
static int _audio_selftest(lua_State *l);
static int _mic_input(lua_State *l);
static int _app_input(lua_State *l);
static int _audio_input(lua_State *l);
static int _midi_status(lua_State *l);
static int _midi_is_off(lua_State *l);
static int _midi_set_off(lua_State *l);
static int _midi_port_off(lua_State *l);
static int _midi_port_out_only(lua_State *l);
static int _midi_port_named(lua_State *l);
static int _midi_set_off_label(lua_State *l);
static int _stage(lua_State *l);
static int _grid_status(lua_State *l);
static int _serialosc_status(lua_State *l);
static int _serialosc_stop(lua_State *l);
static int _midi_route_test(lua_State *l);
static int _link_info(lua_State *l);
#endif
/// run command in child process, blocking (replaces `os.execute`)
static int _execute(lua_State *l);

// clock
static int _clock_schedule_sleep(lua_State *l);
static int _clock_schedule_sync(lua_State *l);
static int _clock_cancel(lua_State *l);
static int _clock_internal_set_tempo(lua_State *l);
static int _clock_internal_start(lua_State *l);
static int _clock_internal_stop(lua_State *l);
static int _clock_crow_in_div(lua_State *l);
#if HAVE_ABLETON_LINK
static int _clock_link_set_tempo(lua_State *l);
static int _clock_link_set_quantum(lua_State *l);
static int _clock_link_set_transport_stop(lua_State *l);
static int _clock_link_set_transport_start(lua_State *l);
static int _clock_link_set_start_stop_sync(lua_State *l);
static int _clock_link_get_number_of_peers(lua_State *l);
#endif
static int _clock_set_source(lua_State *l);
static int _clock_get_time_beats(lua_State *l);
static int _clock_get_tempo(lua_State *l);

// audio performance
static int _audio_get_cpu_load(lua_State *l);
static int _audio_get_xrun_count(lua_State *l);

static int _audio_get_input_ports(lua_State *l);
static int _audio_get_output_ports(lua_State *l);
static int _audio_get_port_connections(lua_State *l);
static int _audio_connect(lua_State *l);
static int _audio_disconnect(lua_State *l);

// time-since measurement
static int _cpu_time_start_timer(lua_State *l);
static int _cpu_time_get_delta(lua_State *l);
static int _wall_time_start_timer(lua_State *l);
static int _wall_time_get_delta(lua_State *l);

// platform detection (CM3 vs PI3 vs OTHER)
static int _platform(lua_State *l);
static int _platform_factory(lua_State *l);
static int _platform_shield(lua_State *l);
#ifdef NORNS_SDL_BRIDGE
static int _show_control(lua_State *l);
static int _open_url(lua_State *l);
static int _grid_window(lua_State *l);
static int _app_input(lua_State *l);
static int _monitor_out(lua_State *l);
#ifdef NORNS_LINUX_DESKTOP
static int _audio_status(lua_State *l);
static int _ui_look(lua_State *l);
static int _ui_file_dialog(lua_State *l);
static int _box_look(lua_State *l);
static int _clipboard_set(lua_State *l);
static int _clipboard_request(lua_State *l);
static int _toast(lua_State *l);
static int _midimap_arm(lua_State *l);
static int _arc_turn(lua_State *l);
#ifdef NORNS_LINUX_DESKTOP
static int _pin_report(lua_State *l);
static int _window_test(lua_State *l);
#endif
#ifdef NORNS_WINDOWS
static int _arc_test(lua_State *l);
#ifdef NORNS_WINDOWS
static int _grid_test(lua_State *l);
#endif
static int _fake_grid_stall(lua_State *l);
static int _test_quit(lua_State *l);
#endif
static int _arc_keys_config(lua_State *l);
static int _arc_drag_config(lua_State *l);
static int _arc_trail_config(lua_State *l);
static int _arc_trail_stop(lua_State *l);
static int _arc_key(lua_State *l);
static int _arc_touch(lua_State *l);
static int _arc_look(lua_State *l);
static int _grid_look(lua_State *l);
static int _windows_reset(lua_State *l);
static int _pane_test(lua_State *l);
static int _arc_keys_block(lua_State *l);
static int _midimap_show(lua_State *l);
static int _window_action(lua_State *l);
static int _midi_actions_menu(lua_State *l);
static int _mic_input(lua_State *l);
static int _app_list(lua_State *l);
static int _midi_in_from(lua_State *l);
static int _midi_out_to(lua_State *l);
static int _serialosc_check(lua_State *l);
static int _grid_conflict_text(lua_State *l);
static int _plugin_note_text(lua_State *l);
static int _mi_foreign_note_text(lua_State *l);
static int _mi_foreign_fix_text(lua_State *l);
static int _midi_in_status(lua_State *l);
#ifndef NORNS_WINDOWS
static int _midi_skipped(lua_State *l);
#endif
static int _alsa_midi_link(lua_State *l);
static int _set_warning(lua_State *l);
#endif
static int _choose_file(lua_State *l);
static int _choose_file_close(lua_State *l);
#endif

// boilerplate: push a lua function to the lua stack, from named field in global 'norns'
static inline void _push_norns_func(const char *field, const char *func) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, field);
    lua_remove(lvm, -2);
    lua_getfield(lvm, -1, func);
    lua_remove(lvm, -2);
}

// boilerplate: push a C function to the lua stack
static inline void lua_register_norns(const char *name, int (*f)(lua_State *l)) {
    lua_pushcfunction(lvm, f), lua_setfield(lvm, -2, name);
}

#if 1 // notused?
static void lua_register_norns_class(const char *class_name, const luaL_Reg *methods, const luaL_Reg *functions) {
    // create the class metatable
    luaL_newmetatable(lvm, class_name);
    lua_pushstring(lvm, "__index");

    // build the table which will become __index
    lua_newtable(lvm);

    // insert class name in __index to help debugging
    lua_pushstring(lvm, "class");
    lua_pushstring(lvm, class_name);
    lua_rawset(lvm, -3);

    // insert methods starting with __ in metatable, else __index table
    for (const luaL_Reg *method = methods; method->name; method++) {
        lua_pushstring(lvm, method->name);
        lua_pushcfunction(lvm, method->func);
        lua_rawset(lvm, strncmp("__", method->name, 2) == 0 ? -5 : -3);
    }

    // insert the built __index table into the metatable and pop the metatable
    lua_rawset(lvm, -3);
    lua_pop(lvm, 1);

    // register any module level functions
    for (const luaL_Reg *function = functions; function->name; function++) {
        lua_register_norns(function->name, function->func);
    }
}
#endif

static void lua_register_cjson() {
#if HAVE_LUA_CJSON
    luaopen_cjson(lvm);
    lua_pushvalue(lvm, -1);
    lua_setglobal(lvm, "_json");
#endif
}

////////////////////////////////
//// extern function definitions

void w_init(void) {
    fprintf(stderr, "starting main lua vm\n");
    lvm = luaL_newstate();
    luaL_openlibs(lvm);
    lua_pcall(lvm, 0, 0, 0);
    lua_shell_install(lvm);

    // initialize embedded third-party modules
    lua_register_cjson();

    ////////////////////////
    // FIXME: document these in lua in some deliberate fashion
    //////////////////

    // make table for global externs
    lua_newtable(lvm);

    // levels
    lua_register_norns("level_adc", &_set_level_adc);
    lua_register_norns("level_dac", &_set_level_dac);
    lua_register_norns("level_ext", &_set_level_ext);
    lua_register_norns("level_tape", &_set_level_tape);
    lua_register_norns("level_monitor", &_set_level_monitor);

    lua_register_norns("monitor_mix_mono", &_set_monitor_mix_mono);
    lua_register_norns("monitor_mix_stereo", &_set_monitor_mix_stereo);

    // fx
    lua_register_norns("rev_on", &_set_rev_on);
    lua_register_norns("rev_off", &_set_rev_off);
    lua_register_norns("rev_param", &_set_rev_param);
    lua_register_norns("level_ext_rev", &_set_level_ext_rev);
    lua_register_norns("level_rev_dac", &_set_level_rev_dac);
    lua_register_norns("level_monitor_rev", &_set_level_monitor_rev);
    lua_register_norns("level_tape_rev", &_set_level_tape_rev);
    lua_register_norns("comp_on", &_set_comp_on);
    lua_register_norns("comp_off", &_set_comp_off);
    lua_register_norns("comp_param", &_set_comp_param);
    lua_register_norns("comp_mix", &_set_comp_mix);

    // tape controls
    lua_register_norns("tape_record_open", &_tape_rec_open);
    lua_register_norns("tape_record_start", &_tape_rec_start);
    lua_register_norns("tape_record_pause", &_tape_rec_pause);
    lua_register_norns("tape_record_stop", &_tape_rec_stop);
    lua_register_norns("tape_play_open", &_tape_play_open);
    lua_register_norns("tape_play_start", &_tape_play_start);
    lua_register_norns("tape_play_pause", &_tape_play_pause);
    lua_register_norns("tape_play_stop", &_tape_play_stop);
    lua_register_norns("tape_play_loop", &_tape_play_loop);
    lua_register_norns("tape_pause", &_tape_pause);
    lua_register_norns("tape_resume", &_tape_resume);
    lua_register_norns("tape_loop", &_tape_loop);

    // polls
    lua_register_norns("poll_start_vu", &_poll_start_vu);
    lua_register_norns("poll_stop_vu", &_poll_stop_vu);
    lua_register_norns("poll_start_cut_phase", &_poll_start_cut_phase);
    lua_register_norns("poll_stop_cut_phase", &_poll_stop_cut_phase);
    lua_register_norns("poll_start_tape", &_poll_start_tape);
    lua_register_norns("poll_stop_tape", &_poll_stop_tape);

    // cut
    lua_register_norns("level_adc_cut", &_set_level_adc_cut);
    lua_register_norns("level_ext_cut", &_set_level_ext_cut);
    lua_register_norns("level_tape_cut", &_set_level_tape_cut);
    lua_register_norns("level_cut_rev", &_set_level_cut_rev);
    lua_register_norns("level_cut_master", &_set_level_cut_master);
    lua_register_norns("level_cut", &_set_level_cut);
    lua_register_norns("level_cut_cut", &_set_level_cut_cut);
    lua_register_norns("pan_cut", &_set_pan_cut);
    lua_register_norns("cut_enable", &_cut_enable);
    lua_register_norns("cut_buffer_clear", &_cut_buffer_clear);
    lua_register_norns("cut_buffer_clear_channel", &_cut_buffer_clear_channel);
    lua_register_norns("cut_buffer_clear_region", &_cut_buffer_clear_region);
    lua_register_norns("cut_buffer_clear_region_channel", &_cut_buffer_clear_region_channel);
    lua_register_norns("cut_buffer_copy_mono", &_cut_buffer_copy_mono);
    lua_register_norns("cut_buffer_copy_stereo", &_cut_buffer_copy_stereo);
    lua_register_norns("cut_buffer_read_mono", &_cut_buffer_read_mono);
    lua_register_norns("cut_buffer_read_stereo", &_cut_buffer_read_stereo);
    lua_register_norns("cut_buffer_write_mono", &_cut_buffer_write_mono);
    lua_register_norns("cut_buffer_write_stereo", &_cut_buffer_write_stereo);
    lua_register_norns("cut_buffer_render", &_cut_buffer_render);
    lua_register_norns("cut_query_position", &_cut_query_position);
    lua_register_norns("cut_reset", &_cut_reset);
    lua_register_norns("cut_param", &_set_cut_param);
    lua_register_norns("cut_param_ii", &_set_cut_param_ii);
    lua_register_norns("cut_param_iif", &_set_cut_param_iif);
    lua_register_norns("level_input_cut", &_set_level_input_cut);

    // crow
    lua_register_norns("crow_send", &_crow_send);

    // serial
    lua_register_norns("serial_send", &_serial_send);

    // util
    lua_register_norns("system_cmd", &_system_cmd);
    lua_register_norns("system_action", &_system_action);
    lua_register_norns("system_glob", &_system_glob);
#ifdef NORNS_LINUX_DESKTOP
    lua_register_norns("ext_list", &_ext_list);     // M8: extra sample folders (links in dust/audio), docs/port/phase-m8.md; since M27 on Linux too (POSIX symlinks)
    lua_register_norns("ext_add", &_ext_add);
    lua_register_norns("ext_remove", &_ext_remove);
    lua_register_norns("ext_pick", &_ext_pick);
    lua_register_norns("ext_sync", &_ext_sync);
    lua_register_norns("ext_legacy_list", &_ext_legacy_list);     // M27: the links the old Import made in dust/audio/mac
    lua_register_norns("ext_legacy_remove", &_ext_legacy_remove);
#ifdef VGRID_SHARE
    lua_register_norns("share_set", &_share_set);               // M57: SHARE GRID / SHARE ARC (kind 0 grid, 1 arc; on 1/0). M71: Linux too
    lua_register_norns("share_status", &_share_status);         // M57: grid=, arc= (off, on, blocked: <program>), grid_open=, arc_open=
    lua_register_norns("share_real_set", &_share_real_set);     // M71: SHARE of a real grid (its serial; on 1/0)
    lua_register_norns("share_real_list", &_share_real_list);   // M71: the real grids, one line each: serial, name, cols, rows, state, plugged, path
    if (getenv("VERDANDI_TEST_HOOKS") != NULL) {
        lua_register_norns("fake_grid", &_fake_grid);           // CI only (Windows M50, Linux M71): a fake grid, listed like a real one
        lua_register_norns("fake_grid_key", &_fake_grid_key);
        lua_register_norns("fake_grid_plug", &_fake_grid_plug); // M71: unplug and plug in again
        lua_register_norns("fake_grid_leds", &_fake_grid_leds); // M71: the lit keys of a fake grid
    }
#endif
#ifdef VGRID_SWITCH
    lua_register_norns("grid_peer", &_grid_peer); // M45 (Linux desktop only): the real grid that takes part in the copy of the LEDs (core/grid.lua)
#endif
    if (getenv("VERDANDI_TEST_HOOKS") != NULL) {
        lua_register_norns("test_drop", &_ext_test_drop); // tests only: a drop on the window without a mouse
#ifdef VGRID_SWITCH
        lua_register_norns("test_fake_grid", &_test_fake_grid); // M43, tests only: a second grid listed like a real one
        lua_register_norns("test_fake_grid_key", &_test_fake_grid_key);
        lua_register_norns("test_fake_grid_leds", &_test_fake_grid_leds);
        lua_register_norns("test_vgrid_leds", &_test_vgrid_leds);
#endif
    }
#endif
#ifdef NORNS_WINDOWS
    lua_register_norns("listdir", &_listdir); // native `ls -p` for the Windows build (lua checks for its presence)
    lua_register_norns("path_is_dir", &_path_is_dir); // util.file_exists is true for a folder, as on Linux (fopen refuses a folder on Windows)
    lua_register_norns("audio_devices", &_audio_devices); // M2: the output devices for SYSTEM > AUDIO
    lua_register_norns("audio_info", &_audio_info);       // M2: what the audio is running on
    lua_register_norns("mic_input", &_mic_input);         // M3: MIC on or off
    lua_register_norns("app_input", &_app_input);         // M3: SYS (WASAPI loopback)
    lua_register_norns("audio_apply", &_audio_apply);     // M3: new settings live
    lua_register_norns("audio_selftest_start", &_audio_selftest_start); // M3: TEST without cables
    lua_register_norns("audio_selftest", &_audio_selftest);
    lua_register_norns("audio_measure", &_audio_measure); // M3: the measured round trip
    lua_register_norns("audio_input", &_audio_input);     // M3: what the input is now (after mic_input / app_input)
    lua_register_norns("serialosc_status", &_serialosc_status); // M6: serialosc (process or service) in key=value lines
    lua_register_norns("serialosc_stop", &_serialosc_stop);
    lua_register_norns("grid_status", &_grid_status);     // M5: the grids in key=value lines (the DEVICES grid page)
    lua_register_norns("stage", &_stage);                 // M5: a timestamped stage line in norns.log
    lua_register_norns("midi_status", &_midi_status);     // M4: the MIDI layer in key=value lines (the DEVICES page)
    lua_register_norns("midi_is_off", &_midi_is_off);     // P2r: is this MIDI device switched off (SYSTEM > DEVICES > MIDI)
    lua_register_norns("midi_set_off", &_midi_set_off);   // P2r: switch it on or off (E3 on the page)
    lua_register_norns("midi_set_off_label", &_midi_set_off_label); // MIDI PORTS step 1: switch an output row by its name when it has no device (it did not open)
    lua_register_norns("midi_port_named", &_midi_port_named); // fix round 5: does a MIDI MAP mapping name this port?
    lua_register_norns("midi_port_out_only", &_midi_port_out_only); // fix round 4: is this port an output-only row of this instance (no input)?
    lua_register_norns("midi_port_off", &_midi_port_off); // P2r: does this port name belong to a device that is off (the MIDI MAP DEVICE row)
    lua_register_norns("midi_route_test", &_midi_route_test); // M4: the loopback measurement of a route
    lua_register_norns("link_info", &_link_info);         // M4: Ableton Link: peers, tempo, latency compensation
#endif
    lua_register_norns("execute", &_execute);

    // low-level monome grid control
    lua_register_norns("grid_set_led", &_grid_set_led);
    lua_register_norns("grid_all_led", &_grid_all_led);
    lua_register_norns("grid_rows", &_grid_rows);
    lua_register_norns("grid_cols", &_grid_cols);
    lua_register_norns("grid_set_rotation", &_grid_set_rotation);
    lua_register_norns("grid_tilt_enable", &_grid_tilt_enable);
    lua_register_norns("grid_tilt_disable", &_grid_tilt_disable);
    lua_register_norns("arc_set_led", &_arc_set_led);
    lua_register_norns("arc_all_led", &_arc_all_led);
    lua_register_norns("monome_refresh", &_monome_refresh);
    lua_register_norns("monome_intensity", &_monome_intensity);

    // register screen funcs
    lua_register_norns("screen_update", &_screen_update);
    lua_register_norns("screen_save", &_screen_save);
    lua_register_norns("screen_restore", &_screen_restore);
    lua_register_norns("screen_font_face", &_screen_font_face);
    lua_register_norns("screen_font_size", &_screen_font_size);
    lua_register_norns("screen_aa", &_screen_aa);
    lua_register_norns("screen_gamma", &_screen_gamma);
    lua_register_norns("screen_brightness", &_screen_brightness);
    lua_register_norns("screen_contrast", &_screen_contrast);
    lua_register_norns("screen_invert", &_screen_invert);
    lua_register_norns("screen_level", &_screen_level);
    lua_register_norns("screen_line_width", &_screen_line_width);
    lua_register_norns("screen_line_cap", &_screen_line_cap);
    lua_register_norns("screen_line_join", &_screen_line_join);
    lua_register_norns("screen_miter_limit", &_screen_miter_limit);
    lua_register_norns("screen_move", &_screen_move);
    lua_register_norns("screen_line", &_screen_line);
    lua_register_norns("screen_move_rel", &_screen_move_rel);
    lua_register_norns("screen_line_rel", &_screen_line_rel);
    lua_register_norns("screen_curve", &_screen_curve);
    lua_register_norns("screen_curve_rel", &_screen_curve_rel);
    lua_register_norns("screen_arc", &_screen_arc);
    lua_register_norns("screen_rect", &_screen_rect);
    lua_register_norns("screen_stroke", &_screen_stroke);
    lua_register_norns("screen_fill", &_screen_fill);
    lua_register_norns("screen_text", &_screen_text);
    lua_register_norns("screen_text_right", &_screen_text_right);
    lua_register_norns("screen_text_center", &_screen_text_center);
    lua_register_norns("screen_text_extents", &_screen_text_extents);
    lua_register_norns("screen_text_trim", &_screen_text_trim);

    lua_register_norns("screen_clear", &_screen_clear);
    lua_register_norns("screen_close", &_screen_close);

    lua_register_norns("screen_export_png", &_screen_export_png);
    lua_register_norns("screen_export_screenshot", &_screen_export_screenshot);
    lua_register_norns("screen_display_png", &_screen_display_png);
    lua_register_norns("screen_peek", &_screen_peek);
    lua_register_norns("screen_poke", &_screen_poke);
    lua_register_norns("screen_rotate", &_screen_rotate);
    lua_register_norns("screen_translate", &_screen_translate);
    lua_register_norns("screen_set_operator", &_screen_set_operator);
    lua_register_norns("screen_current_point", &_screen_current_point);

    // image
    // clang-format off
    static luaL_Reg _image_methods[WEAVER_NUM_IMAGE_METHODS+1] = {
        {"__gc", _image_free},
        {"__tostring", _image_tostring},
        {"__eq", _image_equals},
        {"_context_focus", _image_context_focus},
        {"_context_defocus", _image_context_defocus},
        {"extents", _image_extents},
        {"name", _image_name},
        {NULL, NULL}
    };

    static luaL_Reg _image_functions[WEAVER_NUM_IMAGE_FUNCTIONS+1] = {
        {"screen_load_png", _screen_load_png},
        {"screen_create_image", _screen_create_image},
        {"screen_display_image", _screen_display_image},
        {"screen_display_image_region", _screen_display_image_region},
        {NULL, NULL}
    };
    // clang-format on
    lua_register_norns_class(_image_class_name, _image_methods, _image_functions);

    // analog output control
    lua_register_norns("gain_hp", &_gain_hp);
    lua_register_norns("adc_rev", &_adc_rev);

    // osc
    lua_register_norns("osc_send", &_osc_send);
#ifdef VERDANDI_COMPANION
    lua_register_norns("companion_claim", &_companion_claim);     // P2e: a tape recording's name, claimed atomically (no two instances ever take one name)
    lua_register_norns("companion_claim_tape", &_companion_claim_tape);
    lua_register_norns("companion_mkdir", &_companion_mkdir);
    lua_register_norns("companion_replace", &_companion_replace); // P2e: a file written under a temporary name replaces the real one in one step (a half-written file is never seen)
    lua_register_norns("companion_running", &_companion_running); // P2e: which other plug-in instances run the same script
    lua_register_norns("companion_status", &_companion_status);   // P2e: a line for the plug-in's status window
    lua_register_norns("midi_panic", &_midi_panic);                 // MIDI PANIC: silences every enabled MIDI output (the DEVICES page's PANIC row); only in the companion
    lua_register_norns("companion_midi_log", &_companion_midi_log); // a line into companion-test.log (the plug-in's log file) from Lua; only in the companion
    lua_register_norns("companion_note", &_companion_note); // plug-in fix round: a line for norns.log (stderr) from Lua; only in the companion
    lua_register_norns("companion_dev_wanted", &_companion_dev_wanted);       // P2b: real grids and arcs of this plug-in instance (lua/core/companion_devices.lua); only in the companion
    lua_register_norns("companion_dev_choice", &_companion_dev_choice);
    lua_register_norns("host_midi_ports", &_host_midi_ports);   // P2k: the MIDI input ports of the system (the plug-in's companion opens only the ones a mapping names)
    lua_register_norns("host_midi_allow", &_host_midi_allow);
    lua_register_norns("companion_voice_outputs", &_companion_voice_outputs); // version 11: "voice outputs" (the SINGLE plug-in's softcut voices on the extra outputs)
    lua_register_norns("companion_voice_status", &_companion_voice_status);
    lua_register_norns("companion_lmap_cap", &_companion_lmap_cap);                 // version 13: LIVE MAP (the SINGLE plug-in's norns only; lua/core/livemap.lua)
    lua_register_norns("companion_lmap_wanted", &_companion_lmap_wanted);
    lua_register_norns("companion_lmap_put", &_companion_lmap_put);
    lua_register_norns("companion_lmap_value", &_companion_lmap_value);
    lua_register_norns("companion_lmap_poll", &_companion_lmap_poll);
    lua_register_norns("companion_lmap_touch", &_companion_lmap_touch);
    lua_register_norns("companion_lmap_touch_state", &_companion_lmap_touch_state);
    lua_register_norns("companion_handover", &_companion_handover); // S3: chunk, delay text and the Sidechain state for the AUDIO page
    lua_register_norns("companion_audio_host", &_companion_audio_host); // P2y: the host's block size (frames), for the read-only AUDIO page; only in the companion
    lua_register_norns("host_midi_flush", &_host_midi_flush);   // P2v: lets go of the notes that hang on the device "Verdandi host" (a script stopped); only in the companion
    lua_register_norns("companion_snapshot_put", &_companion_snapshot_put); // P2c: the snapshot of the settings, for the plug-in to keep in the project
    lua_register_norns("window_pin_get", &_window_pin_get);                 // P2d: the window's PIN, for the same snapshot
    lua_register_norns("companion_dev_slots", &_companion_dev_slots);
    lua_register_norns("companion_dev_candidates", &_companion_dev_candidates);
    lua_register_norns("companion_dev_note", &_companion_dev_note);
    lua_register_norns("companion_dev_status", &_companion_dev_status);
#endif
    lua_register_norns("osc_send_crone", &_osc_send_crone);

    // midi
    lua_register_norns("midi_send", &_midi_send);
    lua_register_norns("midi_clock_receive", &_midi_clock_receive);

    // get list of available crone engines
    lua_register_norns("report_engines", &_request_engine_report);
    // load a named engine
    lua_register_norns("load_engine", &_load_engine);
    // free engine
    lua_register_norns("free_engine", &_free_engine);

    // send an indexed command
    lua_register_norns("send_command", &_send_command);

    // start/stop an indexed metro with callback
    lua_register_norns("metro_start", &_metro_start);
    lua_register_norns("metro_stop", &_metro_stop);
    lua_register_norns("metro_set_time", &_metro_set_time);

    // get the current high-resolution CPU time
    lua_register_norns("get_time", &_get_time);
    // usleep!
    lua_register_norns("usleep", &_micro_sleep);

    // start / stop a poll
    lua_register_norns("start_poll", &_start_poll);
    lua_register_norns("stop_poll", &_stop_poll);
    lua_register_norns("set_poll_time", &_set_poll_time);
    lua_register_norns("request_poll_value", &_request_poll_value);

    // audio context controls
    lua_register_norns("audio_pitch_on", &_set_audio_pitch_on);
    lua_register_norns("audio_pitch_off", &_set_audio_pitch_off);

    // start audio (query for sclang readiness)
    lua_register_norns("start_audio", &_start_audio);
    // restart the audio process (recompile sclang)
    lua_register_norns("restart_audio", &_restart_audio);

    // returns channels, frames, samplerate
    lua_register_norns("sound_file_inspect", &_sound_file_inspect);

    // clock
    lua_register_norns("clock_schedule_sleep", &_clock_schedule_sleep);
    lua_register_norns("clock_schedule_sync", &_clock_schedule_sync);
    lua_register_norns("clock_cancel", &_clock_cancel);
    lua_register_norns("clock_internal_set_tempo", &_clock_internal_set_tempo);
    lua_register_norns("clock_internal_start", &_clock_internal_start);
    lua_register_norns("clock_internal_stop", &_clock_internal_stop);
    lua_register_norns("clock_crow_in_div", &_clock_crow_in_div);
#if HAVE_ABLETON_LINK
    lua_register_norns("clock_link_set_tempo", &_clock_link_set_tempo);
    lua_register_norns("clock_link_set_quantum", &_clock_link_set_quantum);
    lua_register_norns("clock_link_get_number_of_peers", &_clock_link_get_number_of_peers);
    lua_register_norns("clock_link_set_transport_start", &_clock_link_set_transport_start);
    lua_register_norns("clock_link_set_transport_stop", &_clock_link_set_transport_stop);
    lua_register_norns("clock_link_set_start_stop_sync", &_clock_link_set_start_stop_sync);
#endif
    lua_register_norns("clock_set_source", &_clock_set_source);
    lua_register_norns("clock_get_time_beats", &_clock_get_time_beats);
    lua_register_norns("clock_get_tempo", &_clock_get_tempo);

    lua_register_norns("audio_get_cpu_load", &_audio_get_cpu_load);
    lua_register_norns("audio_get_xrun_count", &_audio_get_xrun_count);

    lua_register_norns("audio_get_input_ports", &_audio_get_input_ports);
    lua_register_norns("audio_get_output_ports", &_audio_get_output_ports);
    lua_register_norns("audio_get_port_connections", &_audio_get_port_connections);
    lua_register_norns("audio_connect", &_audio_connect);
    lua_register_norns("audio_disconnect", &_audio_disconnect);

    lua_register_norns("cpu_time_start_timer", &_cpu_time_start_timer);
    lua_register_norns("cpu_time_get_delta", &_cpu_time_get_delta);
    lua_register_norns("wall_time_start_timer", &_wall_time_start_timer);
    lua_register_norns("wall_time_get_delta", &_wall_time_get_delta);

    // platform
    lua_register_norns("platform", &_platform);
    lua_register_norns("platform_factory", &_platform_factory);
    lua_register_norns("platform_shield", &_platform_shield);
#ifdef NORNS_SDL_BRIDGE
    lua_register_norns("show_control", &_show_control);
    lua_register_norns("open_url", &_open_url);
    lua_register_norns("grid_window", &_grid_window);
#ifndef NORNS_WINDOWS
    lua_register_norns("app_input", &_app_input);
#endif
    lua_register_norns("monitor_out", &_monitor_out);
#ifdef NORNS_LINUX_DESKTOP
#ifndef NORNS_WINDOWS
    lua_register_norns("mic_input", &_mic_input);
#endif
    lua_register_norns("app_list", &_app_list);
    lua_register_norns("midi_in_from", &_midi_in_from);
    lua_register_norns("midi_out_to", &_midi_out_to);
    lua_register_norns("serialosc_check", &_serialosc_check);
    lua_register_norns("grid_conflict_text", &_grid_conflict_text);
    lua_register_norns("plugin_note_text", &_plugin_note_text);
    lua_register_norns("mi_foreign_note_text", &_mi_foreign_note_text);
    lua_register_norns("mi_foreign_fix_text", &_mi_foreign_fix_text);
    lua_register_norns("midi_in_status", &_midi_in_status);
#ifndef NORNS_WINDOWS
    lua_register_norns("midi_skipped", &_midi_skipped);
#endif
    lua_register_norns("alsa_midi_link", &_alsa_midi_link);
#endif
#ifdef NORNS_LINUX_DESKTOP
    lua_register_norns("audio_status", &_audio_status);
    lua_register_norns("ui_look", &_ui_look);
    lua_register_norns("ui_file_dialog", &_ui_file_dialog);
    lua_register_norns("box_look", &_box_look);
    lua_register_norns("clipboard_set", &_clipboard_set);
    lua_register_norns("clipboard_request", &_clipboard_request);
    lua_register_norns("toast", &_toast);
    lua_register_norns("midimap_arm", &_midimap_arm);
    lua_register_norns("arc_turn", &_arc_turn);
#ifdef NORNS_LINUX_DESKTOP
    lua_register_norns("pin_report", &_pin_report);
    lua_register_norns("window_test", &_window_test);
#endif
#ifdef NORNS_WINDOWS
    lua_register_norns("arc_test", &_arc_test);
#ifdef NORNS_WINDOWS
    lua_register_norns("grid_test", &_grid_test); // CI only (VERDANDI_TEST_HOOKS=1): the virtual grid window driven like a mouse (docs/port/phase-m50-1.md)
#endif
    lua_register_norns("fake_grid_stall", &_fake_grid_stall);
    lua_register_norns("test_quit", &_test_quit);
#endif
    lua_register_norns("arc_keys_config", &_arc_keys_config);
    lua_register_norns("arc_drag_config", &_arc_drag_config);
    lua_register_norns("arc_touch", &_arc_touch); // M60: the touch of a mapped encoder begins or ends (the trail of a let-go encoder)
    lua_register_norns("arc_trail_stop", &_arc_trail_stop); // M62
    lua_register_norns("arc_key", &_arc_key); // M62
    lua_register_norns("arc_trail_config", &_arc_trail_config); // M58: ARC TRAIL, the trailing wheel of the arc window
    lua_register_norns("arc_look", &_arc_look); // M59: ARC LEDS and ARC BOX
    lua_register_norns("grid_look", &_grid_look); // M66: GRID LEDS and GRID
    lua_register_norns("windows_reset", &_windows_reset); // M66: THEME > RESET WINDOWS
    lua_register_norns("pane_test", &_pane_test); // M66, CI only (VERDANDI_TEST_HOOKS=1)
    lua_register_norns("arc_keys_block", &_arc_keys_block);
    lua_register_norns("midimap_show", &_midimap_show);
    lua_register_norns("window_action", &_window_action);
    lua_register_norns("midi_actions_menu", &_midi_actions_menu);
    lua_register_norns("set_warning", &_set_warning);
#endif
    lua_register_norns("choose_file", &_choose_file);
    lua_register_norns("choose_file_close", &_choose_file_close);
#endif

    // name global extern table
    lua_setglobal(lvm, "_norns");

    // run system init code
    char *config = getenv("NORNS_CONFIG");
    char *home = getenv("HOME");
    char cmd[256];

    if (config == NULL) {
        snprintf(cmd, 256, "dofile('%s/norns/lua/core/config.lua')\n", home);
    } else {
        snprintf(cmd, 256, "dofile('%s')\n", config);
    }
    fprintf(stderr, "running lua config file: %s", cmd);
    w_run_code(cmd);
    w_run_code("require('core/norns')");
}

// run startup code
// audio backend should be running
void w_startup(void) {
    lua_getglobal(lvm, "_startup");
    l_report(lvm, l_docall(lvm, 0, 0));
}

void w_post_startup(void) {
    lua_getglobal(lvm, "_post_startup");
    l_report(lvm, l_docall(lvm, 0, 0));
}

void w_deinit(void) {
    fprintf(stderr, "shutting down lua vm\n");
    lua_close(lvm);
}

//----------------------------------
//---- static definitions
//

#define STRING_NUM(n) #n
#define LUA_ARG_ERROR(n) "error: requires " STRING_NUM(n) " arguments"
#define lua_check_num_args(n)                   \
    if (lua_gettop(l) != n) {                   \
        return luaL_error(l, LUA_ARG_ERROR(n)); \
    }

//--------------------------------
//--- screen

/***
 * screen: update (flip buffer)
 * @function s_update
 */
int _screen_update(lua_State *l) {
    lua_check_num_args(0);
    screen_event_update();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: save attributes
 * @function s_save
 */
int _screen_save(lua_State *l) {
    lua_check_num_args(0);
    screen_event_save();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: restore attributes
 * @function s_restore
 */
int _screen_restore(lua_State *l) {
    lua_check_num_args(0);
    screen_event_restore();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set font face
 * @function s_font_face
 */
int _screen_font_face(lua_State *l) {
    lua_check_num_args(1);
    int x = (int)luaL_checkinteger(l, 1) - 1;
    if (x < 0)
        x = 0;
    screen_event_font_face(x);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set font size
 * @function s_font_size
 */
int _screen_font_size(lua_State *l) {
    lua_check_num_args(1);
    int x = (int)luaL_checknumber(l, 1);
    screen_event_font_size(x);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: change antialias mode for drawing
 * @function s_aa
 * @tparam integer state, 0=off, 1=on
 */
int _screen_aa(lua_State *l) {
    lua_check_num_args(1);
    int x = (int)luaL_checkinteger(l, 1);
    screen_event_aa(x);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: change gamma curve for drawing
 * @function s_gamma
 * @tparam double gamma, 0.0 <
 */
int _screen_gamma(lua_State *l) {
    lua_check_num_args(1);
    double g = luaL_checknumber(l, 1);
    screen_event_gamma(g);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: change pre-charge voltage for drawing
 * @function s_brightness
 * @tparam int level, [0, 15]
 */
int _screen_brightness(lua_State *l) {
    lua_check_num_args(1);
    int b = luaL_checkinteger(l, 1);
    screen_event_brightness(b);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: change contrast level of screen
 * @function s_contrast
 * @tparam int level, [0, 255]
 */
int _screen_contrast(lua_State *l) {
    lua_check_num_args(1);
    int c = luaL_checkinteger(l, 1);
    screen_event_contrast(c);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: invert the screen's pixels, it is not
 * required to call screen_update() to take effect.
 * @function s_invert
 */
int _screen_invert(lua_State *l) {
    lua_check_num_args(1);
    int i = luaL_checkinteger(l, 1);
    screen_event_invert(i);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: change level (color)
 * @function s_level
 * @tparam integer level, 0 (black) to 15 (white)
 */
int _screen_level(lua_State *l) {
    lua_check_num_args(1);
    int x = (int)luaL_checkinteger(l, 1);
    screen_event_level(x);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set line width
 * @function s_line_width
 * @tparam integer width line width
 */
int _screen_line_width(lua_State *l) {
    lua_check_num_args(1);
    double x = luaL_checknumber(l, 1);
    screen_event_line_width(x);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set line cap
 * @function s_line_cap
 * @tparam string line cap style ("butt", "round" or "square"). default is "butt".
 */
int _screen_line_cap(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_event_line_cap(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set line join
 * @function s_line_join
 * @tparam string line join style ("miter", "round" or "bevel"). default is "miter".
 */
int _screen_line_join(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_event_line_join(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set miter limit
 * @function s_miter_limit
 * @tparam double miter limit
 */
int _screen_miter_limit(lua_State *l) {
    lua_check_num_args(1);
    double limit = luaL_checknumber(l, 1);
    screen_event_miter_limit(limit);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: move position
 * @function s_move
 * @param x
 * @param y
 */
int _screen_move(lua_State *l) {
    lua_check_num_args(2);
    double x = luaL_checknumber(l, 1);
    double y = luaL_checknumber(l, 2);
    screen_event_move(x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: draw line to position
 * @function s_line
 * @param x
 * @param y
 */
int _screen_line(lua_State *l) {
    lua_check_num_args(2);
    double x = luaL_checknumber(l, 1);
    double y = luaL_checknumber(l, 2);
    screen_event_line(x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: move position rel
 * @function s_move_rel
 * @param x
 * @param y
 */
int _screen_move_rel(lua_State *l) {
    lua_check_num_args(2);
    double x = luaL_checknumber(l, 1);
    double y = luaL_checknumber(l, 2);
    screen_event_move_rel(x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: draw line to position rel
 * @function s_line_rel
 * @param x
 * @param y
 */
int _screen_line_rel(lua_State *l) {
    lua_check_num_args(2);
    double x = (int)luaL_checknumber(l, 1);
    double y = (int)luaL_checknumber(l, 2);
    screen_event_line_rel(x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: draw curve
 * @function s_curve
 * @param x
 * @param y
 */
int _screen_curve(lua_State *l) {
    lua_check_num_args(6);
    double x1 = luaL_checknumber(l, 1);
    double y1 = luaL_checknumber(l, 2);
    double x2 = luaL_checknumber(l, 3);
    double y2 = luaL_checknumber(l, 4);
    double x3 = luaL_checknumber(l, 5);
    double y3 = luaL_checknumber(l, 6);
    screen_event_curve(x1, y1, x2, y2, x3, y3);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: draw curve rel
 * @function s_curve_rel
 * @param x
 * @param y
 */
int _screen_curve_rel(lua_State *l) {
    lua_check_num_args(6);
    double x1 = luaL_checknumber(l, 1);
    double y1 = luaL_checknumber(l, 2);
    double x2 = luaL_checknumber(l, 3);
    double y2 = luaL_checknumber(l, 4);
    double x3 = luaL_checknumber(l, 5);
    double y3 = luaL_checknumber(l, 6);
    screen_event_curve_rel(x1, y1, x2, y2, x3, y3);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: draw arc
 * @function s_arc
 * @param x
 * @param y
 */
int _screen_arc(lua_State *l) {
    lua_check_num_args(5);
    double x = luaL_checknumber(l, 1);
    double y = luaL_checknumber(l, 2);
    double r = luaL_checknumber(l, 3);
    double a1 = luaL_checknumber(l, 4);
    double a2 = luaL_checknumber(l, 5);
    screen_event_arc(x, y, r, a1, a2);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: draw rect
 * @function s_rect
 * @param x
 * @param y
 */
int _screen_rect(lua_State *l) {
    lua_check_num_args(4);
    double x = luaL_checknumber(l, 1);
    double y = luaL_checknumber(l, 2);
    double w = luaL_checknumber(l, 3);
    double h = luaL_checknumber(l, 4);
    screen_event_rect(x, y, w, h);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: stroke, or apply width/color to line(s)
 * @function s_stroke
 */
int _screen_stroke(lua_State *l) {
    lua_check_num_args(0);
    screen_event_stroke();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: fill path
 * @function s_fill
 */
int _screen_fill(lua_State *l) {
    lua_check_num_args(0);
    screen_event_fill();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: text
 * @function s_text
 * @tparam string text test to print
 */
int _screen_text(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_event_text(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: right-justified text
 */
int _screen_text_right(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_event_text_right(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: center-justified text
 */
int _screen_text_center(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_event_text_center(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: text trimmed to width
 */
int _screen_text_trim(lua_State *l) {
    lua_check_num_args(2);
    const char *s = luaL_checkstring(l, 1);
    double w = luaL_checknumber(l, 2);
    screen_event_text_trim(s, w);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: clear to black
 * @function s_clear
 */
int _screen_clear(lua_State *l) {
    lua_check_num_args(0);
    screen_event_clear();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: close path
 * @function s_close
 */
int _screen_close(lua_State *l) {
    lua_check_num_args(0);
    screen_event_close_path();
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: text_extents
 * @function s_text_extents
 * @tparam gets x/y displacement of a string
 */
int _screen_text_extents(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);

    screen_event_text_extents(s);
    screen_results_wait();
    union screen_results_data *data = screen_results_get();
#if 1 // legacy API
    lua_pushinteger(l, (int)data->text_extents.width);
    lua_pushinteger(l, (int)data->text_extents.height);
    screen_results_free();
    return 2;
#else
    lua_pushnumber(l, data->text_extents.x_bearing);
    lua_pushnumber(l, data->text_extents.y_bearing);
    lua_pushnumber(l, data->text_extents.width);
    lua_pushnumber(l, data->text_extents.height);
    lua_pushnumber(l, data->text_extents.x_advance);
    lua_pushnumber(l, data->text_extents.y_advance);
    event_data_free(ev);
    return 6;
#endif
}

/***
 * screen: export_png
 * @function s_export_png
 * @tparam string filename
 */
int _screen_export_png(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_event_export_png(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: export_screenshot
 * @function s_export_screenshot
 * @tparam string filename
 */
int _screen_export_screenshot(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    screen_export_screenshot(s);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: display_png
 * @function s_display_png
 * @tparam string filename
 */
int _screen_display_png(lua_State *l) {
    lua_check_num_args(3);
    const char *s = luaL_checkstring(l, 1);
    double x = luaL_checknumber(l, 2);
    double y = luaL_checknumber(l, 3);
    screen_event_display_png(s, x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: peek
 * @function s_peek
 * @tparam integer x screen x position (0-127)
 * @tparam integer y screen y position (0-63)
 * @tparam integer w rectangle width to grab
 * @tparam integer h rectangle height to grab
 */
int _screen_peek(lua_State *l) {
    lua_check_num_args(4);
    int x = luaL_checkinteger(l, 1);
    int y = luaL_checkinteger(l, 2);
    int w = luaL_checkinteger(l, 3);
    int h = luaL_checkinteger(l, 4);
    lua_settop(l, 0);
    if ((x >= 0) && (x <= 127) && (y >= 0) && (y <= 63) && (w > 0) && (h > 0)) {
        screen_event_peek(x, y, w, h);
        screen_results_wait();
        union screen_results_data *results = screen_results_get();
        lua_pushlstring(l, results->peek.buf, results->peek.w * results->peek.h);
        screen_results_free();
    } else {
        fprintf(stderr, "WARNING: invalid position arguments to screen_peek()\n");
        lua_pushlstring(l, "", 0);
    }
    return 1;
}

/***
 * screen: poke
 * @function s_poke
 * @tparam integer x screen x position (0-127)
 * @tparam integer y screen y position (0-63)
 * @tparam integer w rectangle width to replace
 * @tparam integer h rectangle height to replace
 * @tparam string buf pixel contents to set
 */
int _screen_poke(lua_State *l) {
    lua_check_num_args(5);
    int x = luaL_checkinteger(l, 1);
    int y = luaL_checkinteger(l, 2);
    size_t w = luaL_checkinteger(l, 3);
    size_t h = luaL_checkinteger(l, 4);
    size_t len;
    uint8_t *buf = (uint8_t *)luaL_checklstring(l, 5, &len);
    lua_settop(l, 1);
    if (buf && len >= w * h) {
        if ((x >= 0) && (x <= 127) && (y >= 0) && (y <= 63) && (w > 0) && (h > 0)) {
            screen_event_poke(x, y, w, h, buf);
        }
    }
    lua_pop(l, 1);
    return 0;
}

/***
 * screen: rotate
 * @function s_rotate
 * @tparam float radians
 */
int _screen_rotate(lua_State *l) {
    lua_check_num_args(1);
    double r = luaL_checknumber(l, 1);
    screen_event_rotate(r);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: translate origin to new position
 * @function s_translate
 * @param x
 * @param y
 */
int _screen_translate(lua_State *l) {
    lua_check_num_args(2);
    double x = luaL_checknumber(l, 1);
    double y = luaL_checknumber(l, 2);
    screen_event_translate(x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: set_operator
 * @function s_set_operator
 * @tparam int operator_type (0 < 23)
 */
int _screen_set_operator(lua_State *l) {
    lua_check_num_args(1);
    int i = luaL_checknumber(l, 1);
    if (i < 0) {
        i = 0;
    }
    if (i > 28) {
        i = 28;
    }
    screen_event_set_operator(i);
    lua_settop(l, 0);
    return 0;
}

int _image_new(lua_State *l, screen_surface_t *surface, const char *name) {
    _image_t *ud = (_image_t *)lua_newuserdata(l, sizeof(_image_t));
    ud->surface = surface;
    ud->context = NULL;
    ud->previous_context = NULL;
    if (name != NULL) {
        ud->name = strdup(name);
    } else {
        ud->name = NULL;
    }
    luaL_getmetatable(l, _image_class_name);
    lua_setmetatable(l, -2);
    return 1;
}

int _image_context_focus(lua_State *l) {
    _image_t *i = _image_check(l, 1);
    union screen_results_data *data;

    if (i->context == NULL) {
        // lazily allocate drawing context
        screen_event_context_new(i->surface);
        screen_results_wait();
        data = screen_results_get();
        i->context = data->context_new.context;
        screen_results_free();
        if (i->context == NULL) {
            luaL_error(l, "unable to create drawing context");
        }
    }
    screen_event_context_get_current();
    screen_results_wait();
    data = screen_results_get();
    i->previous_context = data->context_get_current.context;
    screen_results_free();
    screen_event_context_set((void *)(i->context));
    lua_settop(l, 0);
    return 0;
}

static void __image_context_defocus(_image_t *i) {
    if (i->previous_context != NULL) {
        screen_event_context_set((void *)(i->previous_context));
        i->previous_context = NULL;
    } else {
        screen_event_context_set_primary();
    }
}

int _image_context_defocus(lua_State *l) {
    __image_context_defocus(_image_check(l, 1));
    lua_settop(l, 0);
    return 0;
}

_image_t *_image_check(lua_State *l, int arg) {
    void *ud = luaL_checkudata(l, arg, _image_class_name);
    luaL_argcheck(l, ud != NULL, arg, "image object expected");
    return (_image_t *)ud;
}

int _image_free(lua_State *l) {
    _image_t *i = _image_check(l, 1);
    // fprintf(stderr, "_image_free(%p): begin\n", i);
    screen_surface_free(i->surface);
    if (i->context != NULL) {
        screen_event_context_get_current();
        screen_results_wait();
        union screen_results_data *data = screen_results_get();
        if (i->context == data->context_get_current.context) {
            // automatically defocus ourselves if we are the current drawing target
            // fprintf(stderr, "_image_free(%p): auto defocus\n", i);
            __image_context_defocus(i);
        }
        screen_results_free();
        screen_event_context_free(i->context);
    }
    if (i->name != NULL) {
        free(i->name);
    }
    // fprintf(stderr, "_image_free(%p): end\n", i);
    return 0;
}

int _image_tostring(lua_State *l) {
    char repr[255];
    _image_t *i = _image_check(l, 1);
    if (i->name != NULL) {
        snprintf(repr, sizeof(repr), "%s: %p (%s)", _image_class_name, i, i->name);
    } else {
        snprintf(repr, sizeof(repr), "%s: %p", _image_class_name, i);
    }
    lua_pushstring(l, repr);
    return 1;
}

int _image_equals(lua_State *l) {
    _image_t *a = _image_check(l, 2);
    _image_t *b = _image_check(l, 1);
    lua_pushboolean(l, a->surface == b->surface);
    return 1;
}

int _image_extents(lua_State *l) {
    screen_surface_extents_t extents;
    _image_t *i = _image_check(l, 1);

    screen_event_surface_get_extents(i->surface);
    screen_results_wait();
    union screen_results_data *data = screen_results_get();
    extents.width = data->surface_get_extents.extents.width;
    extents.height = data->surface_get_extents.extents.height;
    screen_results_free();

    if (extents.width && extents.height) {
        lua_pushinteger(l, extents.width);
        lua_pushinteger(l, extents.height);
        return 2;
    }
    return 0;
}

int _image_name(lua_State *l) {
    _image_t *i = _image_check(l, 1);
    if (i->name) {
        lua_pushstring(l, i->name);
        return 1;
    }
    return 0;
}

/***
 * screen: create_image
 * @function screen_create_image
 * @tparam number width image width
 * @tparam number height image height
 */
int _screen_create_image(lua_State *l) {
    lua_check_num_args(2);
    double width = luaL_checknumber(l, 1);
    double height = luaL_checknumber(l, 2);
    if (width < 1 || height < 1) {
        luaL_error(l, "image dimensions too small; must be >= 1");
    }
    screen_surface_t *s = screen_surface_new(width, height);
    if (s != NULL) {
        return _image_new(l, s, NULL);
    }
    luaL_error(l, "image creation failed");
    return 0;
}

/***
 * screen: load_png
 * @function screen_load_png
 * @tparam string string file path
 */
int _screen_load_png(lua_State *l) {
    lua_check_num_args(1);
    const char *name = luaL_checkstring(l, 1);
    screen_surface_t *s = screen_surface_load_png(name);
    if (s != NULL) {
        return _image_new(l, s, name);
    }
    luaL_error(l, "image loading failed");
    return 0;
}

/***
 * screen: display_image
 * @function screen_display_image
 * @tparam image image object
 * @tparam number x position
 * @tparam number y position
 */
int _screen_display_image(lua_State *l) {
    lua_check_num_args(3);
    _image_t *i = _image_check(l, 1);
    double x = luaL_checknumber(l, 2);
    double y = luaL_checknumber(l, 3);
    screen_event_display_surface(i->surface, x, y);
    lua_settop(l, 0);
    return 0;
}

/***
 * screen: display_image_region
 * @function screen_display_image_region
 * @tparam image image object
 * @tparam number left inset within image
 * @tparam number top inset within image
 * @tparam number width from right within image
 * @tparam number height from top within image
 * @tparam number x position
 * @tparam number y position
 */
int _screen_display_image_region(lua_State *l) {
    lua_check_num_args(7);
    _image_t *i = _image_check(l, 1);
    double left = luaL_checknumber(l, 2);
    double top = luaL_checknumber(l, 3);
    double width = luaL_checknumber(l, 4);
    double height = luaL_checknumber(l, 5);
    double x = luaL_checknumber(l, 6);
    double y = luaL_checknumber(l, 7);
    screen_event_display_surface_region(i->surface, left, top, width, height, x, y);
    return 0;
}

/***
 * screen: request current draw point
 */
int _screen_current_point(lua_State *l) {
    lua_settop(l, 0);
    screen_event_current_point();
    screen_results_wait();
    union screen_results_data *results = screen_results_get();
    lua_pushnumber(l, results->current_point.x);
    lua_pushnumber(l, results->current_point.y);
    screen_results_free();
    return 2;
}

///-- end screen commands
//---------------------

/***
 * headphone: set level
 * @function gain_hp
 * @tparam integer level level (0-63)
 */
int _gain_hp(lua_State *l) {
    lua_check_num_args(1);
    int level = (int)luaL_checkinteger(l, 1);
    i2c_hp(level);
    lua_settop(l, 0);
    return 0;
}

int _adc_rev(lua_State *l) {
    int rev = adc_rev();
    lua_pushinteger(l, (lua_Integer)rev);
    return 1;
}

#ifdef VERDANDI_COMPANION
extern "C" void vmidi_win_panic(void);
extern "C" void vmidi_win_log(const char *line);
/***
 * the plug-in companion only: MIDI panic (CC 120, CC 123 and a note off for each note, on all 16 channels, to every enabled MIDI output)
 * @function midi_panic */
int _midi_panic(lua_State *l) {
    (void)l;
    vmidi_win_panic();
    return 0;
}
/***
 * the plug-in companion only: one line into companion-test.log (and norns.log)
 * @function companion_midi_log */
int _companion_midi_log(lua_State *l) {
    vmidi_win_log(luaL_checkstring(l, 1));
    return 0;
}
/***
 * the plug-in companion only: one line of text into norns.log (stderr), for what a script or a mod does that the plug-in cannot see from outside (a grid key at a handler)
 * @function companion_note
 */
int _companion_note(lua_State *l) {
    const char *t = luaL_checkstring(l, 1);
    fprintf(stderr, "%s\n", t);
    fflush(stderr);
    return 0;
}


// ---- plugin stage P2e (docs: plugin/docs/phase-p2e.md): the folders that every plug-in instance shares (tape, script data) are written so that two instances never clash (companion/comp_share.c) ---------------------
extern "C" void vcomp_set_text(const char *text);
#ifdef _WIN32
#include "platform/windows/companion/comp_share.h"
#endif

/***
 * the plug-in companion only: claim the name of a tape recording. The file is created (empty) with "must not exist" in one step: if another instance (or an earlier take) has the name, the name gets the date, the time and a counter
 * ("0007-20260601-142233-1.wav") and that is the name that is claimed. Returns the name that was claimed (the path as given when it was free).
 * @function companion_claim
 */
int _companion_claim(lua_State *l) {
    const char *path = luaL_checkstring(l, 1);
    char out[1400];
    snprintf(out, sizeof out, "%s", path);
#ifdef _WIN32
    int r = cshare_claim(path, out, sizeof out);
    if (r == 2) {
        fprintf(stderr, "tape: the name %s was taken: it is %s\n", path, out);
        fflush(stderr);
    }
#endif
    lua_pushstring(l, out);
    return 1;
}

/***
 * the plug-in companion only: claim the name of a TAPE recording. A file that this instance wrote itself keeps its name (a script that records over its own file works as on norns); a file of another instance
 * (or one with no record of its writer) is never overwritten: the recording gets the dated name.
 * @function companion_claim_tape
 */
int _companion_claim_tape(lua_State *l) {
    const char *path = luaL_checkstring(l, 1);
    char out[1400];
    snprintf(out, sizeof out, "%s", path);
#ifdef _WIN32
    char owner[64];
    wchar_t dir[1024];
    if (GetEnvironmentVariableA("VERDANDI_COMPANION_INSTANCE_ID", owner, sizeof owner) > 0 && GetEnvironmentVariableW(L"VERDANDI_COMPANION_OWNERS_DIR", dir, 1024) > 0) {
        int r = cshare_claim_tape(path, owner, dir, out, sizeof out);
        if (r == 2) {
            fprintf(stderr, "tape: the name %s is a recording of another instance: the new recording is %s\n", path, out);
            fflush(stderr);
        }
    } else {
        cshare_claim(path, out, sizeof out);
    }
#endif
    lua_pushstring(l, out);
    return 1;
}

/***
 * the plug-in companion only: make a folder and every folder above it (the system call: no shell, so a blank in the path or a link in it does not matter). Returns true when the folder is there
 * @function companion_mkdir
 */
int _companion_mkdir(lua_State *l) {
    const char *path = luaL_checkstring(l, 1);
#ifdef _WIN32
    lua_pushboolean(l, cshare_mkdirs(path));
#else
    (void)path;
    lua_pushboolean(l, 0);
#endif
    return 1;
}

/***
 * the plug-in companion only: the file written under a temporary name replaces the final one in one step
 * @function companion_replace
 */
int _companion_replace(lua_State *l) {
    const char *from = luaL_checkstring(l, 1), *to = luaL_checkstring(l, 2);
#ifdef _WIN32
    lua_pushboolean(l, cshare_replace(from, to));
#else
    lua_pushboolean(l, rename(from, to) == 0 ? 1 : 0);
#endif
    return 1;
}

/***
 * the plug-in companion only: registers this instance as running the script <name> (a small file in the folder given by VERDANDI_COMPANION_RUNNING_DIR that goes away when this program ends, however it ends)
 * and returns how many OTHER instances run the same script
 * @function companion_running
 */
int _companion_running(lua_State *l) {
    const char *name = luaL_checkstring(l, 1);
    int others = 0;
#ifdef _WIN32
    wchar_t dir[1024];
    if (GetEnvironmentVariableW(L"VERDANDI_COMPANION_RUNNING_DIR", dir, 1024) > 0) others = cshare_running(dir, name);
    if (others < 0) others = 0;
#else
    (void)name;
#endif
    lua_pushinteger(l, others);
    return 1;
}

/***
 * the plug-in companion only: a line for the status window of the plug-in (and norns.log)
 * @function companion_status
 */
int _companion_status(lua_State *l) {
    const char *t = luaL_checkstring(l, 1);
    fprintf(stderr, "%s\n", t);
    fflush(stderr);
    vcomp_set_text(t);
    return 0;
}

// plugin stage P2b (docs: plugin/docs/phase-p2b.md): the real grids and arcs of this instance. The Lua side is lua/core/companion_devices.lua. The C side is companion/comp_real_glue.cc and the shared memory with the plug-in.
extern "C" {
int vcomp_dev_wanted(char *buf, size_t n);
unsigned vcomp_host_midi_flush(void);
unsigned vcomp_host_block_frames(void);
unsigned vcomp_handover(char *range, size_t n, int *sidechain_live); // S3 (audio_backend_pump.c)
void vcomp_voice_set(int mode); // version 11: voice outputs (audio_backend_pump.c)
int vcomp_voice_status(unsigned *inuse, unsigned *taken, int *mode);
void vcomp_dev_set_choice(const char *text);
void vcomp_snap_put(const char *text);
int vcomp_lmap_cap(void); // version 13: LIVE MAP (audio_backend_pump.c)
const char *vcomp_lmap_wanted(void);
void vcomp_lmap_put(const char *text);
int vcomp_lmap_value(unsigned slot, float value);
unsigned vcomp_lmap_poll(unsigned *slots, float *values, unsigned max);
unsigned long long vcomp_lmap_touch(unsigned long long lo, unsigned long long hi);
void vcomp_lmap_touch_state(unsigned long long *ack, unsigned long long *asked, unsigned long long *ok, unsigned long long *echo, unsigned long long *blocked);
void ccg_set_wanted(const char *kind, const char *names);
int ccg_candidates(char *buf, size_t n);
int ccg_note_for(const char *name, char *buf, size_t n);
int ccg_status(char *buf, size_t n);
}
/*** the project's record of the real devices of this instance (a string), or nil when the plug-in handed none over
 * @function companion_dev_wanted */
int _companion_dev_wanted(lua_State *l) {
    char buf[1024];
    if (!vcomp_dev_wanted(buf, sizeof buf)) {
        lua_pushnil(l);
        return 1;
    }
    lua_pushstring(l, buf);
    return 1;
}
/*** the choice of this instance (the record), for the plug-in to keep in the project
 * @function companion_dev_choice */
int _companion_dev_choice(lua_State *l) {
    vcomp_dev_set_choice(luaL_checkstring(l, 1));
    return 0;
}
/*** the snapshot of this instance's settings (text), for the plug-in to keep in the project
 * @function companion_snapshot_put */
extern "C" {
int vmidi_win_host_ports(char *buf, size_t n);
void vmidi_win_host_allow(const char *names);
unsigned vmidi_win_flush_outputs(void); // MIDI PORTS step 1
}
/*** the MIDI input ports of the system, in the names norns shows (opened or not), one per line (P2k, the plug-in's companion)
 * @function host_midi_ports */
int _host_midi_ports(lua_State *l) {
    char buf[4096];
    vmidi_win_host_ports(buf, sizeof buf);
    lua_pushstring(l, buf);
    return 1;
}
/*** the ports the companion opens (names, one per line); every other port stays closed (P2k)
 * @function host_midi_allow */
int _host_midi_allow(lua_State *l) {
    vmidi_win_host_allow(luaL_checkstring(l, 1));
    return 0;
}
/*** P2v: the notes that are on and the sustain pedals that are down on the device "Verdandi host" are let go (called when a script stops). Returns how many messages were made
 * @function host_midi_flush */
/***
 * the size of the host's last block in frames (0 = none yet); the plug-in's read-only AUDIO page shows it
 * @function companion_audio_host */
int _companion_audio_host(lua_State *l) {
    lua_pushinteger(l, (lua_Integer)vcomp_host_block_frames());
    return 1;
}

/***
 * S3: the hand-over from norns to the host: the pump's chunk in frames, the delay range as text ("5-11 ms", the same words as the plug-in's window), and true while a track feeds the Sidechain
 * @function companion_handover */
int _companion_handover(lua_State *l) {
    char range[48] = "";
    int live = 0;
    unsigned chunk = vcomp_handover(range, sizeof range, &live);
    lua_pushinteger(l, (lua_Integer)chunk);
    lua_pushstring(l, range);
    lua_pushboolean(l, live);
    return 3;
}

/*** version 11: the choice of "voice outputs" (1 main mix, 2 separate, 3 main + out) (the only choice; the voices are always sent after their own level), from PARAMS
 * @function companion_voice_outputs */
int _companion_voice_outputs(lua_State *l) {
    vcomp_voice_set((int)luaL_checkinteger(l, 1) - 1);
    return 0;
}
/*** version 11: returns has_voice_outputs, the voices whose output is in use (bits 0..5), the voices that are out of the main mix now (bits 0..5), the mode (0..2)
 * @function companion_voice_status */
int _companion_voice_status(lua_State *l) {
    unsigned inuse = 0, taken = 0;
    int mode = 0;
    int cap = vcomp_voice_status(&inuse, &taken, &mode);
    lua_pushboolean(l, cap);
    lua_pushinteger(l, (lua_Integer)inuse);
    lua_pushinteger(l, (lua_Integer)taken);
    lua_pushinteger(l, (lua_Integer)mode);
    return 4;
}

/*** version 13, LIVE MAP: true in the SINGLE plug-in's norns (the plug-in has host parameters for norns parameters)
 * @function companion_lmap_cap */
int _companion_lmap_cap(lua_State *l) {
    lua_pushboolean(l, vcomp_lmap_cap());
    return 1;
}
/*** the project's map text (the plug-in keeps it in the Live project), or nil
 * @function companion_lmap_wanted */
int _companion_lmap_wanted(lua_State *l) {
    const char *t = vcomp_lmap_wanted();
    if (t) lua_pushstring(l, t);
    else lua_pushnil(l);
    return 1;
}
/*** norns' map text, for the plug-in to keep in the project
 * @function companion_lmap_put */
int _companion_lmap_put(lua_State *l) {
    vcomp_lmap_put(luaL_checkstring(l, 1));
    return 0;
}
/*** a mapped parameter changed in norns: slot (1..128; 129 = "norns is ready"), value (0..1); returns true when the plug-in could take it
 * @function companion_lmap_value */
int _companion_lmap_value(lua_State *l) {
    int slot = (int)luaL_checkinteger(l, 1);
    double v = luaL_checknumber(l, 2);
    if (v < 0.0) v = 0.0;
    if (v > 1.0) v = 1.0;
    lua_pushboolean(l, slot >= 1 && slot <= 129 && vcomp_lmap_value((unsigned)(slot - 1), (float)v) == 0); // (129: the "norns is ready" mark)
    return 1;
}
/*** the values the host changed since the last call: a table {[slot] = value} (slot 1..128, the newest value of each)
 * @function companion_lmap_poll */
int _companion_lmap_poll(lua_State *l) {
    unsigned slots[512];
    float vals[512];
    unsigned n = vcomp_lmap_poll(slots, vals, 512);
    lua_newtable(l);
    for (unsigned i = 0; i < n; i++) {
        lua_pushnumber(l, (lua_Number)vals[i]);
        lua_rawseti(l, -2, (lua_Integer)slots[i] + 1);
    }
    return 1;
}
/*** ask the plug-in to touch slots (the plug-in tells Live a slider was moved, so that Live lists it): two masks, slots 1..64 and 65..128; returns the request's number
 * @function companion_lmap_touch */
int _companion_lmap_touch(lua_State *l) {
    unsigned long long lo = (unsigned long long)luaL_checkinteger(l, 1), hi = (unsigned long long)luaL_checkinteger(l, 2);
    lua_pushinteger(l, (lua_Integer)vcomp_lmap_touch(lo, hi));
    return 1;
}
/*** the plug-in's answer: the number of the last finished request, and what the last pass did (slots asked, answered OK by the host, edit came back from Live, blocked 0/1 Live is recording/2 no host handler)
 * @function companion_lmap_touch_state */
int _companion_lmap_touch_state(lua_State *l) {
    unsigned long long ack, asked, ok, echo, blocked;
    vcomp_lmap_touch_state(&ack, &asked, &ok, &echo, &blocked);
    lua_pushinteger(l, (lua_Integer)ack);
    lua_pushinteger(l, (lua_Integer)asked);
    lua_pushinteger(l, (lua_Integer)ok);
    lua_pushinteger(l, (lua_Integer)echo);
    lua_pushinteger(l, (lua_Integer)blocked);
    return 5;
}

int _host_midi_flush(lua_State *l) {
    lua_pushinteger(l, (lua_Integer)vcomp_host_midi_flush() + (lua_Integer)vmidi_win_flush_outputs()); // (MIDI PORTS step 1: and the notes left on the output ports)
    return 1;
}
int _companion_snapshot_put(lua_State *l) {
    vcomp_snap_put(luaL_checkstring(l, 1));
    return 0;
}
/*** the window's PIN (always on top), true or false: the plug-in keeps it in the project
 * @function window_pin_get */
int _window_pin_get(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_pin_get() != 0);
    return 1;
}
/*** the names of the four slots of a kind ("grid" or "arc"), separated by newlines: the real devices these name are the ones this instance opens
 * @function companion_dev_slots */
int _companion_dev_slots(lua_State *l) {
    const char *kind = luaL_checkstring(l, 1);
    const char *names = luaL_checkstring(l, 2);
    ccg_set_wanted(kind, names);
    return 0;
}
/*** the real devices that are plugged in and free: lines "label<TAB>serial<TAB>port<TAB>friendly name"
 * @function companion_dev_candidates */
int _companion_dev_candidates(lua_State *l) {
    char buf[2048];
    ccg_candidates(buf, sizeof buf);
    lua_pushstring(l, buf);
    return 1;
}
/*** why the device a slot names does not work ("in use by instance 2"), "" when it works
 * @function companion_dev_note */
int _companion_dev_note(lua_State *l) {
    char buf[400];
    ccg_note_for(luaL_checkstring(l, 1), buf, sizeof buf);
    lua_pushstring(l, buf);
    return 1;
}
/*** the window's lines about real devices
 * @function companion_dev_status */
int _companion_dev_status(lua_State *l) {
    char buf[1024];
    ccg_status(buf, sizeof buf);
    lua_pushstring(l, buf);
    return 1;
}
#endif

/***
 * osc: send to arbitrary address
 * @function osc_send
 */
int _osc_send(lua_State *l) {
    const char *host = NULL;
    const char *port = NULL;
    const char *path = NULL;
    lo_message msg;

    int nargs = lua_gettop(l);

    // address
    luaL_checktype(l, 1, LUA_TTABLE);

    if (lua_rawlen(l, 1) != 2) {
        luaL_argerror(l, 1, "address should be a table in the form {host, port}");
    }

    lua_pushnumber(l, 1);
    lua_gettable(l, 1);
    if (lua_isstring(l, -1)) {
        host = lua_tostring(l, -1);
    } else {
        luaL_argerror(l, 1, "address should be a table in the form {host, port}");
    }
    lua_pop(l, 1);

    lua_pushnumber(l, 2);
    lua_gettable(l, 1);
    if (lua_isstring(l, -1)) {
        port = lua_tostring(l, -1);
    } else {
        luaL_argerror(l, 1, "address should be a table in the form {host, port}");
    }
    lua_pop(l, 1);

    // path
    luaL_checktype(l, 2, LUA_TSTRING);
    path = lua_tostring(l, 2);

    if ((host == NULL) || (port == NULL) || (path == NULL)) {
        return 1;
    }

    msg = lo_message_new();

    // add args (optional)
    if (nargs > 2) {
        luaL_checktype(l, 3, LUA_TTABLE);
        for (size_t i = 1; i <= lua_rawlen(l, 3); i++) {
            lua_pushnumber(l, i);
            lua_gettable(l, 3);
            int argtype = lua_type(l, -1);

            switch (argtype) {
            case LUA_TNIL:
                lo_message_add_nil(msg);
                break;
            case LUA_TNUMBER:
                lo_message_add_float(msg, lua_tonumber(l, -1));
                break;
            case LUA_TBOOLEAN:
                if (lua_toboolean(l, -1)) {
                    lo_message_add_true(msg);
                } else {
                    lo_message_add_false(msg);
                }
                break;
            case LUA_TSTRING:
                lo_message_add_string(msg, lua_tostring(l, -1));
                break;
            default:
                lo_message_free(msg);
                luaL_error(l, "invalid osc argument type %s", lua_typename(l, argtype));
                break;
            } /* switch */

            lua_pop(l, 1);
        }
    }
    osc_send(host, port, path, msg);
    lo_message_free(msg);

    lua_settop(l, 0);
    return 0;
}

/***
 * osc: send to crone
 * @function osc_send
 */
int _osc_send_crone(lua_State *l) {
    const char *path = NULL;
    lo_message msg;

    int nargs = lua_gettop(l);

    // path
    luaL_checktype(l, 1, LUA_TSTRING);
    path = lua_tostring(l, 1);

    if (path == NULL) {
        return 1;
    }

    msg = lo_message_new();

    // add args (optional)
    if (nargs > 2) {
        luaL_checktype(l, 3, LUA_TTABLE);
        for (size_t i = 1; i <= lua_rawlen(l, 3); i++) {
            lua_pushnumber(l, i);
            lua_gettable(l, 3);
            int argtype = lua_type(l, -1);

            switch (argtype) {
            case LUA_TNIL:
                lo_message_add_nil(msg);
                break;
            case LUA_TNUMBER:
                lo_message_add_float(msg, lua_tonumber(l, -1));
                break;
            case LUA_TBOOLEAN:
                if (lua_toboolean(l, -1)) {
                    lo_message_add_true(msg);
                } else {
                    lo_message_add_false(msg);
                }
                break;
            case LUA_TSTRING:
                lo_message_add_string(msg, lua_tostring(l, -1));
                break;
            default:
                lo_message_free(msg);
                luaL_error(l, "invalid osc argument type %s", lua_typename(l, argtype));
                break;
            } /* switch */

            lua_pop(l, 1);
        }
    }
    osc_send_crone(path, msg);
    lo_message_free(msg);

    lua_settop(l, 0);
    return 0;
}

/***
 * crow: send
 * @function _crow_send
 */
int _crow_send(lua_State *l) {
    struct dev_crow *d;
    const char *s;

    if (lua_gettop(l) != 2) {
        return luaL_error(l, "wrong number of arguments");
    }

    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    d = (dev_crow *)lua_touserdata(l, 1);
    s = luaL_checkstring(l, 2);
    lua_settop(l, 0);

    dev_crow_send(d, s);

    return 0;
}

int _serial_send(lua_State *l) {
    struct dev_serial *d;
    const char *s;

    if (lua_gettop(l) != 2) {
        return luaL_error(l, "wrong number of arguments");
    }

    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    d = (struct dev_serial *)lua_touserdata(l, 1);
    size_t len = 0;
    s = luaL_checklstring(l, 2, &len);
    lua_settop(l, 0);

    dev_serial_send(d, s, len);

    return 0;
}

/***
 * midi: send
 * @function midi_send
 */
int _midi_send(lua_State *l) {
    struct dev_midi *md;
    size_t nbytes;
    uint8_t *data;

    lua_check_num_args(2);

    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    md = (dev_midi *)lua_touserdata(l, 1);

    luaL_checktype(l, 2, LUA_TTABLE);
    nbytes = lua_rawlen(l, 2);
    data = (uint8_t *)malloc(nbytes);

    for (unsigned int i = 1; i <= nbytes; i++) {
        lua_pushinteger(l, i);
        lua_gettable(l, 2);

        // TODO: lua_isnumber
        data[i - 1] = lua_tointeger(l, -1);
        lua_pop(l, 1);
    }

    dev_midi_send(md, data, nbytes);
    free(data);

    return 0;
}

/***
 * midi: clock_receive
 * @function midi_receive
 */
int _midi_clock_receive(lua_State *l) {
    struct dev_midi *md;
    lua_check_num_args(2);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    md = (dev_midi *)lua_touserdata(l, 1);
    int enabled = lua_tointeger(l, 2);
    md->clock_enabled = enabled > 0;
    // fprintf(stderr, "set clock_enabled to %d on device %p\n", enabled, md);
    return 0;
}

#ifdef NORNS_LINUX_DESKTOP
static bool monome_alive(struct dev_monome *md, const char *fn) {
    if (md != NULL && dev_list_has_monome(md)) {
        return true;
    }
    static int said = 0;
    if (said < 5) {
        said++;
        fprintf(stderr, "weaver: %s: this grid or arc is gone (a script kept a removed device); the call is ignored\n", fn);
    }
    return false;
}
#endif

/***
 * grid: set led
 * @function grid_set_led
 * @param dev grid device
 * @param x x
 * @param y y
 * @param z level (0-15)
 */
int _grid_set_led(lua_State *l) {
    lua_check_num_args(5);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_set_led")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int x = (int)luaL_checkinteger(l, 2) - 1; // convert from 1-base
    int y = (int)luaL_checkinteger(l, 3) - 1; // convert from 1-base
    int z = (int)luaL_checkinteger(l, 4);     // don't convert value!
    bool rel = lua_toboolean(l, 5);
    dev_monome_grid_set_led(md, x, y, z, rel);
    lua_settop(l, 0);
    return 0;
}

int _arc_set_led(lua_State *l) {
    lua_check_num_args(5);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_arc_set_led")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int n = (int)luaL_checkinteger(l, 2) - 1; // convert from 1-base
    int x = (int)luaL_checkinteger(l, 3) - 1; // convert from 1-base
    int val = (int)luaL_checkinteger(l, 4);   // don't convert value!
    bool rel = lua_toboolean(l, 5);
    dev_monome_arc_set_led(md, n, x, val, rel);
    lua_settop(l, 0);
    return 0;
}

/***
 * grid: set all LEDs
 * @function grid_all_led
 * @param dev grid device
 * @param z level (0-15)
 */
int _grid_all_led(lua_State *l) {
    lua_check_num_args(3);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_all_led")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int z = (int)luaL_checkinteger(l, 2); // don't convert value!
    bool rel = lua_toboolean(l, 3);
    dev_monome_all_led(md, z, rel);
    lua_settop(l, 0);
    return 0;
}

int _arc_all_led(lua_State *l) {
    return _grid_all_led(l);
}

/***
 * grid: set rotation
 * @param dev grid device
 * @param z (rotation 0-3 - or is it 0,90,180,270?)
 */
int _grid_set_rotation(lua_State *l) {
    lua_check_num_args(2);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_set_rotation")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int z = (int)luaL_checkinteger(l, 2); // don't convert value!
    dev_monome_set_rotation(md, z);
    lua_settop(l, 0);
    return 0;
}

/***
 * grid: enable tilt
 * @param dev grid device
 * @param id sensor number
 */
int _grid_tilt_enable(lua_State *l) {
    lua_check_num_args(2);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_tilt_enable")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int id = (int)luaL_checkinteger(l, 2); // don't convert value!
    dev_monome_tilt_enable(md, id);
    lua_settop(l, 0);
    return 0;
}
/***
 * grid: disable tilt
 * @param dev grid device
 * @param id sensor number
 */
int _grid_tilt_disable(lua_State *l) {
    lua_check_num_args(2);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_tilt_disable")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int id = (int)luaL_checkinteger(l, 2); // don't convert value!
    dev_monome_tilt_disable(md, id);
    lua_settop(l, 0);
    return 0;
}

/***
 * monome: refresh
 * @function monome_refresh
 * @param dev grid device
 */
int _monome_refresh(lua_State *l) {
    lua_check_num_args(1);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_monome_refresh")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    dev_monome_refresh(md);
    lua_settop(l, 0);
    return 0;
}

/***
 * monome: intensity
 * @function monome_intensity
 * @param dev device
 */
int _monome_intensity(lua_State *l) {
    lua_check_num_args(2);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_monome_intensity")) {
            lua_settop(l, 0);
        return 0;
    }
#endif
    int i = (int)luaL_checkinteger(l, 2); // don't convert value!
    dev_monome_intensity(md, i);
    lua_settop(l, 0);
    return 0;
}

/***
 * grid: rows
 * @function grid_rows
 * @param dev grid device
 */
int _grid_rows(lua_State *l) {
    lua_check_num_args(1);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_rows")) {
            lua_pushinteger(l, 0);
        return 1;
    }
#endif
    lua_pushinteger(l, dev_monome_grid_rows(md));
    return 1;
}

/***
 * grid: cold
 * @function grid_cols
 * @param dev grid device
 */
int _grid_cols(lua_State *l) {
    lua_check_num_args(1);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    struct dev_monome *md = (dev_monome *)lua_touserdata(l, 1);
#ifdef NORNS_LINUX_DESKTOP
    // a grid or arc that is gone (a stale device a script kept: writing to it is a write into freed memory): ignored, said in the log (docs/port/KNOWN-ISSUES.md 28)
    if (!monome_alive(md, "_grid_cols")) {
            lua_pushinteger(l, 0);
        return 1;
    }
#endif
    lua_pushinteger(l, dev_monome_grid_cols(md));
    return 1;
}

//-- audio processing controls
int _load_engine(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    o_load_engine(s);
    lua_settop(l, 0);
    return 0;
}

int _free_engine(lua_State *l) {
    lua_check_num_args(0);
    o_free_engine();
    lua_settop(l, 0);
    return 0;
}

int _send_command(lua_State *l) {
    int nargs = lua_gettop(l);
    if (nargs < 1) {
        return luaL_error(l, "wrong number of arguments");
    }

    char *cmd = NULL;
    char *fmt = NULL;

    int idx = (int)luaL_checkinteger(l, 1) - 1; // 1-base to 0-base
    // FIXME: this isn't really safe.
    // to make it safe would mean locks, which is bad.
    // might be better to put name/fmt on stack from lua on every call
    cmd = o_get_commands()[idx].name;
    fmt = o_get_commands()[idx].format;

    // FIXME: refactor this, should go in oracle!
    lo_message msg = lo_message_new();

    const char *s;
    int d;
    double f;

    for (int i = 2; i <= nargs; i++) {
        switch (fmt[i - 2]) {
        case 's':
            if (lua_isstring(l, i)) {
                s = lua_tostring(l, i);
                lo_message_add_string(msg, s);
            } else {
                lo_message_free(msg);
                return luaL_error(l, "failed string type check");
            }
            break;
        case 'i':
            if (lua_isnumber(l, i)) {
                d = (int)lua_tonumber(l, i);
                lo_message_add_int32(msg, d);
            } else {
                lo_message_free(msg);
                return luaL_error(l, "failed int type check");
            }
            break;
        case 'f':
            if (lua_isnumber(l, i)) {
                f = lua_tonumber(l, i);
                lo_message_add_float(msg, (float)f);
            } else {
                lo_message_free(msg);
                return luaL_error(l, "failed double type check");
            }
            break;
        default:
            break;
        } /* switch */
    }

    if ((cmd == NULL) || (fmt == NULL)) {
        lo_message_free(msg);
        return luaL_error(l, "null format/command string");
    }

    o_send_command(cmd, msg);
    lo_message_free(msg);
    lua_settop(l, 0);
    return 0;
}

int _request_engine_report(lua_State *l) {
    o_request_engine_report();
    return 0;
}

/***
 * metro: start
 * @function metro_start
 */
int _metro_start(lua_State *l) {
    static int idx = 0;
    double seconds = -1.0; // metro will re-use previous value
    int count = -1;        // default: infinite
    int stage = 0;

    int nargs = lua_gettop(l);

    if (nargs > 0) {
        idx = (int)luaL_checkinteger(l, 1) - 1; // convert from 1-based
    }

    if (nargs > 1) {
        seconds = (double)luaL_checknumber(l, 2);
    }

    if (nargs > 2) {
        count = (int)luaL_checkinteger(l, 3);
    }

    if (nargs > 3) {
        stage = (int)luaL_checkinteger(l, 4) - 1; // convert from 1-based
    }

    metro_start(idx, seconds, count, stage);
    lua_settop(l, 0);
    return 0;
}

/***
 * metro: stop
 * @function metro_stop
 */
int _metro_stop(lua_State *l) {
    lua_check_num_args(1);
    int idx = (int)luaL_checkinteger(l, 1) - 1;
    metro_stop(idx);
    lua_settop(l, 0);
    return 0;
}

/***
 * metro: set time
 * @function metro_set_time
 */
int _metro_set_time(lua_State *l) {
    lua_check_num_args(2);
    int idx = (int)luaL_checkinteger(l, 1) - 1;
    float sec = (float)luaL_checknumber(l, 2);
    metro_set_time(idx, sec);
    lua_settop(l, 0);
    return 0;
}

/***
 * request current time since Epoch
 * @function get_time
 */
int _get_time(lua_State *l) {
    struct timeval tv;
    struct timezone tz;
    gettimeofday(&tv, &tz);
    // returns two results: microseconds, seconds
    lua_pushinteger(l, (lua_Integer)tv.tv_sec);
    lua_pushinteger(l, (lua_Integer)tv.tv_usec);
    return 2;
}

// usleep
int _micro_sleep(lua_State *l) {
    lua_check_num_args(1);
    int usec = (float)luaL_checknumber(l, 1);
    usleep(usec);
    lua_settop(l, 0);
    return 0;
}

//---- c -> lua glue

//--- hardware input:

// helper for calling grid handlers
static inline void _call_grid_handler(int id, int x, int y, int state) {
    _push_norns_func("grid", "key");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushinteger(lvm, x + 1);  // convert to 1-base
    lua_pushinteger(lvm, y + 1);  // convert to 1-base
    lua_pushinteger(lvm, state);
    l_report(lvm, l_docall(lvm, 4, 0));
}

int _clock_schedule_sleep(lua_State *l) {
    lua_check_num_args(2);
    int coro_id = (int)luaL_checkinteger(l, 1);
    double seconds = luaL_checknumber(l, 2);

    if (seconds < 0) {
        seconds = 0;
    }

    clock_scheduler_schedule_sleep(coro_id, seconds);

    return 0;
}

int _clock_schedule_sync(lua_State *l) {
    int coro_id = (int)luaL_checkinteger(l, 1);
    double sync_beat = luaL_checknumber(l, 2);
    double offset = luaL_optnumber(l, 3, 0);

    if (sync_beat <= 0) {
        luaL_error(l, "invalid sync beat: %f", sync_beat);
    } else {
        clock_scheduler_schedule_sync(coro_id, sync_beat, offset);
    }

    return 0;
}

int _clock_cancel(lua_State *l) {
    lua_check_num_args(1);
    int coro_id = (int)luaL_checkinteger(l, 1);
    clock_scheduler_clear(coro_id);
    return 0;
}

int _clock_internal_set_tempo(lua_State *l) {
    lua_check_num_args(1);
    double bpm = luaL_checknumber(l, 1);
    clock_internal_set_tempo(bpm);
    return 0;
}

int _clock_internal_start(lua_State *l) {
    clock_internal_restart();
    return 0;
}

int _clock_internal_stop(lua_State *l) {
    clock_internal_stop();
    return 0;
}

int _clock_crow_in_div(lua_State *l) {
    lua_check_num_args(1);
    int div = (int)luaL_checkinteger(l, 1);
    clock_crow_in_div(div);
    return 0;
}

#if HAVE_ABLETON_LINK
int _clock_link_get_number_of_peers(lua_State *l) {
    uint64_t peers = clock_link_number_of_peers();
    lua_pushinteger(l, (lua_Integer)peers);
    return 1;
}

int _clock_link_set_tempo(lua_State *l) {
    lua_check_num_args(1);
    double bpm = luaL_checknumber(l, 1);
    clock_link_set_tempo(bpm);
    return 0;
}

int _clock_link_set_quantum(lua_State *l) {
    lua_check_num_args(1);
    double quantum = luaL_checknumber(l, 1);
    clock_link_set_quantum(quantum);
    return 0;
}

int _clock_link_set_transport_start(lua_State *l) {
    clock_link_set_transport_start();
    return 0;
}

int _clock_link_set_transport_stop(lua_State *l) {
    clock_link_set_transport_stop();
    return 0;
}

int _clock_link_set_start_stop_sync(lua_State *l) {
    lua_check_num_args(1);
    bool enabled = lua_toboolean(l, 1);
    clock_link_set_start_stop_sync(enabled);
    return 0;
}
#endif

int _clock_set_source(lua_State *l) {
    lua_check_num_args(1);
    int source = (int)luaL_checkinteger(l, 1);
    clock_set_source((clock_source_t)source);
    return 0;
}

int _clock_get_time_beats(lua_State *l) {
    lua_pushnumber(l, clock_get_beats());
    return 1;
}

int _clock_get_tempo(lua_State *l) {
    lua_pushnumber(l, clock_get_tempo());
    return 1;
}

int _audio_get_cpu_load(lua_State *l) {
    lua_pushnumber(l, jack_client_get_cpu_load());
    return 1;
}

int _audio_get_xrun_count(lua_State *l) {
    lua_pushnumber(l, jack_client_get_xrun_count());
    return 1;
}

static int _push_port_list(lua_State *l, const char **names) {
    const char **element = names;
    int index = 1;

    lua_newtable(l);

    if (element != NULL) {
        while (*element != NULL) {
            lua_pushstring(l, *element);
            lua_rawseti(l, -2, index);
            ++index;
            ++element;
        }
    }

    jack_client_free_port_list(names);
    return 1;
}

int _audio_get_input_ports(lua_State *l) {
    return _push_port_list(l, jack_client_get_input_ports());
}

int _audio_get_output_ports(lua_State *l) {
    return _push_port_list(l, jack_client_get_output_ports());
}

int _audio_get_port_connections(lua_State *l) {
    lua_check_num_args(1);
    const char *port = lua_tostring(l, 1);
    return _push_port_list(l, jack_client_get_port_connections(port));
}

int _audio_connect(lua_State *l) {
    lua_check_num_args(2);
    const char *source = lua_tostring(l, 1);
    const char *destination = lua_tostring(l, 2);
    lua_pushboolean(l, jack_client_connect(source, destination));
    return 1;
}

int _audio_disconnect(lua_State *l) {
    lua_check_num_args(2);
    const char *source = lua_tostring(l, 1);
    const char *destination = lua_tostring(l, 2);
    lua_pushboolean(l, jack_client_disconnect(source, destination));
    return 1;
}

int _cpu_time_start_timer(lua_State *l) {
    cpu_time_start();
    return 0;
}

int _cpu_time_get_delta(lua_State *l) {
    lua_pushnumber(l, cpu_time_get_delta_ns());
    return 1;
}

int _wall_time_start_timer(lua_State *l) {
    wall_time_start();
    return 0;
}

int _wall_time_get_delta(lua_State *l) {
    lua_pushnumber(l, wall_time_get_delta_ns());
    return 1;
}

//--------------------------------------------------
//--- define lua handlers for system callbacks

void w_handle_monome_add(void *mdev) {
    struct dev_monome *md = (struct dev_monome *)mdev;
    int id = md->dev.id;
#ifdef NORNS_LINUX_DESKTOP
    // another process (serialosc) on this grid's serial port? one log line, a note on the device window
    serialosc_device_added(id, md->dev.path, md->dev.serial);
    {
        lua_getglobal(lvm, "_norns");
        lua_getfield(lvm, -1, "grid_conflict_changed");
        lua_remove(lvm, -2);
        if (lua_isfunction(lvm, -1)) {
            l_report(lvm, l_docall(lvm, 0, 0));
        } else {
            lua_pop(lvm, 1);
        }
    }
#endif
    const char *serial = md->dev.serial;
    const char *name = md->dev.name;
    _push_norns_func("monome", "add");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushstring(lvm, serial);
    lua_pushstring(lvm, name);
    lua_pushlightuserdata(lvm, mdev);
    l_report(lvm, l_docall(lvm, 4, 0));
}

void w_handle_monome_remove(int id) {
#ifdef NORNS_LINUX_DESKTOP
    serialosc_device_removed(id);
    {
        // the note of serialosc follows the device list: looked at again now
        lua_getglobal(lvm, "_norns");
        lua_getfield(lvm, -1, "grid_conflict_changed");
        lua_remove(lvm, -2);
        if (lua_isfunction(lvm, -1)) {
            l_report(lvm, l_docall(lvm, 0, 0));
        } else {
            lua_pop(lvm, 1);
        }
    }
#endif
    _push_norns_func("monome", "remove");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    l_report(lvm, l_docall(lvm, 1, 0));
}

void w_handle_grid_key(int id, int x, int y, int state) {
    _call_grid_handler(id, x, y, state > 0);
}

void w_handle_grid_tilt(int id, int sensor, int x, int y, int z) {
    _push_norns_func("grid", "tilt");
    lua_pushinteger(lvm, id + 1);     // convert to 1-base
    lua_pushinteger(lvm, sensor + 1); // convert to 1-base
    lua_pushinteger(lvm, x + 1);      // convert to 1-base
    lua_pushinteger(lvm, y + 1);      // convert to 1-base
    lua_pushinteger(lvm, z + 1);
    l_report(lvm, l_docall(lvm, 5, 0));
}

void w_handle_arc_encoder_delta(int id, int n, int delta) {
    _push_norns_func("arc", "delta");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushinteger(lvm, n + 1);  // convert to 1-base
    lua_pushinteger(lvm, delta);
    l_report(lvm, l_docall(lvm, 3, 0));
}

void w_handle_arc_encoder_key(int id, int n, int state) {
    _push_norns_func("arc", "key");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushinteger(lvm, n + 1);  // convert to 1-base
    lua_pushinteger(lvm, state);
    l_report(lvm, l_docall(lvm, 3, 0));
}

void w_handle_hid_add(void *p) {
    struct dev_hid *dev = (struct dev_hid *)p;
    struct dev_common *base = (struct dev_common *)p;
    int id = base->id;

    _push_norns_func("hid", "add");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushstring(lvm, base->name);

    // push table of event types
    int ntypes = dev->num_types;
    lua_createtable(lvm, ntypes, 0);
    for (int i = 0; i < ntypes; i++) {
        lua_pushinteger(lvm, dev->types[i]);
        lua_rawseti(lvm, -2, i + 1);
    }

    // table of tables of event codes
    lua_createtable(lvm, ntypes, 0);
    for (int i = 0; i < ntypes; i++) {
        int ncodes = dev->num_codes[i];
        lua_createtable(lvm, ncodes, 0);
        for (int j = 0; j < ncodes; j++) {
            lua_pushinteger(lvm, dev->codes[i][j]);
            lua_rawseti(lvm, -2, j + 1);
        }
        lua_rawseti(lvm, -2, i + 1);
    }

    lua_pushlightuserdata(lvm, dev);
    lua_pushstring(lvm, dev->guid);
    l_report(lvm, l_docall(lvm, 6, 0));
}

void w_handle_hid_remove(int id) {
    _push_norns_func("hid", "remove");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    l_report(lvm, l_docall(lvm, 1, 0));
}

void w_handle_hid_event(int id, uint8_t type, dev_code_t code, int value) {
    _push_norns_func("hid", "event");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushinteger(lvm, type);
    lua_pushinteger(lvm, code);
    lua_pushinteger(lvm, value);
    l_report(lvm, l_docall(lvm, 4, 0));
}

void w_handle_crow_add(void *p) {
    struct dev_crow *dev = (struct dev_crow *)p;
    struct dev_common *base = (struct dev_common *)p;
    int id = base->id;

    _push_norns_func("crow", "add");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushstring(lvm, base->name);
    lua_pushlightuserdata(lvm, dev);
    l_report(lvm, l_docall(lvm, 3, 0));
}

void w_handle_crow_remove(int id) {
    _push_norns_func("crow", "remove");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    l_report(lvm, l_docall(lvm, 1, 0));
}

void w_handle_crow_event(void *dev, int id) {
    struct dev_crow *d = (struct dev_crow *)dev;
    _push_norns_func("crow", "event");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushstring(lvm, d->line);
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_serial_config(char *path, char *name, char *vendor, char *model, char *serial, char *interface) {
    _push_norns_func("serial", "match");
    lua_pushstring(lvm, vendor);
    lua_pushstring(lvm, model);
    lua_pushstring(lvm, serial);
    lua_pushstring(lvm, interface);
    l_report(lvm, l_docall(lvm, 4, 1));
    if (lua_isnil(lvm, -1)) {
        fprintf(stderr, "no serial handler found for device %s at %s\n", name, path);
        return;
    }
    if (!lua_isstring(lvm, -1)) {
        fprintf(stderr, "serial handler id expected, got %s\n", lua_typename(lvm, lua_type(lvm, -1)));
        return;
    }

    dev_list_add(DEV_TYPE_SERIAL, path, strdup(name != NULL ? name : "unknown"), lvm);
}

void w_handle_serial_add(void *p) {
    struct dev_serial *dev = (struct dev_serial *)p;
    struct dev_common *base = (struct dev_common *)p;
    int id = base->id;

    _push_norns_func("serial", "add");
    lua_pushstring(lvm, dev->handler_id);
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushstring(lvm, base->name);
    lua_pushlightuserdata(lvm, dev);
    l_report(lvm, l_docall(lvm, 4, 0));
}

void w_handle_serial_remove(uint32_t id, char *handler_id) {
    _push_norns_func("serial", "remove");
    lua_pushstring(lvm, handler_id);
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_serial_event(void *dev, uint32_t id, char *data, ssize_t len) {
    struct dev_serial *d = (struct dev_serial *)dev;
    _push_norns_func("serial", "event");
    lua_pushstring(lvm, d->handler_id);
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushlstring(lvm, data, len);
    l_report(lvm, l_docall(lvm, 3, 0));
}

void w_handle_midi_add(void *p) {
    struct dev_midi *dev = (struct dev_midi *)p;
    struct dev_common *base = (struct dev_common *)p;
    int id = base->id;

    _push_norns_func("midi", "add");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_pushstring(lvm, base->name);
    lua_pushlightuserdata(lvm, dev);
#ifdef NORNS_LINUX_DESKTOP
    // the fourth argument: this is the JACK MIDI device, the "virtual" device of the desktop (in and out): it takes the first free vport like a real device
    lua_pushboolean(lvm, base->path != NULL && strcmp(base->path, JACK_MIDI_PATH) == 0);
    l_report(lvm, l_docall(lvm, 4, 0));
#else
    l_report(lvm, l_docall(lvm, 3, 0));
#endif
}

void w_handle_midi_remove(int id) {
    _push_norns_func("midi", "remove");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    l_report(lvm, l_docall(lvm, 1, 0));
}

void w_handle_midi_event(int id, uint8_t *data, size_t nbytes) {
    _push_norns_func("midi", "event");
    lua_pushinteger(lvm, id + 1); // convert to 1-base
    lua_createtable(lvm, nbytes, 0);
    for (size_t i = 0; i < nbytes; i++) {
        lua_pushinteger(lvm, data[i]);
        lua_rawseti(lvm, -2, i + 1);
    }
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_osc_event(char *from_host, char *from_port, char *path, lo_message msg) {
    const char *types = NULL;
    int argc;
    lo_arg **argv = NULL;

    types = lo_message_get_types(msg);
    argc = lo_message_get_argc(msg);
    argv = lo_message_get_argv(msg);

    _push_norns_func("osc", "event");

    lua_pushstring(lvm, path);

    lua_createtable(lvm, argc, 0);
    for (int i = 0; i < argc; i++) {
        switch (types[i]) {
        case LO_INT32:
            lua_pushinteger(lvm, argv[i]->i);
            break;
        case LO_FLOAT:
            lua_pushnumber(lvm, argv[i]->f);
            break;
        case LO_STRING:
            lua_pushstring(lvm, &argv[i]->s);
            break;
        case LO_BLOB:
            lua_pushlstring(lvm, (const char *)lo_blob_dataptr((lo_blob)argv[i]),
                            lo_blob_datasize((lo_blob)argv[i]));
            break;
        case LO_INT64:
            lua_pushinteger(lvm, argv[i]->h);
            break;
        case LO_DOUBLE:
            lua_pushnumber(lvm, argv[i]->d);
            break;
        case LO_SYMBOL:
            lua_pushstring(lvm, &argv[i]->S);
            break;
        case LO_CHAR:
            lua_pushlstring(lvm, (const char *)&argv[i]->c, 1);
            break;
        case LO_MIDI:
            lua_pushlstring(lvm, (const char *)&argv[i]->m, 4);
            break;
        case LO_TRUE:
            lua_pushboolean(lvm, 1);
            break;
        case LO_FALSE:
            lua_pushboolean(lvm, 0);
            break;
        case LO_NIL:
            lua_pushnil(lvm);
            break;
        case LO_INFINITUM:
            lua_pushnumber(lvm, INFINITY);
            break;
        default:
            fprintf(stderr, "unknown osc typetag: %c\n", types[i]);
            lua_pushnil(lvm);
            break;
        } /* switch */
        lua_rawseti(lvm, -2, i + 1);
    }

    lua_createtable(lvm, 2, 0);
    lua_pushstring(lvm, from_host);
    lua_rawseti(lvm, -2, 1);
    lua_pushstring(lvm, from_port);
    lua_rawseti(lvm, -2, 2);

    l_report(lvm, l_docall(lvm, 3, 0));
}

// helper for pushing array of c strings
static inline void _push_string_array(const char **arr, const int n) {
    // push a table of strings
    lua_createtable(lvm, n, 0);
    for (int i = 0; i < n; i++) {
        lua_pushstring(lvm, arr[i]);
        lua_rawseti(lvm, -2, i + 1);
    }
    // push count of entries
    lua_pushinteger(lvm, n);
}

// audio engine report handlers
void w_handle_engine_report(const char **arr, const int n) {
    _push_norns_func("report", "engines");
    _push_string_array(arr, n);
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_startup_ready_ok() {
    _push_norns_func("startup_status", "ok");
    l_report(lvm, l_docall(lvm, 0, 0));
}

void w_handle_startup_ready_timeout() {
    _push_norns_func("startup_status", "timeout");
    l_report(lvm, l_docall(lvm, 0, 0));
}

// helper: push table of commands
// each entry is a subtatble: {name, format}
static void _push_commands() {
    o_lock_descriptors();
    const struct engine_command *p = o_get_commands();
    const int n = o_get_num_commands();
    lua_createtable(lvm, n, 0);
    for (int i = 0; i < n; i++) {
        // create subtable on stack
        lua_createtable(lvm, 2, 0);
        // put command string on stack; assign to subtable, pop
        lua_pushstring(lvm, p[i].name);
        lua_rawseti(lvm, -2, 1);
        // put format string on stack; assign to subtable, pop
        lua_pushstring(lvm, p[i].format);
        lua_rawseti(lvm, -2, 2);
        // subtable is on stack; assign to master table and pop
        lua_rawseti(lvm, -2, i + 1);
    }
    o_unlock_descriptors();
    lua_pushinteger(lvm, n);
}

// helper: push table of polls
// each entry is a subtable: { name, type }
// FIXME: this is silly, just use full format specification as for commands
static void _push_polls() {
    o_lock_descriptors();
    const struct engine_poll *p = o_get_polls();
    const int n = o_get_num_polls();
    lua_createtable(lvm, n, 0);
    for (int i = 0; i < n; ++i) {
        // create subtable on stack
        lua_createtable(lvm, 2, 0);
        // put poll index on stack; assign to subtable, pop
        lua_pushinteger(lvm, i + 1); // convert to 1-base
        lua_rawseti(lvm, -2, 1);
        // put poll name on stack; assign to subtable, pop
        lua_pushstring(lvm, p[i].name);
        lua_rawseti(lvm, -2, 2);
        /// FIXME: just use a format string....
        if (p[i].type == POLL_TYPE_VALUE) {
            lua_pushstring(lvm, "value");
        } else {
            lua_pushstring(lvm, "data");
        }
        // put type string on stack; assign to subtable, pop
        lua_rawseti(lvm, -2, 3);
        // subtable is on stack; assign to master table and pop
        lua_rawseti(lvm, -2, i + 1); // convert to 1-base
    }
    o_unlock_descriptors();
    lua_pushinteger(lvm, n);
}

void w_handle_engine_loaded() {
    _push_norns_func("report", "commands");
    _push_commands();
    l_report(lvm, l_docall(lvm, 2, 0));

    _push_norns_func("report", "polls");
    _push_polls();
    l_report(lvm, l_docall(lvm, 2, 0));

    _push_norns_func("report", "did_engine_load");
    l_report(lvm, l_docall(lvm, 0, 0));
    // TODO
    // _push_params();
}

// metro handler
void w_handle_metro(const int idx, const int stage) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "metro");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, idx + 1);   // convert to 1-based
    lua_pushinteger(lvm, stage + 1); // convert to 1-based
    l_report(lvm, l_docall(lvm, 2, 0));
}

// clock handlers
void w_handle_clock_resume(const int coro_id, double value) {
    lua_getglobal(lvm, "clock");
    lua_getfield(lvm, -1, "resume");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, coro_id);
    lua_pushnumber(lvm, value);
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_clock_start() {
    _push_norns_func("clock", "start");
    l_report(lvm, l_docall(lvm, 0, 0));
}

void w_handle_clock_stop() {
    _push_norns_func("clock", "stop");
    l_report(lvm, l_docall(lvm, 0, 0));
}

// gpio handler
void w_handle_key(const int n, const int val) {
#ifdef NORNS_SDL_BRIDGE
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_KEY, n, val);
#endif
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "key");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, n);
    lua_pushinteger(lvm, val);
    l_report(lvm, l_docall(lvm, 2, 0));
}

// macOS window: a button on the device (lua/core/menu.lua _norns.window_button)
void w_handle_window_button(const int n) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "window_button");
    lua_remove(lvm, -2);
    if (!lua_isfunction(lvm, -1)) {
        lua_pop(lvm, 1);
        return;
    }
    lua_pushinteger(lvm, n);
    l_report(lvm, l_docall(lvm, 1, 0));
}

// gpio handler
void w_handle_enc(const int n, const int delta) {
#ifdef NORNS_SDL_BRIDGE
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ENC, n, delta);
#endif
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "enc");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, n);
    lua_pushinteger(lvm, delta);
    l_report(lvm, l_docall(lvm, 2, 0));
}

// system/battery
void w_handle_battery(const int percent, const int current) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "battery");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, percent);
    lua_pushinteger(lvm, current);
    l_report(lvm, l_docall(lvm, 2, 0));
}

// system/power
void w_handle_power(const int present) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "power");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, present);
    l_report(lvm, l_docall(lvm, 1, 0));
}

// stat
void w_handle_stat(const uint32_t disk, const uint16_t temp, const uint16_t cpu,
                   const uint16_t cpu1, const uint16_t cpu2, const uint16_t cpu3, const uint16_t cpu4) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "stat");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, disk);
    lua_pushinteger(lvm, temp);
    lua_pushinteger(lvm, cpu);
    lua_pushinteger(lvm, cpu1);
    lua_pushinteger(lvm, cpu2);
    lua_pushinteger(lvm, cpu3);
    lua_pushinteger(lvm, cpu4);
    l_report(lvm, l_docall(lvm, 7, 0));
}

void w_handle_poll_value(int idx, float val) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "poll");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, idx + 1); // convert to 1-base
    lua_pushnumber(lvm, val);
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_poll_data(int idx, int size, uint8_t *data) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "poll");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, idx + 1); // convert index to 1-based
    lua_createtable(lvm, size, 0);
    // FIXME: would like a better way of passing a byte array to lua!
    for (int i = 0; i < size; ++i) {
        lua_pushinteger(lvm, data[i]);
        lua_rawseti(lvm, -2, 1);
    }
    lua_pushinteger(lvm, size);
    l_report(lvm, l_docall(lvm, 2, 0));
}

// argument is an array of 12 bytes
void w_handle_poll_io_levels(uint8_t *levels) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "vu");
    lua_remove(lvm, -2);
    for (int i = 0; i < 12; ++i) {
        lua_pushinteger(lvm, levels[i]);
    }
    l_report(lvm, l_docall(lvm, 12, 0));
}

void w_handle_poll_softcut_phase(int idx, float val) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "softcut_phase");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, idx + 1);
    lua_pushnumber(lvm, val);
    l_report(lvm, l_docall(lvm, 2, 0));
}

void w_handle_tape_status(int play_state, float play_pos_s, float play_len_s, int rec_state, float rec_pos_s, int loop_enabled) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "tape_status");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, play_state);
    lua_pushnumber(lvm, play_pos_s);
    lua_pushnumber(lvm, play_len_s);
    lua_pushinteger(lvm, rec_state);
    lua_pushnumber(lvm, rec_pos_s);
    lua_pushinteger(lvm, loop_enabled);
    l_report(lvm, l_docall(lvm, 6, 0));
}

void w_handle_tape_play_file(const char *path) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "tape_play_file");
    lua_remove(lvm, -2);
    if (path) {
        lua_pushstring(lvm, path);
        l_report(lvm, l_docall(lvm, 1, 0));
    } else {
        lua_pushnil(lvm);
        l_report(lvm, l_docall(lvm, 1, 0));
    }
}

void w_handle_tape_rec_file(const char *path) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "tape_rec_file");
    lua_remove(lvm, -2);
    if (path) {
        lua_pushstring(lvm, path);
        l_report(lvm, l_docall(lvm, 1, 0));
    } else {
        lua_pushnil(lvm);
        l_report(lvm, l_docall(lvm, 1, 0));
    }
}

void w_handle_softcut_render(int idx, float sec_per_sample, float start, size_t size, float *data) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "softcut_render");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, idx + 1);
    lua_pushnumber(lvm, start);
    lua_pushnumber(lvm, sec_per_sample);
    lua_createtable(lvm, size, 0);
    for (size_t i = 0; i < size; ++i) {
        lua_pushnumber(lvm, data[i]);
        lua_rawseti(lvm, -2, i + 1);
    }
    l_report(lvm, l_docall(lvm, 4, 0));
}

void w_handle_softcut_position(int idx, float pos) {
    lua_getglobal(lvm, "_norns");
    lua_getfield(lvm, -1, "softcut_position");
    lua_remove(lvm, -2);
    lua_pushinteger(lvm, idx + 1);
    lua_pushnumber(lvm, pos);
    l_report(lvm, l_docall(lvm, 2, 0));
}

// handle system command capture
void w_handle_system_cmd(char *capture, const int cb_ref) {
    lua_rawgeti(lvm, LUA_REGISTRYINDEX, cb_ref);
    lua_pushstring(lvm, capture != NULL ? capture : "");
    l_report(lvm, l_docall(lvm, 1, 0));
    // free the callback ref created in _system_cmd
    luaL_unref(lvm, LUA_REGISTRYINDEX, cb_ref);
}

// handle detached system action launch result. ok reports the launch, not how
// the action ended
void w_handle_system_cmd_done(bool ok, char *err, const int cb_ref) {
    lua_rawgeti(lvm, LUA_REGISTRYINDEX, cb_ref);
    lua_pushboolean(lvm, ok);
    if (err != NULL) {
        lua_pushstring(lvm, err);
    } else {
        lua_pushnil(lvm);
    }
    l_report(lvm, l_docall(lvm, 2, 0));
    // free the callback ref created in _system_action
    luaL_unref(lvm, LUA_REGISTRYINDEX, cb_ref);
}

void w_handle_screen_refresh() {
    lua_getglobal(lvm, "refresh");
    l_report(lvm, l_docall(lvm, 0, 0));
}

void w_handle_custom_weave(struct event_custom *ev) {
    // call the externally defined `op` function passing in the current lua
    // state
    ev->ops->weave(lvm, ev->value, ev->context);
}

// helper: set poll given by lua to given state
static int poll_set_state(lua_State *l, bool val) {
    lua_check_num_args(1);
    int idx = (int)luaL_checkinteger(l, 1) - 1; // convert from 1-based
    o_set_poll_state(idx, val);
    lua_settop(l, 0);
    return 0;
}

int _start_poll(lua_State *l) {
    return poll_set_state(l, true);
}

int _stop_poll(lua_State *l) {
    return poll_set_state(l, false);
}

int _set_poll_time(lua_State *l) {
    lua_check_num_args(2);
    int idx = (int)luaL_checkinteger(l, 1) - 1; // convert from 1-based
    float val = (float)luaL_checknumber(l, 2);
    o_set_poll_time(idx, val);
    lua_settop(l, 0);
    return 0;
}

int _request_poll_value(lua_State *l) {
    lua_check_num_args(1);
    int idx = (int)luaL_checkinteger(l, 1) - 1; // convert from 1-based
    o_request_poll_value(idx);
    lua_settop(l, 0);
    return 0;
}

// audio context control
int _set_level_adc(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_adc(val);
    lua_settop(l, 0);
    return 0;
}

int _set_level_dac(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_dac(val);
    lua_settop(l, 0);
    return 0;
}

int _set_level_ext(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_ext(val);
    lua_settop(l, 0);
    return 0;
}

int _set_level_monitor(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_monitor(val);
    lua_settop(l, 0);
    return 0;
}

int _set_monitor_mix_mono(lua_State *l) {
    o_set_monitor_mix_mono();
    return 0;
}

int _set_monitor_mix_stereo(lua_State *l) {
    o_set_monitor_mix_stereo();
    return 0;
}

int _set_audio_pitch_on(lua_State *l) {
    o_set_audio_pitch_on();
    return 0;
}

int _set_audio_pitch_off(lua_State *l) {
    o_set_audio_pitch_off();
    return 0;
}

int _set_level_tape(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_tape(val);
    lua_settop(l, 0);
    return 0;
}

int _tape_rec_open(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    o_tape_rec_open((char *)s);
    lua_settop(l, 0);
    return 0;
}

int _tape_rec_start(lua_State *l) {
    o_tape_rec_start();
    return 0;
}

int _tape_rec_pause(lua_State *l) {
    lua_check_num_args(1);
    int paused;
    if (lua_isboolean(l, 1)) {
        paused = lua_toboolean(l, 1);
    } else {
        paused = (int)luaL_checknumber(l, 1) != 0 ? 1 : 0;
    }
    o_tape_rec_pause(paused);
    return 0;
}

int _tape_rec_stop(lua_State *l) {
    o_tape_rec_stop();
    return 0;
}

int _tape_play_open(lua_State *l) {
    lua_check_num_args(1);
    const char *s = luaL_checkstring(l, 1);
    o_tape_play_open((char *)s);
    lua_settop(l, 0);
    return 0;
}

int _tape_play_start(lua_State *l) {
    o_tape_play_start();
    return 0;
}

int _tape_play_pause(lua_State *l) {
    lua_check_num_args(1);
    int paused;
    if (lua_isboolean(l, 1)) {
        paused = lua_toboolean(l, 1);
    } else {
        paused = (int)luaL_checknumber(l, 1) != 0 ? 1 : 0;
    }
    o_tape_play_pause(paused);
    return 0;
}

int _tape_play_stop(lua_State *l) {
    o_tape_play_stop();
    return 0;
}

int _tape_play_loop(lua_State *l) {
    lua_check_num_args(1);
    int enabled;
    if (lua_isboolean(l, 1)) {
        enabled = lua_toboolean(l, 1);
    } else {
        enabled = (int)luaL_checknumber(l, 1) != 0 ? 1 : 0;
    }
    o_tape_play_loop(enabled);
    return 0;
}

int _tape_pause(lua_State *l) {
    o_tape_pause();
    return 0;
}

int _tape_resume(lua_State *l) {
    o_tape_resume();
    return 0;
}

int _tape_loop(lua_State *l) {
    lua_check_num_args(1);
    int enabled;
    if (lua_isboolean(l, 1)) {
        enabled = lua_toboolean(l, 1);
    } else {
        enabled = (int)luaL_checknumber(l, 1) != 0 ? 1 : 0;
    }
    o_tape_loop(enabled);
    return 0;
}

int _poll_start_vu(lua_State *l) {
    o_poll_start_vu();
    return 0;
}

int _poll_stop_vu(lua_State *l) {
    o_poll_stop_vu();
    return 0;
}

int _poll_start_cut_phase(lua_State *l) {
    o_poll_start_cut_phase();
    return 0;
}

int _poll_stop_cut_phase(lua_State *l) {
    o_poll_stop_cut_phase();
    return 0;
}

int _poll_start_tape(lua_State *l) {
    (void)l;
    o_poll_start_tape();
    return 0;
}

int _poll_stop_tape(lua_State *l) {
    (void)l;
    o_poll_stop_tape();
    return 0;
}

int _cut_enable(lua_State *l) {
    lua_check_num_args(2);
    int idx = (int)luaL_checkinteger(l, 1) - 1;
    float val = (float)luaL_checknumber(l, 2);
    o_cut_enable(idx, val);
    return 0;
}

int _set_level_adc_cut(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_adc_cut(val);
    return 0;
}

int _set_level_ext_cut(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_ext_cut(val);
    return 0;
}

int _set_level_tape_cut(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_tape_cut(val);
    return 0;
}

int _set_level_cut_rev(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_cut_rev(val);
    return 0;
}

int _set_level_cut_master(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_cut_master(val);
    return 0;
}

int _set_level_cut(lua_State *l) {
    lua_check_num_args(2);
    int idx = (int)luaL_checkinteger(l, 1) - 1;
    float val = (float)luaL_checknumber(l, 2);
    o_set_level_cut(idx, val);
    return 0;
}

int _set_level_cut_cut(lua_State *l) {
    lua_check_num_args(3);
    int src = (int)luaL_checkinteger(l, 1) - 1;
    int dest = (int)luaL_checkinteger(l, 2) - 1;
    float val = (float)luaL_checknumber(l, 3);
    o_set_level_cut_cut(src, dest, val);
    return 0;
}

int _set_pan_cut(lua_State *l) {
    lua_check_num_args(2);
    int idx = (int)luaL_checkinteger(l, 1) - 1;
    float val = (float)luaL_checknumber(l, 2);
    o_set_pan_cut(idx, val);
    return 0;
}

int _cut_buffer_clear(lua_State *l) {
    o_cut_buffer_clear();
    return 0;
}

int _cut_buffer_clear_channel(lua_State *l) {
    lua_check_num_args(1);
    int ch = (int)luaL_checkinteger(l, 1) - 1;
    o_cut_buffer_clear_channel(ch);
    return 0;
}

int _cut_buffer_clear_region(lua_State *l) {
    lua_check_num_args(4);
    float start = (float)luaL_checknumber(l, 1);
    float dur = (float)luaL_checknumber(l, 2);
    float fade = (float)luaL_checknumber(l, 3);
    float preserve = (float)luaL_checknumber(l, 4);
    o_cut_buffer_clear_region(start, dur, fade, preserve);
    return 0;
}

int _cut_buffer_clear_region_channel(lua_State *l) {
    lua_check_num_args(5);
    int ch = (int)luaL_checkinteger(l, 1) - 1;
    float start = (float)luaL_checknumber(l, 2);
    float dur = (float)luaL_checknumber(l, 3);
    float fade_time = (float)luaL_checknumber(l, 4);
    float preserve = (float)luaL_checknumber(l, 5);
    o_cut_buffer_clear_region_channel(ch, start, dur, fade_time, preserve);
    return 0;
}

int _cut_buffer_copy_mono(lua_State *l) {
    lua_check_num_args(8);
    int src_ch = (int)luaL_checkinteger(l, 1) - 1;
    int dst_ch = (int)luaL_checkinteger(l, 2) - 1;
    float src_start = (float)luaL_checknumber(l, 3);
    float dst_start = (float)luaL_checknumber(l, 4);
    float dur = (float)luaL_checknumber(l, 5);
    float fade_time = (float)luaL_checknumber(l, 6);
    float preserve = (float)luaL_checknumber(l, 7);
    int reverse = (int)luaL_checkinteger(l, 8);
    o_cut_buffer_copy_mono(src_ch, dst_ch, src_start, dst_start, dur, fade_time, preserve, reverse);
    return 0;
}

int _cut_buffer_copy_stereo(lua_State *l) {
    lua_check_num_args(6);
    float srcStart = (float)luaL_checknumber(l, 1);
    float dstStart = (float)luaL_checknumber(l, 2);
    float dur = (float)luaL_checknumber(l, 3);
    float fadeTime = (float)luaL_checknumber(l, 4);
    float preserve = (float)luaL_checknumber(l, 5);
    int reverse = (int)luaL_checkinteger(l, 6);
    o_cut_buffer_copy_stereo(srcStart, dstStart, dur, fadeTime, preserve, reverse);
    return 0;
}

int _cut_buffer_read_mono(lua_State *l) {
    lua_check_num_args(8);
    const char *s = luaL_checkstring(l, 1);
    float start_src = (float)luaL_checknumber(l, 2);
    float start_dst = (float)luaL_checknumber(l, 3);
    float dur = (float)luaL_checknumber(l, 4);
    int ch_src = (int)luaL_checkinteger(l, 5) - 1;
    int ch_dst = (int)luaL_checkinteger(l, 6) - 1;
    float preserve = (float)luaL_checknumber(l, 7);
    float mix = (float)luaL_checknumber(l, 8);
    o_cut_buffer_read_mono((char *)s, start_src, start_dst, dur, ch_src, ch_dst, preserve, mix);
    return 0;
}

int _cut_buffer_read_stereo(lua_State *l) {
    lua_check_num_args(6);
    const char *s = luaL_checkstring(l, 1);
    float start_src = (float)luaL_checknumber(l, 2);
    float start_dst = (float)luaL_checknumber(l, 3);
    float dur = (float)luaL_checknumber(l, 4);
    float preserve = (float)luaL_checknumber(l, 5);
    float mix = (float)luaL_checknumber(l, 6);
    o_cut_buffer_read_stereo((char *)s, start_src, start_dst, dur, preserve, mix);
    return 0;
}

int _cut_buffer_write_mono(lua_State *l) {
    lua_check_num_args(4);
    const char *s = luaL_checkstring(l, 1);
    float start = (float)luaL_checknumber(l, 2);
    float dur = (float)luaL_checknumber(l, 3);
    int ch = (int)luaL_checkinteger(l, 4) - 1;
    o_cut_buffer_write_mono((char *)s, start, dur, ch);
    return 0;
}

int _cut_buffer_write_stereo(lua_State *l) {
    lua_check_num_args(3);
    const char *s = luaL_checkstring(l, 1);
    float start = (float)luaL_checknumber(l, 2);
    float dur = (float)luaL_checknumber(l, 3);
    o_cut_buffer_write_stereo((char *)s, start, dur);
    return 0;
}

int _cut_buffer_render(lua_State *l) {
    lua_check_num_args(4);
    int ch = (int)luaL_checkinteger(l, 1) - 1;
    float start = (float)luaL_checknumber(l, 2);
    float dur = (float)luaL_checknumber(l, 3);
    int samples = (int)luaL_checknumber(l, 4);
    o_cut_buffer_render(ch, start, dur, samples);
    return 0;
}

int _cut_query_position(lua_State *l) {
    lua_check_num_args(1);
    int i = (int)luaL_checkinteger(l, 1) - 1;
    o_cut_query_position(i);
    return 0;
}

int _cut_reset(lua_State *l) {
    o_cut_reset();
    return 0;
}

int _set_cut_param(lua_State *l) {
    lua_check_num_args(3);
    const char *s = luaL_checkstring(l, 1);
    int voice = (int)luaL_checkinteger(l, 2) - 1;
    float val = (float)luaL_checknumber(l, 3);
    o_set_cut_param((char *)s, voice, val);
    return 0;
}

int _set_cut_param_ii(lua_State *l) {
    lua_check_num_args(3);
    const char *s = luaL_checkstring(l, 1);
    int a = (int)luaL_checkinteger(l, 2) - 1;
    int b = (int)luaL_checkinteger(l, 3) - 1;
    o_set_cut_param_ii((char *)s, a, b);
    return 0;
}

int _set_cut_param_iif(lua_State *l) {
    lua_check_num_args(4);
    const char *s = luaL_checkstring(l, 1);
    int a = (int)luaL_checkinteger(l, 2) - 1;
    int b = (int)luaL_checkinteger(l, 3) - 1;
    float val = (float)luaL_checknumber(l, 4);
    o_set_cut_param_iif((char *)s, a, b, val);
    return 0;
}

int _set_level_input_cut(lua_State *l) {
    lua_check_num_args(3);
    int ch = (int)luaL_checkinteger(l, 1) - 1;
    int voice = (int)luaL_checkinteger(l, 2) - 1;
    float val = (float)luaL_checknumber(l, 3);
    o_set_level_input_cut(ch, voice, val);
    return 0;
}

// rev effects controls
int _set_rev_on(lua_State *l) {
    o_set_rev_on();
    return 0;
}

int _set_rev_off(lua_State *l) {
    o_set_rev_off();
    return 0;
}

int _set_level_monitor_rev(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_monitor_rev(val);
    return 0;
}

int _set_level_ext_rev(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_ext_rev(val);
    return 0;
}

int _set_level_tape_rev(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_tape_rev(val);
    return 0;
}

int _set_level_rev_dac(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_level_rev_dac(val);
    return 0;
}

int _set_rev_param(lua_State *l) {
    lua_check_num_args(2);
    const char *s = luaL_checkstring(l, 1);
    float val = (float)luaL_checknumber(l, 2);
    o_set_rev_param(s, val);
    return 0;
}

// comp effects controls
int _set_comp_on(lua_State *l) {
    o_set_comp_on();
    return 0;
}

int _set_comp_off(lua_State *l) {
    o_set_comp_off();
    return 0;
}

int _set_comp_mix(lua_State *l) {
    lua_check_num_args(1);
    float val = (float)luaL_checknumber(l, 1);
    o_set_comp_mix(val);
    return 0;
}

int _set_comp_param(lua_State *l) {
    lua_check_num_args(2);
    const char *s = luaL_checkstring(l, 1);
    float val = (float)luaL_checknumber(l, 2);
    o_set_comp_param(s, val);
    return 0;
}

int _start_audio(lua_State *l) {
    norns_hello_start();
    return 0;
}

int _restart_audio(lua_State *l) {
    o_restart_audio();
    norns_hello_start();
    return 0;
}

int _sound_file_inspect(lua_State *l) {
    lua_check_num_args(1);
    const char *path = luaL_checkstring(l, 1);
    struct snd_file_desc desc = snd_file_inspect(path);
    lua_pushinteger(l, desc.channels);
    lua_pushinteger(l, desc.frames);
    lua_pushinteger(l, desc.samplerate);
    return 3;
}

int _system_cmd(lua_State *l) {
    lua_check_num_args(2);
    const char *cmd = luaL_checkstring(l, 1);
    // create a ref to callback to prevent prevent garbage collection
    const int cb_ref = luaL_ref(l, LUA_REGISTRYINDEX);
    bool ok = system_cmd(cmd, cb_ref);
    if (!ok) {
        // no event will fire, so free the ref here
        luaL_unref(l, LUA_REGISTRYINDEX, cb_ref);
    }
    lua_pushboolean(l, ok);
    return 1;
}

int _system_action(lua_State *l) {
    lua_check_num_args(2);
    const char *action = luaL_checkstring(l, 1);
    // create a ref to callback to prevent garbage collection
    const int cb_ref = luaL_ref(l, LUA_REGISTRYINDEX);
    bool ok = system_action(action, cb_ref);
    if (!ok) {
        // unknown action, so no event will fire. free the ref here
        luaL_unref(l, LUA_REGISTRYINDEX, cb_ref);
    }
    lua_pushboolean(l, ok);
    return 1;
}

int _system_glob(lua_State *l) {
    lua_check_num_args(1);
    const char *pattern = luaL_checkstring(l, 1);

    int glob_status = 0;
    int glob_flags = GLOB_MARK | GLOB_TILDE | GLOB_BRACE;
    glob_t g;

    unsigned int i;

    glob_status = glob(pattern, glob_flags, NULL, &g);

    if (glob_status != 0) {
        lua_pushnil(l);
        lua_pushinteger(l, glob_status);
        return 2;
    }

    lua_newtable(l);
    for (i = 1; i <= g.gl_pathc; i++) {
        lua_pushstring(l, g.gl_pathv[i - 1]);
        lua_rawseti(l, -2, i);
    }
    globfree(&g);
    return 1;
}

#ifdef NORNS_WINDOWS
extern "C" int norns_win_listdir(const char *dir, void (*cb)(const char *name, int isdir, void *ud), void *ud);
extern "C" int norns_win_is_dir(const char *path);

struct listdir_state {
    std::vector<std::string> dirs, files;
};

static void listdir_add(const char *name, int isdir, void *ud) {
    listdir_state *st = (listdir_state *)ud;
    if (isdir) {
        st->dirs.push_back(std::string(name) + "/");
    } else {
        st->files.push_back(name);
    }
}

/***
 * true when the name is a folder (a trailing slash is fine)
 * @function path_is_dir
 * @tparam string path
 */
int _path_is_dir(lua_State *l) {
    lua_check_num_args(1);
    lua_pushboolean(l, norns_win_is_dir(luaL_checkstring(l, 1)) != 0);
    return 1;
}

/***
 * names in a folder, folders first (with a "/" after the name), then files; hidden names left out; sorted. nil when it cannot be opened.
 * @function listdir
 * @tparam string path
 */
int _listdir(lua_State *l) {
    lua_check_num_args(1);
    const char *dir = luaL_checkstring(l, 1);
    listdir_state st;
    if (norns_win_listdir(dir, listdir_add, &st) != 0) {
        lua_pushnil(l);
        return 1;
    }
    std::sort(st.dirs.begin(), st.dirs.end());
    std::sort(st.files.begin(), st.files.end());
    lua_newtable(l);
    int i = 1;
    for (const auto &d : st.dirs) {
        lua_pushstring(l, d.c_str());
        lua_rawseti(l, -2, i++);
    }
    for (const auto &f : st.files) {
        lua_pushstring(l, f.c_str());
        lua_rawseti(l, -2, i++);
    }
    return 1;
}

#endif // NORNS_WINDOWS (the list functions above)

#ifdef NORNS_LINUX_DESKTOP
/* ---- M8: extra sample folders. the rules are in platform/common/extfolders.c; here the paths of this home and the Lua shape ---- */
static std::string ext_home(void) {
    const char *h = getenv("NORNS_HOME");
    if (!h || !*h) {
        h = getenv("HOME");
    }
    return h && *h ? h : ".";
}
// the list of ext folders; 0.9.0 called the file extra-folders.conf: an old one is renamed once so that nothing added there is lost
static std::string ext_conf(void) {
    std::string now = ext_home() + "/ext-folders.conf", old = ext_home() + "/extra-folders.conf";
    FILE *f = fopen(now.c_str(), "rb");
    if (f) {
        fclose(f);
    } else if ((f = fopen(old.c_str(), "rb")) != NULL) {
        fclose(f);
        rename(old.c_str(), now.c_str());
    }
    return now;
}
static std::string ext_dust(void) { return ext_home() + "/dust"; }
static std::string ext_audio(void) { return ext_home() + "/dust/audio"; }

/***
 * the ext folders: a list of {name=, path=, state=} with state "ok", "missing" (unplugged, renamed), "nolink" (made again at the next start) or "blocked" (a real folder has that name)
 * @function ext_list
 */
int _ext_list(lua_State *l) {
    static ef_item items[EF_MAX];
    int n = ef_list(ext_conf().c_str(), ext_audio().c_str(), items, EF_MAX);
    static const char *states[] = {"ok", "missing", "nolink", "blocked"};
    lua_newtable(l);
    for (int i = 0; i < n; i++) {
        lua_newtable(l);
        lua_pushstring(l, items[i].name);
        lua_setfield(l, -2, "name");
        lua_pushstring(l, items[i].path);
        lua_setfield(l, -2, "path");
        lua_pushstring(l, states[items[i].state >= 0 && items[i].state <= 3 ? items[i].state : 1]);
        lua_setfield(l, -2, "state");
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}

/***
 * add a folder: returns ok (false = refused), a plain sentence, the link name
 * @function ext_add
 * @tparam string path
 */
int _ext_add(lua_State *l) {
    const char *path = luaL_checkstring(l, 1);
    char msg[400], name[200];
    int r = ef_add(ext_conf().c_str(), ext_audio().c_str(), ext_dust().c_str(), path, msg, sizeof msg, name, sizeof name);
    lua_pushboolean(l, r >= 0);
    lua_pushstring(l, msg);
    lua_pushstring(l, name);
    return 3;
}

/***
 * remove an ext folder's shortcut (never its files): returns ok, a plain sentence
 * @function ext_remove
 * @tparam string name
 */
int _ext_remove(lua_State *l) {
    const char *name = luaL_checkstring(l, 1);
    char msg[400];
    int r = ef_remove(ext_conf().c_str(), ext_audio().c_str(), name, msg, sizeof msg);
    lua_pushboolean(l, r >= 0);
    lua_pushstring(l, msg);
    return 2;
}

/***
 * the folder picker of Windows; the choice comes back as _norns.ext_folder_chosen(path) ("" = cancelled)
 * @function ext_pick
 */
int _ext_pick(lua_State *l) {
    (void)l;
    sdl_bridge_pick_folder();
    return 0;
}

/***
 * at start: the links that are missing are made again; returns how many
 * @function ext_sync
 */
int _ext_sync(lua_State *l) {
    lua_pushinteger(l, ef_sync(ext_conf().c_str(), ext_audio().c_str()));
    return 1;
}

#ifdef VGRID_SWITCH
#ifdef VGRID_SWITCH
/* M45: _norns.grid_peer(dev or nil): the real grid that takes part in the copy of the LEDs at a switch between it and the virtual grid (docs/port/phase-m45.md) */
int _grid_peer(lua_State *l) {
    lua_check_num_args(1);
    if (lua_islightuserdata(l, 1)) {
        struct dev_monome *md = (struct dev_monome *)lua_touserdata(l, 1);
        dev_list_grid_peer_set(md != NULL ? md->dev.path : NULL);
    } else {
        dev_list_grid_peer_set(NULL);
    }
    return 0;
}
#endif
/* M43, tests only (VERDANDI_TEST_HOOKS): a second grid that norns lists like a real one (on = true plugs it in, false plugs it out); returns whether it is there */
int _test_fake_grid(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_test_fake_grid(lua_toboolean(l, 1)));
    return 1;
}
/* a key of that grid: x, y (0-based), down */
int _test_fake_grid_key(lua_State *l) {
    sdl_bridge_test_fake_grid_key((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), lua_toboolean(l, 3));
    return 0;
}
/* the lit keys of that grid: how many (-1: it is not plugged in) and the list as text "x,y=level" */
int _test_fake_grid_leds(lua_State *l) {
    char out[2048];
    int n = sdl_bridge_test_fake_grid_leds(out, sizeof out);
    lua_pushinteger(l, n);
    lua_pushstring(l, out);
    return 2;
}

/* the lit keys of the virtual grid (the window's device): how many (-1: the window is closed) and the list */
int _test_vgrid_leds(lua_State *l) {
    char out[2048];
    int n = sdl_bridge_test_vgrid_leds(out, sizeof out);
    lua_pushinteger(l, n);
    lua_pushstring(l, out);
    return 2;
}
#endif

/* tests only (VERDANDI_TEST_HOOKS): the event the window system sends when a file or folder is dropped on the window */
int _ext_test_drop(lua_State *l) {
    sdl_bridge_test_drop(luaL_checkstring(l, 1));
    return 0;
}

/***
 * the links the old Import made in dust/audio/mac (never copies): a list of {name=, path=, state="ok"|"missing"}; empty where there are none (Windows)
 * @function ext_legacy_list
 */
int _ext_legacy_list(lua_State *l) {
    static ef_item items[EF_MAX * 8];
    int n = ef_legacy_list(ext_audio().c_str(), items, EF_MAX * 8);
    lua_newtable(l);
    for (int i = 0; i < n; i++) {
        lua_newtable(l);
        lua_pushstring(l, items[i].name);
        lua_setfield(l, -2, "name");
        lua_pushstring(l, items[i].path);
        lua_setfield(l, -2, "path");
        lua_pushstring(l, items[i].state == EF_OK ? "ok" : "missing");
        lua_setfield(l, -2, "state");
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}

/***
 * take away one old import link (only a real link; the original and copies are never touched): returns ok, a plain sentence
 * @function ext_legacy_remove
 * @tparam string name
 */
int _ext_legacy_remove(lua_State *l) {
    const char *name = luaL_checkstring(l, 1);
    char msg[400];
    int r = ef_legacy_remove(ext_audio().c_str(), name, msg, sizeof msg);
    lua_pushboolean(l, r >= 0);
    lua_pushstring(l, msg);
    return 2;
}
#endif // NORNS_LINUX_DESKTOP

#ifdef VGRID_SHARE
#include "platform/windows/osc_front/osc_front.h"
#include "platform/windows/osc_front/osc_front_win.h"
/***
 * M57 (Linux too since M71): SHARE GRID / SHARE ARC. kind 0 = the virtual grid, 1 = the virtual arc. on: 1 or 0. returns 1 (on), 0 (off) or -1 (blocked: another program holds UDP port 12002; the reason is in share_status)
 * @function share_set
 */
int _share_set(lua_State *l) {
    int kind = (int)luaL_checkinteger(l, 1);
    // (a number is on when it is not 0: lua_toboolean would take 0 for true. found by the CI probe of windows-m1 47941130403)
    int on = lua_type(l, 2) == LUA_TNUMBER ? lua_tointeger(l, 2) != 0 : lua_toboolean(l, 2);
#ifdef VERDANDI_COMPANION
    if (on) { // plugin stage P1: the companion never starts the SHARE service (UDP 12002 belongs to the standalone)
        lua_pushinteger(l, -1);
        return 1;
    }
#endif
    if (kind < 0 || kind >= OSC_FRONT_KINDS) {
        lua_pushinteger(l, 0);
        return 1;
    }
    osc_front_win_init();
    lua_pushinteger(l, osc_front_set_share(kind, on));
    return 1;
}

/***
 * M57 (Linux too since M71): the switches, "key=value" lines: grid=off|on|blocked: <program>, arc=..., grid_open=0|1, arc_open=0|1
 * @function share_status
 * @treturn string
 */
int _share_status(lua_State *l) {
    char g[160], a[160], text[512];
    osc_front_win_init();
    osc_front_state(OSC_FRONT_GRID, g, sizeof g);
    osc_front_state(OSC_FRONT_ARC, a, sizeof a);
    snprintf(text, sizeof text, "grid=%s\narc=%s\ngrid_open=%d\narc_open=%d\n", g, a, sdl_bridge_share_open(OSC_FRONT_GRID), sdl_bridge_share_open(OSC_FRONT_ARC));
    lua_pushstring(l, text);
    return 1;
}

/***
 * M71: SHARE of a real grid, by its serial (a line of share_real_list). on: 1 or 0. returns 1 (on), 0 (off), -1 (blocked: the reason is in share_real_list) or -2 (no such grid)
 * @function share_real_set
 */
int _share_real_set(lua_State *l) {
    const char *serial = luaL_checkstring(l, 1);
    int on = lua_type(l, 2) == LUA_TNUMBER ? lua_tointeger(l, 2) != 0 : lua_toboolean(l, 2);
#ifdef VERDANDI_COMPANION
    if (on) { // plugin stage P1: no SHARE in the companion
        lua_pushinteger(l, -1);
        return 1;
    }
#endif
    osc_front_win_init();
    lua_pushinteger(l, dev_list_share_real(serial, on));
    return 1;
}

/***
 * M71: the real grids, one line each, tab separated: serial, name, cols, rows, state (off, on, blocked: <program>), plugged (0 or 1), path
 * @function share_real_list
 * @treturn string
 */
int _share_real_list(lua_State *l) {
    static char text[4096];
    osc_front_win_init();
    dev_list_share_real_text(text, sizeof text);
    lua_pushstring(l, text);
    return 1;
}

extern "C" int vgrid_win_fake_grid(int cols, int rows, const char *name);
extern "C" int vgrid_win_fake_key(int index, int x, int y, int down);
extern "C" int vgrid_win_fake_plug(int index, int on);
extern "C" int vgrid_win_fake_leds(int index, char *out, size_t n);
static bool fake_hooks_on(void) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    return e != NULL && strcmp(e, "1") == 0;
}

/***
 * CI only (needs VERDANDI_TEST_HOOKS=1): a fake grid that is listed like a real one (its serial is m100000n) and records what it is sent (<home>/fakedev-grid-N.log)
 * @function fake_grid
 * @tparam integer cols 16 (a 128 or a 256)
 * @tparam integer rows 8 or 16
 * @tparam string name
 * @treturn integer the index of the fake grid (1 to 4), or 0
 */
int _fake_grid(lua_State *l) {
    lua_pushinteger(l, fake_hooks_on() ? vgrid_win_fake_grid((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), luaL_checkstring(l, 3)) : 0);
    return 1;
}

/***
 * CI only: a key of a fake grid goes down or up (x, y 0-based)
 * @function fake_grid_key
 */
int _fake_grid_key(lua_State *l) {
    lua_pushboolean(l, fake_hooks_on() && vgrid_win_fake_key((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), (int)luaL_checkinteger(l, 3), lua_toboolean(l, 4)) != 0);
    return 1;
}

/***
 * CI only (M71): a fake grid is unplugged (on 0) or plugged in again with the same serial and name (on 1)
 * @function fake_grid_plug
 */
int _fake_grid_plug(lua_State *l) {
    lua_pushboolean(l, fake_hooks_on() && vgrid_win_fake_plug((int)luaL_checkinteger(l, 1), lua_toboolean(l, 2)) != 0);
    return 1;
}

/***
 * CI only (M71): the lit keys of a fake grid as "x,y=level" words, and how many there are (-1: the grid is not plugged in)
 * @function fake_grid_leds
 * @treturn string
 * @treturn integer
 */
int _fake_grid_leds(lua_State *l) {
    char out[2048];
    int n = fake_hooks_on() ? vgrid_win_fake_leds((int)luaL_checkinteger(l, 1), out, sizeof out) : -1;
    lua_pushstring(l, n >= 0 ? out : "");
    lua_pushinteger(l, n);
    return 2;
}
#endif // VGRID_SHARE

#ifdef NORNS_WINDOWS
#include "platform/windows/audio/audio_win.h"
#include "platform/windows/midi/midi_win.h"
#include "platform/windows/audio/exit_win.h"

/***
 * Windows: the sound card's output devices, one per line: uid, name, inputs (0), outputs, separated by tabs (the format of the macOS audio tool, read by SYSTEM > AUDIO)
 * @function audio_devices
 * @treturn string
 */
int _audio_devices(lua_State *l) {
    lua_check_num_args(0);
    static char text[8192];
    verdandi_audio_devices_text(text, sizeof text);
    lua_pushstring(l, text);
    return 1;
}

/***
 * Windows: what the audio runs on: a table {mode = "device" | "null" | "fallback", device, in_device, host_api, host_apis, input = "off" | "mic" | "system", rate, frames, out_latency_ms, in_latency_ms,
 * block_ms, engine_ms, peak_db, measured_ms, in_active, note, in_note, sys_note, to_scsynth, from_scsynth, underruns, drops, scsynth}
 * @function audio_info
 * @treturn table
 */
int _audio_info(lua_State *l) {
    lua_check_num_args(0);
    verdandi_audio_info_t a;
    verdandi_audio_info(&a);
    lua_newtable(l);
#define SET_S(k, v) lua_pushstring(l, v), lua_setfield(l, -2, k)
#define SET_N(k, v) lua_pushnumber(l, v), lua_setfield(l, -2, k)
#define SET_I(k, v) lua_pushinteger(l, (lua_Integer)(v)), lua_setfield(l, -2, k)
    SET_S("mode", a.mode);
    SET_S("device", a.device);
    SET_S("in_device", a.in_device);
    SET_S("host_api", a.host_api);
    SET_S("host_apis", a.host_apis);
    SET_S("asio_note", a.asio_note);
    SET_S("wanted_note", a.wanted_note);
    SET_N("card_rate", a.card_rate);
    SET_I("rate_warn", a.rate_warn);
    SET_I("asio_registered", a.asio_registered);
    SET_I("asio_usable", a.asio_usable);
    lua_pushboolean(l, a.asio_flavour);
    lua_setfield(l, -2, "asio_flavour");
    SET_S("input", a.input);
    SET_I("rate", a.rate);
    SET_I("frames", a.frames);
    SET_N("out_latency_ms", a.out_latency_ms);
    SET_N("in_latency_ms", a.in_latency_ms);
    SET_N("block_ms", a.block_ms);
    SET_N("engine_ms", a.engine_ms);
    SET_N("total_ms", a.total_ms);
    SET_I("card_frames", a.card_frames);
    SET_I("engine_lag", a.engine_lag);
    SET_I("lag_raises", a.lag_raises);
    SET_N("device_rate", a.device_rate);
    SET_S("config", a.config_text);
    lua_pushboolean(l, a.exclusive);
    lua_setfield(l, -2, "exclusive");
    SET_N("peak_db", a.peak_db);
    SET_N("measured_ms", a.measured_ms);
    SET_S("note", a.note);
    SET_S("in_note", a.in_note);
    SET_S("sys_note", a.sys_note);
    SET_S("sys_reason", a.sys_reason);
    lua_pushboolean(l, a.sys_available);
    lua_setfield(l, -2, "sys_available");
    SET_I("to_scsynth", a.to_sc);
    SET_I("from_scsynth", a.from_sc);
    SET_I("underruns", a.underruns);
    SET_I("drops", a.drops);
    SET_I("xruns", a.card_xruns);
    SET_I("clock_rate", a.clock_rate);
    lua_pushboolean(l, a.in_active);
    lua_setfield(l, -2, "in_active");
    lua_pushboolean(l, a.scsynth_attached);
    lua_setfield(l, -2, "scsynth");
#undef SET_S
#undef SET_N
#undef SET_I
    return 1;
}

static int win_mic_on = 0, win_sys_on = 0;

/***
 * Windows: the sound card's input on or off crone's input (the MIC / OFF / SYS button, lua/core/menu.lua). SYS has priority
 * @function mic_input
 * @tparam boolean live
 */
int _mic_input(lua_State *l) {
    win_mic_on = lua_toboolean(l, 1);
    lua_pushboolean(l, verdandi_audio_input(win_mic_on, win_sys_on) == 0);
    return 1;
}

/***
 * Windows: SYS: what the system plays, by WASAPI loopback ("system"), or nothing (nil). the label is not used here
 * @function app_input
 * @tparam string target
 */
int _app_input(lua_State *l) {
    const char *target = lua_gettop(l) >= 1 && !lua_isnil(l, 1) ? luaL_checkstring(l, 1) : NULL;
    win_sys_on = target && !strcmp(target, "system");
    lua_pushboolean(l, verdandi_audio_input(win_mic_on, win_sys_on) == 0);
    return 1;
}

/***
 * Windows: what the input really is now ("off", "mic", "system") and why a choice did not work (a note, "" if all is well)
 * @function audio_input
 * @treturn string
 * @treturn string
 */
/***
 * Windows: the MIDI layer in "key=value" lines: devices, cables, note=<device: what is wrong>, open=<device>, osc_port, route_state, route (the last route test)
 * @function midi_status
 * @treturn string
 */
int _serialosc_status(lua_State *l) {
    static char text[4096];
    vgrid_win_serialosc_status(text, sizeof text);
    lua_pushstring(l, text);
    return 1;
}

int _serialosc_stop(lua_State *l) {
    lua_pushinteger(l, vgrid_win_serialosc_stop());
    return 1;
}

int _grid_status(lua_State *l) {
    static char text[4096];
    vgrid_win_status(text, sizeof text);
    lua_pushstring(l, text);
    return 1;
}

int _stage(lua_State *l) {
    verdandi_stage(luaL_checkstring(l, 1));
    return 0;
}

/***
 * Windows (P2r): is this MIDI device (the opaque pointer of a midi device) switched off? true / false; nil when it is not a device of the MIDI layer
 * @function midi_is_off */
int _midi_is_off(lua_State *l) {
    lua_check_num_args(1);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    int r = dev_midi_win_is_off(lua_touserdata(l, 1));
    if (r < 0) {
        lua_pushnil(l);
    } else {
        lua_pushboolean(l, r);
    }
    return 1;
}

/***
 * Windows (P2r): switch a MIDI device on or off (the file is written, the device leaves norns' list and comes back in the same slot). Returns true when it was done
 * @function midi_set_off */
int _midi_set_off(lua_State *l) {
    lua_check_num_args(2);
    luaL_checktype(l, 1, LUA_TLIGHTUSERDATA);
    int off = lua_toboolean(l, 2);
    lua_pushboolean(l, dev_midi_win_set_off(lua_touserdata(l, 1), off) > 0);
    return 1;
}

/***
 * Windows (MIDI PORTS step 1, plug-in): switch an output row by its label when the row has no device (the port did not open, so the row cannot be reached through a device). Returns true when it was done
 * @function midi_set_off_label */
int _midi_set_off_label(lua_State *l) {
    lua_check_num_args(2);
    int off = lua_toboolean(l, 2);
    lua_pushboolean(l, vmidi_win_set_off_label(luaL_checkstring(l, 1), off) > 0);
    return 1;
}

/***
 * Windows (P2r): does this port name ("Name", "Name 2") or device name belong to a device that is switched off?
 * @function midi_port_off */
int _midi_port_off(lua_State *l) {
    lua_check_num_args(1);
    lua_pushboolean(l, vmidi_win_port_off(luaL_checkstring(l, 1)) != 0);
    return 1;
}

/***
 * Windows (fix round 4): is this port (by its name "Name", "Name 2") an output-only row of this instance, a port no mapping names, opened for its output only?
 * @function midi_port_out_only */
int _midi_port_out_only(lua_State *l) {
    lua_check_num_args(1);
    lua_pushboolean(l, vmidi_win_port_out_only(luaL_checkstring(l, 1)) != 0);
    return 1;
}

/***
 * Windows (fix round 5, plug-in): does a MIDI MAP mapping name this port (by its name "Name", "Name 2")? Such a port cannot be switched off on the MIDI page
 * @function midi_port_named */
int _midi_port_named(lua_State *l) {
    lua_check_num_args(1);
    lua_pushboolean(l, vmidi_win_port_named(luaL_checkstring(l, 1)) != 0);
    return 1;
}

int _midi_status(lua_State *l) {
    static char text[8192];
    vmidi_win_status(text, sizeof text);
    lua_pushstring(l, text);
    return 1;
}

/***
 * Windows: measure a route (round trip and jitter) in the background: kind "midi" with the name of a device whose input and output are joined by a cable, or "osc". the result comes in midi_status
 * @function midi_route_test
 * @tparam string kind
 * @tparam string device
 * @treturn integer 0 started
 * @treturn string why not
 */
int _midi_route_test(lua_State *l) {
    char msg[200];
    const char *kind = luaL_optstring(l, 1, "midi");
    const char *dev = luaL_optstring(l, 2, "");
    int rc = vmidi_win_route_test(kind, dev, msg, sizeof msg);
    lua_pushinteger(l, rc);
    lua_pushstring(l, msg);
    return 2;
}

/***
 * Windows: Ableton Link: a table with peers, tempo, latency_ms (what is added to the beat for the sound card)
 * @function link_info
 * @treturn table
 */
int _link_info(lua_State *l) {
    lua_newtable(l);
    lua_pushinteger(l, (lua_Integer)clock_link_number_of_peers());
    lua_setfield(l, -2, "peers");
    lua_pushnumber(l, clock_link_get_tempo());
    lua_setfield(l, -2, "tempo");
    lua_pushnumber(l, clock_link_latency_ms());
    lua_setfield(l, -2, "latency_ms");
    lua_pushboolean(l, clock_link_start_stop_sync_enabled());
    lua_setfield(l, -2, "sync");
    lua_pushboolean(l, clock_link_is_playing());
    lua_setfield(l, -2, "playing");
    return 1;
}

int _audio_input(lua_State *l) {
    verdandi_audio_info_t a;
    verdandi_audio_info(&a);
    lua_pushstring(l, a.input);
    lua_pushstring(l, a.sys_note[0] ? a.sys_note : a.in_note);
    return 2;
}

/***
 * Windows: use new audio settings NOW (the AUDIO page): the stream is reopened, the engine and the script run on. argument: audio.conf lines. returns the code (0 runs, 1 reverted, 2 silence) and one plain sentence
 * @function audio_apply
 * @tparam string conf
 * @treturn integer
 * @treturn string
 */
int _audio_apply(lua_State *l) {
    char msg[512];
    int rc = verdandi_audio_apply(luaL_checkstring(l, 1), msg, sizeof msg);
    lua_pushinteger(l, rc);
    lua_pushstring(l, msg);
    return 2;
}

/***
 * Windows: TEST without cables: start the two-second self-test of the card and the engine
 * @function audio_selftest_start
 */
int _audio_selftest_start(lua_State *l) {
    (void)l;
    verdandi_audio_selftest_start();
    return 0;
}

/***
 * Windows: the self-test: a table {state = 0 never | 1 running | 2 done, verdict = 0 ok | 1 no card | 2 scsynth not attached | 3 card late | 4 engine late | 5 glitches, callbacks, avg_ms, max_ms, expect_ms, engine_blocks, late, glitches}
 * @function audio_selftest
 * @treturn table
 */
int _audio_selftest(lua_State *l) {
    verdandi_selftest_t t;
    verdandi_audio_selftest(&t);
    lua_newtable(l);
    lua_pushinteger(l, t.state);
    lua_setfield(l, -2, "state");
    lua_pushinteger(l, t.verdict);
    lua_setfield(l, -2, "verdict");
    lua_pushinteger(l, t.callbacks);
    lua_setfield(l, -2, "callbacks");
    lua_pushnumber(l, t.avg_ms);
    lua_setfield(l, -2, "avg_ms");
    lua_pushnumber(l, t.max_ms);
    lua_setfield(l, -2, "max_ms");
    lua_pushnumber(l, t.expect_ms);
    lua_setfield(l, -2, "expect_ms");
    lua_pushinteger(l, (lua_Integer)t.engine_blocks);
    lua_setfield(l, -2, "engine_blocks");
    lua_pushinteger(l, (lua_Integer)t.late);
    lua_setfield(l, -2, "late");
    lua_pushinteger(l, (lua_Integer)t.glitches);
    lua_setfield(l, -2, "glitches");
    return 1;
}

/***
 * Windows: measure the round trip (a click out, watched on the input)
 * @function audio_measure
 */
int _audio_measure(lua_State *l) {
    (void)l;
    verdandi_audio_measure();
    return 0;
}
#endif

int _execute(lua_State *l) {
    lua_check_num_args(1);
    const char *cmd = luaL_checkstring(l, 1);
    char *capture = NULL;
    size_t size = 0;
    system_cmd_sync(cmd, &capture, &size);
    lua_pushstring(l, capture ? capture : "");
    free(capture);
    return 1;
}

int _platform(lua_State *l) {
    lua_check_num_args(0);
    lua_pushinteger(l, platform());
    return 1;
}

int _platform_factory(lua_State *l) {
    lua_check_num_args(0);
    lua_pushboolean(l, platform_factory());
    return 1;
}

int _platform_shield(lua_State *l) {
    lua_check_num_args(0);
    lua_pushboolean(l, platform_shield());
    return 1;
}

#ifdef NORNS_SDL_BRIDGE
/***
 * macOS window: show a key/enc event that lua sent to _norns.key/_norns.enc itself
 * (keyboard as hardware keys); events from matron are shown by w_handle_key/enc.
 * @function show_control
 * @tparam integer kind 1 = key, 2 = enc
 * @tparam integer n 1-3
 * @tparam integer value key 0/1, enc delta
 */
int _show_control(lua_State *l) {
    lua_check_num_args(3);
    sdl_bridge_show_control((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), (int)luaL_checkinteger(l, 3));
    return 0;
}

/***
 * macOS: open a web page (http/https) or a local file in its default app
 * @function open_url
 * @tparam string url
 */
int _open_url(lua_State *l) {
    lua_check_num_args(1);
    lua_pushboolean(l, macos_open_url(luaL_checkstring(l, 1)) == 0);
    return 1;
}

/***
 * macOS: open or close a virtual device window
 * @function grid_window
 * @tparam string which "grid" (also with no argument), "arc" or "keys"
 */
int _grid_window(lua_State *l) {
    int which = SDL_BRIDGE_GRID;
    if (lua_gettop(l) > 0 && !lua_isnil(l, 1)) {
        const char *s = luaL_checkstring(l, 1);
        if (strcmp(s, "arc") == 0) {
            which = SDL_BRIDGE_ARC;
        } else if (strcmp(s, "keys") == 0) {
            which = SDL_BRIDGE_KEYS;
        } else if (strcmp(s, "grid") != 0) {
            return luaL_error(l, "grid_window: unknown window '%s'", s);
        }
    }
    sdl_bridge_toggle_window(which);
    return 0;
}

#ifdef NORNS_LINUX_DESKTOP
/***
 * Linux desktop: what crone connected to and what went wrong with the sound card
 * @function audio_status
 * @treturn string warning ("" if none)
 * @treturn string input device (JACK client) crone reads, "" if none
 * @treturn string output device crone plays to, "" if none
 */
int _audio_status(lua_State *l) {
    for (int i = 0; i < 3; i++) {
        char buf[1024];
        crone_audio_status(i, buf, sizeof(buf));
        lua_pushstring(l, buf);
    }
    return 3;
}

/***
 * Linux desktop: the look of the screen (SYSTEM > UI)
 * @function ui_look
 * @tparam number brightness 0.1 to 1
 * @tparam number r tint, 0-255
 * @tparam number g
 * @tparam number b
 * @tparam number gamma 0.4 to 1.0 (1.0: linear)
 */
int _ui_look(lua_State *l) {
    sdl_bridge_set_screen_look(luaL_checknumber(l, 1), (int)luaL_checkinteger(l, 2), (int)luaL_checkinteger(l, 3), (int)luaL_checkinteger(l, 4),
                               luaL_checknumber(l, 5));
    return 0;
}

/***
 * Linux desktop: the tick of "Open the file dialog when a script loads a file" in the window's menu
 * @function ui_file_dialog
 * @tparam boolean on
 */
int _ui_file_dialog(lua_State *l) {
    sdl_bridge_set_file_dialog(lua_toboolean(l, 1));
    return 0;
}

/***
 * Linux desktop: the look of the box (SYSTEM > BOX, docs/port/box-style-plan.md)
 * @function box_look
 * @tparam number style 0 aluminium, 1 pixel
 * @tparam string box colour as RRGGBB
 * @tparam string keys
 * @tparam string encoders
 * @tparam string buttons
 * @tparam string font
 * @tparam number show_buttons 1: the row of page buttons is shown, 0: hidden
 * @tparam number pixel_look the look of the pixel style: 0 pixel, 1 retro, 2 8-bit, 3 16-bit (default 0)
 */
int _box_look(lua_State *l) {
    sdl_bridge_set_box_look((int)luaL_checkinteger(l, 1), luaL_checkstring(l, 2), luaL_checkstring(l, 3), luaL_checkstring(l, 4), luaL_checkstring(l, 5),
                            luaL_checkstring(l, 6), (int)luaL_optinteger(l, 7, 1), (int)luaL_optinteger(l, 8, 0));
    return 0;
}

/***
 * Linux desktop: put a text on the system clipboard (the colour picker's Ctrl+C)
 * @function clipboard_set
 * @tparam string text
 */
int _clipboard_set(lua_State *l) {
    sdl_bridge_clipboard_set(luaL_checkstring(l, 1));
    return 0;
}

/***
 * Linux desktop: a short message on the box (the toast beside E1)
 * @function toast
 * @tparam string text
 */
int _toast(lua_State *l) {
    sdl_bridge_toast(luaL_checkstring(l, 1));
    return 0;
}

/***
 * Linux desktop: MIDI MAP learn (docs/port/midi-map-plan.md): 1 while a pick or a listen is open, the window then reports a click on E1-E3 / K1-K3 as _norns.midimap_pick(kind, n) instead of pressing or turning
 * @function midimap_arm
 * @tparam integer armed 0 or 1
 */
int _midimap_arm(lua_State *l) {
    sdl_bridge_midimap_arm((int)luaL_checkinteger(l, 1));
    return 0;
}

/***
 * Linux desktop: turn a ring of the virtual arc window (the same path as the mouse; docs/port/arc-plan.md)
 * @function arc_turn
 * @tparam integer n ring 1-4
 * @tparam integer ticks signed, 1024 to a turn
 * @treturn boolean true if the window is open and took the turn
 */
int _arc_turn(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_arc_turn((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2)) != 0);
    return 1;
}

#ifdef NORNS_WINDOWS
/***
 * Windows CI only (needs VERDANDI_TEST_HOOKS=1): drive the virtual arc window like a mouse. what 1 wheel (value = hundredths of a notch), 2 drag (value = degrees round the ring), 3 ring press (value 1 down, 0 up), 4 save the window's picture (HOME/arc_window_<value>.png)
 * @function arc_test
 * @treturn boolean true if the window is open and the hooks are on
 */
int _arc_test(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_arc_test((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2) - 1, (int)luaL_checkinteger(l, 3)) != 0);
    return 1;
}

#ifdef NORNS_WINDOWS
/***
 * Windows CI only (needs VERDANDI_TEST_HOOKS=1): drive the virtual grid window through the function the mouse events call
 * @function grid_test
 * @tparam integer what 1 left button on key (c, r), 2 right button, value 1 down / 0 up; 3 size button c (1 to 3) clicked; 4 save the picture as grid_window_<value>.png in the norns home
 * @tparam integer c column (0-based) or size button
 * @tparam integer r row (0-based)
 * @tparam integer value
 * @treturn boolean true if the window was open and the action was handed over
 */
int _grid_test(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_grid_test((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), (int)luaL_checkinteger(l, 3), (int)luaL_checkinteger(l, 4)) != 0);
    return 1;
}
#endif
#endif

#ifdef NORNS_LINUX_DESKTOP
/***
 * CI only (needs VERDANDI_TEST_HOOKS=1): log one line, "pin report <n>: ...", with the always-on-top state of every Verdandi window (norns.log)
 * @function pin_report
 * @tparam integer n a number to find the line again
 * @treturn boolean true if the hooks are on
 */
int _pin_report(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_pin_report((int)luaL_checkinteger(l, 1)) != 0);
    return 1;
}

/***
 * CI only (needs VERDANDI_TEST_HOOKS=1): put the main window in a state the PIN press must notice (1 minimize, 2 hide, 3 show and restore, 4 cover it with a window of our own, 5 take the cover away)
 * @function window_test
 * @tparam integer op
 * @treturn boolean true if the hooks are on
 */
int _window_test(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_window_test((int)luaL_checkinteger(l, 1)) != 0);
    return 1;
}
#endif

#ifdef NORNS_WINDOWS
extern "C" int vgrid_win_fake_stall(int index, int on);
static bool test_hooks_on(void) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    return e != NULL && strcmp(e, "1") == 0;
}

/***
 * Windows CI only: a fake grid stops reading (a grid that does not answer) or goes on
 * @function fake_grid_stall
 */
int _fake_grid_stall(lua_State *l) {
    lua_pushboolean(l, test_hooks_on() && vgrid_win_fake_stall((int)luaL_checkinteger(l, 1), lua_toboolean(l, 2)) != 0);
    return 1;
}

/***
 * Windows CI only: what the right-click menu's Quit and the window's close button do (the event they post)
 * @function test_quit
 */
int _test_quit(lua_State *l) {
    if (test_hooks_on()) {
        event_post(event_data_new(EVENT_QUIT));
    }
    lua_pushboolean(l, test_hooks_on());
    return 1;
}
#endif

/***
 * Linux desktop: the ramp setting of the arc keys in the arc window
 * @function arc_keys_config
 * @tparam integer ramp 0 or 1
 */
int _arc_keys_config(lua_State *l) {
    sdl_bridge_arc_keys_ramp((int)luaL_checkinteger(l, 1));
    return 0;
}

/***
 * Linux and Windows desktop (M59): the colours of the arc window (SYSTEM > LOOK: ARC LEDS, ARC BOX)
 * @function arc_look
 * @tparam integer led_r, led_g, led_b the lit colour of the leds, 0-255
 * @tparam integer box_r, box_g, box_b the colour of the box
 */
int _arc_look(lua_State *l) {
    sdl_bridge_arc_look((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), (int)luaL_checkinteger(l, 3), (int)luaL_checkinteger(l, 4), (int)luaL_checkinteger(l, 5),
                        (int)luaL_checkinteger(l, 6));
    return 0;
}

/***
 * Linux and Windows desktop (M66): the colours of the virtual grid window (THEME: GRID LEDS, GRID)
 * @function grid_look
 * @tparam integer led_r, led_g, led_b the lit colour of the keys, 0-255
 * @tparam integer plate_r, plate_g, plate_b the colour of the plate
 */
int _grid_look(lua_State *l) {
    sdl_bridge_grid_look((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2), (int)luaL_checkinteger(l, 3), (int)luaL_checkinteger(l, 4), (int)luaL_checkinteger(l, 5),
                         (int)luaL_checkinteger(l, 6));
    return 0;
}

/***
 * Linux and Windows desktop (M66): THEME > RESET WINDOWS: the virtual grid and arc windows forget where the owner left them and go back to the automatic place
 * @function windows_reset
 */
int _windows_reset(lua_State *l) {
    (void)l;
    sdl_bridge_windows_reset();
    return 0;
}

/***
 * CI only (VERDANDI_TEST_HOOKS=1): the owner's move of the grid (op 1) or arc (op 2) window to x, y; op 3 writes the line "pane report N: ..." (token N) to norns.log; op 4 / 5 toggle the grid / arc window
 * @function pane_test
 * @tparam integer op
 * @tparam integer x, y, token
 * @treturn boolean sent
 */
int _pane_test(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_pane_test((int)luaL_checkinteger(l, 1), (int)luaL_optinteger(l, 2, 0), (int)luaL_optinteger(l, 3, 0), (int)luaL_optinteger(l, 4, 0)) != 0);
    return 1;
}

/***
 * Linux and Windows desktop (M58): the trailing wheel of the arc window (MIDI MAP > ARC TRAIL)
 * @function arc_trail_config
 * @tparam integer step 0 off, 1 short, 2 medium, 3 long, 4 longest
 */
/***
 * Linux and Windows desktop (M60): the touch of an encoder that drives a ring of the arc through MIDI MAP (a Push 2's touch notes) begins or ends. its end is the "let go" of a wheel: the trail starts as it does after the mouse
 * @function arc_touch
 * @tparam integer n ring 1 to 4
 * @tparam integer down 1 the touch begins (a trail on the ring stops), 0 it ends
 * @treturn boolean true if the arc window is open and the message was handed over
 */
int _arc_touch(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_arc_touch((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2)) != 0);
    return 1;
}

int _arc_trail_config(lua_State *l) {
    sdl_bridge_arc_trail_config((int)luaL_checkinteger(l, 1), (int)luaL_optinteger(l, 2, 0));
    return 0;
}

/***
 * Linux and Windows desktop (M62): every wheel trail of the arc window stops (a script is loaded or unloaded)
 * @function arc_trail_stop
 */
int _arc_trail_stop(lua_State *l) {
    sdl_bridge_arc_trail_stop();
    return 0;
}

/***
 * Linux and Windows desktop (M62): the MIDI device button that MIDI MAP > ARC KEY maps to the arc's round key (key 1)
 * @function arc_key
 * @tparam integer op 0 up (the device button is let go, or the mapping is gone), 1 down, 2 toggle (a press, mode LATCH)
 * @treturn boolean true if the arc window is open and the message was handed over
 */
int _arc_key(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_arc_key((int)luaL_checkinteger(l, 1)) != 0);
    return 1;
}

/***
 * Linux and Windows desktop: how a left-button drag turns a ring of the arc window (MIDI MAP > ARC DRAG)
 * @function arc_drag_config
 * @tparam integer updown 1 up and down (up is clockwise), 0 round the ring
 */
int _arc_drag_config(lua_State *l) {
    sdl_bridge_arc_drag_config((int)luaL_checkinteger(l, 1));
    return 0;
}

/***
 * Linux desktop: a text entry is open (1) or closed (0): the arc window takes none of its keys while it is open (lua/lib/textentry.lua)
 * @function arc_keys_block
 * @tparam integer blocked 0 or 1
 */
int _arc_keys_block(lua_State *l) {
    sdl_bridge_arc_keys_block((int)luaL_checkinteger(l, 1));
    return 0;
}

/***
 * Linux desktop: MIDI MAP learn: how the window lights the controls: state 0 off, 1 pick (the six in turn), 2 listen (the control blinks)
 * @function midimap_show
 * @tparam integer state 0-2
 * @tparam integer control 1-3 = K1-K3, 4-6 = E1-E3 (0 for none)
 */
int _midimap_show(lua_State *l) {
    sdl_bridge_midimap_show((int)luaL_checkinteger(l, 1), (int)luaL_checkinteger(l, 2));
    return 0;
}

/***
 * Linux desktop: MIDI actions (docs/port/midi-actions-plan.md): do what a click on a button of the window does (the main thread of the window runs it, like the mouse)
 * @function window_action
 * @tparam string name one of mix tape home params input grid arc pin (keys on the Mac) maiden manual mute detach fullscreen screenshot
 * @treturn boolean true if the name is one of the 14 and the action was handed over
 */
int _window_action(lua_State *l) {
    lua_pushboolean(l, sdl_bridge_window_action(luaL_checkstring(l, 1)) != 0);
    return 1;
}

/***
 * Linux desktop: the tick of "MIDI actions enabled" in the window's menu (lua holds the value in midimap.conf and says it at start and at every change)
 * @function midi_actions_menu
 * @tparam boolean on
 */
int _midi_actions_menu(lua_State *l) {
    sdl_bridge_set_midi_actions(lua_toboolean(l, 1));
    return 0;
}

/***
 * Linux desktop: ask for the system clipboard (the colour picker's Ctrl+V): the answer comes later as _norns.clipboard_text(text, status)
 * @function clipboard_request
 */
int _clipboard_request(lua_State *l) {
    (void)l;
    sdl_bridge_clipboard_request();
    return 0;
}

/***
 * Linux desktop: a note that stays on the device screen until cleared with ""
 * @function set_warning
 * @tparam string text
 */
int _set_warning(lua_State *l) {
    sdl_bridge_set_warning(luaL_checkstring(l, 1));
    return 0;
}
#endif

/***
 * Linux desktop: the sound card's own input (capture ports of the card crone chose) on or off crone's input
 * @function mic_input
 * @tparam boolean live
 */
#ifdef NORNS_LINUX_DESKTOP
#ifndef NORNS_WINDOWS
int _mic_input(lua_State *l) {
    input_route_mic(lua_toboolean(l, 1));
    return 0;
}
#endif

/***
 * Linux desktop: the applications that can be heard as input (names without the stream number), then whether
 * the optional sink monitor input is switched on
 * @function app_list
 * @treturn table names
 * @treturn boolean monitor input enabled
 */
int _app_list(lua_State *l) {
    app_audio_app_t apps[32];
    int n = app_audio_list(apps, 32);
    lua_createtable(l, n, 0);
    for (int i = 0; i < n; i++) {
        lua_pushstring(l, apps[i].name);
        lua_rawseti(l, -2, i + 1);
    }
    lua_pushboolean(l, input_route_monitor_enabled());
    return 2;
}
/***
 * Linux desktop: start the optional MIDI auto-connect: JACK MIDI output ports whose name starts with one of the
 * prefixes (separated by ;) are linked to Verdandi:midi_in and kept linked
 * @function midi_in_from
 * @tparam string prefixes
 * @treturn boolean on
 */
int _midi_in_from(lua_State *l) {
    lua_pushboolean(l, midi_autoconnect_start(luaL_checkstring(l, 1)));
    return 1;
}

/***
 * Linux desktop: start the optional MIDI output auto-connect: Verdandi:midi_out is linked to the JACK MIDI input ports whose name starts with one of
 * the prefixes (separated by ;) and kept linked
 * @function midi_out_to
 * @tparam string prefixes
 * @treturn boolean on
 */
int _midi_out_to(lua_State *l) {
    lua_pushboolean(l, midi_autoconnect_start_out(luaL_checkstring(l, 1)));
    return 1;
}

/***
 * Linux desktop: the note for the device window if serialosc has a grid or arc that norns has open, else nil
 * @function grid_conflict_text
 * @treturn string note
 */
int _grid_conflict_text(lua_State *l) {
    const char *t = serialosc_conflict_text();
    if (t != NULL) {
        lua_pushstring(l, t);
    } else {
        lua_pushnil(l);
    }
    return 1;
}

/***
 * Linux desktop: the note for the device window if a SuperCollider plug-in found by linux/plugin_arch_check is still built for another
 * machine, else nil
 * @function plugin_note_text
 * @treturn string note
 */
int _plugin_note_text(lua_State *l) {
    const char *t = plugin_arch_note_text();
    if (t != NULL) {
        lua_pushstring(l, t);
    } else {
        lua_pushnil(l);
    }
    return 1;
}

/***
 * Linux desktop: the note for the device window when a script downloaded the Raspberry Pi mi-UGens while norns runs, else nil
 * @function mi_foreign_note_text
 * @treturn string note
 */
int _mi_foreign_note_text(lua_State *l) {
    const char *t = mi_foreign_note_text();
    if (t != NULL) {
        lua_pushstring(l, t);
    } else {
        lua_pushnil(l);
    }
    return 1;
}

/***
 * Linux desktop: the items of that download for SYSTEM > CLEAN UP, one "path<TAB>reason" per line, else nil
 * @function mi_foreign_fix_text
 * @treturn string lines
 */
int _mi_foreign_fix_text(lua_State *l) {
    const char *t = mi_foreign_fix_text();
    if (t != NULL) {
        lua_pushstring(l, t);
    } else {
        lua_pushnil(l);
    }
    return 1;
}

/***
 * Linux desktop: check a device path as if norns had just opened it (what a plug-in does); the note, or nil (tests)
 * @function serialosc_check
 * @tparam string path
 * @treturn string note
 */
int _serialosc_check(lua_State *l) {
    serialosc_device_added(-1000, luaL_checkstring(l, 1), NULL);
    return _grid_conflict_text(l);
}

/***
 * Linux desktop: the optional ALSA auto-connect of "Verdandi out" (alsa_midi_out_to= in audio.conf): how many ALSA ports it is subscribed to and the names of their clients
 * @function alsa_midi_link
 * @treturn integer count
 * @treturn string names
 */
int _alsa_midi_link(lua_State *l) {
    char names[256];
    int n = aseq_out_link_status(names, sizeof names);
    lua_pushinteger(l, n);
    lua_pushstring(l, names);
    return 2;
}

/***
 * Linux desktop: state of the MIDI auto-connect
 * @function midi_in_status
 * @treturn boolean on
 * @treturn integer linked ports
 * @treturn string their names
 */
int _midi_in_status(lua_State *l) {
    int count = 0;
    char names[1024];
    int on = midi_autoconnect_status(&count, names, sizeof(names));
    lua_pushboolean(l, on);
    lua_pushinteger(l, count);
    lua_pushstring(l, names);
    return 3;
}

#ifndef NORNS_WINDOWS
/***
 * Linux desktop (M37): the MIDI ports that could not be opened because another program has them (SYSTEM > DEVICES). they are tried again by themselves
 * @function midi_skipped
 * @treturn integer how many
 * @treturn string one line "name: reason" for each
 */
int _midi_skipped(lua_State *l) {
    char text[1024];
    int count = dev_list_midi_skipped_text(text, sizeof(text));
    lua_pushinteger(l, count);
    lua_pushstring(l, text);
    return 2;
}
#endif

#endif

/***
 * what the input hears besides the Mac's own input (lua/core/menu.lua, MIC button)
 * @function app_input
 * @tparam string target "system" (every other app), an app's bundle id, or nil for none
 * @tparam string label for a note on the device ("input: <label>"), nil for none
 */
#ifndef NORNS_WINDOWS
int _app_input(lua_State *l) {
    const char *target = lua_gettop(l) >= 1 && !lua_isnil(l, 1) ? luaL_checkstring(l, 1) : NULL;
    const char *label = lua_gettop(l) >= 2 && !lua_isnil(l, 2) ? luaL_checkstring(l, 2) : NULL;
    sdl_bridge_app_input(target, label);
    return 0;
}
#endif

/***
 * macOS: whether the input monitor is heard (true) or goes to TAPE only (false: the input
 * is other apps, which play directly)
 * @function monitor_out
 * @tparam boolean on
 */
int _monitor_out(lua_State *l) {
    o_set_monitor_out(lua_toboolean(l, 1));
    return 0;
}

/***
 * macOS: the Finder's open panel for lua's fileselect; the choice comes back as
 * _norns.file_chosen(path). again while it is open: it goes to the folder
 * @function choose_file
 * @tparam string folder where it starts
 */
int _choose_file(lua_State *l) {
    sdl_bridge_choose_file(lua_gettop(l) >= 1 && !lua_isnil(l, 1) ? luaL_checkstring(l, 1) : NULL);
    return 0;
}

/***
 * macOS: the open panel of choose_file goes away
 * @function choose_file_close
 */
int _choose_file_close(lua_State *l) {
    (void)l;
    sdl_bridge_choose_file_close();
    return 0;
}
#endif

#pragma GCC diagnostic pop
