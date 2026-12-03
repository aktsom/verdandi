# M52 step A: the start-up animation runs by real time (Linux desktop only)

Owner's report: the start-up animation of the Linux build looks laggy or slow, the same after every restart; on Windows it looks smooth. macOS and Windows must behave exactly as before.

## What the code did (read, not guessed)
`matron/src/hello.cc` draws the animation in its own thread, one *tick* per loop (a light lives 64 to 128 ticks). The loop slept `usleep(5 ms)` after each tick. On the Linux desktop each tick also **waits** for the main thread to show the frame (`sdl_bridge_present` -> `bridge_call`: a request to the main thread and a wait for its answer: pixel conversion, the redraw of the screen area, the blit, `SDL_UpdateWindowSurfaceRects`). So one tick took 5 ms plus what showing a frame cost on that machine, and the animation's speed was 1 / (5 ms + cost): about 166 ticks a second where showing is quick (too fast to be seen: the display shows 60), 33 where it takes 25 ms (slow motion). Nothing limited the rate and nothing tied it to time. Windows is different: its sleep is a timer tick of about 15 ms (the file's own comment says so), and showing a frame is asynchronous and coalesced (`present_coalesce.h`: the animation thread never waits), so its speed is fixed by the sleep and does not depend on the cost of a frame.
The drawing path uses no GPU (cairo into an SDL window surface, X11 put-image): what matters is the CPU, the X server and the compositor, and the size of the window; a modest GPU alone is not the cause.

## What changed (Linux desktop only: `HELLO_PACED`)
- `matron/src/platform/linux/hello_pace.h` (pure, tested): a tick is due every 1/60 s of real time. The loop waits until one is due and runs the ticks that are due; **the frame is shown once** per batch (ticks before the last only move the lights; their frames are not shown), at most **3 ticks at once**; a longer stall is not paid back (the lights do not jump). The animation takes the same time on every machine; a machine that cannot show 60 frames a second shows fewer frames and does not play slower. The fade-out at the end uses the same pace.
- `hello.cc`: the new loop is inside `#ifdef HELLO_PACED` (defined when `NORNS_LINUX_DESKTOP` is defined and `NORNS_WINDOWS` is not). The old loop is the `#else` part, **text unchanged**.
- One line in `logs/norns.log` at the end of the animation (Linux only): `hello: N ticks in S s (R ticks/s), F frames shown, showing a frame took A ms on average, M ms at most (the first one X ms, the longest after it Y ms)`. It is the measurement of present() at start-up on the machine that ran it.
- Timeout of the SuperCollider wait: unchanged in *ticks* (2400). It was 12 s when a tick took 5 ms; now a tick is 1/60 s, so it is **40 s** of real time. Chosen on purpose: on a machine where showing a frame was slow the old timeout was already longer than 12 s, and a shorter one could have turned a slow start into a false "SUPERCOLLIDER FAIL". Cost: a real failure is reported later (40 s). If the owner prefers 12 s of real time, it is one number (`timeout_ticks`); say so.
- Side effect, intended: `o_query_startup()` (the OSC question to SuperCollider) goes out 60 times a second, not 200.

## Tests
| test | what it shows |
|---|---|
| `linux/tests/hello_pace_test.c` | simulated clock: with showing a frame costing 1, 8, 14, 25 and 40 ms the animation advances 60 ticks/s (59.8 to 60.1); a batch is at most 3; after a 2 s stall one batch of 3 and the missed ticks are dropped; nothing due early. With `-DOLD_LOOP` (the old loop) the same checks fail: 166.7, 77.0, 52.7, 33.4 and 22.3 ticks/s |
| `linux/tests/hello_views_test.sh` | `unifdef` evaluates hello.cc for the Windows build, the Mac build and the device build and compares each with the file of commit 98246fe9 (`linux/tests/fixtures/hello_view_*.txt`): identical in all three; the paced loop is in the Linux view only. With the guard taken out the Windows view differs and the test fails |
| `linux/tests/hello_probe_test.sh` | the real norns on Xvfb writes the `hello:` line and ran at no more than 64 ticks/s. The old code writes no such line (fails) |
Proofs: `docs/port/phase-m52-without.txt`. `unifdef` (BSD-3-Clause, a build-time tool, not shipped) was added to `linux/setup-deps.sh`.

## Measured, and what was not
- On this sandbox's Xvfb (software X server, no compositor): the animation ran at 59.9 to 60.2 ticks/s; showing a frame took 2.4 to 3.0 ms on average; the first frame 6 to 72 ms; one run had a first frame of about 3 s (the main thread was busy with the window at that moment). The CI prints the same line in its log. **This says nothing about the owner's laptop**: Xvfb has no real display, no compositor. The same line in the laptop's `norns.log` is the real measurement (see HARDWARE-CHECKLIST, M52).
- Not tested here: how it looks on a real display (smoothness is a human judgement), the Windows and Mac builds (only their source is proven unchanged; the Windows CI runs the usual tests).
