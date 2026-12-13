// osc_front.cc: see osc_front.h. one thread, one lock (recursive: a handler runs inside the receive that holds it), liblo servers bound to 127.0.0.1 only.
#include "osc_front.h"

#include <lo/lo.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define SOCK_BAD INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define SOCK_BAD (-1)
#endif

namespace {

struct Slot {
    std::string key; // M71: a real device's key (its serial); "" for the two virtual devices
    void (*feed_fn)(void *device, const uint8_t *bytes, size_t n) = nullptr; // M71: a real device's own way to take bytes (NULL: the host's feed)
    bool wanted = false;
    bool attached = false;
    int cols = 0, rows = 0;
    void *dev = nullptr;
    sock_t sock = SOCK_BAD;
    int port = 0;
    std::string id, type;
    std::string host = "127.0.0.1"; // where the messages go (/sys/host, /sys/port, /sys/prefix: as serialosc: 127.0.0.1, 8000, /monome)
    int dport = 8000;
    std::string prefix = "/monome";
};

struct Front {
    std::recursive_mutex lock;
    osc_front_host_t host{};
    bool inited = false;
    Slot slot[OSC_FRONT_MAX];
    sock_t disc = SOCK_BAD;
    std::vector<std::pair<std::string, int>> notify;
    std::thread th;
    bool run = false;
    // the port 12002 is tried again at most every 400 ms while no switch is on
    std::chrono::steady_clock::time_point probed{};
    bool probed_valid = false;
    std::string held_by; // "" = free
};

Front F;

bool is_grid(int kind) { return kind >= 0 && kind < OSC_FRONT_MAX && (kind == OSC_FRONT_GRID || (kind >= OSC_FRONT_KINDS && F.slot[kind].cols > 0)); }

void sock_close(sock_t s) {
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

void sock_start() {
#ifdef _WIN32
    static bool started = false;
    if (!started) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        started = true;
    }
#endif
}

// a UDP socket on 127.0.0.1, port 0 = the OS picks one. never shared (no SO_REUSEADDR, exclusive on Windows): the bind itself says whether the port is free. returns SOCK_BAD when it is not
sock_t open_loopback(int port, int *bound) {
    sock_start();
    sock_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == SOCK_BAD) {
        return SOCK_BAD;
    }
#ifdef _WIN32
    BOOL excl = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&excl, sizeof excl);
#endif
    sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (sockaddr *)&a, sizeof a) != 0) {
        sock_close(s);
        return SOCK_BAD;
    }
    socklen_t len = sizeof a;
    if (bound != nullptr) {
        *bound = port;
        if (getsockname(s, (sockaddr *)&a, &len) == 0) {
            *bound = ntohs(a.sin_port);
        }
    }
    return s;
}

bool port_free(int port) {
    sock_t s = open_loopback(port, nullptr);
    if (s == SOCK_BAD) {
        return false;
    }
    sock_close(s);
    return true;
}

// a destination: this computer only (a program that sets /sys/host to anything else is not obeyed)
bool loopback_addr(const std::string &host, int port, sockaddr_in *out) {
    memset(out, 0, sizeof *out);
    out->sin_family = AF_INET;
    out->sin_port = htons((unsigned short)port);
    std::string h = host == "localhost" ? "127.0.0.1" : host;
    if (inet_pton(AF_INET, h.c_str(), &out->sin_addr) != 1) {
        return false;
    }
    return (ntohl(out->sin_addr.s_addr) >> 24) == 127;
}

// a message from this socket to host:port (serialised by liblo, which frees the message)
void send_msg(sock_t from, const std::string &host, int port, const char *path, lo_message m) {
    sockaddr_in to;
    if (from != SOCK_BAD && port > 0 && port < 65536 && loopback_addr(host, port, &to)) {
        size_t len = 0;
        lo_message_serialise(m, path, nullptr, &len);
        std::vector<char> buf(len);
        if (lo_message_serialise(m, path, buf.data(), &len) != nullptr) {
            sendto(from, buf.data(), (int)len, 0, (sockaddr *)&to, sizeof to);
        }
    }
    lo_message_free(m);
}

