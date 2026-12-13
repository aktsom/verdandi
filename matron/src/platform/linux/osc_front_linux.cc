// osc_front_linux.cc (M71, docs/port/phase-m71.md): the Linux side of the OSC front, the same job as platform/windows/osc_front/osc_front_win.cc: the front is started once, bytes for the virtual devices go
// to vgrid_win_feed (the names of the Windows build are kept: one code path in sdl_bridge.cc), and the program that holds UDP port 12002 is named from /proc.
#include "../windows/osc_front/osc_front.h"
#include "../windows/osc_front/osc_front_win.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>

extern "C" {

// the process that has the UDP socket on this port (127.0.0.1 or any address): /proc/net/udp names the socket's inode, /proc/<pid>/fd/ the process. what cannot be read (another user's process) is not found: the
// caller says "another program"
int osc_front_win_owner(int port, char *name, size_t cap) {
    char want[16];
    snprintf(want, sizeof want, ":%04X", port);
    FILE *f = fopen("/proc/net/udp", "r");
    if (f == NULL) {
        return 0;
    }
    char line[512];
    unsigned long inode = 0;
    (void)!fgets(line, sizeof line, f); // the header
    while (fgets(line, sizeof line, f) != NULL) {
        char local[64] = "";
        unsigned long ino = 0;
        // sl local_address rem_address st tx_queue:rx_queue tr:tm->when retrnsmt uid timeout inode
        unsigned uid = 0, timeout = 0, retr = 0;
        char rem[64], st[8], q[32], tr[32];
        if (sscanf(line, " %*d: %63s %63s %7s %31s %31s %x %u %u %lu", local, rem, st, q, tr, &retr, &uid, &timeout, &ino) < 9) {
            continue;
        }
        const char *colon = strchr(local, ':');
        if (colon != NULL && strcmp(colon, want) == 0 && (strncmp(local, "0100007F", 8) == 0 || strncmp(local, "00000000", 8) == 0)) {
            inode = ino;
            break;
        }
    }
    fclose(f);
    if (inode == 0) {
        return 0;
    }
    char target[64];
    snprintf(target, sizeof target, "socket:[%lu]", inode);
    DIR *proc = opendir("/proc");
    if (proc == NULL) {
        return 0;
    }
    int found = 0;
    struct dirent *e;
    while (!found && (e = readdir(proc)) != NULL) {
        if (atoi(e->d_name) <= 0) {
            continue;
        }
        std::string fdp = std::string("/proc/") + e->d_name + "/fd";
        DIR *fds = opendir(fdp.c_str());
        if (fds == NULL) {
            continue;
        }
        struct dirent *g;
        while ((g = readdir(fds)) != NULL) {
            char link[128];
            ssize_t n = readlink((fdp + "/" + g->d_name).c_str(), link, sizeof link - 1);
            if (n <= 0) {
                continue;
            }
            link[n] = 0;
            if (strcmp(link, target) == 0) {
                char comm[64] = "";
                FILE *c = fopen((std::string("/proc/") + e->d_name + "/comm").c_str(), "r");
                if (c != NULL) {
                    if (fgets(comm, sizeof comm, c) != NULL) {
                        comm[strcspn(comm, "\n")] = 0;
                    }
                    fclose(c);
                }
                if (comm[0] != 0) {
                    snprintf(name, cap, "%s", comm);
                    found = 1;
                }
                break;
            }
        }
        closedir(fds);
    }
    closedir(proc);
    return found;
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
