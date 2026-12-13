-- M57 (docs/port/phase-m57.md): the SHARE GRID and SHARE ARC rows of SYSTEM > PORTS (Windows). rows and their place (GRID: monome rows, VIRTUAL GRID, SHARE GRID; ARC: VIRTUAL ARC, SHARE ARC; MIDI ROUTES below),
-- the texts "off", "on", "blocked" (the program in the line under the rows), K3 switches at once (and tries again when blocked), nothing wider than the screen, no rows where there is no service (the Mac).
--   FONT_WIDTHS=<table> lua5.3 linux/tests/ports_share_test.lua
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path
local fails = 0
local function check(c, w) if not c then fails = fails + 1; print("FAIL " .. w) end end

local W
if os.getenv("FONT_WIDTHS") then W = dofile("linux/tests/page_width.lua"); W.load(os.getenv("FONT_WIDTHS")); W.install()
else screen = setmetatable({}, {__index = function() return function() end end}); screen.text_extents = function(s) return #s * 5 end end
util = {clamp = function(x, a, b) return math.max(a, math.min(b, x)) end}
local drawn = {}
local base = {}
for _, k in ipairs({"clear", "text", "text_right"}) do base[k] = screen[k] end
screen.clear = function() drawn = {}; if base.clear then base.clear() end end
screen.text = function(s) drawn[#drawn + 1] = s; if base.text then base.text(s) end end
screen.text_right = function(s) drawn[#drawn + 1] = s; if base.text_right then base.text_right(s) end end
local function shown(s) for _, t in ipairs(drawn) do if t:find(s, 1, true) then return true end end return false end

-- a fake front: the state of the two switches, the holder of the port, what is open
local F = {grid = "off", arc = "off", grid_open = 0, arc_open = 0, holder = nil, calls = {}}
local function reset() F.grid, F.arc, F.grid_open, F.arc_open, F.holder, F.calls = "off", "off", 0, 0, nil, {} end
_norns = {ext_list = function() return {} end, alsa_midi_link = function() return 0, "" end,
  grid_status = function() return "" end, midi_status = function() return "backend=WinMM\ndevices=0\ncables=0\nosc_port=9201\nroute_state=idle\n" end,
  serialosc_status = function() return "" end, serialosc_stop = function() return 0 end}
_norns.share_status = function()
  return string.format("grid=%s\narc=%s\ngrid_open=%d\narc_open=%d\n", F.grid, F.arc, F.grid_open, F.arc_open)
end
_norns.share_set = function(kind, on)
  F.calls[#F.calls + 1] = {kind, on}
  local key = kind == 0 and "grid" or "arc"
  if on then
    if F.holder then F[key] = "off"; return -1 end -- the port is held: stays off
    F[key] = "on"; F[key .. "_open"] = 1; return 1
  end
  F[key] = "off"; return 0
end
local redraws = 0
_menu = {timer = {start = function() end, stop = function() end}, redraw = function() redraws = redraws + 1 end, set_page = function() end}
norns = {none = function() end, menu = {status = function() return true end}}
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
midi = {devices = {}, vports = {}, update_devices = function() end}
for i = 1, 16 do midi.vports[i] = {name = "none"} end
arc, hid = {devices = {}, vports = {}}, {devices = {}, vports = {}}
grid = {devices = {}, vports = {}, vslot = 1}
for i = 1, 4 do grid.vports[i] = {name = "none"} end

local function try(platform)
  os.getenv = (function(real) return function(k) if k == "NORNS_PLATFORM" then return platform end return real(k) end end)(F.real_getenv or os.getenv)
end
F.real_getenv = os.getenv
try("windows")
package.loaded["core/menu/ports"] = nil
local m = dofile("lua/core/menu/ports.lua")
m.init() -- (the old pages read their data)

local function names(secs) local t = {} for _, s in ipairs(secs) do t[#t + 1] = s.head end return table.concat(t, ",") end
local function find(secs, label) for _, s in ipairs(secs) do for _, r in ipairs(s.rows) do if r.label == label then return r, s.head end end end end
local function labels(sec) local t = {} for _, r in ipairs(sec.rows) do t[#t + 1] = r.label end return table.concat(t, "|") end

-- ---- off: the rows and their places ----
local secs = m.sections()
check(names(secs) == "GRID,ARC,MIDI ROUTES", "sections: " .. names(secs))
check(labels(secs[1]):match("VIRTUAL GRID|SHARE GRID$") ~= nil, "GRID ends with VIRTUAL GRID, SHARE GRID: " .. labels(secs[1]))
check(labels(secs[2]) == "VIRTUAL ARC|SHARE ARC", "ARC: " .. labels(secs[2]))
local r = find(secs, "SHARE GRID")
check(r and r.value == "off" and r.share == 0, "SHARE GRID reads off")
r = find(secs, "SHARE ARC")
check(r and r.value == "off" and r.share == 1, "SHARE ARC reads off")
check(find(secs, "VIRTUAL ARC").value == "closed", "the virtual arc is closed")

-- ---- on: the virtual device is handed over ----
local lines, total = m.lines()
local function pos_of(label) for _, l in ipairs(lines) do if l.row and l.row.label == label then return l.i end end end
m.pos = pos_of("SHARE GRID")
m.key(3, 1)
check(#F.calls == 1 and F.calls[1][1] == 0 and F.calls[1][2] == true, "K3 on SHARE GRID asks for the switch at once")
secs = m.sections()
check(find(secs, "SHARE GRID").value == "on", "SHARE GRID reads on (M70: short, so that the row name is not cut): " .. tostring(find(secs, "SHARE GRID").value))
check(find(secs, "VIRTUAL GRID").value == "shared", "the virtual grid is shown as shared")
check(find(secs, "SHARE ARC").value == "off", "the arc switch is independent (still off)")
check(find(secs, "SHARE GRID").help:find("Scripts do not get it", 1, true) ~= nil, "a note says the scripts do not get it while it is on")
m.draw_rows()
check(shown("on"), "the value is drawn")
check(shown("SHARE GRID") and not shown("SHARE G.."), "M70: the row name SHARE GRID is drawn whole, not cut (SHARE G..)")
check(find(secs, "SHARE GRID").help:find("other programs", 1, true) ~= nil, "the help still says that other programs use it")
-- K3 again: off
lines, total = m.lines(); m.pos = pos_of("SHARE GRID")
m.key(3, 1)
check(F.calls[2][2] == false, "K3 on an on switch turns it off")
check(find(m.sections(), "SHARE GRID").value == "off", "off again")

-- ---- the arc, independent ----
lines, total = m.lines(); m.pos = pos_of("SHARE ARC")
m.key(3, 1)
secs = m.sections()
check(find(secs, "SHARE ARC").value == "on" and find(secs, "SHARE GRID").value == "off", "SHARE ARC on, SHARE GRID off")
check(find(secs, "VIRTUAL ARC").value == "shared", "the virtual arc is shown as shared")

-- ---- blocked: the port is held ----
reset()
F.holder = "testprog.exe"
-- (the front says what holds the port in the state text, as osc_front_state does)
local real_status = _norns.share_status
_norns.share_status = function()
  local g = F.holder and F.grid == "off" and F.blocked_grid and ("blocked: " .. F.holder) or F.grid
  return string.format("grid=%s\narc=%s\ngrid_open=%d\narc_open=%d\n", g, F.arc, F.grid_open, F.arc_open)
end
lines, total = m.lines(); m.pos = pos_of("SHARE GRID")
m.key(3, 1)
F.blocked_grid = true
secs = m.sections()
r = find(secs, "SHARE GRID")
check(r.value == "blocked" and r.program == "testprog.exe", "blocked reads blocked and carries the program name: " .. tostring(r.value) .. " " .. tostring(r.program))
check(r.warn == true, "a blocked row is a warning")
check(r.help:find("Blocked by testprog.exe", 1, true) and r.help:find("press K3", 1, true), "the help names the program and says to try again")
m.draw_rows()
check(shown("blocked") and shown("SHARE GRID") and not shown("SHARE G.."), "blocked is drawn and the row name is whole")
check(shown("Blocked by testprog.exe"), "M70: the line under the rows names the program that holds the port")
-- the program quits: K3 tries again and it works
F.holder = nil; F.blocked_grid = false
lines, total = m.lines(); m.pos = pos_of("SHARE GRID")
m.key(3, 1)
check(F.calls[#F.calls][2] == true, "K3 on a blocked row asks again")
check(find(m.sections(), "SHARE GRID").value == "on", "on after the other program let go")

-- ---- width ----
if W then
  reset(); F.grid, F.arc, F.grid_open, F.arc_open = "on", "blocked: some-long-program-name.exe", 1, 0
  _norns.share_status = real_status
  m.pos = 1
  for p = 1, 8 do m.pos = p; m.draw_rows() end
  check(W.widest == nil or W.widest <= 128, "nothing wider than the screen")
end

-- ---- M71: Linux has the same rows (the same service), and a build without the service (the Mac) has none ----
local function row_names(secs) local t = {} for _, sec in ipairs(secs) do for _, r in ipairs(sec.rows) do t[#t + 1] = r.label end end return table.concat(t, "|") end
try("windows")
package.loaded["core/menu/ports"] = nil
m = dofile("lua/core/menu/ports.lua")
local win_rows = row_names(m.sections())
try("linux")
reset()
package.loaded["core/menu/ports"] = nil
m = dofile("lua/core/menu/ports.lua")
secs = m.sections()
check(find(secs, "SHARE GRID") ~= nil and find(secs, "SHARE ARC") ~= nil and find(secs, "VIRTUAL ARC") ~= nil, "M71: the same SHARE rows on Linux")
check(find(secs, "SHARE GRID").value == "off", "M71: off at the start on Linux")
F.holder = "serialosc"; F.grid = "off"
local _real = _norns.share_status
_norns.share_status = function() return "grid=blocked: serialosc\narc=off\ngrid_open=0\narc_open=0\n" end
local lr = find(m.sections(), "SHARE GRID")
check(lr.value == "blocked" and lr.help:find("serialosc", 1, true) and lr.help:find("does not stop", 1, true) and lr.help:find("SYSTEM > DEVICES", 1, true), "M71: blocked on Linux names the program, says nothing is stopped and where the way to stop serialosc is")
_norns.share_status = _real
F.holder = nil
local share_set_saved = _norns.share_set
local saved_status, saved_set = _norns.share_status, _norns.share_set
_norns.share_status, _norns.share_set = nil, nil
package.loaded["core/menu/ports"] = nil
m = dofile("lua/core/menu/ports.lua")
secs = m.sections()
check(find(secs, "SHARE GRID") == nil and find(secs, "SHARE ARC") == nil and find(secs, "VIRTUAL ARC") == nil, "no SHARE rows and no ARC section where there is no service (the Mac)")
_norns.share_status, _norns.share_set = saved_status, saved_set

-- ---- M71: a SHARE row for every real grid ----
local R = {}   -- the fake service: the real grids
local rcalls = {}
local function reset_real()
  R = {
    {serial = "m1000001", name = "monome 128 m1000001", cols = 16, rows = 8, state = "off", plugged = 1, path = "\\\\.\\COM6"},
    {serial = "m1000002", name = "monome 256 m1000002", cols = 16, rows = 16, state = "off", plugged = 1, path = "\\\\.\\COM4"},
  }
  rcalls = {}
end
_norns.share_real_list = function()
  local t = {}
  for _, g in ipairs(R) do t[#t + 1] = table.concat({g.serial, g.name, g.cols, g.rows, g.state, g.plugged, g.path}, "\t") end
  return table.concat(t, "\n")
end
_norns.share_real_set = function(serial, on)
  rcalls[#rcalls + 1] = {serial, on}
  for _, g in ipairs(R) do
    if g.serial == serial then
      if on and F.holder then g.state = "off"; return -1 end
      g.state = on and "on" or "off"
      return on and 1 or 0
    end
  end
  return -2
end
for _, platform in ipairs({"windows", "linux"}) do
  try(platform)
  reset(); reset_real()
  package.loaded["core/menu/ports"] = nil
  m = dofile("lua/core/menu/ports.lua")
  m.init()
  local sg = m.sections()
  local g128, g256 = find(sg, "SHARE 128 COM6"), find(sg, "SHARE 256 COM4")
  check(g128 ~= nil and g256 ~= nil, platform .. ": M71: one SHARE row for every real grid, named by its size and its port")
  check(g128 and g128.value == "off" and g256 and g256.value == "off", platform .. ": M71: both are off at the start")
  local _, head = find(sg, "SHARE 128 COM6")
  check(head == "GRID", platform .. ": M71: the rows are in the GRID section, next to SHARE GRID")
  check(row_names(sg):find("SHARE GRID|SHARE 128 COM6|SHARE 256 COM4", 1, true), platform .. ": M71: the rows follow SHARE GRID in the order of the grids")
  -- K3 on the first, then on the second: independent
  lines, total = m.lines(); m.pos = pos_of("SHARE 128 COM6"); m.key(3, 1)
  check(R[1].state == "on" and R[2].state == "off", platform .. ": M71: K3 shares one grid only")
  lines, total = m.lines(); m.pos = pos_of("SHARE 256 COM4"); m.key(3, 1)
  check(R[1].state == "on" and R[2].state == "on", platform .. ": M71: both grids can be shared at once")
  sg = m.sections()
  check(find(sg, "SHARE 128 COM6").value == "on" and find(sg, "SHARE 256 COM4").value == "on", platform .. ": M71: both rows say on")
  lines, total = m.lines(); m.pos = pos_of("SHARE 128 COM6"); m.key(3, 1)
  check(R[1].state == "off" and R[2].state == "on", platform .. ": M71: K3 on an on row turns only that grid off")
  -- unplugged and shared: the row stays
  R[2].plugged = 0
  local ur = find(m.sections(), "SHARE 256 COM4")
  check(ur and ur.value == "on" and ur.help:find("unplugged", 1, true), platform .. ": M71: an unplugged grid that is shared keeps its row (and says so)")
  -- blocked: the program is named (M70 style)
  R[2].plugged = 1; R[2].state = "blocked: Max.exe"
  local br = find(m.sections(), "SHARE 256 COM4")
  check(br.value == "blocked" and br.program == "Max.exe" and br.help:find("Blocked by Max.exe", 1, true), platform .. ": M71: a blocked row is short and the program is in its help")
  m.pos = pos_of("SHARE 256 COM4"); m.draw_rows()
  check(shown("blocked") and shown("Blocked by Max.exe"), platform .. ": M71: blocked and the program are drawn")
end

try("linux")
package.loaded["core/menu/ports"] = nil
m = dofile("lua/core/menu/ports.lua")
check(m.real_label({cols = 16, rows = 8, path = "/dev/ttyUSB0"}) == "SHARE 128 ttyUSB0", "M71: the label of a Linux grid is its size and its port")
check(m.real_label({cols = 16, rows = 8, serial = "m1000001", path = "pipe\\verdandi-grid-1248-1-m1000001"}) == "SHARE 128 #0001", "M71: a very long port name gives way to the end of the serial")
check(m.real_label({cols = 8, rows = 8, path = "/dev/ttyACM1"}) == "SHARE 64 ttyACM1", "M71: 64 keys")
check(m.real_label({cols = 16, rows = 16, path = "\\\\.\\com4"}) == "SHARE 256 COM4", "M71: a Windows port is written in capitals")

print(fails == 0 and "ports share: all passed" or (fails .. " failures"))
os.exit(fails == 0)