// ---- helpers for the arguments (a client may send floats where we want ints)
bool num(const lo_arg *a, char t, double *out) {
    switch (t) {
    case 'i': *out = a->i; return true;
    case 'h': *out = (double)a->h; return true;
    case 'f': *out = a->f; return true;
    case 'd': *out = a->d; return true;
    case 'T': *out = 1; return true;
    case 'F': *out = 0; return true;
    default: return false;
    }
}

struct Args {
    lo_arg **argv;
    const char *types;
    int argc;
    bool ok = true;
    int at(int i, int lo = 0, int hi = 255) {
        double v = 0;
        if (i >= argc || !num(argv[i], types[i], &v)) {
            ok = false;
            return 0;
        }
        int n = (int)v;
        return n < lo ? lo : (n > hi ? hi : n);
    }
};

// ---- the device protocol
void send_to(Slot &s, lo_message m, const char *path) { send_msg(s.sock, s.host, s.dport, path, m); }

void reply_info(Slot &s, const std::string &host, int port) {
    auto one = [&](const char *path, lo_message m) { send_msg(s.sock, host, port, path, m); };
    lo_message m = lo_message_new();
    lo_message_add_string(m, s.id.c_str());
    one("/sys/id", m);
    if (s.cols > 0) {
        m = lo_message_new();
        lo_message_add_int32(m, s.cols);
        lo_message_add_int32(m, s.rows);
        one("/sys/size", m);
    }
    m = lo_message_new();
    lo_message_add_string(m, s.host.c_str());
    one("/sys/host", m);
    m = lo_message_new();
    lo_message_add_int32(m, s.dport);
    one("/sys/port", m);
    m = lo_message_new();
    lo_message_add_string(m, s.prefix.c_str());
    one("/sys/prefix", m);
    m = lo_message_new();
    lo_message_add_int32(m, 0);
    one("/sys/rotation", m);
}

void feed(Slot &s, const std::vector<uint8_t> &b) {
    if (b.empty() || s.dev == nullptr) {
        return;
    }
    if (s.feed_fn != nullptr) {
        s.feed_fn(s.dev, b.data(), b.size());
    } else if (F.host.feed != nullptr) {
        F.host.feed(s.dev, b.data(), b.size());
    }
}

void pack_levels(std::vector<uint8_t> &out, Args &a, int from, int count) { // count levels, two to a byte, high nibble first
    for (int i = 0; i < count; i += 2) {
        int hi = a.at(from + i, 0, 15), lo = a.at(from + i + 1, 0, 15);
        out.push_back((uint8_t)(hi << 4 | lo));
    }
}

void grid_message(Slot &s, const std::string &p, Args &a) {
    std::vector<uint8_t> m;
    if (p == "/grid/led/set") {
        int x = a.at(0), y = a.at(1), v = a.at(2);
        m = {(uint8_t)(v ? 0x11 : 0x10), (uint8_t)x, (uint8_t)y};
    } else if (p == "/grid/led/all") {
        m = {(uint8_t)(a.at(0) ? 0x13 : 0x12)};
    } else if (p == "/grid/led/map") {
        m = {0x14, (uint8_t)a.at(0), (uint8_t)a.at(1)};
        for (int i = 0; i < 8; i++) {
            m.push_back((uint8_t)a.at(2 + i));
        }
    } else if (p == "/grid/led/row") {
        int x = a.at(0), y = a.at(1);
        for (int i = 2; i < a.argc; i++) {
            m.insert(m.end(), {0x15, (uint8_t)(x + 8 * (i - 2)), (uint8_t)y, (uint8_t)a.at(i)});
        }
    } else if (p == "/grid/led/col") {
        int x = a.at(0), y = a.at(1);
        for (int i = 2; i < a.argc; i++) {
            m.insert(m.end(), {0x16, (uint8_t)x, (uint8_t)(y + 8 * (i - 2)), (uint8_t)a.at(i)});
        }
    } else if (p == "/grid/led/intensity") {
        m = {0x17, (uint8_t)a.at(0, 0, 15)};
    } else if (p == "/grid/led/level/set") {
        m = {0x18, (uint8_t)a.at(0), (uint8_t)a.at(1), (uint8_t)a.at(2, 0, 15)};
    } else if (p == "/grid/led/level/all") {
        m = {0x19, (uint8_t)a.at(0, 0, 15)};
    } else if (p == "/grid/led/level/map") {
        m = {0x1A, (uint8_t)a.at(0), (uint8_t)a.at(1)};
        pack_levels(m, a, 2, 64);
    } else if (p == "/grid/led/level/row") {
        int x = a.at(0), y = a.at(1);
        for (int g = 0; 2 + g * 8 + 7 < a.argc; g++) {
            m.insert(m.end(), {0x1B, (uint8_t)(x + 8 * g), (uint8_t)y});
            pack_levels(m, a, 2 + g * 8, 8);
        }
    } else if (p == "/grid/led/level/col") {
        int x = a.at(0), y = a.at(1);
        for (int g = 0; 2 + g * 8 + 7 < a.argc; g++) {
            m.insert(m.end(), {0x1C, (uint8_t)x, (uint8_t)(y + 8 * g)});
            pack_levels(m, a, 2 + g * 8, 8);
        }
    } else {
        return;
    }
    if (a.ok) {
        feed(s, m);
    }
}

