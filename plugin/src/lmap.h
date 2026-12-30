// LIVE MAP (the SINGLE plug-in): the map of which norns parameter sits in which host parameter ("slot"). Plain C++, no SDK, no host calls: parsed, written and tested by itself (plugin/tests/lmap_test.cc).
//
// The map is TEXT. norns (lua/core/livemap.lua) makes it and tells it to the plug-in; the plug-in keeps it in the project's state and gives it back to norns when the companion starts. The same text is what the
// plug-in's host parameters get their names from. Lines, fields separated by a TAB, a TAB, a line end or a backslash inside a field is written \t \n \\ :
//
//   LM1                                              the first line: this text is a LIVE MAP map, version 1 (anything else is not a map)
//   h  on=1  hint=1                                  switches saved with the project: mapping on, the first-time hint has been shown (a line this version does not know is skipped)
//   s  <slot 1..128>  <M|R>  <scope>  <id>  <name>  <t|->
//         M = mapped: the slot carries a norns parameter and is shown to the host under <name>
//         R = retired: the slot was cleared; it stays EMPTY (shown to the host as "Slot nnn") and is never given to another parameter until the owner frees it (the line is then left out)
//         scope = "sys" (a parameter of norns itself) or the short name of a script (the next build); id = the parameter's id; name = what Live and Push 2 show (norns keeps it to 12 characters)
//         t = the host has been sent the touch that makes Live list the slider, - = not yet
//   a slot without a line is free (never used)
//
// What the plug-in needs of it: the title of each slot, nothing else. It does not look at scope or id.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace companion {

constexpr int kLmapSlots = 128;
constexpr int kLmapTitleMax = 24; // bytes of a title the plug-in gives to the host (norns keeps names to 12 characters; a longer one from a newer norns is cut, never refused)

struct LmapSlot {
    char state = 0; // 0 free, 'M' mapped, 'R' retired
    std::string scope, id, name;
    bool touched = false;
};

struct LmapMap {
    bool on = false, hint = false;
    LmapSlot slot[kLmapSlots];
    int mapped() const { int n = 0; for (auto &s : slot) n += s.state == 'M' ? 1 : 0; return n; }
    int retired() const { int n = 0; for (auto &s : slot) n += s.state == 'R' ? 1 : 0; return n; }
    int touchedCount() const { int n = 0; for (auto &s : slot) n += (s.state == 'M' && s.touched) ? 1 : 0; return n; }
    bool empty() const { for (auto &s : slot) if (s.state) return false; return !on && !hint; }
};

inline std::string lmapEscape(const std::string &t) {
    std::string o;
    for (char c : t) {
        if (c == '\t') o += "\\t";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\\') o += "\\\\";
        else o += c;
    }
    return o;
}
inline std::string lmapUnescape(const std::string &t) {
    std::string o;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == '\\' && i + 1 < t.size()) {
            char n = t[++i];
            o += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
        } else o += t[i];
    }
    return o;
}

// text -> map. false = not a map text (the map is left empty). An empty text is a valid empty map (the project had nothing mapped).
inline bool lmapParse(const std::string &text, LmapMap &out) {
    out = LmapMap();
    if (text.empty()) return true;
    size_t pos = 0;
    bool first = true;
    while (pos <= text.size()) {
        size_t e = text.find('\n', pos);
        std::string line = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        pos = e == std::string::npos ? text.size() + 1 : e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            first = false;
            if (line != "LM1") { out = LmapMap(); return false; }
            continue;
        }
        if (line.empty()) continue;
        std::vector<std::string> f;
        size_t a = 0;
        for (;;) {
            size_t t = line.find('\t', a);
            if (t == std::string::npos) { f.push_back(line.substr(a)); break; }
            f.push_back(line.substr(a, t - a));
            a = t + 1;
        }
        if (f[0] == "h") {
            for (size_t i = 1; i < f.size(); i++) {
                if (f[i] == "on=1") out.on = true;
                else if (f[i] == "hint=1") out.hint = true;
            }
        } else if (f[0] == "s" && f.size() >= 6) {
            int n = std::atoi(f[1].c_str());
            if (n < 1 || n > kLmapSlots) continue;
            LmapSlot &s = out.slot[n - 1];
            const char st = f[2].empty() ? 0 : f[2][0];
            std::string id = lmapUnescape(f[4]);
            if (st == 'M' && !id.empty()) {
                s.state = 'M';
                s.scope = lmapUnescape(f[3]);
                s.id = id;
                s.name = lmapUnescape(f[5]);
                s.touched = f.size() >= 7 && f[6] == "t";
            } else if (st == 'M' || st == 'R') { // (a mapped line without a parameter points at nothing: it is a retired slot, not a mapped one)
                s = LmapSlot();
                s.state = 'R';
            }
        }
    }
    return true;
}

