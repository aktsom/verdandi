# M55 step B (Linux desktop only): the virmidi note on the home screen only when it is news

## Before
Every start with `alsa_midi_out_to=` set showed "ALSA MIDI: VERDANDI OUT -> Virtual Raw MIDI 0-0. REAPER: ENABLE ..." for 20 seconds after the ports were found, even when the route and the Reaper side had not changed.

## Now
- `lua/core/virmidi.lua`: the note of a WORKING route is shown only when the route is new or changed. The route is the setting plus the ports it matched (`route_key`, "VirMIDI|VirMIDI 3-0"). The route that was shown is remembered in one small file (`/home/we/.virmidi-route`, `M.ROUTE`); the next start with the same route says nothing. `M.watch(link, now)` is the watcher the menu uses (it reads the remembered route once, so a note stays up its 20 seconds, and remembers the route when its note is first shown).
- Unchanged, and always shown: "snd-virmidi is not loaded. SYSTEM > DEVICES > VIRMIDI" and "no port named ... yet (waiting)". A known route that breaks and comes back says nothing new; a route that is broken says so every time.
- Unchanged: the wording of every note, the route itself (the ALSA sequencer link made in C++), SYSTEM > DEVICES > VIRMIDI (the Reaper entry and the guide stay there). `menu.lua` only calls the watcher; it runs only where `_norns.alsa_midi_link` exists (the Linux desktop), so macOS and Windows are unchanged.
- The first start after this build shows the note once (nothing was remembered yet), then not again. A write that fails only makes the note show again.

## Tests
`linux/tests/virmidi_test.lua` (registered already): a working, unchanged route shows no note; a changed port, a changed setting and a first start show it; a gone module and a missing port still warn; the stored route survives across starts (seven simulated starts). Proof on the old code: `m55-virmidi-note-without.txt`.