void ring_message(Slot &s, const std::string &p, Args &a) {
    std::vector<uint8_t> m;
    if (p == "/ring/set") {
        m = {0x90, (uint8_t)a.at(0, 0, 3), (uint8_t)a.at(1, 0, 63), (uint8_t)a.at(2, 0, 15)};
    } else if (p == "/ring/all") {
        m = {0x91, (uint8_t)a.at(0, 0, 3), (uint8_t)a.at(1, 0, 15)};
    } else if (p == "/ring/map") {
        m = {0x92, (uint8_t)a.at(0, 0, 3)};
        pack_levels(m, a, 1, 64);
    } else if (p == "/ring/range") {
        m = {0x93, (uint8_t)a.at(0, 0, 3), (uint8_t)a.at(1, 0, 63), (uint8_t)a.at(2, 0, 63), (uint8_t)a.at(3, 0, 15)};
    } else {
        return;
    }
    if (a.ok) {
        feed(s, m);
    }
}

void device_message(int kind, const char *path, const char *types, lo_arg **argv, int argc) {
    Slot &s = F.slot[kind];
    if (!s.attached) {
        return;
    }
    std::string p = path;
    Args a{argv, types, argc};
    if (p.compare(0, 5, "/sys/") == 0) {
        if (p == "/sys/port") {
            int v = a.at(0, 1, 65535);
            if (a.ok) {
                s.dport = v;
            }
        } else if (p == "/sys/host") {
            sockaddr_in probe;
            if (argc >= 1 && types[0] == 's' && loopback_addr(&argv[0]->s, 1, &probe)) {
                s.host = &argv[0]->s;
            }
        } else if (p == "/sys/prefix") {
            if (argc >= 1 && types[0] == 's') {
                std::string v = &argv[0]->s;
                s.prefix = v.empty() || v[0] != '/' ? "/" + v : v;
            }
        } else if (p == "/sys/rotation") {
            // the virtual devices are not rotated for other programs (the window's rotation is only how the plate is drawn): 0 stays 0, /sys/info says so
        } else if (p == "/sys/info") {
            std::string host = s.host;
            int port = s.dport;
            if (argc == 1 && types[0] == 'i') {
                port = a.at(0, 1, 65535);
            } else if (argc >= 2 && types[0] == 's') {
                host = &argv[0]->s;
                port = a.at(1, 1, 65535);
            }
            reply_info(s, host, port);
        }
        return;
    }
    if (p.compare(0, s.prefix.size(), s.prefix) != 0) {
        return;
    }
    std::string rest = p.substr(s.prefix.size());
    if (is_grid(kind)) {
        grid_message(s, rest, a);
    } else {
        ring_message(s, rest, a);
    }
}

// ---- discovery
void notify_all(const char *path, Slot &s) {
    for (auto &n : F.notify) {
        lo_message m = lo_message_new();
        lo_message_add_string(m, s.id.c_str());
        lo_message_add_string(m, s.type.c_str());
        lo_message_add_int32(m, s.port);
        send_msg(F.disc, n.first, n.second, path, m);
    }
    F.notify.clear(); // as serialosc: a notification is sent once, the program asks again (/serialosc/notify)
}

