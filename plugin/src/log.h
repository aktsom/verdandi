// the log file (logs/companion-test.log in the Verdandi folder of the owner). Written by ONE background thread that is started when the
// first instance is activated (never while the host scans the plug-in) and stopped when the last instance is gone.
// The audio thread only puts small plain records into a fixed ring (no allocation, no lock, no wait); the thread formats and writes them.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>

namespace companion {

enum LogType : uint8_t {
    LT_SETUP = 1,    // a: processMode, i: maxBlock, v0: sampleRate, b: sample size
    LT_ACTIVE,       // a: 0/1
    LT_FIRSTBLOCK,   // i: numSamples, a: numOutputs, b: busesWithBuffers
    LT_BLOCKSIZE,    // i: new block size
    LT_TRANSPORT,    // a: flags (low 8), b: flags >> 8, v0 tempo, v1 ppq, v2 tsNum, v3 tsDen, i: projectSamples
    LT_HEARTBEAT,    // v0 tempo, v1 ppq, v2 speed, v3 blocks (as double), a: playing, i: projectSamples, b: min block, c: max block
    LT_MIDI,         // a: kind, b: channel, c: data1, d: data2 (0..16383 or velocity*16383), i: sampleOffset
    LT_OFFLINE,      // a: reason (0 processMode, 1 speed), v0: speed
    LT_PARAM,        // a: id low, i: value as double in v0
    LT_OVERLOAD,     // not used in P0
    LT_SPIKE,        // P2v/P2w spike (a: 7 = one event of the mapping sweep, see the text in log.cpp)  P2v spike (CC probe): a: 5 a controller as a legacy CC out event (v0: variant 1 = a, 2 = b; b: channel index as sent, c: controller, d: value), 6 the same bytes as a data event (variant 3 = d), 4 the host gave no output list; i: sample position of the plug-in's clock
    LT_CTLTRACE,     // P2j: v[0] value (0..1), v[1] block number, c: controller, b: point number, a: points in the queue, i: sample offset
    LT_MIDIEVT,      // P2w (only with the user environment variable VERDANDI_MIDI_LOG=1): one event written to the host's output list. a: kind (1 note on, 2 note off, 3 poly pressure, 4 controller, 5 program change, 6 channel pressure, 7 pitch bend), b: channel index as written, c: note / controller, d: value (data 2 for a bend), v[0]: sample offset in the block, v[1]: block length, i: the plug-in's count of blocks
    LT_MIDIOUT       // P2v: a: 0 the first message left through the event output bus (b: status, c: data1, d: data2), 1 hanging notes were let go by the plug-in (v0: how many, v1: why: 1 deactivated or ended, 2 companion restarted or ended), 2 the host refused events (v0: how many in this block)
};

struct LogRecord {
    uint8_t type = 0, a = 0;
    uint16_t b = 0, c = 0, d = 0;
    int64_t i = 0;
    double v[4] = {0, 0, 0, 0};
};

// a single producer (the audio thread of one instance), a single consumer (the log thread)
class Ring {
  public:
    static constexpr uint32_t kSize = 512; // power of two
    bool push(const LogRecord &r) {
        uint32_t w = w_.load(std::memory_order_relaxed);
        if (w - r_.load(std::memory_order_acquire) >= kSize) {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        buf_[w & (kSize - 1)] = r;
        w_.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(LogRecord &r) {
        uint32_t rd = r_.load(std::memory_order_relaxed);
        if (rd == w_.load(std::memory_order_acquire)) return false;
        r = buf_[rd & (kSize - 1)];
        r_.store(rd + 1, std::memory_order_release);
        return true;
    }
    uint32_t takeDropped() { return dropped_.exchange(0); }

  private:
    LogRecord buf_[kSize];
    std::atomic<uint32_t> w_{0}, r_{0}, dropped_{0};
};

// what the log thread needs to say about an instance
struct InstanceTag {
    std::atomic<uint32_t> no{0}, id{0};
};

// text lines from threads that may allocate (the host's main thread): initialize, state, buses
void logText(const InstanceTag *who, const std::string &line);
// the log thread: reference counted (each active instance holds one)
void logAcquire();
void logRelease();
void logRegister(Ring *ring, const InstanceTag *who);
void logUnregister(Ring *ring);
std::string logPath();
std::string logStatus(); // "" when all is well, else why the file cannot be written
void setHostName(const std::string &name);
std::string hostName();

} // namespace companion
