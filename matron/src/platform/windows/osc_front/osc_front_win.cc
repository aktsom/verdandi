/*
 * osc_front_win.cc: the Windows side of the OSC front (docs/port/phase-m57.md). the front itself (osc_front.cc) is portable and tested on Linux; this file adds what only Windows knows: which program holds
 * UDP port 12002 (the table of UDP ports, then the process), and the way into the virtual devices.
 */

#include <windows.h>
#include <iphlpapi.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

#include "osc_front.h"
#include "osc_front_win.h"

extern "C" {

int osc_front_win_owner(int port, char *name, size_t cap) {
    if (cap == 0) {
        return 0;
    }
    name[0] = 0;
    DWORD size = 0;
    GetExtendedUdpTable(NULL, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0);
    if (size == 0) {
        return 0;
    }
    std::vector<char> buf(size + 4096);
    size = (DWORD)buf.size();
    if (GetExtendedUdpTable(buf.data(), &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) != NO_ERROR) {
        return 0;
    }
    MIB_UDPTABLE_OWNER_PID *t = (MIB_UDPTABLE_OWNER_PID *)buf.data();
    DWORD pid = 0;
    for (DWORD i = 0; i < t->dwNumEntries; i++) {
        // the port is in network byte order in the low 16 bits
        int p = (int)(((t->table[i].dwLocalPort & 0xff) << 8) | ((t->table[i].dwLocalPort >> 8) & 0xff));
        if (p != port) {
            continue;
        }
        DWORD addr = t->table[i].dwLocalAddr; // 0 = any, 0x0100007f = 127.0.0.1
        if (addr == 0 || addr == 0x0100007f) {
            pid = t->table[i].dwOwningPid;
            break;
        }
    }
    if (pid == 0) {
        return 0;
    }
    if (pid == GetCurrentProcessId()) {
        snprintf(name, cap, "verdandi");
        return 1;
    }
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h == NULL) {
        return 0;
    }
    char path[MAX_PATH * 2];
    DWORD n = sizeof path;
    int ok = QueryFullProcessImageNameA(h, 0, path, &n) ? 1 : 0;
    CloseHandle(h);
    if (!ok) {
        return 0;
    }
    const char *base = strrchr(path, '\\');
    snprintf(name, cap, "%s", base != NULL ? base + 1 : path);
    return name[0] != 0;
}

static void host_feed(void *device, const uint8_t *bytes, size_t n) {
    vgrid_win_feed((struct vgrid_device *)device, bytes, n);
}

static int host_owner(int port, char *name, size_t cap) {
    return osc_front_win_owner(port, name, cap);
}

static void host_changed(void) {
    sdl_bridge_share_changed();
}

void osc_front_win_init(void) {
    static int done = 0;
    if (done) {
        return;
    }
    done = 1;
    osc_front_host_t h;
    memset(&h, 0, sizeof h);
    h.feed = host_feed;
    h.owner = host_owner;
    h.changed = host_changed;
    osc_front_init(&h);
}

} // extern "C"