void disc_message(const char *path, const char *types, lo_arg **argv, int argc) {
    std::string p = path;
    Args a{argv, types, argc};
    std::string host = "127.0.0.1";
    int port = 0;
    if (argc >= 2 && types[0] == 's') {
        host = &argv[0]->s;
        port = a.at(1, 1, 65535);
    } else if (argc == 1 && types[0] == 'i') {
        port = a.at(0, 1, 65535);
    } else {
        return;
    }
    if (p == "/serialosc/list") {
        for (int k = 0; k < OSC_FRONT_MAX; k++) {
            Slot &s = F.slot[k];
            if (s.attached) {
                lo_message m = lo_message_new();
                lo_message_add_string(m, s.id.c_str());
                lo_message_add_string(m, s.type.c_str());
                lo_message_add_int32(m, s.port);
                send_msg(F.disc, host, port, "/serialosc/device", m);
            }
        }
    } else if (p == "/serialosc/notify") {
        sockaddr_in probe;
        if (!loopback_addr(host, port, &probe)) {
            return;
        }
        auto n = std::make_pair(host, port);
        bool there = false;
        for (auto &x : F.notify) {
            there = there || x == n;
        }
        if (!there) {
            F.notify.push_back(n);
        }
    }
}

// one datagram: a message, or a bundle of them
void dispatch(int which, const char *data, size_t n) { // which: -1 discovery, else the kind
    if (n >= 16 && memcmp(data, "#bundle", 8) == 0) {
        size_t at = 16;
        while (at + 4 <= n) {
            uint32_t sz = ((uint8_t)data[at] << 24) | ((uint8_t)data[at + 1] << 16) | ((uint8_t)data[at + 2] << 8) | (uint8_t)data[at + 3];
            at += 4;
            if (sz == 0 || at + sz > n) {
                return;
            }
            dispatch(which, data + at, sz);
            at += sz;
        }
        return;
    }
    const char *path = lo_get_path((void *)data, (ssize_t)n);
    if (path == nullptr) {
        return;
    }
    int result = 0;
    lo_message m = lo_message_deserialise((void *)data, n, &result);
    if (m == nullptr) {
        return;
    }
    if (which < 0) {
        disc_message(path, lo_message_get_types(m), lo_message_get_argv(m), lo_message_get_argc(m));
    } else {
        device_message(which, path, lo_message_get_types(m), lo_message_get_argv(m), lo_message_get_argc(m));
    }
    lo_message_free(m);
}

// ---- the thread: every open socket, 20 ms at a time
void loop() {
    for (;;) {
        std::vector<std::pair<sock_t, int>> socks; // socket, which
        {
            std::lock_guard<std::recursive_mutex> g(F.lock);
            if (!F.run) {
                return;
            }
            if (F.disc != SOCK_BAD) {
                socks.push_back({F.disc, -1});
            }
            for (int k = 0; k < OSC_FRONT_MAX; k++) {
                if (F.slot[k].sock != SOCK_BAD) {
                    socks.push_back({F.slot[k].sock, k});
                }
            }
        }
        if (socks.empty()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        fd_set set;
        FD_ZERO(&set);
        int maxfd = 0;
        for (auto &s : socks) {
            FD_SET(s.first, &set);
            if ((int)s.first > maxfd) {
                maxfd = (int)s.first;
            }
        }
        timeval tv = {0, 20000};
        if (select(maxfd + 1, &set, nullptr, nullptr, &tv) <= 0) {
            continue;
        }
        std::lock_guard<std::recursive_mutex> g(F.lock);
        for (auto &s : socks) {
            // (a socket closed meanwhile is not read: the lock is held while one is closed)
            bool alive = s.second < 0 ? s.first == F.disc : s.first == F.slot[s.second].sock;
            if (!alive || !FD_ISSET(s.first, &set)) {
                continue;
            }
            static char buf[65536];
            for (int guard = 0; guard < 64; guard++) {
                int got = (int)recv(s.first, buf, sizeof buf, 0);
                if (got <= 0) {
                    break;
                }
                dispatch(s.second, buf, (size_t)got);
                timeval none = {0, 0};
                fd_set one;
                FD_ZERO(&one);
                FD_SET(s.first, &one);
                if (select((int)s.first + 1, &one, nullptr, nullptr, &none) <= 0) {
                    break;
                }
            }
        }
    }
}

void ensure_thread() {
    if (!F.run) {
        F.run = true;
        F.th = std::thread(loop);
    }
}

void close_slot_socket(Slot &s) {
    if (s.sock != SOCK_BAD) {
        sock_close(s.sock);
        s.sock = SOCK_BAD;
    }
    s.port = 0;
}

void maybe_close_discovery() {
    for (auto &s : F.slot) {
        if (s.wanted || s.attached) {
            return;
        }
    }
    if (F.disc != SOCK_BAD) {
        sock_close(F.disc);
        F.disc = SOCK_BAD;
    }
    F.notify.clear();
    F.probed_valid = false;
}

std::vector<uint8_t> clear_bytes(int kind) {
    if (is_grid(kind)) {
        return {0x12};
    }
    std::vector<uint8_t> m;
    for (int r = 0; r < 4; r++) {
        m.insert(m.end(), {0x91, (uint8_t)r, 0});
    }
    return m;
}

void note_held(void) {
    char name[128] = "";
    if (F.host.owner == nullptr || !F.host.owner(OSC_FRONT_PORT, name, sizeof name) || name[0] == 0) {
        snprintf(name, sizeof name, "another program");
    }
    F.held_by = name;
    F.probed = std::chrono::steady_clock::now();
    F.probed_valid = true;
}

} // namespace

