//
// Created by emb on 11/18/18.
//

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <iostream>
#include <memory>
#include <thread>

#include "BufDiskWorker.h"
#include "MixerClient.h"
#include "OscInterface.h"
#include "SoftcutClient.h"

#include "crone.h"
#include "crone_main.h"
#ifdef NORNS_LINUX_DESKTOP
#include "AudioStatus.h"
#endif
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
#include <cerrno>
#include <jack/jack.h>

#include "LinkKeeper.h"
#endif

static inline void sleep(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

static std::unique_ptr<crone::MixerClient> m;
static std::unique_ptr<crone::SoftcutClient> sc;

#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
// M47 (docs/port/phase-m47.md): the links between crone's mixer and softcut are looked at every second and made again when one is missing (crone_main made them once, at start, and never looked again)
static std::thread keeper;
static std::mutex keeper_mtx;
static std::condition_variable keeper_cv;
static bool keeper_stop = false;

static double keeper_now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void keep_links() {
    using crone::LinkKeeper::Link;
    jack_client_t *c = m->jackClient();
    std::vector<Link> want;
    for (int i = 0; i < 2; ++i) {
        // crone's cut send (outputs 3 and 4) to softcut's inputs, softcut's outputs to crone's cut return (inputs 3 and 4)
        want.push_back(Link{m->getOutputPortName(crone::MixerClient::SinkCut * 2 + i), sc->getInputPortName(i)});
        want.push_back(Link{sc->getOutputPortName(i), m->getInputPortName(crone::MixerClient::SourceCut * 2 + i)});
    }
    crone::LinkKeeper::Voice voice;
    for (;;) {
        for (const auto &w : want) {
            jack_port_t *p = jack_port_by_name(c, w.from.c_str());
            if (p == nullptr) {
                continue;
            }
            if (jack_port_connected_to(p, w.to.c_str())) {
                std::string l = voice.line(w, 0, 0, keeper_now());
                if (!l.empty()) {
                    fprintf(stderr, "%s\n", l.c_str());
                }
                continue;
            }
            int err = jack_connect(c, w.from.c_str(), w.to.c_str());
            std::string l = (err == 0 || err == EEXIST) ? voice.line(w, 1, 0, keeper_now()) : voice.line(w, 2, err, keeper_now());
            if (!l.empty()) {
                fprintf(stderr, "%s\n", l.c_str());
            }
        }
        std::unique_lock<std::mutex> lk(keeper_mtx);
        if (keeper_cv.wait_for(lk, std::chrono::seconds(1), [] { return keeper_stop; })) {
            return;
        }
    }
}

static void keeper_end() {
    {
        std::lock_guard<std::mutex> lk(keeper_mtx);
        keeper_stop = true;
    }
    keeper_cv.notify_all();
    if (keeper.joinable()) {
        keeper.join();
    }
}
#endif

// the clients' process callbacks stop: nothing runs on while exit() tears down
void crone_stop() {
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    keeper_end();
#endif
    if (m) {
        m->stop();
    }
    if (sc) {
        sc->stop();
    }
}

void crone_cleanup() {
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    keeper_end();
#endif
    std::cout << "stopping clients" << std::endl;
    m->stop();
    sc->stop();
    std::cout << "cleaning up clients..." << std::endl;
    m->cleanup();
    sc->cleanup();
    crone::OscInterface::deinit();
    std::cout << "goodbye" << std::endl;
}

int crone_main() {
    using namespace crone;
    using std::cerr;
    using std::cout;
    using std::endl;

    m = std::make_unique<MixerClient>();
    sc = std::make_unique<SoftcutClient>();
    crone_init(m.get(), sc.get());

    cout << "initializing buffer management worker.." << endl;
    BufDiskWorker::init(48000);

#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    // M47, tests only (needs VERDANDI_TEST_HOOKS too): CRONE_TEST_SOFTCUT_LATE_MS=<n>: softcut's JACK client is made n ms AFTER the first attempt to link crone and softcut, so that the attempt fails as it did on the
    // owner's laptop ("Client::connect(): port failed": the ports were not there yet). CRONE_TEST_NO_KEEPER=1: no link keeper (what crone did before M47)
    const char *late_env = getenv("CRONE_TEST_SOFTCUT_LATE_MS");
    const int late_ms = (getenv("VERDANDI_TEST_HOOKS") != nullptr && late_env != nullptr) ? atoi(late_env) : 0;
    const bool no_keeper = getenv("VERDANDI_TEST_HOOKS") != nullptr && getenv("CRONE_TEST_NO_KEEPER") != nullptr;
    if (late_ms > 0) {
        cout << "setting up jack clients (test: softcut " << late_ms << " ms late).." << endl;
        m->setup();
        m->start();
        cout << "connecting ports... " << endl;
        m->connectAdcPorts();
        m->connectDacPorts();
        for (int i = 0; i < 2; ++i) { // the first attempt: softcut has no ports yet
            if (jack_connect(m->jackClient(), m->getOutputPortName(MixerClient::SinkCut * 2 + i), (std::string("softcut:input_") + std::to_string(i + 1)).c_str()) != 0) {
                cerr << "Client::connect(): port failed for channel " << i << endl;
            }
        }
        sleep(late_ms);
        sc->setup();
        sc->start();
        cout << "softcut is up (test); the first attempt is not made again" << endl;
    } else
#endif
    {
        cout << "setting up jack clients.." << endl;
        m->setup();
        sc->setup();

        cout << "starting jack clients.." << endl;
        m->start();
        sc->start();

        cout << "connecting ports... " << endl;
        m->connectAdcPorts();
        m->connectDacPorts();
        m->connect<2, 2>(sc.get(), MixerClient::SinkCut, SoftcutClient::SourceAdc);
        sc->connect<6, 6>(m.get(), 0, MixerClient::SourceCut);
    }
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    if (!no_keeper) {
        keeper = std::thread(keep_links); // (the first look, at once, says what is there and makes what is missing)
    }
#endif

    cout << "starting OSC interface..." << endl;
    OscInterface::init(m.get(), sc.get());
    OscInterface::printServerMethods();

    return 0;
}

#if 0
int main() {
    crone_main();

    cout << "entering main loop..." << endl;
    while(!OscInterface::shouldQuit())  {
        sleep(100);
    }
    
    crone_cleanup();

 }
#endif
#ifdef NORNS_LINUX_DESKTOP
// which: 0 warning text (empty if none), 1 input client crone connected to, 2 output client
void crone_audio_status(int which, char *out, size_t n) {
    std::string v = crone::AudioStatus::get(which);
    snprintf(out, n, "%s", v.c_str());
}
#endif
