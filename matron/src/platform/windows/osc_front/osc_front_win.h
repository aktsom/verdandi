/*
 * osc_front_win.h: the Windows side of the OSC front (docs/port/phase-m57.md): who holds a port, the link to the virtual devices, and what Lua can ask (_norns.share_set, _norns.share_status).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct vgrid_device;
// vgrid_device_win.c (M57)
extern void vgrid_win_set_sink(struct vgrid_device *g, void (*sink)(void *sctx, int ev, int a, int b), void *sctx);
extern void vgrid_win_feed(struct vgrid_device *g, const uint8_t *bytes, size_t n);

// the front is started once (the first call; the later ones do nothing)
extern void osc_front_win_init(void);
// sdl_bridge.cc: apply the switches on the SDL thread (a switch changed)
extern void sdl_bridge_share_changed(void);
// sdl_bridge.cc: is the window (and the device) of this kind open
extern int sdl_bridge_share_open(int kind);
// the program that holds a UDP port on 127.0.0.1: its file name into name, 1 if found
extern int osc_front_win_owner(int port, char *name, size_t cap);

#ifdef __cplusplus
}
#endif
