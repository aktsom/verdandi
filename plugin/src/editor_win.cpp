// the small plug-in window (Windows only): a few lines of text that show what the host tells the plug-in, plus buttons for the test value.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <string>

#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/pluginview.h"

#include "companion_config.h"
#include "controller.h"
#include "ids.h"
#include "../ipc/companion_ipc.h"
#include "log.h"
#include "push_active.h"
#include "version.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace companion {
namespace {

constexpr UINT_PTR kTimerId = 1;
constexpr int kIdMinus = 201, kIdPlus = 202, kIdPlus10 = 203, kIdTones = 204, kIdShow = 205, kIdLmapTest = 206;
constexpr int kExtraRow = kLiveMap ? 34 : 0; // version 13: the SINGLE plug-in has a second row of buttons (LIVE MAP); the other plug-ins' window is as it was
constexpr int kW = 720, kH = 420 + kExtraRow;

class CompanionView : public CPluginView {
  public:
    explicit CompanionView(CompanionController *c) : ctl_(c) {
        ctl_->addRef();
        ViewRect r(0, 0, kW, kH);
        setRect(r);
    }
    ~CompanionView() override { ctl_->release(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override { return FIDStringsEqual(type, kPlatformTypeHWND) ? kResultTrue : kResultFalse; }
    tresult PLUGIN_API canResize() override { return kResultFalse; }
    tresult PLUGIN_API onSize(ViewRect *r) override {
        if (r) rect = *r;
        return kResultOk;
    }

    void attachedToParent() override {
        static bool registered = false;
        if (!registered) {
            WNDCLASSA wc{};
            wc.lpfnWndProc = &CompanionView::wndProc;
            wc.hInstance = GetModuleHandleA(nullptr);
            wc.lpszClassName = "VerdandiCompanionTestView";
            wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
            wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
            RegisterClassA(&wc);
            registered = true;
        }
        HWND parent = (HWND)systemWindow;
        hwnd_ = CreateWindowExA(0, "VerdandiCompanionTestView", "", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, kW, kH, parent, nullptr, GetModuleHandleA(nullptr), this);
    }
    void removedFromParent() override {
        if (hwnd_) {
            KillTimer(hwnd_, kTimerId);
            DestroyWindow(hwnd_);
            if (font_) { DeleteObject(font_); font_ = nullptr; }
            text_ = nullptr;
            hwnd_ = nullptr;
        }
    }

  private:
    static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
        CompanionView *self = (CompanionView *)GetWindowLongPtrA(h, GWLP_USERDATA);
        if (m == WM_NCCREATE) {
            self = (CompanionView *)((CREATESTRUCTA *)l)->lpCreateParams;
            SetWindowLongPtrA(h, GWLP_USERDATA, (LONG_PTR)self);
        } else if (m == WM_CREATE && self) {
            self->build(h);
        } else if (m == WM_TIMER && self) {
            self->refresh();
            return 0;
        } else if (m == WM_COMMAND && self && HIWORD(w) == BN_CLICKED) {
            self->button(LOWORD(w));
            return 0;
        }
        return DefWindowProcA(h, m, w, l);
    }
    void build(HWND h) {
        font_ = CreateFontA(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, "Consolas");
        // (P2j) a read-only edit field with a scroll bar: the status text is longer than the window and was cut off in a plain label; long lines wrap, the mouse wheel and the bar scroll
        text_ = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "starting", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 8, 6, kW - 16, kH - 50 - kExtraRow, h, nullptr, GetModuleHandleA(nullptr), nullptr);
        SendMessageA(text_, WM_SETFONT, (WPARAM)font_, TRUE);
        struct B { const char *t; int id, x; } bs[] = {{"Test value -1", kIdMinus, 8}, {"Test value +1", kIdPlus, 150}, {"Test value +10", kIdPlus10, 292}, {"Test tones on/off", kIdTones, 434}, {"Show/hide norns", kIdShow, 576}};
        for (auto &b : bs) CreateWindowExA(0, "BUTTON", b.t, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, b.x, kH - 38 - kExtraRow, 135, 28, h, (HMENU)(INT_PTR)b.id, GetModuleHandleA(nullptr), nullptr);
        if (kLiveMap) CreateWindowExA(0, "BUTTON", "LIVE MAP test: name and touch all 128 slots (again: end the test)", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 8, kH - 38, 703, 28, h, (HMENU)(INT_PTR)kIdLmapTest, GetModuleHandleA(nullptr), nullptr);
        SetTimer(h, kTimerId, 100, nullptr);
        refresh();
    }
    void button(int id) {
        if (id == kIdShow) { // P2h: the X of the norns window only hides it; this brings it back (and hides it again)
            if (auto si = ctl_->info()) si->showRequests.fetch_add(1);
            return;
        }
        if (id == kIdLmapTest) { // version 13: the 128-slot check (names "test 001" .. "test 128", every slot touched; say how many Live took)
            ctl_->lmapTestToggle();
            refresh();
            return;
        }
        if (id == kIdTones) { // the P0 test tones, a fallback switch (off by default)
            double nv = ctl_->getParamNormalized(kParamTones) > 0.5 ? 0.0 : 1.0;
            ctl_->beginEdit(kParamTones);
            ctl_->setParamNormalized(kParamTones, nv);
            ctl_->performEdit(kParamTones, nv);
            ctl_->endEdit(kParamTones);
            refresh();
            return;
        }
        int delta = id == kIdMinus ? -1 : id == kIdPlus ? 1 : id == kIdPlus10 ? 10 : 0;
        if (!delta) return;
        ParamValue cur = ctl_->getParamNormalized(kParamTest) * kTestValueMax;
        int v = (int)(cur + 0.5) + delta;
        if (v < 0) v = 0;
        if (v > kTestValueMax) v = kTestValueMax;
        double n = (double)v / kTestValueMax;
        ctl_->beginEdit(kParamTest);
        ctl_->setParamNormalized(kParamTest, n);
        ctl_->performEdit(kParamTest, n);
        ctl_->endEdit(kParamTest);
        refresh();
    }
    static const char *midiName(uint8_t k) {
        switch (k) {
        case kNoteOn: return "note on ";
        case kNoteOff: return "note off";
        case kController: return "ctrl    ";
        case kPolyPressure: return "pressure";
        }
        return "?";
    }
    void refresh() {
        if (!hwnd_ && !text_) return;
        auto si = ctl_->info();
        char buf[6144];
        int n = 0;
        n += std::snprintf(buf + n, sizeof buf - n, "%s  build %s\r\n", kPluginTitle, kBuild);
        if (!si) {
            n += std::snprintf(buf + n, sizeof buf - n, "No audio information: the host runs the audio part of this plug-in in another process.\r\nTest value: %d\r\n", (int)(ctl_->getParamNormalized(kParamTest) * kTestValueMax + 0.5));
        } else {
            uint32_t mask = si->busActiveMask.load();
            n += std::snprintf(buf + n, sizeof buf - n, "Instance %u (id %08x)   host: %s\r\nWorking folder: one of companion\\instances (the log says which; the instance's state is in the project)\r\n", si->instanceNo.load(), si->instanceId.load(), hostName().c_str());
            n += std::snprintf(buf + n, sizeof buf - n, "Tempo: %.3f BPM   Time signature: %d/%d\r\n", si->tempo.load(), si->tsNum.load(), si->tsDen.load());
            uint32_t f = si->ctxFlags.load();
            n += std::snprintf(buf + n, sizeof buf - n, "Play state: %s%s%s\r\n", (f & ProcessContext::kPlaying) ? "PLAYING" : "stopped", (f & ProcessContext::kRecording) ? " RECORDING" : "", (f & ProcessContext::kCycleActive) ? " LOOP" : "");
            n += std::snprintf(buf + n, sizeof buf - n, "Beat position: %.4f   Bar start: %.4f   Samples: %lld\r\n", si->ppq.load(), si->barPos.load(), (long long)si->projSamples.load());
            n += std::snprintf(buf + n, sizeof buf - n, "Sample rate: %.0f Hz   Block: last %d, max %d (seen %d..%d)\r\n", si->sampleRate.load(), si->lastBlock.load(), si->maxBlock.load(), si->minSeen.load(), si->maxSeen.load());
            int pm = si->processMode.load();
            n += std::snprintf(buf + n, sizeof buf - n, "Process mode: %s   Speed: %.2fx real time%s\r\n", pm == 2 ? "OFFLINE" : pm == 1 ? "prefetch" : pm == 0 ? "realtime" : "?", si->speed.load(), si->offlineSeen.load() ? (pm == 2 ? "   (an offline pass: freeze or export)" : "   (an offline pass was seen earlier, now back in real-time)") : "");
            {
                char lt[400];
                si->getLinkText(lt, sizeof lt);
                int ls = si->linkState.load();
                const char *st = ls == kLinkRunning ? "RUNNING" : ls == kLinkStarting ? "STARTING" : ls == kLinkEngineStarting ? "norns up, sound engine STARTING" : ls == kLinkEngineFailed ? "norns up, SOUND ENGINE FAILED" : ls == kLinkFailed ? "FAILED" : ls == kLinkStopped ? "stopped" : "off";
                n += std::snprintf(buf + n, sizeof buf - n, "Verdandi: %s   %s\r\n", st, lt);
                if (si->offlineSilence.load()) n += std::snprintf(buf + n, sizeof buf - n, "OFFLINE (Freeze or bounce): real-time only, so the output is silent. Record the output to an audio track, then freeze that.\r\n");
                {
                    // S3 (display only): the hand-over text comes from the same function as norns' AUDIO page (cipc_handover_range_text, plugin/ipc/companion_ipc.h): chunk and delay range
                    char ho[48];
                    cipc_handover_range_text(ho, sizeof ho, si->engineFrames.load(), (uint32_t)si->sampleRate.load());
                    n += std::snprintf(buf + n, sizeof buf - n, "Latency %u frames (plug-in), hand-over chunk %u frames, delay %s (up to %u frames = %.1f ms; not added to the latency)   Underruns %llu   Dropped blocks %llu   Restarts %llu\r\n", si->latencyFrames.load(), (unsigned)cipc_handover_chunk(si->engineFrames.load()), ho, si->engineFrames.load(), si->sampleRate.load() > 0 ? 1000.0 * si->engineFrames.load() / si->sampleRate.load() : 0.0, (unsigned long long)si->linkUnderruns.load(), (unsigned long long)si->linkDropped.load(), (unsigned long long)si->linkRestarts.load());
                    n += std::snprintf(buf + n, sizeof buf - n, "Sidechain into norns' input: %s\r\n", si->sidechainLive.load() ? "a track feeds it" : "nothing (silent)");
                    if (kVoiceOutputs) { // version 11: softcut's voices on the extra outputs (norns PARAMS > SOFTCUT > voice outputs)
                        const uint32_t vm = si->voiceMode.load(), vo = si->voiceOut.load();
                        std::string list;
                        for (int v = 0; v < 6; v++) if ((vo >> v) & 1u) list += (list.empty() ? "" : " ") + std::to_string(v + 1);
                        n += std::snprintf(buf + n, sizeof buf - n, "Voice outputs (norns PARAMS > SOFTCUT): %s   Voices out of the main mix now: %s%s\r\nThe voice outputs carry each voice dry (its own level only; no pan, reverb or compressor): add effects on the track in Live. In main mix they stay silent.\r\n", vm == 1 ? "separate" : vm == 2 ? "main + out" : "main mix", list.empty() ? "none" : list.c_str(), list.empty() ? "" : "   (a track on Monitor Off still counts as in use: that voice is then silent)");
                    }
                }
                n += std::snprintf(buf + n, sizeof buf - n, "Companion: blocks %llu   MIDI in %llu   MIDI not played: while starting %llu, during offline passes %llu   lost %llu   Verdandi sees tempo %.3f ppq %.4f jumps %llu\r\n", (unsigned long long)si->linkCompBlocks.load(), (unsigned long long)si->linkCompMidi.load(), (unsigned long long)si->midiDropStarting.load(), (unsigned long long)si->midiDropOffline.load(), (unsigned long long)si->linkMidiLost.load(), si->compTempo.load(), si->compPpq.load(), (unsigned long long)si->compJumps.load());
            }
            std::string buses;
            for (int b = 0; b < kBusCount; b++) buses += (mask >> b & 1) ? "1" : "0";
            if (kLiveMap) { // version 13: LIVE MAP
                const std::string lm = ctl_->lmapStatus();
                n += std::snprintf(buf + n, sizeof buf - n, "%s", lm.c_str());
            }
            n += std::snprintf(buf + n, sizeof buf - n, "Output buses on (main first): %s   Active: %s   Blocks: %llu\r\n", buses.c_str(), si->active.load() ? "yes" : "no", (unsigned long long)si->blocks.load());
            n += std::snprintf(buf + n, sizeof buf - n, "Test value: %d   Gain: %.1f dB   Tones: %s   Saved %u times\r\n", si->testValue.load(), si->gainDb.load(), si->tonesOn.load() ? "on" : "off", si->saveCount.load());
            {
                // the first start of Verdandi can take long: Windows scans the new files (Windows Defender), many of them
                int ls2 = si->linkState.load();
                if ((ls2 == kLinkStarting || ls2 == kLinkEngineStarting) && si->linkSeconds.load() >= 10)
                    n += std::snprintf(buf + n, sizeof buf - n, "First start: Windows may scan new files, please wait (%u s so far; the first start can take a minute or more, later starts take a few seconds).\r\n", si->linkSeconds.load());
            }
            n += std::snprintf(buf + n, sizeof buf - n, "Host MIDI: note on %llu, note off %llu, pressure %llu (merged %llu), controllers %llu%s\r\n", (unsigned long long)si->midiNoteOn.load(), (unsigned long long)si->midiNoteOff.load(),
                               (unsigned long long)si->midiPressure.load(), (unsigned long long)si->midiPressureMerged.load(), (unsigned long long)si->midiCtrlSeen.load(), si->midiBad.load() ? "   (some keys above 127 were skipped)" : "");
            {   // P2v: MIDI out (the device "Verdandi host" of norns): what left through the event output bus, by kind, and what did not
                n += std::snprintf(buf + n, sizeof buf - n, "MIDI out: notes %llu, bend %llu, CC %llu, other %llu   dropped %llu%s\r\n", (unsigned long long)si->outNotes.load(), (unsigned long long)si->outBend.load(), (unsigned long long)si->outCC.load(), (unsigned long long)si->outOther.load(),
                                   (unsigned long long)(si->outCompDropped.load() + si->outHostRefused.load() + si->outNoList.load() + si->outOffline.load()),
                                   si->outReleased.load() || si->outCompFlushes.load() ? "   hanging notes let go: yes" : "");
            }
            {   // P2o: the Push and the active instance, one short line
                uint32_t me = si->instanceNo.load(), act = pushActive().active();
                if (!si->pushReader.load()) n += std::snprintf(buf + n, sizeof buf - n, "Push: this instance reads no Push port (DEVICE is not a Push port)\r\n");
                else if (act == 0) n += std::snprintf(buf + n, sizeof buf - n, "Push: no active instance yet, every instance on the Push port reads it (arm this track and touch the Push once)\r\n");
                else if (act == me) {
                    int64_t ago = si->pushLastAtMs.load() ? (int64_t)(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() - si->pushLastAtMs.load()) / 1000 : -1;
                    char when[48] = "";
                    if (ago >= 0) std::snprintf(when, sizeof when, " (taken %lld s ago)", (long long)ago);
                    n += std::snprintf(buf + n, sizeof buf - n, "Push: THIS is the active instance%s   given on %llu, dropped %llu\r\n", when, (unsigned long long)si->pushReplayed.load(), (unsigned long long)si->pushDropped.load());
                } else n += std::snprintf(buf + n, sizeof buf - n, "Push: instance %u is the active instance; this one waits (arm this track and touch the Push once)   dropped %llu\r\n", act, (unsigned long long)si->pushDropped.load());
            }
            n += std::snprintf(buf + n, sizeof buf - n, "Into norns: MIDI delivered to the device 'Verdandi host' %llu, found no device %llu   Clock: ticks %llu, start %llu, stop %llu, position %llu\r\n", (unsigned long long)si->compDelivered.load(),
                               (unsigned long long)si->compNoDev.load(), (unsigned long long)si->compTicks.load(), (unsigned long long)si->compStarts.load(), (unsigned long long)si->compStops.load(), (unsigned long long)si->compSpps.load());
            {
                uint64_t vg = si->devVGrid.load(), va = si->devVArc.load();
                char gtx[96] = "closed", atx[96] = "closed";
                if (vg) std::snprintf(gtx, sizeof gtx, "open, %llu keys (keys in %llu, LED frames %llu)", (unsigned long long)vg, (unsigned long long)si->devGridIn.load(), (unsigned long long)si->devGridLeds.load());
                if (va) std::snprintf(atx, sizeof atx, "open, %llu rings (turns in %llu, LED frames %llu)", (unsigned long long)va, (unsigned long long)si->devArcIn.load(), (unsigned long long)si->devArcLeds.load());
                n += std::snprintf(buf + n, sizeof buf - n, "This instance's grid: virtual grid %s   virtual arc %s   real devices %llu\r\n", gtx, atx, (unsigned long long)si->devReal.load());
            }
            {   // P2b: this instance's real grid and arc, or "none", and why a named one does not work
                std::string dt = si->getDevText();
                if (dt.empty()) dt = "Real grid: none\nReal arc: none\n";
                for (char c : dt) {
                    if (c == '\n') n += std::snprintf(buf + n, sizeof buf - n, "\r\n");
                    else if (n + 3 < (int)sizeof buf) buf[n++] = c;
                }
                buf[n < (int)sizeof buf ? n : (int)sizeof buf - 1] = 0;
            }
            uint32_t cnt = si->midiCount.load(std::memory_order_acquire);
            n += std::snprintf(buf + n, sizeof buf - n, "Last notes and controllers (last 6 of %u; value 0-127):\r\n", cnt);
            for (uint32_t i = 0; i < 6 && i < cnt; i++) {
                uint64_t p = si->midi[(cnt - 1 - i) % SharedInfo::kMidiKeep].load(std::memory_order_relaxed);
                unsigned v14 = (unsigned)((p >> 32) & 0xffff), v7 = (v14 * 127u + 8191u) / 16383u;
                n += std::snprintf(buf + n, sizeof buf - n, "  %s ch %u  %u  value %u\r\n", midiName((uint8_t)p), (unsigned)((p >> 8) & 0xff) + 1, (unsigned)((p >> 16) & 0xffff), v7 > 127 ? 127u : v7);
            }
        }
        if (si) n += std::snprintf(buf + n, sizeof buf - n, "norns window: %s (the X of the window only hides it; the button below brings it back)\r\n", si->normsWinHidden.load() ? "HIDDEN" : "shown");
        n += std::snprintf(buf + n, sizeof buf - n, "Log: %s\r\n", logPath().c_str());
        if (n != last_ || last_text_ != buf) {
            // the text is set again when it changes (every 100 ms at most): the place in it stays (the first visible line), else a scrolled-down reader would be thrown to the top
            LRESULT top = SendMessageA(text_, EM_GETFIRSTVISIBLELINE, 0, 0);
            SetWindowTextA(text_, buf);
            if (top > 0) SendMessageA(text_, EM_LINESCROLL, 0, top);
            last_text_ = buf;
            last_ = n;
        }
    }

    CompanionController *ctl_;
    HWND hwnd_ = nullptr, text_ = nullptr;
    HFONT font_ = nullptr;
    std::string last_text_;
    int last_ = -1;
};

} // namespace

IPlugView *createCompanionView(CompanionController *c) { return new CompanionView(c); }

} // namespace companion
#endif
