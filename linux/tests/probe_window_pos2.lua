# M66: the restart of probe_window_pos.lua: the files are there, the windows open where the owner left them (the grid's far place moved onto the screen), RESET WINDOWS deletes the files
norns.script.load("code/probe/window_probe.lua")
#sleep 3
_norns.grid_window("grid")
_norns.grid_window("arc")
#sleep 3
_norns.pane_test(3, 0, 0, 11)
#sleep 1
_norns.windows_reset()
#sleep 3
_norns.pane_test(3, 0, 0, 12)
#sleep 1
#sh ls "$NORNS_HOME" | grep -c -e '^grid-window.conf' -e '^arc-window.conf' > "$MARKS.confcount"
print("PROBE pos2 done")
