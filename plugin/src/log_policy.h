// Two small rules of the plug-in's log file (companion-test.log), as plain functions so that they can be tested without a host (plugin/tests/log_policy_test.cc).
// Neither changes anything but what is WRITTEN to the log file: the log is read by nobody but the owner (it is never sent to norns, to Maiden or to the companion).
#pragma once
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <system_error>

namespace companion {

// 1. The "heartbeat" line. It used to be written every two seconds (about 4,500 lines a day) and buried the lines that matter. It is now written when the first one is due, when something it
// reports changes (play / stop, tempo, the range of block sizes), and otherwise once in kQuietSeconds, so that the log still shows how long a session was alive.
struct HeartbeatGate {
    static constexpr double kQuietSeconds = 300.0;
    bool have = false;
    bool playing = false;
    double tempo = 0, at = 0;
    unsigned minBlock = 0, maxBlock = 0;
    // `now` in seconds on any steady clock. Returns true when a line is to be written (and remembers what it was written for)
    bool due(bool playing_, double tempo_, unsigned minBlock_, unsigned maxBlock_, double now) {
        const bool change = !have || playing_ != playing || std::fabs(tempo_ - tempo) > 0.0005 || minBlock_ != minBlock || maxBlock_ != maxBlock;
        if (!change && now - at < kQuietSeconds) return false;
        have = true;
        playing = playing_;
        tempo = tempo_;
        minBlock = minBlock_;
        maxBlock = maxBlock_;
        at = now;
        return true;
    }
};

// 2. A new session (the host program was started again) keeps the log of the sessions before it instead of adding to it: companion-test.log (this session) and its older half .1 (when it passed the
// cap), companion-test.log.previous (the session before), .previous2 and .previous3 (the ones before that). Nothing older is kept, so there are never more than five files, each about 2 MB at the most.
// Called once per host process, before the first line of the session is written. Failures (a file another program holds open) are ignored: the log then simply goes on in the old file.
// Returns true when the old log was moved.
inline bool rotateForNewSession(const std::filesystem::path &log) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(log, ec) || fs::file_size(log, ec) == 0) return false;
    auto with = [&](const char *suffix) { fs::path p = log; p += suffix; return p; };
    fs::remove(with(".previous3"), ec);
    fs::rename(with(".previous2"), with(".previous3"), ec);
    fs::rename(with(".previous"), with(".previous2"), ec);
    fs::remove(with(".1"), ec); // the older half of the session that ended: its newest part (the main file) is what is kept
    ec.clear();
    fs::rename(log, with(".previous"), ec);
    return !ec;
}

} // namespace companion
