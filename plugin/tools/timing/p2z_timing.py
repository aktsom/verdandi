#!/usr/bin/env python3
"""p2z_timing.py: the measurement tool of phase P2z (late MIDI out and clock timing). Plain Python 3, no packages.
Nothing here changes the plug-in; it only READS what Live saved.

  python p2z_timing.py grid  OUT.mid  [--mode sixteenths|beats] [--bars 4] [--bpm 70]
        writes the MIDI file for the Live clip that plays exactly on the grid (drag it into an arrangement track)
  python p2z_timing.py midi  --als SET.als [--src TRACK] [--rec TRACK] [--bpm N] [--csv OUT.csv] [--echo-log echo.csv] [--dump]
        TEST 1: reads the saved Live set (.als = gzipped XML), pairs every recorded note with the note of the source clip it answers and
        prints the offset in milliseconds (min / max / average / spread). --dump lists the tracks and clips found (use it first)
  python p2z_timing.py audio --wav FILE.wav [--ref-channel 0] [--test-channel 1] [--csv OUT.csv]
        TEST 2: reads a short WAV (stereo: Live's click on one side, norns' click on the other) and prints how late the norns click is
        against the Live click, in milliseconds (min / max / average / spread)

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
    with gzip.open(path, "rb") as f:
        data = f.read()
    return ET.fromstring(data)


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
    res = []
    for tr in root.iter("MidiTrack"):
        notes = []
        clips = []
        for clip in tr.iter("MidiClip"):
            n, start = clip_notes(clip)
            clips.append((start, len(n), clip.get("Time"), val(clip, "CurrentEnd")))
            notes.extend(n)
        notes.sort()
        res.append({"name": track_name(tr), "notes": notes, "clips": clips})
    return res


def set_tempo(root):
    for t in root.iter("Tempo"):
        m = t.find("Manual")
        if m is not None and m.get("Value"):
            v = fnum(m.get("Value"))
            if v > 20:
                return v
    return None


def pair_notes(src, rec, window=0.5):
    """for every recorded note: the source note of the same pitch that is nearest in time (within `window` beats), each source note used once. returns (pairs, unmatched recorded, unused source)"""
    used = set()
    pairs = []
    lost = 0
    for (rt, rp, _d, _v) in rec:
        best = None
        for i, (st, sp, _sd, _sv) in enumerate(src):
            if sp != rp or i in used:
                continue
            d = rt - st
            if abs(d) <= window and (best is None or abs(d) < abs(best[1])):
                best = (i, d)
        if best is None:
            lost += 1
        else:
            used.add(best[0])
            pairs.append((src[best[0]][0], rt, best[1], rp))
    return pairs, lost, len(src) - len(used)


def cmd_midi(a):
    root = load_set(a.als)
    tracks = tracks_of(root)
    bpm = a.bpm or set_tempo(root)
    if a.dump or not (a.src and a.rec):
        print("tempo of the set: %s BPM" % ("%.3f" % bpm if bpm else "not found (give --bpm)"))
        for i, t in enumerate(tracks):
            print("track %d  %-30s  %4d notes in %d clip(s)" % (i, t["name"], len(t["notes"]), len(t["clips"])))
            for c in t["clips"]:
                print("          clip starts at beat %.3f, %d notes (Time=%s, end %s)" % (c[0], c[1], c[2], c[3]))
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
    pairs, lost, unused = pair_notes(src["notes"], rec["notes"])
    ms = 60000.0 / bpm
    offs = [p[2] * ms for p in pairs]
    print("source track '%s': %d notes. recording track '%s': %d notes. tempo %.3f BPM (1 beat = %.2f ms)" % (src["name"], len(src["notes"]), rec["name"], len(rec["notes"]), bpm, ms))
    print("paired %d notes; %d recorded notes found no source note within 1/2 beat; %d source notes were not answered" % (len(pairs), lost, unused))
    print_stats("OFFSET of the recorded note after the grid note (positive = late)", offs)
    if offs:
        k = max(1, len(offs) // 10)
        print("  the %d earliest: %s" % (k, ", ".join("%.1f" % v for v in sorted(offs)[:k])))
        print("  the %d latest:   %s" % (k, ", ".join("%.1f" % v for v in sorted(offs)[-k:])))
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["source_beat", "recorded_beat", "offset_ms", "pitch"])
            for s, r, d, p in pairs:
                w.writerow(["%.6f" % s, "%.6f" % r, "%.3f" % (d * ms), p])
        print("every pair is in %s" % a.csv)
    if a.echo_log:
        echo_log(a.echo_log)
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
    offs = []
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
            used.add(best[0]); offs.append(best[1])
    print("click spacing of the reference: %.1f ms. paired %d clicks (reference clicks without a partner: %d)" % (period, len(offs), len(r_on) - len(offs)))
    print_stats("OFFSET of the norns click after the Live click (positive = late)", offs)
    print("  note: both clicks are found by the same rule (the first sample above %.0f%% of the file's peak), so a different attack of the two sounds can move the result by about a millisecond" % (a.threshold * 100))
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f); w.writerow(["offset_ms"]); [w.writerow(["%.3f" % o]) for o in offs]
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description="measurement tool of phase P2z (read-only)")
    sub = p.add_subparsers(dest="cmd")
    g = sub.add_parser("grid"); g.add_argument("out"); g.add_argument("--mode", choices=["sixteenths", "beats"], default="sixteenths"); g.add_argument("--bars", type=int, default=4); g.add_argument("--bpm", type=float, default=70.0)
    m = sub.add_parser("midi"); m.add_argument("--als", required=True); m.add_argument("--src"); m.add_argument("--rec"); m.add_argument("--bpm", type=float); m.add_argument("--csv"); m.add_argument("--echo-log"); m.add_argument("--dump", action="store_true")
    w = sub.add_parser("audio"); w.add_argument("--wav", required=True); w.add_argument("--ref-channel", type=int, default=0); w.add_argument("--test-channel", type=int, default=1); w.add_argument("--threshold", type=float, default=0.25); w.add_argument("--csv")
    a = p.parse_args(argv)
    if a.cmd == "grid":
        make_grid_midi(a.out, a.mode, a.bars, a.bpm); return 0
    if a.cmd == "midi":
        return cmd_midi(a)
    if a.cmd == "audio":
        return cmd_audio(a)
    p.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
