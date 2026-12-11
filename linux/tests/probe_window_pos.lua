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
print("PROBE pos done")
