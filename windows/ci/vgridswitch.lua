-- vgridswitch.lua: a small script for the CI check of the switch between a real grid and the virtual grid on Windows (windows/ci/maiden_probe.py, VERDANDI_PROBE=vgrid, stage 3 of M50). it uses port 1 whatever grid
-- is on it, draws a diagonal when it starts (and only then: what is on a grid after a switch is what the program copied, not what the script draws again) and records the keys it gets and how often it was
-- told of a grid. SW is read from the console afterwards.
SW = {keys = {}, adds = 0, removes = 0, ready = false}
local g = grid.connect(1)

function g.key(x, y, z) SW.keys[#SW.keys + 1] = x .. "," .. y .. ":" .. z end

function init()
  g:all(0)
  for i = 1, math.min(g.cols, g.rows) do g:led(i, i, 15) end
  g:refresh()
  grid.add = function(dev) SW.adds = SW.adds + 1 end
  grid.remove = function(dev) SW.removes = SW.removes + 1 end
  SW.ready = true
end

function redraw()
  screen.clear()
  screen.move(0, 10)
  screen.text("grid switch probe")
  screen.update()
end