extern "C" {

void osc_front_init(const osc_front_host_t *host) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    F.host = *host;
    F.inited = true;
}

void osc_front_shutdown(void) {
    {
        std::lock_guard<std::recursive_mutex> g(F.lock);
        for (auto &s : F.slot) {
            s.wanted = false;
            s.attached = false;
            close_slot_socket(s);
        }
        if (F.disc != SOCK_BAD) {
            sock_close(F.disc);
            F.disc = SOCK_BAD;
        }
        F.notify.clear();
        F.run = false;
    }
    if (F.th.joinable()) {
        F.th.join();
    }
}

int osc_front_set_share(int kind, int on) {
    if (kind < 0 || kind >= OSC_FRONT_MAX) {
        return 0;
    }
    int result;
    {
        std::lock_guard<std::recursive_mutex> g(F.lock);
        Slot &s = F.slot[kind];
        if (!on) {
            if (!s.wanted) {
                return 0;
            }
            s.wanted = false;
            result = 0;
        } else {
            if (s.wanted) {
                return 1;
            }
            if (F.disc == SOCK_BAD) {
                // tried by binding: nothing is claimed free that was not tried
                F.disc = open_loopback(OSC_FRONT_PORT, nullptr);
                if (F.disc == SOCK_BAD) {
                    note_held();
                    return -1;
                }
            }
            F.held_by.clear();
            s.wanted = true;
            ensure_thread();
            result = 1;
        }
    }
    if (F.host.changed != nullptr) {
        F.host.changed();
    }
    {
        std::lock_guard<std::recursive_mutex> g(F.lock);
        maybe_close_discovery();
    }
    return result;
}

const char *osc_front_state(int kind, char *buf, size_t cap) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    if (kind < 0 || kind >= OSC_FRONT_MAX) {
        snprintf(buf, cap, "off");
        return buf;
    }
    if (F.slot[kind].wanted) {
        snprintf(buf, cap, "on");
        return buf;
    }
    if (F.disc == SOCK_BAD) {
        auto now = std::chrono::steady_clock::now();
        if (!F.probed_valid || now - F.probed > std::chrono::milliseconds(400)) {
            if (port_free(OSC_FRONT_PORT)) {
                F.held_by.clear();
                F.probed = now;
                F.probed_valid = true;
            } else {
                note_held();
            }
        }
        if (!F.held_by.empty()) {
            snprintf(buf, cap, "blocked: %s", F.held_by.c_str());
            return buf;
        }
    }
    snprintf(buf, cap, "off");
    return buf;
}

int osc_front_wanted(int kind) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    return kind >= 0 && kind < OSC_FRONT_MAX && F.slot[kind].wanted;
}

int osc_front_attached(int kind) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    return kind >= 0 && kind < OSC_FRONT_MAX && F.slot[kind].attached;
}

