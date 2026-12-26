# Decision for the owner: the late clock of Verdandi Companion (P2z)

Plain words. Nothing is built. Technical detail, with file names and tags, is in `phase-p2z.md`. Numbers marked **measured** are yours (Live 12.4.17, 48 kHz, buffer 128); **calculated** and **simulated** are mine and not yet seen in Live.

## What we know (cause found)
* **The cause of the late click and the late notes is one clock tick.** norns follows Live through MIDI clock, and after every Play it counts the ticks one place behind Live. One tick is 60000 / (24 x tempo) milliseconds: **35.7 ms at 70 BPM, 20.8 ms at 120, 17.9 ms at 140**. Your 140 BPM recording confirms it: the click moved by 17.74 ms where one tick predicts 17.85 ms (**measured**).
* **What is left (about 8 ms, measured)** is the sound engine: it starts a note at the next 256-sample step (0 to 5.3 ms, a saw-tooth) and hands the sound over one step later (5.3 ms), plus about half a millisecond of scheduler. This part does not depend on the tempo.
* **Separate from the clock:** Live moves MIDI that it records earlier by the latency the plug-in declares (measured in Test 1: -9 ms at buffer 128, -16 ms at 512). That is why a recorded note can sit early or late, and it is not caused by the clock.

## What the click is today and after each option (norns' click against Live's click)
| | 70 BPM | 120 BPM | 140 BPM |
|---|---|---|---|
| **Today** | 43.8 ms (measured) | about 28.9 ms (calculated) | 26.1 ms (measured) |
| **After option A, B or C** | about 8 ms (5.8 to 11.2) | about 8 ms | about 8 ms |
The result is the same tempo-independent 8 ms because the tick part disappears and only the engine is left.

## The options, smallest first

### Option A. Count the first tick of every Play (the real fix)
* **What changes in how norns' clock behaves:** norns' beat equals Live's beat (within a fraction of a millisecond plus the engine) instead of one tick behind. A script that waits for the next beat (`clock.sync`) wakes up at Live's beat instead of one tick after it. The message "transport started" reaches scripts one tick earlier than today (35.7 ms at 70 BPM). Stop is unchanged.
* **What could go wrong:**
  1. Scripts that were "tuned by ear" against the old delay become one tick early. For most scripts this is the intended behaviour: they now line up with Live.
  2. **Stop then Play again within 0.17 s:** today the first tick is not lost in this case (no lag) but the pause is mistaken for a tempo, so the tempo shown dips (62 to 66 BPM at 70, **simulated**) for about one beat. The fix handles the first tick the same way every time, which should remove both the lag and this dip; I would test exactly this case before it ships.
  3. **Play from the middle of the song** (Continue) has the same lost tick today; the fix covers it, and it must be tested too.
  4. Loops and jumps while playing are not affected (the ticks do not stop).
* **Who is affected:** it is written for the plug-in only, in the same way the plug-in's other clock settings are kept apart. **macOS Verdandi, Linux and the Windows standalone stay exactly as they are.** The same lost tick also exists for a real MIDI clock device in the standalone; changing that would need your agreement and a test with real hardware, and I do not recommend it now.
* **Effort:** small (about half a day with tests and the Live check; one short change plus simulations of the cases above).

### Option B. Make the tempo right in the first two beats (add to A)
* **What changes:** today the very first Play after the plug-in has started shows 120 BPM before the first tick and then wrong tempos (down to 18.5 BPM in the second beat, right again from the third beat; **simulated**). The click does not move, but a script that **reads** the tempo in that window gets nonsense. B makes the tempo right from the second tick. In the same code, B also removes the tempo dip of the quick stop/play case.
* **What could go wrong:** a script that reads the tempo in the first beats now gets the correct number: no known risk.
* **Plug-in only, same as A. Effort:** small, in the same change as A.

### Option C. Use Live's own tempo and position directly instead of MIDI clock (a switch that already exists)
* **What changes:** norns takes tempo and position from Live straight away. There is no tick to lose, so there is no one-tick lag, and the tempo is right even before the first Play (no more 120). In the simulation the clock error is 0.4 ms at every buffer size and tempo.
* **What could go wrong:** it is a different path from the one a hardware norns uses, so a script that depends on MIDI-clock behaviour could behave differently; it has been tested only in simulation, never by you in Live; I have not checked how it shows on norns' clock menu.
* **How to try it without any new build:** set the user variable named in the notes (value "host"), restart Live and record the same click test once at 70 BPM. If the click comes out at about 8 ms, you have the answer, and no code is needed to decide between A and C.
* **Plug-in only. Effort:** none to try; small to make permanent.

