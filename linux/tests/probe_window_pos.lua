# M66 (docs/port/phase-m66.md): the places of the grid and arc windows in the real program under Xvfb. first run: both windows open on the automatic places (nothing saved), the owner moves each (the hook
# _norns.pane_test), the files appear, closing and opening puts them back, a place far off every screen is moved back onto the screen when it opens. the second run (a restart, same home, probe_window_pos2.lua)
# opens them again, and RESET WINDOWS deletes the files. every "pane report N" line is in $NORNS_HOME/pane_report.log
norns.script.load("code/probe/window_probe.lua")
#sleep 3
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 3
_norns.pane_test(3, 0, 0, 1)
#sleep 1
_norns.pane_test(1, 211, 143, 0)
_norns.pane_test(2, 433, 301, 0)
#sleep 2
_norns.pane_test(3, 0, 0, 2)
#sh cp "$NORNS_HOME/grid-window.conf" "$MARKS.gridconf"; cp "$NORNS_HOME/arc-window.conf" "$MARKS.arcconf"
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 2
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 3
_norns.pane_test(3, 0, 0, 3)
#sleep 1
_norns.pane_test(1, 20000, 15000, 0)
#sleep 2
_norns.grid_window("grid")
#sleep 2
_norns.grid_window("grid")
#sleep 3
_norns.pane_test(3, 0, 0, 4)
#sleep 1
#sh cp "$NORNS_HOME/grid-window.conf" "$MARKS.gridconf_far"
# M68 (docs/port/phase-m68.md): the size the owner made is remembered. the grid is 128 keys (780 x 478 units), the arc 688 x 240 units; the screen is 1280 x 800
_norns.pane_test(6, 936, 574, 0)  -- the owner drags the grid to 1.2 times its units, the arc to 1.1 times
_norns.pane_test(7, 757, 264, 0)
#sleep 2
_norns.pane_test(3, 0, 0, 21)
#sh cp "$NORNS_HOME/grid-window.conf" "$MARKS.gridconf_sz"; cp "$NORNS_HOME/arc-window.conf" "$MARKS.arcconf_sz"
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 2
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 3
_norns.pane_test(3, 0, 0, 22)   -- closed and opened again: the sizes are as they were left
#sleep 1
_norns.pane_test(10, 3, 0, 0)   -- 256 keys: another shape (780 x 830 units), the scale is the owner's, and the window stays on the screen
#sleep 3
_norns.pane_test(3, 0, 0, 23)
#sleep 1
_norns.pane_test(10, 2, 0, 0)   -- back to 128 keys: the shape of the saved size, so the size as it was left
#sleep 3
_norns.pane_test(3, 0, 0, 24)
#sleep 1
_norns.pane_test(6, 702, 430, 0) -- the grid again, smaller: 0.9 times its units
#sleep 2
_norns.pane_test(8, 0, 0, 0)    -- ROT of the grid with the window open: the shape turns, the scale stays
#sleep 2
_norns.pane_test(3, 0, 0, 25)
_norns.grid_window("grid")
#sleep 2
_norns.grid_window("grid")
#sleep 3
_norns.pane_test(3, 0, 0, 26)   -- closed and opened in the turned shape: the same
#sleep 1
_norns.pane_test(8, 0, 0, 0)
#sleep 1
_norns.pane_test(8, 0, 0, 0)
#sleep 1
_norns.pane_test(8, 0, 0, 0)    -- four ROTs: the first shape, the size as it was
#sleep 2
_norns.pane_test(3, 0, 0, 27)
#sleep 1
_norns.pane_test(9, 0, 0, 0)    -- ROT of the arc
#sleep 2
_norns.pane_test(3, 0, 0, 28)
#sleep 1
_norns.pane_test(9, 0, 0, 0)
#sleep 1
_norns.pane_test(9, 0, 0, 0)
#sleep 1
_norns.pane_test(9, 0, 0, 0)
#sleep 2
_norns.pane_test(3, 0, 0, 29)
#sleep 2
#sh cp "$NORNS_HOME/grid-window.conf" "$MARKS.gridconf_sz2"; cp "$NORNS_HOME/arc-window.conf" "$MARKS.arcconf_sz2"
print("PROBE pos done")
