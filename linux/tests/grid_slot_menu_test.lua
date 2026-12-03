-- M53 step C1 (docs/port/phase-m53-c1.md): the slot of the virtual grid is chosen on SYSTEM > DEVICES > GRID ("virtual grid" for a slot), and nowhere else (the entry "virtual grid slot" is gone from PARAMS).
-- the real code path: the real menu page (lua/core/menu/devices.lua), the real grid code (lua/core/grid.lua) and the real state code (lua/core/state.lua: save_state writes system.state, resume reads it).
-- what is proven: the choice works with the virtual grid closed and open (the live move), is written to system.state at once, is restored at the start, an older system.state keeps its slot, and the result is the one
-- the old PARAMS setting gave (while the entry still exists the test runs both paths and compares them; after it is gone the same results are held as literal values). run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/grid_slot_menu_test.lua     (the Linux desktop; also windows)
--   NORNS_PLATFORM=macos lua5.3 linux/tests/grid_slot_menu_test.lua     (the Mac: skipped, no such setting there)
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local platform = os.getenv("NORNS_PLATFORM")
if platform ~= "linux" and platform ~= "windows" then print("grid_slot_menu_test: skipped (not the Linux desktop or Windows)") os.exit(0) end
local fails = 0
local real_print = print
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
print = function() end
tab = require "tabutil"
inf = math.huge
local tmp = os.tmpname(); os.remove(tmp); os.execute("mkdir -p " .. tmp)
_path = {data = tmp .. "/", code = tmp .. "/", dust = tmp .. "/"}
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
local peer_log = {}
_norns = {grid_rows = function() return 8 end, grid_cols = function() return 16 end, arc_set_led = function() end, arc_all_led = function() end, monome_refresh = function() end,
          grid_all_led = function() end, grid_peer = function(d) peer_log[#peer_log + 1] = d and d.tag or "nil" end}
local function plain()
  local t = {devices = {}, vports = {}, update_devices = function() end}
  for i = 1, 16 do t.vports[i] = {name = "none"} end
  return t
end
midi, arc, hid = plain(), plain(), plain()
grid = require "core/grid"
screen = setmetatable({}, {__index = function() return function() end end})
_menu = {redraw = function() end, set_page = function() end}
local State = dofile("lua/core/state.lua")
norns = {state = State, script = {clear = function() end}, scripterror = function() end}
for i = 1, 16 do State.clock.midi_out[i] = 1 end
local m = dofile("lua/core/menu/devices.lua")

local R1, R2, V = {tag = "r1"}, {tag = "r2"}, {tag = "virtual"}
local function plug(id, serial, name, dev) _norns.grid.add(id, serial, name, dev) end
local function slots() local t = {} for i = 1, 4 do t[i] = grid.vports[i].name end return table.concat(t, "|") end
local function saved() local t = {} for i = 1, 4 do t[i] = grid.persistent_name(i) end return table.concat(t, "|") end
local function file() local f = io.open(_path.data .. "system.state") if not f then return nil end local s = f:read("*a") f:close() return s end
local function slot_line() local s = file(); return s and s:match("norns%.state%.grid_virtual_slot = (%d+)") end
local function virtual_on() plug(9, "v0", "virtual grid", V) end
local function virtual_off() _norns.grid.remove(9) end
-- a start with two real grids that are in slots 1 and 2 (as a fresh start has them), nothing saved yet
local function fresh()
  for id in pairs(grid.devices) do _norns.grid.remove(id) end
  for i = 1, 4 do grid.vports[i].name = "none" end
  grid.switch = nil
  grid.vslot = 1
  State.grid_virtual_slot = nil
  os.remove(_path.data .. "system.state")
  plug(1, "m1", "monome 128", R1)
  plug(2, "m2", "monome 128", R2)
  peer_log = {}
end
-- the menu code path: DEVICES > GRID > slot > "virtual grid"
local function menu_choose(slot)
  m.init()
  m.pos = 2; m.key(3, 1)
  m.pos = slot; m.key(3, 1)
  local at
  for i, n in ipairs(m.options.grid) do if n:find("^virtual grid") then at = i end end
  check(at ~= nil, "the choice \"virtual grid\" is in the list of slot " .. slot)
  m.pos = at; m.key(3, 1)
end
-- the old path: the entry of PARAMS (only while it exists)
local params_entry
local function params_install()
  params = {lookup = {}, vals = {}}
  function params:add_group() end
  function params:add_option(id, name, opts, default) self.lookup[id] = true; self.vals[id] = default end
  function params:set_action(id, f) self.action = f end
  function params:set_save() end
  function params:get(id) return self.vals[id] end
  function params:set(id, v, silent) self.vals[id] = v; if not silent and self.action then self.action(v) end end
  if grid.add_params then grid.add_params() end
  params_entry = params.lookup["virtual_grid_slot"] == true
end
local function params_choose(slot) params:set("virtual_grid_slot", slot) end
params_install()

-- what a run leaves: the slots, the saved names, the slot of the virtual grid, the line in system.state, the peer, the port of the real grids
local function snap(tag)
  local s = tag .. ": slots " .. slots() .. " saved " .. saved() .. " vslot " .. grid.vslot .. " file " .. tostring(slot_line()) .. " peer " .. tostring(peer_log[#peer_log]) ..
    " ports " .. tostring(grid.devices[1] and grid.devices[1].port) .. "," .. tostring(grid.devices[2] and grid.devices[2].port)
  return s
end
local N1, N2, NV = "monome 128 m1", "monome 128 m2", "virtual grid v0"
-- the cases; each is run by the menu and, while the entry exists, by PARAMS; the two must leave the same
local cases = {
  {name = "closed, slot 3", slot = 3, open_first = false, then_open = true,
   expect = {closed = "slots " .. N1 .. "|" .. N2 .. "|none|none saved " .. N1 .. "|" .. N2 .. "|none|none vslot 3 file 3", opened = "slots " .. N1 .. "|" .. N2 .. "|" .. NV .. "|none"}},
  {name = "closed, slot 2", slot = 2, open_first = false, then_open = true,
   expect = {closed = "slots " .. N1 .. "|" .. N2 .. "|none|none saved " .. N1 .. "|" .. N2 .. "|none|none vslot 2 file 2", opened = "slots " .. N1 .. "|" .. NV .. "|" .. N2 .. "|none"}},
  {name = "open (slot 1), moved to 2 live", slot = 2, open_first = true, then_open = false,
   expect = {closed = "slots " .. N1 .. "|" .. NV .. "|" .. N2 .. "|none saved " .. N1 .. "|" .. N2 .. "|none|none vslot 2 file 2"}},
  {name = "open (slot 1), moved to 4 live", slot = 4, open_first = true, then_open = false,
   expect = {closed = "slots " .. N1 .. "|" .. N2 .. "|none|" .. NV .. " saved " .. N1 .. "|" .. N2 .. "|none|none vslot 4 file 4"}},
}
local function strip(s) return (s:gsub("^[^:]*: ", ""):gsub(" peer %S+ ports %S+", "")) end
for _, c in ipairs(cases) do
  local results = {}
  for _, path in ipairs({"menu", "params"}) do
    if path == "menu" or params_entry then
      fresh()
      if c.open_first then virtual_on() end
      if path == "menu" then menu_choose(c.slot) else params_choose(c.slot) end
      local r = {first = snap(c.name .. " " .. path)}
      check(slot_line() == tostring(c.slot), c.name .. " (" .. path .. "): system.state has grid_virtual_slot = " .. c.slot .. " at once (" .. tostring(slot_line()) .. ")")
      local f = file()
      check(f ~= nil and f:find("grid%.vports%[%d%]%.name") ~= nil and not f:find("name = 'virtual grid", 1, true), c.name .. " (" .. path .. "): the file holds no virtual grid among the slots")
      if c.then_open then virtual_on(); r.opened = snap(c.name .. " " .. path .. " opened") end
      -- the start: the two real grids are added (slot 1 and 2 as a fresh start), then State.resume reads system.state
      if c.then_open then virtual_off() end
      for id in pairs(grid.devices) do _norns.grid.remove(id) end
      for i = 1, 4 do grid.vports[i].name = "none" end
      grid.vslot = 1
      State.grid_virtual_slot = nil
      plug(1, "m1", "monome 128", R1); plug(2, "m2", "monome 128", R2)
      State.resume()
      check(grid.vslot == c.slot, c.name .. " (" .. path .. "): restored at the start: the slot is " .. c.slot .. " (" .. tostring(grid.vslot) .. ")")
      virtual_on()
      r.restored = slots()
      results[path] = r
    end
  end
  local mn = results.menu
  check(strip(mn.first):find(c.expect.closed, 1, true) == 1 or strip(mn.first):find(c.expect.closed:gsub("%-", "%%-"):gsub("%|", "|"), 1, true) ~= nil, c.name .. ": the result is the expected one (" .. strip(mn.first) .. ") (wanted " .. c.expect.closed .. ")")
  if c.expect.opened then check(mn.opened:find(c.expect.opened, 1, true) ~= nil, c.name .. ": opened afterwards: " .. mn.opened .. " (wanted " .. c.expect.opened .. ")") end
  if c.then_open then check(mn.restored == mn.opened:match("slots (.-) saved") , c.name .. ": after the restart and opening the virtual grid is where it was (" .. mn.restored .. ")") end
  if results.params then
    check(results.params.first:gsub("^[^:]*: ", "") == mn.first:gsub("^[^:]*: ", ""), c.name .. ": the menu and the old PARAMS setting leave the same\n   menu:   " .. mn.first .. "\n   params: " .. results.params.first)
    if c.then_open then check(results.params.opened:gsub("^[^:]*: ", "") == mn.opened:gsub("^[^:]*: ", ""), c.name .. ": the same when opened afterwards") end
    check(results.params.restored == mn.restored, c.name .. ": the same after the restart")
  end
end

-- an older system.state (written by a build that had the PARAMS entry) keeps its slot
fresh()
local f = io.open(_path.data .. "system.state", "w")
f:write("-- norns system state\nnorns.state.grid_virtual_slot = 2\n")
f:close()
for id in pairs(grid.devices) do _norns.grid.remove(id) end
for i = 1, 4 do grid.vports[i].name = "none" end
grid.vslot = 1
plug(1, "m1", "monome 128", R1)
State.resume()
check(grid.vslot == 2, "an older system.state with grid_virtual_slot = 2 keeps slot 2 (" .. tostring(grid.vslot) .. ")")
check(norns.state.grid_virtual_slot == 2, "... and the value is still in norns.state")

-- the entry is gone from PARAMS (the owner's step C1)
check(not params_entry, "PARAMS has no entry \"virtual grid slot\" any more")
check(grid.add_params == nil, "the grid code adds no entry to PARAMS")

if fails == 0 then real_print("grid_slot_menu_test: all passed" .. (params_entry and " (compared with the old PARAMS path)" or "")) else real_print("grid_slot_menu_test: " .. fails .. " failed") os.exit(1) end
