#include <exception>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef __APPLE__
#include <pthread.h>
#include <sys/event.h>
#else
#include <sys/prctl.h>
#endif
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "crone_main.h"
#ifdef NORNS_WINDOWS
#include "platform/windows/audio/audio_win.h"
#include "platform/windows/audio/exit_win.h"
#ifdef VERDANDI_COMPANION
#include "platform/windows/audio/companion_host.h"
#include "platform/windows/companion/companion_engine_win.h"
static int verdandi_win_exit_adapter(int code) {
    verdandi_win_exit(code);
    return 0;
}
#endif
#endif
#include "matron_main.h"
#include "platform/common/desktop_platform.h"

#include "sidecar.h"

#ifdef NORNS_SDL_BRIDGE
#include <pthread.h>

#include "platform/macos/sdl_bridge.h"

static int norns_argc;
static char **norns_argv;
#endif

#ifdef __APPLE__
// darwin has no PR_SET_PDEATHSIG: the sidecar watches its parent with kqueue instead
static void *watch_parent(void *p) {
    (void)p;
    int kq = kqueue();
    struct kevent ke;
    EV_SET(&ke, getppid(), EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, NULL);
    if (kq < 0 || kevent(kq, &ke, 1, NULL, 0, NULL) < 0 || kevent(kq, NULL, 0, &ke, 1, NULL) >= 0) {
        _exit(0);
    }
    return NULL;
}
#endif

#ifdef NORNS_SDL_BRIDGE
// matron and crone run off the main thread; the main thread belongs to the window (sdl_bridge)
static void crone_at_exit(void) {
    crone_stop();
#ifndef __APPLE__
    // everything is stopped. glibc's pthread_cond_destroy waits for the waiters of the static
    // condition variable crone::BufDiskWorker::qCv, whose worker thread never leaves it: without
    // this exit() hangs in the static destructors (macOS does not wait)
    fflush(NULL);
#ifdef NORNS_WINDOWS
    verdandi_win_exit(0); // (stops the card first; exit_win.h)
#endif
    _exit(0);
#endif
}

static void *norns_thread(void *p) {
    (void)p;
    try {
        crone_main();
    } catch (const std::exception &e) {
        // no jack server (norns started on its own, jackd gone): a message, not a crash report
        fprintf(stderr, "norns: cannot start audio: %s\n", e.what());
        _exit(1);
    }
    // matron_cleanup() ends with exit(): stop crone's jack clients before exit tears down the
    // objects their process callbacks use
    atexit(crone_at_exit);
    matron_main(norns_argc, norns_argv);
    matron_cleanup();
    crone_cleanup();
    sidecar_client_cleanup();
    exit(0);
    return NULL;
}
#endif

#ifdef NORNS_WINDOWS
// Windows has no fork(): the sidecar (shell commands over nng) runs as a thread of this process
static int sidecar_sync_fd = -1;
static void *sidecar_thread(void *p) {
    (void)p;
    sidecar_server_main(sidecar_sync_fd);
    return NULL;
}
static int sidecar_spawn(int sync_write_fd) {
    sidecar_sync_fd = sync_write_fd;
    pthread_t t;
    if (pthread_create(&t, NULL, sidecar_thread, NULL) == 0) {
        pthread_detach(t);
    }
    return 1; // as the parent: the caller goes on to wait for the listener
}
#else
static int sidecar_spawn(int sync_write_fd) {
    (void)sync_write_fd;
    return fork();
}
#endif

int main(int argc, char **argv) {
    // update.sh gates the final reboot on this. exiting 0 before any
    // fork/jack/hardware init proves the new binary links
    if (argc > 1 && strcmp(argv[1], "--check") == 0) {
        printf("norns: --check ok\n");
        return 0;
    }

#ifdef VERDANDI_COMPANION
    // plugin stage P1: started by the plug-in (norns-companion --companion <shared memory> ...). Never opens a card, a grid, Push 2 or MIDI hardware.
    vcomp_engine_selftest();
    vcomp_parse_args(argc, argv);
    vcomp_set_exit(verdandi_win_exit_adapter);
    if (vcomp_is_companion() && vcomp_engine_prepare() != 0) return 3; // its own home, ports and environment (the standalone's launcher does this for Verdandi.exe)
    if (vcomp_is_companion()) argc = 1; // the companion's own options are read; matron's option parser (getopt) must not see them
#endif
#ifdef NORNS_WINDOWS
    {
        // the first line of norns.log: which build runs (the launcher read BUILD.txt)
        const char *build = getenv("VERDANDI_BUILD");
        fprintf(stderr, "Verdandi Windows build %s\n", build && *build ? build : "unknown");
    }
    // the sound card (WASAPI through PortAudio) or null audio, and the bridge to scsynth: before crone makes its first JACK client
    if (verdandi_audio_boot() != 0) {
        return 0; // VERDANDI_AUDIO_LIST=1: the device list was printed
    }
    atexit(verdandi_audio_shutdown);
#ifdef VERDANDI_COMPANION
    if (vcomp_is_companion()) {
        vcomp_set_state(1); // CIPC_ST_STARTING: the plug-in shows "starting"
        vcomp_engine_start(); // sclang and scsynth, in a job that ends with this process
    }
#endif
#endif

    int exec_name_size = strlen(argv[0]);

    int sync_pipe[2];
    if (pipe(sync_pipe) == -1) {
        perror("pipe");
        return 1;
    }

    if (sidecar_spawn(sync_pipe[1]) == 0) {
        close(sync_pipe[0]);

        strncpy(argv[0], "sidecar [norns]", exec_name_size);

#ifdef __APPLE__
        pthread_setname_np(pthread_self(), "sidecar");
        pthread_t watcher;
        pthread_create(&watcher, NULL, watch_parent, NULL);
#else
        // child, set the thread name to sidecar for added clarity in gdb
        if (prctl(PR_SET_NAME, (uintptr_t)"sidecar") < 0) {
            perror("prctl(PR_SET_NAME)");
        }

        // arrange to receive SIGHUP when the thread which forked the child exits
        if (prctl(PR_SET_PDEATHSIG, SIGHUP) < 0) {
            perror("prctl(PR_SET_PDEATHSIG)");
        }
#endif

        // detach this processes stdin from parent
        int fd = open("/dev/null", O_RDONLY);
        dup2(fd, 0);

        sidecar_server_main(sync_pipe[1]);
    } else {
#ifndef NORNS_WINDOWS
        close(sync_pipe[1]); // Parent closes write end
#endif
        // (Windows: the sidecar is a thread of this process and owns the write end. closing it here, before the thread had written its byte, made the read below return at once: the client then dialled a
        // listener that did not exist yet: "sidecar: establishing connection failed: Connection refused", from time to time)

        // block here until the child writes a byte (meaning NNG listener is up)
        char b;
        read(sync_pipe[0], &b, 1);
        close(sync_pipe[0]);

        // parent
        sidecar_client_init();

#ifdef NORNS_SDL_BRIDGE
        norns_argc = argc;
        norns_argv = argv;
        sdl_bridge_init();
        pthread_t tid;
        pthread_create(&tid, NULL, norns_thread, NULL);
        sdl_bridge_run();
#endif
        crone_main();
        matron_main(argc, argv);

        matron_cleanup();
        crone_cleanup();
        sidecar_client_cleanup();
    }
    return 0;
}