#!/usr/bin/env python3
"""p2z_timing.py: the measurement tool of phase P2z (late MIDI out and clock timing). Plain Python 3, no packages.
Nothing here changes the plug-in; it only READS what Live saved.

  python p2z_timing.py grid  OUT.mid  [--mode sixteenths|beats] [--bars 4] [--bpm 70]
        writes the MIDI file for the Live clip that plays exactly on the grid (drag it into an arrangement track)
  python p2z_timing.py midi  --als SET.als [--src TRACK] [--rec TRACK] [--bpm N] [--csv OUT.csv] [--echo-log echo.csv] [--dump]
        TEST 1: reads the saved Live set (.als = gzipped XML), pairs every recorded note with the note of the source clip it answers and
        prints the offset in milliseconds (min / max / average / spread). --dump lists the tracks and clips found (use it first)
  python p2z_timing.py audio --wav FILE.wav [--ref-channel 0] [--test-channel 1] [--first N] [--list] [--csv OUT.csv]
        TEST 2: reads a short WAV (stereo: Live's click on one side, norns' click on the other) and prints how late the norns click is
        against the Live click, in milliseconds (min / max / average / spread)

  python p2z_timing.py notes --als SET.als --rec TRACK [--step 0.25] [--origin 0] [--skip-beats N] [--clip N] [--list] [--csv OUT.csv]
        A REAL SCRIPT (awake, ...): reads the notes the plug-in's MIDI out gave Live on the track TRACK and prints how far each is from the nearest line of Live's beat grid (positive = late), with a
        histogram. No source clip is needed: the script plays on the grid (--step 0.25 = sixteenths, from beat 0 = bar 1)

  python p2z_timing.py cc    --als SET.als [--track NAME] [--bpm N] [--probe] [--raw] [--csv OUT.csv]
        PART D: reads the controller (CC) envelopes of the recorded clips of a saved Live set and prints, per track and controller, the number of events with their values and times.
        --probe sorts them into the five cases of the P2y probe (VERDANDI_MIDI_SPIKE=ccblock) and says which of the sent values are in the clip. --raw prints the structure found (for adapting the tool)

Every number is printed with how many notes or clicks it is based on. Nothing is guessed: notes that find no partner are counted and said.
"""
import argparse
import csv
import gzip
import math
import re
import struct
import sys
import xml.etree.ElementTree as ET

# ------------------------------------------------------------------ statistics
def stats(values):
    n = len(values)
    if n == 0:
        return None
    mean = sum(values) / n
    var = sum((v - mean) ** 2 for v in values) / n
    return {"n": n, "min": min(values), "max": max(values), "mean": mean, "sd": math.sqrt(var), "spread": max(values) - min(values)}


def print_stats(title, values, unit="ms"):
    s = stats(values)
    if s is None:
        print("%s: no values" % title)
        return
    print("%s: n=%d  min %.2f %s  max %.2f %s  average %.2f %s  spread (max-min) %.2f %s  sd %.2f %s" %
          (title, s["n"], s["min"], unit, s["max"], unit, s["mean"], unit, s["spread"], unit, s["sd"], unit))


# ------------------------------------------------------------------ grid: a standard MIDI file
def vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.append((n & 0x7F) | 0x80)
        n >>= 7
    return bytes(reversed(out))


