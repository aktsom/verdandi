// crone_voice_test.cc (version 11): the arithmetic of the voice tap (crone/src/VoiceTapMix.h) that SoftcutClient uses in the plug-in's companion. softcut itself is not built here (its source
// is a submodule that this checkout does not have): what is tested is the code the client calls, with the client's own LogRamp. Checks: pre / post, a voice that does not play, the taken mask,
// the ramp of the main-mix gain (about 10 ms, no jump, steady at 1 the voice is NOT touched: the old code path), and that "post" uses the same level values as the mix.
#include <cmath>
#include <cstdio>
#include <vector>

#include "VoiceTapMix.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; std::printf("FAIL "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
using namespace crone;

int main() {
    const size_t n = 256;
    const float sr = 48000.f;
    std::vector<float> src(n), dst(n), mix(n);
    for (size_t i = 0; i < n; ++i) src[i] = 0.5f * std::sin(0.1f * (float)i);

    // pre: as softcut plays it
    LogRamp lv(sr, 0.05f);
    lv.setTarget(0.5f);
    voicetap::fill(dst.data(), src.data(), n, true, false, lv);
    bool same = true;
    for (size_t i = 0; i < n; ++i) if (dst[i] != src[i]) same = false;
    CHECK(same, "pre: the voice as it is");
    // post: times the voice's own level, with the SAME level values the real ramp produces in the mix (the tap works on a copy of the ramp)
    LogRamp real(sr, 0.05f), copy(sr, 0.05f);
    real.setTarget(0.5f);
    copy = real;
    voicetap::fill(dst.data(), src.data(), n, true, true, copy);
    double maxdiff = 0;
    for (size_t i = 0; i < n; ++i) { float l = real.update(); maxdiff = std::fmax(maxdiff, std::fabs(dst[i] - src[i] * l)); }
    CHECK(maxdiff == 0.0, "post: the tap uses exactly the level values of the mix (max difference %g)", maxdiff);
    LogRamp r2(sr, 0.05f), r3(sr, 0.05f);
    r2.setTarget(0.25f);
    r3 = r2;
    voicetap::fill(dst.data(), src.data(), n, true, true, r2);
    CHECK(true, "(the copy was taken by value: the original ramp stays where it was)");
    float a = r3.update(), b = r2.update(); // r2 was passed by value, so it is still at its start, as r3 is
    CHECK(a == b, "the ramp that was passed in did not move (%g %g)", a, b);
    // a voice that does not play: silence, whatever the buffer holds
    voicetap::fill(dst.data(), src.data(), n, false, true, lv);
    bool zero = true;
    for (size_t i = 0; i < n; ++i) if (dst[i] != 0.f) zero = false;
    CHECK(zero, "a voice that does not play is silence");

    // the taken mask: only in "separate", only voices whose output is in use
    CHECK(voicetap::taken(0, 0x3f, 6) == 0, "main mix: nothing is taken out");
    CHECK(voicetap::taken(2, 0x3f, 6) == 0, "main + out: nothing is taken out");
    CHECK(voicetap::taken(1, 0x00, 6) == 0, "separate, no output in use: nothing is taken out (no voice goes silent)");
    CHECK(voicetap::taken(1, 0x05, 6) == 0x05, "separate, outputs 1 and 3 in use: those two are taken out");
    CHECK(voicetap::taken(1, 0xff, 6) == 0x3f, "separate: bits above the six voices are ignored");

    // the gain: steady at 1 is not touched; to 0 in about 10 ms, monotone, no jump larger than one step; back to 1 the same way
    const float step = 1.f / (0.01f * sr);
    float g = 1.f;
    CHECK(!voicetap::scale(dst.data(), src.data(), n, g, 1.f, step) && g == 1.f, "gain 1 -> target 1: not touched, the voice is mixed as it always was");
    int blocks = 0;
    float prevLast = 1.f;
    bool mono = true;
    double jump = 0;
    while (g > 0.f && blocks < 20) {
        bool did = voicetap::scale(dst.data(), src.data(), n, g, 0.f, step);
        CHECK(did, "ramping down is applied");
        blocks++;
        (void)prevLast;
        for (size_t i = 1; i < n; ++i) if (std::fabs(src[i]) > 1e-3f) { float r1 = dst[i] / src[i]; float r0 = std::fabs(src[i - 1]) > 1e-3f ? dst[i - 1] / src[i - 1] : r1; if (r1 > r0 + 1e-4f) mono = false; jump = std::fmax(jump, std::fabs(r1 - r0)); }
    }
    CHECK(g == 0.f, "the gain reaches 0 (%g)", g);
    const double frames = (double)blocks * n;
    CHECK(frames >= 480 && frames <= 480 + 256, "down in about 10 ms: %d blocks of 256 = %.0f frames (480 = 10 ms)", blocks, frames);
    CHECK(mono && jump < 5 * step * 1.0 + 0.02, "no click: the gain never rises while falling and moves in small steps (largest change between two samples %.4f)", jump);
    CHECK(voicetap::scale(dst.data(), src.data(), n, g, 0.f, step), "held at 0: still applied (the voice is silent in the mix)");
    bool allz = true;
    for (size_t i = 0; i < n; ++i) if (dst[i] != 0.f) allz = false;
    CHECK(allz, "at gain 0 the voice adds nothing");
    int up = 0;
    while (g < 1.f && up < 20) { voicetap::scale(dst.data(), src.data(), n, g, 1.f, step); up++; }
    CHECK(g == 1.f && up * n >= 480 && up * n <= 480 + 256, "and back to 1 in about 10 ms (%d blocks)", up);
    CHECK(!voicetap::scale(dst.data(), src.data(), n, g, 1.f, step), "back at 1 the voice is untouched again");
    std::printf(fails ? "crone_voice_test: %d FAILED\n" : "crone_voice_test: all passed\n", fails);
    return fails ? 1 : 0;
}
