-- M50 stage 4 (docs/port/phase-m50-4.md): on SYSTEM > DEVICES > GRID, choosing "virtual grid" for a slot is the setting "virtual grid slot" (the same rules as PARAMS), not a plain name in a slot (which used to take the slot of
-- a real grid for good and leave the virtual grid's name behind). run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/devices_grid_virtual_test.lua     (the Linux desktop; also windows)
--   NORNS_PLATFORM=macos lua5.3 linux/tests/devices_grid_virtual_test.lua     (the Mac: the old behaviour, a name in a slot)
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local platform = os.getenv("NORNS_PLATFORM")
local on = platform == "linux" or platform == "windows"
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end
print = function() end
tab = require 'tabutil'
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
_norns = {grid_rows = function() return 8 end, grid_cols = function() return 16 end, arc_set_led = function() end, arc_all_led = function() end, monome_refresh = function() end,
          grid_all_led = function() end, grid_peer = function() end}
midi = {devices = {}, vports = {}, update_devices = function() end}
for i = 1, 16 do midi.vports[i] = {name = "none"} end
arc, hid = {devices = {}, vports = {}}, {devices = {}, vports = {}}
grid = require 'core/grid'
screen = setmetatable({}, {__index = function() return function() end end})
_menu = {redraw = function() end, set_page = function() end}
local m = dofile("lua/core/menu/devices.lua")

local function slots() local t = {} for i = 1, 4 do t[i] = grid.vports[i].name end return table.concat(t, "|") end
_norns.grid.add(1, "m1", "monome 128", {})
_norns.grid.add(2, "m2", "monome 128", {})
_norns.grid.add(9, "v0", "virtual grid", {})
local N1, N2, NV = "monome 128 m1", "monome 128 m2", "virtual grid v0"
check(slots() == (on and NV .. "|" .. N2 .. "|" .. N1 .. "|none" or N1 .. "|" .. N2 .. "|" .. NV .. "|none"), "setup: " .. slots())

-- the menu: DEVICES > GRID > slot 2 > the entry "virtual grid"
m.init()
m.pos = 2          -- the list of the types: midi, grid, ...
m.key(3, 1)
check(m.section == "grid" and m.mode == "list", "the GRID list is open")
m.pos = 2          -- slot 2
m.key(3, 1)
check(m.mode == "select", "the choice of a device for slot 2 is open")
local at
for i, name in ipairs(m.options.grid) do if name:find("^virtual grid") then at = i end end
check(at ~= nil, "the virtual grid is among the choices")
m.pos = at
m.key(3, 1)
if on then
  check(grid.vslot == 2, "the choice is the setting: the virtual grid slot is 2 (" .. tostring(grid.vslot) .. ")")
  check(slots() == N1 .. "|" .. NV .. "|" .. N2 .. "|none", "the real grid of slot 1 is back, the virtual grid is in slot 2, the real grid of slot 2 in slot 3 (" .. slots() .. ")")
  check(grid.persistent_name(2) == N2 and grid.persistent_name(3) == "none", "the saved settings have no virtual grid (" .. grid.persistent_name(2) .. "|" .. grid.persistent_name(3) .. ")")
else
  check(grid.set_virtual_slot == nil, "the Mac has no such setting")
  check(slots() == N1 .. "|" .. NV .. "|" .. N2 .. "|none" or slots():find(NV, 1, true), "the Mac: a plain name in the slot as before (" .. slots() .. ")")
end
-- with the virtual grid CLOSED the choice is there too (the owner picks the slot before he opens it)
if on then
  _norns.grid.remove(9)
  m.mode = "list"; m.section = "grid"; m.pos = 3
  m.key(3, 1)
  check(m.mode == "select", "closed: the choice of a device for slot 3 is open")
  local gen
  for i, name in ipairs(m.options.grid) do if name == "virtual grid" then gen = i end end
  check(gen ~= nil, "closed: \"virtual grid\" is among the choices (" .. table.concat(m.options.grid, ", ") .. ")")
  m.pos = gen
  local before = slots()
  m.key(3, 1)
  check(grid.vslot == 3, "closed: the choice is the setting: 3 (" .. tostring(grid.vslot) .. ")")
  check(slots() == before, "closed: no slot changes now (" .. before .. " then " .. slots() .. ")")
  _norns.grid.add(9, "v0", "virtual grid", {})
  check(slots() == N1 .. "|" .. N2 .. "|" .. NV .. "|none", "opened afterwards: it is in slot 3 at once and nothing moved (" .. slots() .. ")")
end
-- the list shows the slots (the top-level list of the types is not about devices: it shows the names of the pages)
m.mode = "type"; m.len = #m.list; m.pos = 1
check(m.list[2] == "grid", "the list of the types has the page GRID")
if fails > 0 then io.stdout:write("devices_grid_virtual_test: " .. fails .. " failed\n") os.exit(1) end
io.stdout:write("devices_grid_virtual_test: all passed (" .. (on and "slots follow the setting" or "the Mac: unchanged") .. ")\n")