### Option D. Make the engine hand over faster (the remaining 8 ms)
* **Can it be reduced?** Yes, but only with a trade-off. The engine works in 256-sample steps. With steps of 128 the average of the remaining part falls from about 8 ms to about 4.5 ms (**calculated**), with steps of 64 to about 2.8 ms. The price is more CPU and a higher risk of audio dropouts, because the engine is called twice or four times as often.
* **How:** the engine step is a setting in the audio configuration (the standalone's file calls it the engine block, default 256). I have not checked if the plug-in reads the same setting; if it does, this needs no code and you can try 128 in the click test. If it does not, a small change is needed.
* **Anything better?** Starting the note at the exact sample inside the step (no saw-tooth) would remove up to 5.3 ms, but it means changing how the engine is told to start sounds; large work, risky, not recommended now.
* **Plug-in only if it is made a plug-in setting. Effort:** none to try if the setting exists.

### Option E. The recorded notes: Live's shift by the declared latency (not a clock problem)
* **What it is:** after A, awake's recorded notes would sit **about 9 ms early** at buffer 128 (and about 31 ms early at 1024 after a restart of Live) instead of 27 ms late today (**calculated**, not measured), because Live moves the recording earlier by the plug-in's declared latency while the notes are only one block late. This is the Test 1 result, and it is separate from the clock.
* **What could be done:** declare a smaller latency (risk: audio dropouts) or leave it. I would leave it until the owner has heard what A does in a real session; recorded clips are not what you hear live.
* **Also:** the declared latency is read once when the plug-in loads; a buffer change in a running Live keeps the old number until Live is restarted. A fix is possible (tell Live the latency changed), medium effort, and not needed for A. It may explain the 33 ms at 1024 that you read (a calculated hypothesis).

## Recommendation
1. **Do A and B together** (one small, plug-in-only change), after two cheap checks (below). They remove the 35.7 / 20.8 / 17.9 ms tick part and the wrong first-beat tempo, and leave macOS, Linux and the standalone untouched.
2. **Try C first as a free experiment** (no build): if it gives about 8 ms in your click test, tell me; then you choose between A+B (the norns-like path) and C (Live's numbers directly) on the facts. My lean is A+B, because it keeps the same clock behaviour as a hardware norns and a real MIDI clock.
3. **Try D (128 steps)** only afterwards, and only if the setting already exists for the plug-in.
4. **Leave E alone** for now.

## Tests still worth doing before a fix, and which are not
* **Worth doing:**
  * **The click test with the host clock source (option C), 70 BPM, buffer 128.** It costs no build and decides A against C. *Reason: it is the only open question that changes what I would build.*
  * **The real awake script at buffer 128**, recorded on a new track against awake's grid. *Reason: it checks that the clock fix addresses your original complaint with the real script. Expected today about 27 ms late (you read 25).* It needs a small `notes` command in the tool, which I can add.
  * **A click recording at buffer 1024, 70 BPM, after a restart of Live.** *Reason: my simulation predicts that the clock jitter inside the block makes the click about 10 ms earlier at 1024 (33 ms instead of 44); your 128 data left no room for that effect. This test settles whether the effect exists; if it does, A would make the click about 12 ms early at 1024, which I would want to know before building.*
  * **The awake test at 1024 with and without restarting Live** (or the same without the script: a note-only recording). *Reason: it tests the stale-latency hypothesis for your 33 ms reading.*
* **Not worth doing:**
  * **A click recording at 120 BPM.** The one-tick rule is confirmed by two tempos (70, 140 BPM, within 0.1 ms); a third adds nothing.
  * **A click recording at buffer 512.** 128 and 1024 already bracket it; 512 would not change a decision.
  * **More recordings at 128 and 70 BPM.** The pattern is already fitted to 0.01 ms.
  * **More testing of the first-beat warm-up.** It does not move the click (first four clicks 44.4 ms against 43.6 for the rest, **measured**); it only matters for scripts that read the tempo.

## What I need from you
Which of A+B, C, or "try C first" do you want, and whether D and the other tests above are wanted. Until you say, nothing is built.