def make_grid_midi(path, mode="sixteenths", bars=4, bpm=70.0, pitch=60):
    ppq = 480
    step = ppq // 4 if mode == "sixteenths" else ppq
    total = bars * 4 * ppq
    events = []  # (tick, order, bytes)
    t = 0
    while t < total:
        events.append((t, 1, bytes([0x90, pitch, 100])))
        events.append((t + 40, 0, bytes([0x80, pitch, 0])))  # a short note: 40 ticks = 1/12 beat
        t += step
    events.sort(key=lambda e: (e[0], e[1]))
    track = bytearray()
    track += vlq(0) + bytes([0xFF, 0x51, 0x03]) + struct.pack(">I", int(60000000 / bpm))[1:]
    track += vlq(0) + bytes([0xFF, 0x58, 0x04, 4, 2, 24, 8])
    last = 0
    for tick, _, data in events:
        track += vlq(tick - last) + data
        last = tick
    track += vlq(max(0, total - last)) + bytes([0xFF, 0x2F, 0x00])
    with open(path, "wb") as f:
        f.write(b"MThd" + struct.pack(">IHHH", 6, 0, 1, ppq))
        f.write(b"MTrk" + struct.pack(">I", len(track)) + bytes(track))
    print("wrote %s: %d notes of pitch %d, one every %s beat, %d bars, tempo %.1f BPM (the tempo of the Live set decides the real speed)" %
          (path, len(events) // 2, pitch, "1/4" if mode == "sixteenths" else "1", bars, bpm))


# ------------------------------------------------------------------ .als: the notes of the tracks
def val(el, tag, default=None):
    c = el.find(tag)
    if c is None:
        return default
    v = c.get("Value")
    return default if v is None else v


def fnum(s, default=0.0):
    try:
        return float(s)
    except (TypeError, ValueError):
        return default


def load_set(path):
    try:
        with gzip.open(path, "rb") as f:
            data = f.read()
    except (OSError, EOFError) as e:
        sys.exit("cannot read %s as a Live set (.als is a gzip file): %s" % (path, e))
    try:
        return ET.fromstring(data)
    except ET.ParseError as e:
        sys.exit("%s is not readable XML: %s" % (path, e))


def track_name(tr):
    n = tr.find("Name/EffectiveName")
    if n is not None and n.get("Value"):
        return n.get("Value")
    n = tr.find("Name/UserName")
    return n.get("Value") if n is not None and n.get("Value") else "(unnamed)"


def clip_notes(clip):
    """absolute arrangement positions (beats) of the notes of one MidiClip: the clip's start on the timeline plus the note's time in the clip, counted from where the clip's content starts
    (Loop/LoopStart + Loop/StartRelative). A looped clip is NOT unrolled (the test clips are not looped)."""
    start = fnum(val(clip, "CurrentStart"), fnum(clip.get("Time")))
    loop = clip.find("Loop")
    origin = 0.0
    if loop is not None:
        origin = fnum(val(loop, "LoopStart")) + fnum(val(loop, "StartRelative"))
    out = []
    for kt in clip.iter("KeyTrack"):
        key = kt.find("MidiKey")
        pitch = int(fnum(key.get("Value"), -1)) if key is not None else -1
        for ev in kt.iter("MidiNoteEvent"):
            if ev.get("IsEnabled", "true") == "false":
                continue
            t = fnum(ev.get("Time"))
            out.append((start + (t - origin), pitch, fnum(ev.get("Duration")), fnum(ev.get("Velocity"))))
    out.sort()
    return out, start


def tracks_of(root):
    """MIDI tracks with each clip ON ITS OWN. Live keeps a recording in more than one place: the clip that is visible in the Arrangement (under MainSequencer/.../ArrangerAutomation: 'main') and, after
    recording over it again, older takes in TakeLanes. They are never mixed: every clip has its number (the order of the file), its place in the file, its notes and whether it is the main one"""
    parent = {c: p for p in root.iter() for c in p}
    res = []
    for tr in root.iter("MidiTrack"):
        clips = []
        for clip in tr.iter("MidiClip"):
            n, start = clip_notes(clip)
            tags, el = [], clip
            while el is not None and el is not tr:
                tags.append(el.tag)
                el = parent.get(el)
            tags.reverse()
            end = fnum(val(clip, "CurrentEnd"), start)
            clips.append({"num": len(clips) + 1, "start": start, "end": end, "notes": n, "path": "/".join(tags[:-1][-5:]), "main": "TakeLanes" not in tags, "time": clip.get("Time")})
        for c in clips:   # the same clip once more (same start, same notes): said in the dump
            c["same_as"] = next((o["num"] for o in clips if o["num"] < c["num"] and abs(o["start"] - c["start"]) < 1e-6 and len(o["notes"]) == len(c["notes"])
                                 and all(abs(x[0] - y[0]) < 1e-6 and x[1] == y[1] for x, y in zip(o["notes"], c["notes"]))), None)
        main = [c for c in clips if c["main"]]
        notes = sorted(x for c in (main or clips) for x in c["notes"])
        res.append({"name": track_name(tr), "notes": notes, "clips": clips, "main": main, "allnotes": sum(len(c["notes"]) for c in clips)})
    return res


def set_tempo(root):
    for t in root.iter("Tempo"):
        m = t.find("Manual")
        if m is not None and m.get("Value"):
            v = fnum(m.get("Value"))
            if v > 20:
                return v
    return None


def grid_window(src):
    """half the grid step of the source notes (the median gap between neighbouring notes of the same pitch); 0.5 beat if it cannot be told"""
    gaps = []
    by = {}
    for t_, p, _d, _v in src:
        by.setdefault(p, []).append(t_)
    for ts in by.values():
        ts.sort()
        gaps += [b - a_ for a_, b in zip(ts, ts[1:]) if b - a_ > 1e-6]
    if not gaps:
        return 0.5
    gaps.sort()
    return 0.5 * gaps[len(gaps) // 2]


def pair_notes(src, rec, window=None):
    """pairs each recorded note with the NEAREST source note of the same pitch within `window` beats (default: half a grid step), one to one: all candidate pairs are taken in order of distance, a note
    that is used is not used again, so one unmatched note cannot shift the others by a whole step. returns (pairs, recorded notes without partner, source notes without partner, window)"""
    if window is None:
        window = grid_window(src)
    cand = []
    for j, (rt, rp, _d, _v) in enumerate(rec):
        for i, (st, sp, _sd, _sv) in enumerate(src):
            if sp == rp and abs(rt - st) <= window + 1e-9:
                cand.append((abs(rt - st), i, j))
    cand.sort()
    us, ur, pairs = set(), set(), []
    for _dist, i, j in cand:
        if i in us or j in ur:
            continue
        us.add(i); ur.add(j)
        pairs.append((src[i][0], rec[j][0], rec[j][0] - src[i][0], rec[j][1]))
    pairs.sort()
    return pairs, len(rec) - len(ur), len(src) - len(us), window


def clip_label(c):
    return "clip %d (%s%s)" % (c["num"], "MAIN: visible in the Arrangement" if c["main"] else "take lane", ", the same as clip %d" % c["same_as"] if c["same_as"] else "")


def clip_stats(src_notes, c, window, ms):
    pairs, lost, unused, w = pair_notes(src_notes, c["notes"], window)
    clamped = [p for p in pairs if abs(p[1] - c["start"]) < 1e-6]
    kept = [p for p in pairs if p not in clamped]
    return pairs, clamped, kept, lost, unused, w


def cmd_midi(a):
    root = load_set(a.als)
    tracks = tracks_of(root)
    bpm = a.bpm or set_tempo(root)
    if a.dump or not (a.src and a.rec):
        print("tempo of the set: %s BPM" % ("%.3f" % bpm if bpm else "not found (give --bpm)"))
        for i, t in enumerate(tracks):
            print("track %d  %-30s  %4d notes in %d clip(s)" % (i, t["name"], t["allnotes"], len(t["clips"])))
            for c in t["clips"]:
                print("          %s: %d notes, starts at beat %.3f, ends at beat %.3f (length %.3f beats = %.2f s), in %s" %
                      (clip_label(c), len(c["notes"]), c["start"], c["end"], c["end"] - c["start"], (c["end"] - c["start"]) * 60.0 / bpm if bpm else float("nan"), c["path"]))
        if not (a.src and a.rec):
            print("\nname the two tracks with --src (the clip that plays on the grid) and --rec (the recording).")
        return 0
    if not bpm:
        print("the tempo is not in the set: give --bpm"); return 2

    def pick(name):
        found = [t for t in tracks if t["name"] == name]
        if not found:
            found = [t for t in tracks if name.lower() in t["name"].lower()]
        return found[0] if found else None
    src, rec = pick(a.src) if a.src else None, pick(a.rec) if a.rec else None
    if not src or not rec:
        print("track not found (--src %r, --rec %r); the tracks are: %s" % (a.src, a.rec, ", ".join(t["name"] for t in tracks))); return 2
    ms = 60000.0 / bpm
    if a.clip is not None:
        used = [c for c in rec["clips"] if c["num"] == a.clip]
        if not used:
            print("the track '%s' has no clip number %d (clips: %s)" % (rec["name"], a.clip, ", ".join(str(c["num"]) for c in rec["clips"]))); return 2
        used = used[0]
        why = "chosen with --clip %d" % a.clip
    else:
        used = (rec["main"] or rec["clips"])[-1] if (rec["main"] or rec["clips"]) else None
        if used is None:
            print("the recording track has no clip"); return 2
        why = "the clip that is visible in the Arrangement (MainSequencer)" if used["main"] else "no main clip found: the last clip of the file"
    src_clips = [c for c in (src["main"] or src["clips"]) if c["same_as"] is None]
    src_notes = sorted(x for c in src_clips for x in c["notes"])
    print("source track '%s': %d notes (%s). recording track '%s': %d clip(s), each analysed on its own. tempo %.3f BPM (1 beat = %.2f ms)" %
          (src["name"], len(src_notes), ", ".join("clip %d" % c["num"] for c in src_clips), rec["name"], len(rec["clips"]), bpm, ms))
    print("EVERY RECORDING CLIP ON ITS OWN (offset of the recorded note after the grid note, positive = late; a note at the clip start is censored and left out):")
    for c in rec["clips"]:
        pairs, clamped, kept, lost, unused, w = clip_stats(src_notes, c, a.window, ms)
        offs = [p[2] * ms for p in kept]
        s = stats(offs)
        print("  %s%s: %d notes, length %.3f beats (%.2f s), end beat %.3f: %s" %
              ("-> " if c is used else "   ", clip_label(c), len(c["notes"]), c["end"] - c["start"], (c["end"] - c["start"]) * 60.0 / bpm, c["end"],
               ("n=%d  min %.2f  max %.2f  average %.2f ms  (no partner: %d recorded, %d grid; censored: %d)" % (s["n"], s["min"], s["max"], s["mean"], lost, unused, len(clamped))) if s else "nothing paired"))
    pairs, clamped, kept, lost, unused, window = clip_stats(src_notes, used, a.window, ms)
    print("\nUSED: %s, %s" % (clip_label(used), why))
    print("paired %d notes, nearest first, within %.4f beat (= %.1f ms, half a grid step); %d recorded notes found no source note; %d source notes were not answered" % (len(pairs), window, window * ms, lost, unused))
    if clamped:
        print("%d note(s) sit exactly at the start of the recording clip (%s): Live cannot place a note before the clip start, so such a note's true offset is the value shown or EARLIER. Left out of the statistics below; shown with --list" %
              (len(clamped), ", ".join("%.3f ms" % (p[2] * ms) for p in clamped[:4])))
    offs = [p[2] * ms for p in kept]
    print_stats("OFFSET of the recorded note after the grid note (positive = late)", offs)
    if offs:
        k = max(1, len(offs) // 10)
        print("  the %d earliest: %s" % (k, ", ".join("%.1f" % v for v in sorted(offs)[:k])))
        print("  the %d latest:   %s" % (k, ", ".join("%.1f" % v for v in sorted(offs)[-k:])))
    if a.list:
        for s_, r, d, pch in pairs:
            print("   grid beat %9.5f  recorded %9.5f  offset %+8.2f ms  pitch %d%s" % (s_, r, d * ms, pch, "   (at the clip start: censored)" if (s_, r, d, pch) in clamped else ""))
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["source_beat", "recorded_beat", "offset_ms", "pitch"])
            for s_, r, d, p in pairs:
                w.writerow(["%.6f" % s_, "%.6f" % r, "%.3f" % (d * ms), p])
        print("every pair of the used clip is in %s" % a.csv)
    if a.echo_log:
        echo_log(a.echo_log)
    return 0


def cmd_notes(a):
    """a REAL script's recording (awake, ...): the notes the plug-in's MIDI out gave Live, recorded on a track, against Live's own grid. There is no source clip: the script plays on the beat grid of the
    arrangement (every STEP beats, 0.25 = sixteenths from beat 0), so each recorded note is compared with the nearest grid line. Offset = recorded - nearest grid line (positive = late)."""
    root = load_set(a.als)
    tracks = tracks_of(root)
    bpm = a.bpm or set_tempo(root)
    if not bpm:
        print("the tempo is not in the set: give --bpm"); return 2
    found = [t for t in tracks if t["name"] == a.rec] or [t for t in tracks if a.rec.lower() in t["name"].lower()]
    if not found:
        print("track not found (--rec %r); the MIDI tracks are: %s" % (a.rec, ", ".join(t["name"] for t in tracks))); return 2
    tr = found[0]
    ms = 60000.0 / bpm
    if a.clip is not None:
        used = [c for c in tr["clips"] if c["num"] == a.clip]
        if not used:
            print("the track '%s' has no clip number %d (clips: %s)" % (tr["name"], a.clip, ", ".join(str(c["num"]) for c in tr["clips"]))); return 2
        used, why = used[0], "chosen with --clip %d" % a.clip
    else:
        pool = tr["main"] or tr["clips"]
        if not pool:
            print("the track '%s' has no clip" % tr["name"]); return 2
        used = pool[-1]
        why = "the clip that is visible in the Arrangement" if used["main"] else "no main clip found: the last clip of the file"
    step = a.step
    print("track '%s': %d clip(s), each is its own recording. tempo %.3f BPM (1 beat = %.2f ms), grid step %.4g beat = %.1f ms, grid starts at beat %.4g" % (tr["name"], len(tr["clips"]), bpm, ms, step, step * ms, a.origin))
    for c in tr["clips"]:
        print("  %s%s: %d notes, starts at beat %.3f, ends at beat %.3f" % ("-> " if c is used else "   ", clip_label(c), len(c["notes"]), c["start"], c["end"]))
    print("\nUSED: %s, %s" % (clip_label(used), why))
    offs, clamped, early, rows = [], [], 0, []
    for (b, pitch, _d, _v) in used["notes"]:
        if b < a.skip_beats - 1e-9:
            early += 1
            continue
        k = round((b - a.origin) / step)
        off = (b - (a.origin + k * step)) * ms
        if abs(b - used["start"]) < 1e-6:
            clamped.append(off); continue
        offs.append(off); rows.append((a.origin + k * step, b, off, pitch))
    if early:
        print("%d note(s) before beat %.3f left out (--skip-beats)" % (early, a.skip_beats))
    if clamped:
        print("%d note(s) sit exactly at the start of the clip (%s): Live cannot place a note before the clip start, so that note's true offset is the value shown or EARLIER. Left out below" % (len(clamped), ", ".join("%.2f ms" % x for x in clamped[:4])))
    print_stats("OFFSET of the recorded note from the nearest grid line (positive = late)", offs)
    if offs:
        half = 0.5 * step * ms
        near = sum(1 for x in offs if abs(x) > 0.8 * half)
        if near:
            print("  WARNING: %d of %d notes are within 20%% of half a grid step (%.0f ms) from a grid line: the grid step or the start beat may be wrong (try --step 0.5 or 0.125), or the notes are not on the grid" % (near, len(offs), half))
        lo, hi = math.floor(min(offs) / 5.0) * 5, math.floor(max(offs) / 5.0) * 5
        print("  spread of the offsets (each # one note; bins of 5 ms):")
        for b0 in range(int(lo), int(hi) + 5, 5):
            n = sum(1 for x in offs if b0 <= x < b0 + 5)
            print("   %+6d .. %+6d ms  %3d %s" % (b0, b0 + 5, n, "#" * n))
        k = max(1, len(offs) // 10)
        print("  the %d earliest: %s" % (k, ", ".join("%.1f" % v for v in sorted(offs)[:k])))
        print("  the %d latest:   %s" % (k, ", ".join("%.1f" % v for v in sorted(offs)[-k:])))
    if a.list:
        for g, b, off, pitch in rows:
            print("   grid beat %9.4f  recorded %9.5f  offset %+8.2f ms  pitch %d" % (g, b, off, pitch))
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["grid_beat", "recorded_beat", "offset_ms", "pitch"])
            for g, b, off, pitch in rows:
                w.writerow(["%.6f" % g, "%.6f" % b, "%.3f" % off, pitch])
        print("every note of the used clip is in %s" % a.csv)
    return 0


def echo_log(path):
    """the optional log of the echo script: for each note that reached the script, how far from the grid (in norns' own beats) it arrived. a note that Live plays on the grid arrives at the
    script one block and some more after the grid: this is where the clock of norns and the incoming note are compared, without Live's recording in between"""
    rows = []
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            rows.append(r)
    ph = []
    for r in rows:
        if r.get("event") != "note_in":
            continue
        beat, tempo = fnum(r.get("beat")), fnum(r.get("tempo"))
        if tempo <= 0:
            continue
        frac = beat * 4.0 - round(beat * 4.0)           # distance to the nearest sixteenth, in sixteenths
        ph.append(frac / 4.0 * 60000.0 / tempo)         # beats to ms
    print_stats("echo log: arrival of the grid note at the script, against norns' beat clock (positive = after the beat)", ph)


# ------------------------------------------------------------------ audio: a WAV
def read_wav(path):
    with open(path, "rb") as f:
        d = f.read()
    if d[:4] != b"RIFF" or d[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos = 12
    fmt = None
    data = None
    while pos + 8 <= len(d):
        cid, size = d[pos:pos + 4], struct.unpack("<I", d[pos + 4:pos + 8])[0]
        body = d[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            tag, ch, rate, _br, _ba, bits = struct.unpack("<HHIIHH", body[:16])
            if tag == 0xFFFE and len(body) >= 26:
                tag = struct.unpack("<H", body[24:26])[0]
            fmt = (tag, ch, rate, bits)
        elif cid == b"data":
            data = body
            break
        pos += 8 + size + (size & 1)
    if fmt is None or data is None:
        raise ValueError("no fmt or data chunk")
    tag, ch, rate, bits = fmt
    n = len(data) // (bits // 8) // ch
    chans = [[0.0] * n for _ in range(ch)]
    if tag == 1 and bits == 16:
        vals = struct.unpack("<%dh" % (n * ch), data[:n * ch * 2]); sc = 1 / 32768.0
    elif tag == 1 and bits == 24:
        vals = []
        for i in range(n * ch):
            b = data[i * 3:i * 3 + 3]
            v = b[0] | (b[1] << 8) | (b[2] << 16)
            vals.append(v - (1 << 24) if v & 0x800000 else v)
        sc = 1 / 8388608.0
    elif tag == 1 and bits == 32:
        vals = struct.unpack("<%di" % (n * ch), data[:n * ch * 4]); sc = 1 / 2147483648.0
    elif tag == 3 and bits == 32:
        vals = struct.unpack("<%df" % (n * ch), data[:n * ch * 4]); sc = 1.0
    else:
        raise ValueError("WAV format %d with %d bits is not supported (16/24/32 bit PCM and 32 bit float are)" % (tag, bits))
    for i in range(n):
        for c in range(ch):
            chans[c][i] = vals[i * ch + c] * sc
    return rate, chans


def onsets(x, rate, rel=0.25, quiet_ms=120.0):
    """times (ms) of the starts of the clicks: the first sample that is above rel * (the peak of the file) after at least quiet_ms below it. the time is interpolated between the samples"""
    peak = max((abs(v) for v in x), default=0.0)
    if peak <= 1e-6:
        return [], 0.0
    thr = rel * peak
    quiet = int(rate * quiet_ms / 1000.0)
    out = []
    last_above = -10 ** 9
    for i, v in enumerate(x):
        if abs(v) >= thr:
            if i - last_above > quiet:
                prev = abs(x[i - 1]) if i > 0 else 0.0
                frac = (thr - prev) / (abs(v) - prev) if abs(v) > prev else 0.0
                out.append((i - 1 + frac) * 1000.0 / rate)
            last_above = i
    return out, peak


def cmd_audio(a):
    rate, ch = read_wav(a.wav)
    if len(ch) < 2:
        print("the file has %d channel(s): it needs two (Live's click on one side, norns on the other)" % len(ch)); return 2
    ref, tst = ch[a.ref_channel], ch[a.test_channel]
    r_on, r_peak = onsets(ref, rate, a.threshold)
    t_on, t_peak = onsets(tst, rate, a.threshold)
    print("%s: %d Hz, %.1f s. channel %d (reference): %d clicks, peak %.3f. channel %d (norns): %d clicks, peak %.3f" %
          (a.wav, rate, len(ref) / float(rate), a.ref_channel, len(r_on), r_peak, a.test_channel, len(t_on), t_peak))
    if len(ref) / float(rate) > 25:
        print("note: the file is longer than 20 s; it is read anyway")
    if len(r_on) < 2 or len(t_on) < 2:
        print("too few clicks found (check the levels and the panning, or --threshold)"); return 2
    gaps = sorted(b - a_ for a_, b in zip(r_on, r_on[1:]))
    period = gaps[len(gaps) // 2]
    pairs = []
    used = set()
    for r in r_on:
        best = None
        for j, t in enumerate(t_on):
            if j in used:
                continue
            d = t - r
            if abs(d) <= 0.45 * period and (best is None or abs(d) < abs(best[1])):
                best = (j, d)
        if best:
            used.add(best[0]); pairs.append((r, best[1]))
    offs = [d for _, d in pairs]
    extra = [t for j, t in enumerate(t_on) if j not in used]
    print("click spacing of the reference: %.1f ms. paired %d clicks (reference clicks without a partner: %d)" % (period, len(offs), len(r_on) - len(offs)))
    if extra:
        print("norns clicks WITHOUT a Live click near them: %d, at %s ms (for example a click of norns' own free-running clock before or just after the transport started; they are left out of the numbers)" %
              (len(extra), ", ".join("%.0f" % e for e in extra[:8])))
    print_stats("OFFSET of the norns click after the Live click (positive = late), ALL clicks", offs)
    n1 = a.first
    if n1 and 0 < n1 < len(offs):
        print_stats("  the FIRST %d clicks after the start" % n1, offs[:n1])
        print_stats("  the clicks AFTER the first %d" % n1, offs[n1:])
        print("  (the first beats of a run can differ from the later ones: see phase-p2z.md, how norns' tempo is set)")
    if a.list:
        for (r, d) in pairs:
            print("   Live click at %9.1f ms: norns click %+8.2f ms" % (r, d))
    print("  note: both clicks are found by the same rule (the first sample above %.0f%% of the file's peak), so a different attack of the two sounds can move the result by about a millisecond" % (a.threshold * 100))
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f); w.writerow(["offset_ms"]); [w.writerow(["%.3f" % o]) for o in offs]
    return 0



# ------------------------------------------------------------------ .als: controller envelopes (part D)
INITIAL_TIME = -1.0e6   # Live puts a first point at a huge negative time (the envelope's starting value): it is not a recorded event [assumption, from memory of the file format]


def controller_map(track):
    """{pointee id: N} from the MidiControllers element of a track: children named ControllerTargets.N carry the id that a ClipEnvelope's PointeeId refers to [assumption: layout from memory]"""
    m = {}
    for mc in track.iter("MidiControllers"):
        for ch in mc:
            if ch.tag.startswith("ControllerTargets."):
                try:
                    n = int(ch.tag.split(".", 1)[1])
                except ValueError:
                    continue
                ident = ch.get("Id")
                if ident is None:
                    c = ch.find("Id")
                    ident = c.get("Value") if c is not None else ch.get("Value")
                if ident is not None:
                    m[str(ident)] = n
    return m


def target_name(n):
    """what ControllerTargets.N is: 0 pitch bend, 1 channel pressure, N >= 2 controller N-2 [assumption from memory: check with the known cases of the probe, the tool prints N as well]"""
    if n is None:
        return "unknown target"
    if n == 0:
        return "pitch bend"
    if n == 1:
        return "channel pressure"
    return "CC %d" % (n - 2)


def clip_envelopes(track):
    """[(clip start beat, origin, target N or None, pointee id, [(abs beat, value, channel or None)], initial value or None)] of every MidiClip of the track"""
    cmap = controller_map(track)
    out = []
    for clip in track.iter("MidiClip"):
        start = fnum(val(clip, "CurrentStart"), fnum(clip.get("Time")))
        loop = clip.find("Loop")
        origin = 0.0
        if loop is not None:
            origin = fnum(val(loop, "LoopStart")) + fnum(val(loop, "StartRelative"))
        for env in clip.iter("ClipEnvelope"):
            pid = env.find("EnvelopeTarget/PointeeId")
            pid = pid.get("Value") if pid is not None else None
            evs, initial = [], None
            for fe in env.iter("FloatEvent"):
                tm, v = fnum(fe.get("Time")), fnum(fe.get("Value"))
                if tm < INITIAL_TIME:
                    initial = v
                    continue
                evs.append((start + (tm - origin), v, fe.get("Channel")))
            out.append((start, origin, cmap.get(str(pid)), pid, evs, initial))
    return out


def cc_report(tr, bpm, name, csv_rows):
    envs = clip_envelopes(tr)
    print("track '%s': %d envelope(s) in %d clip(s)" % (name, len(envs), len(list(tr.iter("MidiClip")))))
    per = {}
    for start, origin, n, pid, evs, initial in envs:
        per.setdefault((n, pid), []).extend(evs)
    allev = []
    for (n, pid), evs in sorted(per.items(), key=lambda kv: (kv[0][0] is None, kv[0][0] if kv[0][0] is not None else 0, str(kv[0][1]))):
        evs.sort(key=lambda e: e[0])   # stable: events at the same time stay in the order of the file
        times = [round(e[0], 6) for e in evs]
        same = len(times) - len(set(times))
        rep = sum(1 for a, b in zip(evs, evs[1:]) if a[1] == b[1])
        chans = sorted(set(e[2] for e in evs if e[2] is not None))
        print("  target N=%s (%s), id %s: %d events, %d distinct times (%d events share a time with another), %d equal to the one before, channel in file: %s" %
              (n, target_name(n), pid, len(evs), len(set(times)), same, rep, ",".join(chans) if chans else "none stored"))
        for b, v, c in evs:
            sec = b * 60.0 / bpm if bpm else float("nan")
            print("      beat %10.5f  %8.3f s  value %g" % (b, sec, v))
            csv_rows.append([name, n, target_name(n), "%.6f" % b, "%.4f" % sec, "%g" % v, c or ""])
            allev.append((b, n, v))
    return allev


# what the P2y probe sent (plugin/docs/phase-p2y.md part C): case -> {controller number: values}
PROBE = {1: {1: [11], 2: [22], 3: [33], 74: [44]}, 2: {1: list(range(1, 17))}, 3: {1: [51, 52, 53, 54, 55]}, 4: {1: [61, 62, 63, 64, 65]}, 5: {1: [71]}}
PROBE_WHAT = {1: "controllers 1, 2, 3, 74 in one block", 2: "controller 1 on 16 channels in one block", 3: "controller 1, values 51-55 in one block", 4: "controller 1, values 61-65 in five blocks", 5: "controller 1 value 71 with a note in one block"}


def probe_report(allev, bpm):
    ev = sorted((b, (n - 2 if n is not None and n >= 2 else None), v) for b, n, v in allev)   # N -> controller number (assumption: N-2)
    clusters = []
    for b, cc, v in ev:
        if clusters and (b - clusters[-1][-1][0]) * 60.0 / bpm < 0.5:
            clusters[-1].append((b, cc, v))
        else:
            clusters.append([(b, cc, v)])
    print("\nPROBE: %d cluster(s) of events (events less than 0.5 s apart are one cluster; a case of the probe is one cluster). Controller number = N - 2 (assumption)" % len(clusters))
    found = {k: [] for k in PROBE}
    for cl in clusters:
        # Live's recording puts a held point of the PREVIOUS case's last value, and repeats of the first value, at the start of a cluster (seen in the owner's set: 16,51,51,... and 55,61,61,...).
        # So a cluster is not judged by ALL its values: every case scores the sent (controller, value) pairs that are in the cluster; most pairs wins, the share of the case's pairs breaks a tie
        have = set((c, v) for _, c, v in cl)
        best = None
        for kk, want in PROBE.items():
            pairs = [(c, v) for c, vs in want.items() for v in vs]
            hit = sum(1 for pv in pairs if pv in have)
            key = (hit, hit / float(len(pairs)))
            if hit and (best is None or key > best[0]):
                best = (key, kk)
        k = best[1] if best else None
        t0 = cl[0][0] * 60.0 / bpm
        got = {}
        for _, c, v in cl:
            got.setdefault(c, []).append(v)
        label = "case %d (%s)" % (k, PROBE_WHAT[k]) if k else "not recognised as a case"
        print("  at %8.3f s: %s: %s" % (t0, label, "; ".join("CC %s: %s" % (c, ",".join("%g" % x for x in vs)) for c, vs in sorted(got.items(), key=lambda kv: (kv[0] is None, kv[0] or 0)))))
        if k:
            found[k].append(got)
    print("\nPROBE SUMMARY (sent values found in the clip; the log of the plug-in says every one of them was sent):")
    for k in sorted(PROBE):
        want = PROBE[k]
        rounds = found[k]
        if not rounds:
            print("  case %d (%s): no cluster found" % (k, PROBE_WHAT[k])); continue
        line = []
        for c, vs in sorted(want.items()):
            have = [sum(1 for g in rounds if x in g.get(c, [])) for x in vs]
            full = sum(1 for g in rounds if all(x in g.get(c, []) for x in vs))
            line.append("CC %d: %d of %d values in every round? %s (rounds with all of them: %d of %d%s)" % (c, sum(1 for h in have if h), len(vs), "yes" if full == len(rounds) else "NO", full, len(rounds), "" if len(vs) == 1 else "; per value: " + ",".join(str(h) for h in have)))
        print("  case %d (%s): %s" % (k, PROBE_WHAT[k], " | ".join(line)))


def cmd_cc(a):
    root = load_set(a.als)
    bpm = a.bpm or set_tempo(root)
    if not bpm:
        print("the tempo is not in the set: give --bpm"); return 2
    rows = []
    allev_total = []
    shown = 0
    for tr in root.iter("MidiTrack"):
        name = track_name(tr)
        if a.track and a.track.lower() not in name.lower():
            continue
        if a.raw:
            print("track '%s': controller ids: %s" % (name, controller_map(tr) or "none found"))
            for e in list(tr.iter("ClipEnvelope"))[:3]:
                print("   ClipEnvelope children: %s; first FloatEvent: %s" % ([c.tag for c in e], next((dict(fe.attrib) for fe in e.iter("FloatEvent")), None)))
        envs = clip_envelopes(tr)
        if not envs:
            continue
        shown += 1
        allev_total.extend(cc_report(tr, bpm, name, rows))
    if not shown:
        print("no controller envelopes found in any MIDI clip%s. Use --raw to see what the file holds, and check that the notes/controllers were RECORDED into a clip (arrangement or session)." % (" of the track '%s'" % a.track if a.track else ""))
        return 2
    print("\nWhat the set file stores: per clip and per controller one envelope of points (time in beats, value); NO channel was found in the file%s. Whether Live merged points that were equal or at the same time when it recorded is not visible here; what is counted above is what is in the file." %
          ("" if not any(r[6] for r in rows) else " (a Channel attribute exists in this one: see the lines)"))
    if a.probe:
        probe_report(allev_total, bpm)
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f); w.writerow(["track", "N", "target", "beat", "seconds", "value", "channel"]); w.writerows(rows)
        print("every event is in %s" % a.csv)
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description="measurement tool of phase P2z (read-only)")
    sub = p.add_subparsers(dest="cmd")
    g = sub.add_parser("grid"); g.add_argument("out"); g.add_argument("--mode", choices=["sixteenths", "beats"], default="sixteenths"); g.add_argument("--bars", type=int, default=4); g.add_argument("--bpm", type=float, default=70.0)
    m = sub.add_parser("midi"); m.add_argument("--als", required=True); m.add_argument("--src"); m.add_argument("--rec"); m.add_argument("--bpm", type=float); m.add_argument("--csv"); m.add_argument("--echo-log"); m.add_argument("--dump", action="store_true"); m.add_argument("--list", action="store_true"); m.add_argument("--clip", type=int, help="analyse this clip number of the recording track (numbers as in --dump) instead of the main clip"); m.add_argument("--window", type=float, help="pairing window in beats (default: half a grid step)")
    c = sub.add_parser("cc"); c.add_argument("--als", required=True); c.add_argument("--track"); c.add_argument("--bpm", type=float); c.add_argument("--probe", action="store_true"); c.add_argument("--raw", action="store_true"); c.add_argument("--csv")
    n = sub.add_parser("notes"); n.add_argument("--als", required=True); n.add_argument("--rec", required=True, help="the track the script's MIDI was recorded on"); n.add_argument("--step", type=float, default=0.25, help="the script's grid in beats (0.25 = sixteenths, the default)"); n.add_argument("--origin", type=float, default=0.0, help="the beat where the grid starts (default 0 = bar 1)"); n.add_argument("--bpm", type=float); n.add_argument("--clip", type=int); n.add_argument("--skip-beats", type=float, default=0.0, help="leave out notes before this beat"); n.add_argument("--list", action="store_true"); n.add_argument("--csv")
    w = sub.add_parser("audio"); w.add_argument("--wav", required=True); w.add_argument("--ref-channel", type=int, default=0); w.add_argument("--test-channel", type=int, default=1); w.add_argument("--threshold", type=float, default=0.25); w.add_argument("--csv"); w.add_argument("--first", type=int, default=4, help="also print the first N clicks on their own (default 4; 0 = off)"); w.add_argument("--list", action="store_true")
    a = p.parse_args(argv)
    if a.cmd == "grid":
        make_grid_midi(a.out, a.mode, a.bars, a.bpm); return 0
    if a.cmd == "midi":
        return cmd_midi(a)
    if a.cmd == "cc":
        return cmd_cc(a)
    if a.cmd == "notes":
        return cmd_notes(a)
    if a.cmd == "audio":
        return cmd_audio(a)
    p.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
