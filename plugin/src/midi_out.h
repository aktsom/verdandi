// midi_out.h (P2v): the plug-in's MIDI output, the parts that need neither the SDK nor the host: where an event goes inside a block, and which notes are on. Plain C++, fixed size, no allocation:
// the audio thread uses it. Tested on its own (plugin/tests/midi_out_test.cc) and through the test host.
//
// The output is ONE event output bus ("MIDI out", 16 channels). Only channel messages go out: note on / off, polyphonic pressure, controllers, program change, channel pressure, pitch bend. No MIDI clock, start, stop,
// continue or other real-time message, no system exclusive (the companion does not queue them).
#pragma once
#include <atomic>
#include <cstdint>

namespace companion {

// where, inside a host block of n frames, an event that norns made at time t_us goes. prevStartUs = the time the PREVIOUS block began (the plug-in's clock, the same one norns stamps events with): an event made while
// that block was being played goes into this block at the same distance from the block's start, so the spacing between events survives and nothing leaves before it was made. Older events (a backlog) go to frame 0;
// an event made after this block began goes to its last frame.
inline int32_t midiOutOffset(uint64_t t_us, uint64_t prevStartUs, uint32_t rate, int32_t n) {
    if (n <= 0) return 0;
    if (prevStartUs == 0 || t_us <= prevStartUs) return 0;
    const double fr = (double)(t_us - prevStartUs) * (double)(rate ? rate : 48000u) / 1e6;
    if (fr >= (double)(n - 1)) return n - 1;
    return (int32_t)fr;
}

// the notes that are on (per channel) and the channels whose sustain pedal is down, of what the plug-in really handed to the host
class MidiOutTracker {
  public:
    void reset() {
        for (auto &c : held_)
            for (auto &w : c) w = 0;
        sustain_ = 0;
    }
    // a message that went out (status 0x80..0xEF; a note on with velocity 0 is a note off)
    void sent(uint8_t status, uint8_t d1, uint8_t d2) {
        const unsigned ch = status & 0x0f;
        const uint8_t kind = status & 0xf0;
        if (kind == 0x90 && d2 != 0) held_[ch][(d1 & 0x7f) >> 5] |= 1u << (d1 & 31);
        else if (kind == 0x80 || kind == 0x90) held_[ch][(d1 & 0x7f) >> 5] &= ~(1u << (d1 & 31));
        else if (kind == 0xb0) {
            if (d1 == 64) { if (d2 >= 64) sustain_ |= (uint16_t)(1u << ch); else sustain_ &= (uint16_t)~(1u << ch); }
            else if (d1 == 123 || d1 == 120) for (auto &w : held_[ch]) w = 0; // all notes off / all sound off
        }
    }
    bool any() const {
        if (sustain_) return true;
        for (auto &c : held_)
            for (auto w : c) if (w) return true;
        return false;
    }
    unsigned heldNotes() const {
        unsigned n = 0;
        for (auto &c : held_)
            for (auto w : c) for (; w; w &= w - 1) ++n; // (portable: MSVC has no __builtin_popcount)
        return n;
    }
    // calls f(status, d1, d2) for every note off and every sustain release that lets everything go, and forgets them. returns how many
    template <class F>
    unsigned release(F f) {
        unsigned made = 0;
        for (unsigned ch = 0; ch < 16; ch++) {
            for (unsigned n = 0; n < 128; n++) {
                if (!(held_[ch][n >> 5] & (1u << (n & 31)))) continue;
                held_[ch][n >> 5] &= ~(1u << (n & 31));
                f((uint8_t)(0x80 | ch), (uint8_t)n, (uint8_t)0);
                made++;
            }
            if (sustain_ & (1u << ch)) {
                sustain_ &= (uint16_t)~(1u << ch);
                f((uint8_t)(0xb0 | ch), (uint8_t)64, (uint8_t)0);
                made++;
            }
        }
        return made;
    }

  private:
    uint32_t held_[16][4] = {};
    uint16_t sustain_ = 0;
};

} // namespace companion
