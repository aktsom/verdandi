# M66: the restart of probe_window_pos.lua: the files are there, the windows open where the owner left them (the grid's far place moved onto the screen), RESET WINDOWS deletes the files
norns.script.load("code/probe/window_probe.lua")
#sleep 3
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 3
_norns.pane_test(3, 0, 0, 11)
#sleep 1
# M67: the owner makes the windows larger, then RESET WINDOWS: the places go, the sizes and the key count stay
_norns.pane_test(6, 920, 600, 0)
_norns.pane_test(7, 640, 380, 0)
#sleep 2
_norns.pane_test(3, 0, 0, 13)
#sleep 1
_norns.windows_reset()
#sleep 3
_norns.pane_test(3, 0, 0, 12)
#sleep 1
# M67: RESET WINDOWS clears the places: no file holds a place. M68: the remembered sizes stay in the files
#sh grep -l '^x=' "$NORNS_HOME/grid-window.conf" "$NORNS_HOME/arc-window.conf" 2> /dev/null | wc -l > "$MARKS.confcount"
#sh grep -l '^w=' "$NORNS_HOME/grid-window.conf" "$NORNS_HOME/arc-window.conf" 2> /dev/null | wc -l > "$MARKS.sizecount"
#sh cp "$NORNS_HOME/grid-window.conf" "$MARKS.gridconf_reset"
# M68: a window closed and opened after RESET WINDOWS comes back at the size the owner made (the size is not a place)
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 2
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 3
_norns.pane_test(3, 0, 0, 14)
#sleep 1
# M68: a real size change from the X server (no hook): xdotool resizes the grid window the way a drag of its edge does; the size event is the owner's and is remembered
#xdo search --name ^grid$ windowsize 800 500
#sleep 2
_norns.pane_test(3, 0, 0, 15)
#sleep 1
#sh cp "$NORNS_HOME/grid-window.conf" "$MARKS.gridconf_xdo"
print("PROBE pos2 done")