static int attach_common(int kind, int cols, int rows, void *device, const char *id, const char *type, void (*feed_fn)(void *, const uint8_t *, size_t)) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    if (kind < 0 || kind >= OSC_FRONT_MAX) {
        return 0;
    }
    Slot &s = F.slot[kind];
    if (!s.wanted || F.disc == SOCK_BAD || s.attached) {
        return 0;
    }
    int port = 0;
    s.sock = open_loopback(0, &port);
    if (s.sock == SOCK_BAD) {
        return 0;
    }
    s.port = port;
    s.cols = cols;
    s.rows = rows;
    s.dev = device;
    s.feed_fn = feed_fn;
    s.host = "127.0.0.1";
    s.dport = 8000;
    s.prefix = "/monome";
    s.id = id;
    s.type = type;
    s.attached = true;
    feed(s, clear_bytes(kind)); // the other program starts from a dark device
    notify_all("/serialosc/add", s);
    return s.port;
}

int osc_front_attach(int kind, int cols, int rows, void *device) {
    if (kind < 0 || kind >= OSC_FRONT_KINDS) {
        return 0;
    }
    if (is_grid(kind)) {
        char t[48];
        snprintf(t, sizeof t, "monome %d (virtual)", cols * rows);
        return attach_common(kind, cols, rows, device, "m0000001", t, nullptr); // the id the virtual grid always had
    }
    return attach_common(kind, cols, rows, device, "m0000002", "monome arc 4 (virtual)", nullptr); // the virtual arc's own id
}

int osc_front_attach_real(int slot, int cols, int rows, void *device, const char *id, const char *type, void (*feed_fn)(void *, const uint8_t *, size_t)) {
    if (slot < OSC_FRONT_KINDS || slot >= OSC_FRONT_MAX) {
        return 0;
    }
    return attach_common(slot, cols, rows, device, id != nullptr ? id : "", type != nullptr ? type : "monome", feed_fn);
}

int osc_front_slot_for(const char *key) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    if (key == nullptr || key[0] == 0) {
        return -1;
    }
    for (int k = OSC_FRONT_KINDS; k < OSC_FRONT_MAX; k++) {
        if (F.slot[k].key == key) {
            return k;
        }
    }
    for (int k = OSC_FRONT_KINDS; k < OSC_FRONT_MAX; k++) {
        if (F.slot[k].key.empty()) {
            F.slot[k].key = key;
            return k;
        }
    }
    return -1;
}

const char *osc_front_slot_key(int slot) {
    return slot >= OSC_FRONT_KINDS && slot < OSC_FRONT_MAX ? F.slot[slot].key.c_str() : "";
}

void osc_front_detach(int kind) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    if (kind < 0 || kind >= OSC_FRONT_MAX) {
        return;
    }
    Slot &s = F.slot[kind];
    if (!s.attached) {
        return;
    }
    notify_all("/serialosc/remove", s);
    feed(s, clear_bytes(kind)); // what the other program drew does not stay on the device that goes back to norns
    s.attached = false;
    s.dev = nullptr;
    s.feed_fn = nullptr;
    close_slot_socket(s);
    maybe_close_discovery();
}

void osc_front_device_event(void *ctx, int ev, int a, int b) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    int kind = (int)(intptr_t)ctx;
    if (kind < 0 || kind >= OSC_FRONT_MAX || !F.slot[kind].attached) {
        return;
    }
    Slot &s = F.slot[kind];
    lo_message m = lo_message_new();
    std::string path = s.prefix;
    if (ev == OSC_FRONT_EV_KEY) { // a = x | y << 8, b = down
        path += "/grid/key";
        lo_message_add_int32(m, a & 0xff);
        lo_message_add_int32(m, (a >> 8) & 0xff);
        lo_message_add_int32(m, b ? 1 : 0);
    } else if (ev == OSC_FRONT_EV_ENC) { // a = ring, b = delta
        path += "/enc/delta";
        lo_message_add_int32(m, a);
        lo_message_add_int32(m, b);
    } else {
        path += "/enc/key";
        lo_message_add_int32(m, a);
        lo_message_add_int32(m, b ? 1 : 0);
    }
    send_to(s, m, path.c_str());
}

int osc_front_device_port(int kind) {
    std::lock_guard<std::recursive_mutex> g(F.lock);
    return kind >= 0 && kind < OSC_FRONT_MAX ? F.slot[kind].port : 0;
}

const char *osc_front_device_id(int kind) {
    return kind >= 0 && kind < OSC_FRONT_MAX ? F.slot[kind].id.c_str() : "";
}

} // extern "C"
