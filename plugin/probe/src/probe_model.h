// The probe's model: 128 slots, their names, and the saved state. Pure C++ (no SDK), so that the state format can be tested by itself.
// PROBE ONLY: a test plug-in for the question "what does Ableton Live (and Push 2 in device mode) do when a plug-in renames its host parameters while it runs?"
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace probe {

constexpr int kSlots = 128;
constexpr int kFirstParamId = 1;          // slot n (0..127) has the host parameter id kFirstParamId + n
constexpr int kTouchSlot = 76;            // slot 077 (0-based 76): the one the "touch" button moves
constexpr int kDupA = 9, kDupB = 10;      // slots 010 and 011: the "same name" pair

// the refresh methods of the three "Name next slot" buttons
enum Method : int32_t { kMethodA = 0, kMethodB = 1, kMethodC = 2 };

// realistic norns-style names, one per press, in this order (a name may be longer than a Push 2 shows: that is part of the test)
inline const char *fixedName(int i) {
    static const char *n[] = {"reverb level", "LEVELS output", "tape speed", "delay feedback", "filter cutoff", "LEVELS monitor", "softcut rate", "SOFTCUT voice outputs",
                              "reverb size", "LEVELS input", "delay time", "filter resonance", "tape level", "engine level", "softcut level", "MOD depth",
                              "MOD rate", "amp attack", "amp release", "pitch glide", "grid brightness", "clock tempo", "mlre rec level", "mlre pre level",
                              // round 2: also long names (about 30 characters) and names with a slash or a colon
                              "softcut: rec level 1", "softcut: pre level 1", "softcut: rate 1 / octave", "LEVELS: monitor and input mix", "clock: midi out / transport",
                              "engine: PolyPerc cutoff", "reverb: input delay (ms)", "compressor: threshold level", "tape / wow and flutter depth", "delay: feedback 1/2",
                              "pitch", "pan", "send", "mix", "drive", "tone", "rate", "gain", "width", "speed", "decay", "bright", "reverb return level / dry", "mod: LFO 2 rate"};
    return n[i % (int)(sizeof n / sizeof n[0])];
}
constexpr int kFixedNames = 48;
inline std::string nameFor(int slot) { // slot 0-based
    if (slot < kFixedNames) return fixedName(slot);
    char b[48];
    std::snprintf(b, sizeof b, "norns param %03d", slot + 1);
    return b;
}
inline std::string defaultName(int slot) {
    char b[24];
    std::snprintf(b, sizeof b, "Slot %03d", slot + 1);
    return b;
}

struct Model {
    std::string name[kSlots];    // empty = unnamed ("Slot nnn")
    int32_t lastMethod = kMethodA;
    int32_t reannounceAtLoad = 1; // 1: when a saved state with names is loaded, announce the titles again a moment later (the controller does it from its timer)
    int title(int slot, std::string &out) const { out = name[slot].empty() ? defaultName(slot) : name[slot]; return 0; }
    std::string shown(int slot) const { return name[slot].empty() ? defaultName(slot) : name[slot]; }
    int nextUnnamed() const { for (int i = 0; i < kSlots; i++) if (name[i].empty()) return i; return -1; }
    int named() const { int n = 0; for (int i = 0; i < kSlots; i++) n += name[i].empty() ? 0 : 1; return n; }
};

// ---- the saved state: 'VPRB', version 1, lastMethod, reannounce, 128 doubles (the values), 128 names (int32 length + UTF-8 bytes)
constexpr uint32_t kMagic = 0x42525056u; // "VPRB"
constexpr int32_t kVersion = 1;

inline void put32(std::vector<uint8_t> &o, int32_t v) { uint8_t b[4]; std::memcpy(b, &v, 4); o.insert(o.end(), b, b + 4); }
inline void putD(std::vector<uint8_t> &o, double v) { uint8_t b[8]; std::memcpy(b, &v, 8); o.insert(o.end(), b, b + 8); }

inline std::vector<uint8_t> serialize(const Model &m, const double *values) {
    std::vector<uint8_t> o;
    put32(o, (int32_t)kMagic); put32(o, kVersion); put32(o, m.lastMethod); put32(o, m.reannounceAtLoad);
    for (int i = 0; i < kSlots; i++) putD(o, values ? values[i] : 0.0);
    for (int i = 0; i < kSlots; i++) { put32(o, (int32_t)m.name[i].size()); o.insert(o.end(), m.name[i].begin(), m.name[i].end()); }
    return o;
}

// false when the bytes are not a probe state (nothing is changed then)
inline bool parse(const uint8_t *p, size_t n, Model &m, double *values) {
    size_t at = 0;
    auto g32 = [&](int32_t &v) { if (at + 4 > n) return false; std::memcpy(&v, p + at, 4); at += 4; return true; };
    int32_t magic, ver, lm, ra;
    if (!g32(magic) || (uint32_t)magic != kMagic || !g32(ver) || ver != kVersion || !g32(lm) || !g32(ra)) return false;
    if (lm < 0 || lm > 2) return false;
    double v[kSlots];
    for (int i = 0; i < kSlots; i++) { if (at + 8 > n) return false; std::memcpy(&v[i], p + at, 8); at += 8; if (!(v[i] >= 0.0 && v[i] <= 1.0)) v[i] = 0.0; }
    Model t;
    t.lastMethod = lm; t.reannounceAtLoad = ra ? 1 : 0;
    for (int i = 0; i < kSlots; i++) {
        int32_t len; if (!g32(len) || len < 0 || len > 120 || at + (size_t)len > n) return false;
        t.name[i].assign((const char *)p + at, (size_t)len); at += (size_t)len;
    }
    m = t;
    if (values) for (int i = 0; i < kSlots; i++) values[i] = v[i];
    return true;
}

} // namespace probe
