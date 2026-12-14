// what the audio thread of one plug-in instance tells the window (all lock free, plain atomics: the audio thread never waits)
#pragma once
#include <atomic>
#include <cstdint>
#include "companion_config.h"

namespace companion {

// one MIDI event as the window shows it, packed in 64 bits: type(8) channel(8) data1(16) data2(16) sampleOffset(16)
enum MidiKind : uint8_t { kNoteOn = 1, kNoteOff = 2, kController = 3, kPolyPressure = 4 };
inline uint64_t packMidi(uint8_t kind, uint8_t ch, uint16_t d1, uint16_t d2, uint16_t off) {
    return (uint64_t)kind | ((uint64_t)ch << 8) | ((uint64_t)d1 << 16) | ((uint64_t)d2 << 32) | ((uint64_t)off << 48);
}

struct SharedInfo {
    static constexpr int kMidiKeep = 12;
    std::atomic<uint32_t> instanceNo{0}; // 1, 2, ... in this process, in the order the instances were made
    std::atomic<uint32_t> instanceId{0}; // random, saved in the state: the same after the set is reopened
    std::atomic<double> sampleRate{0};
    std::atomic<int32_t> maxBlock{0}, lastBlock{0}, minSeen{0}, maxSeen{0};
    std::atomic<int32_t> processMode{-1}; // 0 realtime, 1 prefetch, 2 offline
    std::atomic<bool> active{false}, offlineSeen{false};
    std::atomic<double> speed{0};         // audio time per wall clock time over the last seconds: 1.0 = real time, above about 2 = faster than real time (offline)
    std::atomic<uint32_t> ctxFlags{0};
    std::atomic<double> tempo{0}, ppq{0}, barPos{0};
    std::atomic<int64_t> projSamples{0};
    std::atomic<int32_t> tsNum{0}, tsDen{0};
    std::atomic<uint64_t> blocks{0};
    std::atomic<uint32_t> busActiveMask{0}; // bit n: output bus n is switched on by the host (set from the host's main thread)
    std::atomic<int32_t> testValue{0};
    std::atomic<double> gainDb{kDefaultGainDb};
    std::atomic<bool> tonesOn{true};
    std::atomic<uint32_t> saveCount{0};
    std::atomic<uint64_t> midi[kMidiKeep];
    std::atomic<uint32_t> midiCount{0};
    std::atomic<uint32_t> midiCtrlSeen{0}; // number of controller messages
    SharedInfo() {
        for (auto &m : midi) m.store(0);
    }
    void pushMidi(uint64_t packed) {
        uint32_t n = midiCount.load(std::memory_order_relaxed);
        midi[n % kMidiKeep].store(packed, std::memory_order_relaxed);
        midiCount.store(n + 1, std::memory_order_release);
    }
};

} // namespace companion

// the window (controller) finds the audio side (processor) of its instance through this table: the processor tells the controller a token in a
// message (IConnectionPoint). It works when both live in one process (Ableton: yes); in another case the window says so and shows nothing.
#include <map>
#include <memory>
#include <mutex>
namespace companion {
inline std::mutex &registryMutex() {
    static std::mutex m;
    return m;
}
inline std::map<int64_t, std::weak_ptr<SharedInfo>> &registryMap() {
    static std::map<int64_t, std::weak_ptr<SharedInfo>> m;
    return m;
}
inline int64_t registryAdd(const std::shared_ptr<SharedInfo> &p) {
    static int64_t next = 1;
    std::lock_guard<std::mutex> lk(registryMutex());
    int64_t t = next++;
    registryMap()[t] = p;
    return t;
}
inline std::shared_ptr<SharedInfo> registryFind(int64_t t) {
    std::lock_guard<std::mutex> lk(registryMutex());
    auto it = registryMap().find(t);
    return it == registryMap().end() ? nullptr : it->second.lock();
}
inline void registryRemove(int64_t t) {
    std::lock_guard<std::mutex> lk(registryMutex());
    registryMap().erase(t);
}
} // namespace companion
