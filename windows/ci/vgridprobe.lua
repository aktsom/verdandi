-- vgridprobe.lua: a small script for the CI check of the virtual grid on Windows (windows/ci/maiden_probe.py, VERDANDI_PROBE=vgrid). it finds the port that the virtual grid is on, draws a diagonal
-- on it and records the keys it gets and how often the grid was added or removed, the way a script from a normal install does (grid.connect(n), g.key, g:led, g:refresh, grid.add / grid.remove).
-- GP is read from the console afterwards.
GP = {name = "none", port = 0, keys = {}, times = {}, adds = 0, removes = 0, ready = false}
local g

local function light()
  if not g then return end
  g:all(0)
  for i = 1, math.min(g.cols, g.rows) do g:led(i, i, 15) end
  g:refresh()
end

function init()
  for i = 1, 4 do
    local v = grid.vports[i]
    if v.device and tostring(v.name):find("^virtual grid") then g = grid.connect(i); GP.port = i end
  end
  if g then
    GP.name = g.name
    g.key = function(x, y, z) GP.keys[#GP.keys + 1] = x .. "," .. y .. ":" .. z; GP.times[#GP.times + 1] = util.time() end
    GP.ready = true
    light()
  end
  grid.add = function(dev) GP.adds = GP.adds + 1; light() end
  grid.remove = function(dev) GP.removes = GP.removes + 1 end
end

function redraw()
  screen.clear()
  screen.move(0, 10)
  screen.text("grid probe")
  screen.update()
end
