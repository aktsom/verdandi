# Phase P2n: the plan for one Push owner, new windows at the smallest size

The owner's hand test of P2m (734f094): verified and not changed: the cross within about 3 s, Ctrl+S then reopen restores box style, colour and DEVICE, `setDirty(true) answered OK; a hidden parameter was edited` and no odd undo entry, the `?ABLETON PUSH 2 2` mark and `PORT MISSING: USING HOST` readable and gone with the Push back, a new instance on the Push port (or Verdandi host and then the Push by itself), the host clock following Live (104) with DEVICE on the Push port.

## Task 1: one instance owns the Push (plan only)
The full plan is `docs/plan-push-owner.md`. Verdict: the hybrid works. Live's routing decides the owner (the instance whose host feed last got a claim: a note, such as the touch of a Push encoder, which Live never de-duplicates), only the owner lets the Push's direct-port messages through, so slow turns stay smooth and the others stay silent. Limits: the plug-in cannot read Live's arm state; a track that gets no Push message from Live cannot claim. **Not built; waiting for the owner's yes** (D-P2N-1).

## Task 2: new windows open at the smallest size
A new plug-in instance has no saved window size (`main-window.conf`) and opened at the full design size (960 x 630 units plus a 16-unit margin each side = 992 x 662 points, larger than most of the owner's older windows). Now, in the plug-in only (`VERDANDI_COMPANION`), a window with no saved size opens at the smallest size the window allows (its minimum, half the design size): **496 x 331 points**. The standalone and the Mac are unchanged (the code is behind `VERDANDI_COMPANION`). A saved instance keeps its own size (it is restored from the project); a window the owner resizes is saved as before. The log says `window: a new instance opens at the smallest size (496x331)`. The window can still be dragged larger (the minimum is the only limit that changed nothing).
Not tested here: a real Windows window (no display); the size is the existing minimum, so it is a size the window already offers.

## CI note
The one `test_host.cpp` failure of P2m (the record missing from the saved state, 4 checks) is a timing race in the test; it passed on the re-run. If it fails again it will be fixed (its wait).
