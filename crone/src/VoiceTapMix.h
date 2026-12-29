/* VoiceTapMix.h: the arithmetic of the voice tap (SINGLE plug-in, protocol 12), in plain functions so that it can be tested without softcut, JACK or a sound card (plugin/tests/crone_voice_test.cc).
 * Used only by SoftcutClient.cpp under VERDANDI_COMPANION; no other build includes it. */
#ifndef CRONE_VOICETAPMIX_H
#define CRONE_VOICETAPMIX_H
#include <cstddef>
#include "Utilities.h"

namespace crone {
namespace voicetap {

/* one voice's block for the plug-in's output. A voice that does not play is silence. The voice is sent times its own level (`level` is a COPY of the voice's LogRamp: it moves exactly as the real one
 * will in the mix, so the tap and the mix see the same level values): a voice that a script stops by setting its level to 0 is silent on its output too. No pan, reverb or compressor (those are on the sum) */
inline void fill(float *dst, const float *src, size_t n, bool playing, LogRamp level) {
    if (!playing) {
        for (size_t i = 0; i < n; ++i) dst[i] = 0.f;
    } else {
        for (size_t i = 0; i < n; ++i) dst[i] = src[i] * level.update();
    }
}

/* does the voice go to the plug-in's extra outputs at all? Only in "separate" (1) and "main + out" (2). In "main mix" (0) the extra outputs stay silent */
inline bool sends(int mode) { return mode == 1 || mode == 2; }

/* the gain of a voice into the main mix moves to `target` (0 = taken out, 1 = in) by `step` per frame (1 / (0.01 s * rate): about 10 ms from one end to the other) and the voice's samples are scaled by it.
 * Returns true if anything was scaled (the gain is not steady at 1); false means `gain` and `target` are both 1 and dst was not touched: the caller mixes the voice as it always did */
inline bool scale(float *dst, const float *src, size_t n, float &gain, float target, float step) {
    if (gain == 1.f && target == 1.f) return false;
    float g = gain;
    for (size_t i = 0; i < n; ++i) {
        if (g < target) g = g + step > target ? target : g + step;
        else if (g > target) g = g - step < target ? target : g - step;
        dst[i] = src[i] * g;
    }
    gain = g;
    return true;
}

/* which voices leave the main mix: mode 1 ("separate") and the voice's output in use in the host. Returns the mask (bit v = voice v+1) */
inline unsigned taken(int mode, unsigned inuse, int voices) {
    unsigned t = 0;
    if (mode == 1) {
        for (int v = 0; v < voices; ++v) {
            if ((inuse >> v) & 1u) t |= 1u << v;
        }
    }
    return t;
}

} // namespace voicetap
} // namespace crone
#endif