// a title for the host: the name cut to kLmapTitleMax bytes (not in the middle of a UTF-8 character), control characters out; empty names are not titles
inline std::string lmapClean(const std::string &name) {
    std::string o;
    for (unsigned char c : name) if (c >= 32 && c != 127) o += (char)c;
    if ((int)o.size() > kLmapTitleMax) {
        size_t n = kLmapTitleMax;
        while (n > 0 && ((unsigned char)o[n] & 0xC0) == 0x80) n--;
        o.resize(n);
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}
inline std::string lmapDefaultTitle(int slot0) {
    char b[24];
    std::snprintf(b, sizeof b, "Slot %03d", slot0 + 1);
    return b;
}
inline std::string lmapTitle(const LmapMap &m, int slot0) {
    if (slot0 < 0 || slot0 >= kLmapSlots) return "";
    const LmapSlot &s = m.slot[slot0];
    if (s.state == 'M') {
        std::string t = lmapClean(s.name);
        if (!t.empty()) return t;
    }
    return lmapDefaultTitle(slot0);
}

inline std::string lmapSerialize(const LmapMap &m) {
    std::string o = "LM1\nh\ton=" + std::string(m.on ? "1" : "0") + "\thint=" + (m.hint ? "1" : "0") + "\n";
    for (int i = 0; i < kLmapSlots; i++) {
        const LmapSlot &s = m.slot[i];
        if (!s.state) continue;
        o += "s\t" + std::to_string(i + 1) + "\t" + std::string(1, s.state) + "\t" + lmapEscape(s.scope) + "\t" + lmapEscape(s.id) + "\t" + lmapEscape(s.name) + "\t" + (s.touched ? "t" : "-") + "\n";
    }
    return o;
}

// "nothing mapped and the switches at their defaults" and "" are the same map: a fresh project that norns tells an empty map is not a changed project
inline std::string lmapCanon(const std::string &text) {
    LmapMap m;
    if (!lmapParse(text, m)) return text;
    return m.empty() ? std::string() : lmapSerialize(m);
}

// ---- the project's state: chunk "VLMP" = u32 text length, the text, u32 number of values, that many float32 (all little endian). The chunk is inside the plug-in's state (processor.cpp); a build that does not know it skips it.
constexpr uint32_t kChunkLmap = 0x504d4c56; // "VLMP"
constexpr uint32_t kMaxLmapText = 16000;
inline uint32_t lmapLe32(const std::string &b, size_t at) { return (uint32_t)(uint8_t)b[at] | ((uint32_t)(uint8_t)b[at + 1] << 8) | ((uint32_t)(uint8_t)b[at + 2] << 16) | ((uint32_t)(uint8_t)b[at + 3] << 24); }
inline void lmapPut32(std::string &o, uint32_t v) { for (int i = 0; i < 4; i++) o += (char)((v >> (8 * i)) & 0xff); }
inline std::string lmapMakeChunk(const std::string &text, const float *values /* kLmapSlots */) {
    std::string o;
    lmapPut32(o, (uint32_t)text.size());
    o += text;
    lmapPut32(o, (uint32_t)kLmapSlots);
    for (int i = 0; i < kLmapSlots; i++) { uint32_t bits; std::memcpy(&bits, &values[i], 4); lmapPut32(o, bits); }
    return o;
}
// false = not a chunk of this kind (cut, or a text longer than we keep): nothing is taken
inline bool lmapParseChunk(const std::string &b, std::string &text, std::vector<float> &vals) {
    if (b.size() < 8) return false;
    const uint32_t tl = lmapLe32(b, 0);
    if (tl > kMaxLmapText || 4 + (uint64_t)tl + 4 > b.size()) return false;
    std::string t = b.substr(4, tl);
    const uint32_t nv = lmapLe32(b, 4 + tl);
    std::vector<float> v;
    for (uint32_t i = 0; i < nv && i < (uint32_t)kLmapSlots && 8 + (uint64_t)tl + 4 * (i + 1) <= b.size(); i++) {
        uint32_t bits = lmapLe32(b, 8 + tl + 4 * i);
        float f;
        std::memcpy(&f, &bits, 4);
        v.push_back((f >= 0.f && f <= 1.f) ? f : 0.f); // (a NaN or a value out of range is not a value)
    }
    text = t;
    vals = v;
    return true;
}

} // namespace companion
