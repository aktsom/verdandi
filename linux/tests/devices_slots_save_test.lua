-- M51: a slot chosen on SYSTEM > DEVICES (grid, MIDI, arc, HID) is written to system.state at once, and the start restores it (lua/core/menu/devices.lua, core/state.lua). run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/devices_slots_save_test.lua     (the Linux desktop; also windows)
--   NORNS_PLATFORM=macos lua5.3 linux/tests/devices_slots_save_test.lua     (the Mac: nothing is written at the choice, as upstream)
-- the owner's case: the real grid set to slot 2 (slot 1 none), Verdandi closed without a script load: the next start had the grid in slot 1 again
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local platform = os.getenv("NORNS_PLATFORM")
local on = platform == "linux" or platform == "windows"
local fails = 0
local real_print = print
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
print = function() end
tab = require "tabutil"
inf = math.huge -- (core/startup.lua: the saved file has -inf)
local tmp = os.tmpname(); os.remove(tmp); os.execute("mkdir -p " .. tmp)
_path = {data = tmp .. "/", code = tmp .. "/", dust = tmp .. "/"}
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
_norns = {grid_rows = function() return 8 end, grid_cols = function() return 16 end, arc_set_led = function() end, arc_all_led = function() end, monome_refresh = function() end,
          grid_all_led = function() end, grid_peer = function() end}
local function plain(names)
  local t = {devices = {}, vports = {}, update_devices = function() end}
  for i = 1, #names do t.devices[i] = {name = names[i]} end
  for i = 1, 16 do t.vports[i] = {name = "none"} end
  return t
end
midi = plain({"Keystation 49", "Launchpad"})
arc = plain({"monome arc 4 a1"})
hid = plain({"Some Keyboard"})
grid = require 'core/grid'
_norns.grid.add(1, "m1", "monome one 128", {})
screen = setmetatable({}, {__index = function() return function() end end})
_menu = {redraw = function() end, set_page = function() end}
local State = dofile("lua/core/state.lua")
norns = {state = State}
for i = 1, 16 do State.clock.midi_out[i] = 1 end
local m = dofile("lua/core/menu/devices.lua")

local function file() local f = io.open(_path.data .. "system.state") if not f then return nil end local s = f:read("*a") f:close() return s end
local function has(s, line) return s ~= nil and s:find(line, 1, true) ~= nil end
-- the menu code path: DEVICES > type > slot > device
local function choose(type_pos, slot, name)
  m.init()
  m.pos = type_pos; m.key(3, 1)
  m.pos = slot; m.key(3, 1)
  local at
  for i, n in ipairs(m.options[m.section]) do if n == name then at = i end end
  check(at ~= nil, "the choice " .. name .. " is in the list of " .. tostring(m.section))
  m.pos = at; m.key(3, 1)
end

check(file() == nil, "setup: no system.state yet")
-- the owner's case: grid slot 1 none, the real grid in slot 2 (it was in slot 1 by itself)
check(grid.vports[1].name == "monome one 128 m1", "setup: the new grid is in slot 1 (" .. grid.vports[1].name .. ")")
choose(2, 1, "none")
choose(2, 2, "monome one 128 m1")
local s = file()
if on then
  check(s ~= nil, "grid: system.state is written right after the choice")
  check(has(s, "grid.vports[1].name = 'none'") and has(s, "grid.vports[2].name = 'monome one 128 m1'"), "grid: the file has slot 1 none and slot 2 the grid")
else
  check(s == nil, "the Mac: nothing is written at the choice (as upstream)")
end
-- the other three types
choose(1, 3, "Launchpad")
s = file()
check(on == has(s, "midi.vports[3].name = 'Launchpad'"), "midi: slot 3 is in the file right after the choice (" .. tostring(on) .. ")")
choose(3, 2, "monome arc 4 a1")
s = file()
check(on == has(s, "arc.vports[2].name = 'monome arc 4 a1'"), "arc: slot 2 is in the file right after the choice")
choose(4, 4, "Some Keyboard")
s = file()
check(on == has(s, "hid.vports[4].name = 'Some Keyboard'"), "hid: slot 4 is in the file right after the choice")
-- a second choice replaces the first: no script load in between
choose(2, 3, "monome one 128 m1") -- the grid moves from slot 2 to 3 (check_and_rename clears slot 2)
s = file()
check(on == has(s, "grid.vports[3].name = 'monome one 128 m1'") and (not on or has(s, "grid.vports[2].name = 'none'")), "grid: a later choice is in the file too")

-- the start: slots as a fresh start has them (the device is added first and takes slot 1), then the saved state is read (core/state.lua resume does a dofile of it)
if on then
  for _, t in ipairs({midi, arc, hid}) do for i = 1, #t.vports do t.vports[i].name = "none" end end
  for i = 1, 4 do grid.vports[i].name = "none" end
  grid.vports[1].name = "monome one 128 m1" -- autofill at the add, before the state is read
  dofile(_path.data .. "system.state")
  check(grid.vports[1].name == "none" and grid.vports[3].name == "monome one 128 m1", "restart: the grid is back in slot 3, not slot 1 (" .. grid.vports[1].name .. "|" .. grid.vports[2].name .. "|" .. grid.vports[3].name .. ")")
  check(midi.vports[3].name == "Launchpad" and arc.vports[2].name == "monome arc 4 a1" and hid.vports[4].name == "Some Keyboard", "restart: midi, arc and hid slots are back")
end
if fails == 0 then real_print("devices_slots_save: passed") else real_print("devices_slots_save: " .. fails .. " failures") end
os.exit(fails == 0 and 0 or 1)
