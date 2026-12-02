-- M45 (docs/port/phase-m45.md): the virtual grid never moves a real grid's slot for good (lua/core/grid.lua). run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/grid_slots_test.lua     (the Linux desktop)
--   NORNS_PLATFORM=windows lua5.3 linux/tests/grid_slots_test.lua   (the Windows build, M50 stage 3: the same rules)
--   NORNS_PLATFORM=macos lua5.3 linux/tests/grid_slots_test.lua     (the Mac: skipped, nothing changes there)
-- the owner's case first: the real grid is in slot 2 and slot 1 is "none" (a mod takes over the grid that is set in slot 2): the virtual grid takes slot 1, goes again, the real grid stays in slot 2
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local platform = os.getenv("NORNS_PLATFORM")
if platform ~= "linux" and platform ~= "windows" then print("grid_slots_test: skipped (not the Linux desktop or Windows)") os.exit(0) end
local fails = 0
local real_print = print
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
local printed = {}
print = function(...) local t = {} for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end printed[#printed + 1] = table.concat(t, " ") end
tab = require 'tabutil'
local peer_log = {}
_norns = {grid_rows = function(d) return d.rows or 8 end, grid_cols = function(d) return d.cols or 16 end, arc_set_led = function() end, arc_all_led = function() end, monome_refresh = function() end,
          grid_all_led = function() end, grid_peer = function(d) peer_log[#peer_log + 1] = d and d.tag or "nil" end}
local Grid = require 'core/grid'

local R1, R2, V = {tag = "r1", rows = 8, cols = 16}, {tag = "r2", rows = 8, cols = 16}, {tag = "virtual", rows = 8, cols = 16}
local N1, N2, NV = "monome 128 m1", "monome 128 m2", "virtual grid v0"
local function plug(id, serial, name, dev) _norns.grid.add(id, serial, name, dev) end
local function slots() local t = {} for i = 1, 4 do t[i] = Grid.vports[i].name end return table.concat(t, "|") end
local function set_slots(a, b, c, d) -- as the menu does it: names into the slots, then update_devices
  local v = {a, b, c, d}
  for i = 1, 4 do Grid.vports[i].name = v[i] or "none" end
  Grid.update_devices()
end
local function virtual_on() plug(9, "v0", "virtual grid", V) end
local function virtual_off() _norns.grid.remove(9) end
local function reset()
  for id in pairs(Grid.devices) do _norns.grid.remove(id) end
  for i = 1, 4 do Grid.vports[i].name = "none" end
  Grid.switch = nil
  Grid.update_devices()
  printed, peer_log = {}, {}
end
local function persist(i) return Grid.persistent_name and Grid.persistent_name(i) or Grid.vports[i].name end -- (what core/state.lua writes: before M45 the slot name as it is)
local function last_peer() return peer_log[#peer_log] end

-- 1. the owner's case: the real grid in slot 2, slot 1 none. five times on and off
reset()
plug(1, "m1", "monome 128", R1)
set_slots("none", N1)
check(slots() == "none|" .. N1 .. "|none|none", "setup 1: " .. slots())
for round = 1, 5 do
  virtual_on()
  check(slots() == NV .. "|" .. N1 .. "|none|none", "1 on, round " .. round .. ": the virtual grid is in slot 1, the real grid stays in slot 2 (" .. slots() .. ")")
  check(Grid.devices[1].port == 2, "1 on, round " .. round .. ": the real grid is on port 2")
  check(persist(1) == "none" and persist(2) == N1, "1 on, round " .. round .. ": the saved settings have slot 1 none and slot 2 the real grid (" .. persist(1) .. ", " .. persist(2) .. ")")
  check(last_peer() == "nil", "1 on, round " .. round .. ": no real grid hands its LEDs to the virtual grid (the peer is " .. tostring(last_peer()) .. ")")
  virtual_off()
  check(slots() == "none|" .. N1 .. "|none|none", "1 off, round " .. round .. ": only slot 1 is cleared, the real grid is still in slot 2 (" .. slots() .. ")")
  check(Grid.devices[1].port == 2, "1 off, round " .. round .. ": the real grid is on port 2")
  check(last_peer() == "nil", "1 off, round " .. round .. ": no peer (" .. tostring(last_peer()) .. ")")
end

-- 2. the real grid in slot 1: the virtual grid takes slot 1 at once, the real grid goes to the first free slot and comes back to slot 1
reset()
plug(1, "m1", "monome 128", R1)
check(slots() == N1 .. "|none|none|none", "setup 2: " .. slots())
for round = 1, 5 do
  virtual_on()
  check(slots() == NV .. "|" .. N1 .. "|none|none", "2 on, round " .. round .. ": " .. slots())
  check(persist(1) == N1 and persist(2) == "none", "2 on, round " .. round .. ": the saved settings still have the real grid in slot 1 (" .. persist(1) .. ", " .. persist(2) .. ")")
  check(last_peer() == "r1", "2 on, round " .. round .. ": the real grid is the peer of the LED copy (" .. tostring(last_peer()) .. ")")
  virtual_off()
  check(slots() == N1 .. "|none|none|none", "2 off, round " .. round .. ": the real grid is in slot 1 again and slot 2 is none again (" .. slots() .. ")")
  check(Grid.devices[1].port == 1, "2 off, round " .. round .. ": the real grid is on port 1")
  check(last_peer() == "r1", "2 off, round " .. round .. ": the peer is the real grid in slot 1")
end

-- 3. the real grid is unplugged and plugged in again while the virtual grid is on
reset()
plug(1, "m1", "monome 128", R1)
set_slots("none", N1)
virtual_on()
_norns.grid.remove(1)
plug(1, "m1", "monome 128", R1)
check(slots() == NV .. "|" .. N1 .. "|none|none" and Grid.devices[1].port == 2, "3a: replugged while on (it was in slot 2): back in slot 2, not in a new one (" .. slots() .. ")")
virtual_off()
check(slots() == "none|" .. N1 .. "|none|none", "3a: after off: " .. slots())
reset()
plug(1, "m1", "monome 128", R1)
virtual_on()
_norns.grid.remove(1)
plug(1, "m1", "monome 128", R1)
check(slots() == NV .. "|" .. N1 .. "|none|none" and Grid.devices[1].port == 2, "3b: replugged while on (it was in slot 1): in the slot it was pushed to (" .. slots() .. ")")
virtual_off()
check(slots() == N1 .. "|none|none|none" and Grid.devices[1].port == 1, "3b: after off: slot 1 again (" .. slots() .. ")")
-- unplugged while off, plugged in while on
reset()
plug(1, "m1", "monome 128", R1)
set_slots("none", N1)
_norns.grid.remove(1)
virtual_on()
plug(1, "m1", "monome 128", R1)
check(Grid.devices[1].port == 2 and slots() == NV .. "|" .. N1 .. "|none|none", "3c: plugged in while on: its remembered slot 2 (" .. slots() .. ")")
virtual_off()
check(slots() == "none|" .. N1 .. "|none|none", "3c: after off: " .. slots())

-- 4. no real grid at all
reset()
for round = 1, 5 do
  virtual_on()
  check(slots() == NV .. "|none|none|none", "4 on, round " .. round .. ": " .. slots())
  virtual_off()
  check(slots() == "none|none|none|none", "4 off, round " .. round .. ": " .. slots())
end

-- 5. the real grid in slot 3
reset()
plug(1, "m1", "monome 128", R1)
set_slots("none", "none", N1)
for round = 1, 3 do
  virtual_on()
  check(slots() == NV .. "|none|" .. N1 .. "|none" and Grid.devices[1].port == 3, "5 on, round " .. round .. ": the real grid stays in slot 3 (" .. slots() .. ")")
  virtual_off()
  check(slots() == "none|none|" .. N1 .. "|none" and Grid.devices[1].port == 3, "5 off, round " .. round .. ": " .. slots())
end

-- 6. two real grids: one in slot 1, one in slot 2
reset()
plug(1, "m1", "monome 128", R1)
plug(2, "m2", "monome 128", R2)
check(slots() == N1 .. "|" .. N2 .. "|none|none", "setup 6: " .. slots())
for round = 1, 3 do
  virtual_on()
  check(slots() == NV .. "|" .. N2 .. "|" .. N1 .. "|none", "6 on, round " .. round .. ": the grid of slot 1 goes to the first free slot, the other stays (" .. slots() .. ")")
  virtual_off()
  check(slots() == N1 .. "|" .. N2 .. "|none|none", "6 off, round " .. round .. ": " .. slots())
end
-- all slots taken: the pushed-out grid has no port while the virtual grid is on, and is in slot 1 again afterwards
reset()
plug(1, "m1", "monome 128", R1)
set_slots(N1, "other a", "other b", "other c")
virtual_on()
check(slots() == NV .. "|other a|other b|other c" and Grid.devices[1].port == nil, "6b: all slots taken: the real grid has no port while the virtual grid is on (" .. slots() .. ")")
virtual_off()
check(slots() == N1 .. "|other a|other b|other c" and Grid.devices[1].port == 1, "6b: back in slot 1 (" .. slots() .. ")")

-- 7. what the owner sets while the virtual grid is on stays
reset()
plug(1, "m1", "monome 128", R1)
set_slots("none", N1)
virtual_on()
set_slots(NV, "none", "none", N1) -- on SYSTEM > DEVICES > GRID: the real grid to slot 4
virtual_off()
check(slots() == "none|none|none|" .. N1, "7: a slot the owner changed while the virtual grid was on stays as the owner left it (" .. slots() .. ")")

-- 8. the saved settings (core/state.lua) while the virtual grid is on
reset()
plug(1, "m1", "monome 128", R1)
set_slots("none", N1)
virtual_on()
local saved = {}
for i = 1, 4 do saved[i] = persist(i) end
check(table.concat(saved, "|") == "none|" .. N1 .. "|none|none", "8: the file written while the virtual grid is on has the settings the owner chose (" .. table.concat(saved, "|") .. ")")
virtual_off()
-- a file from an older package that has the virtual grid's name in slot 1: it is no setting
reset()
set_slots(NV, N1)
plug(1, "m1", "monome 128", R1)
virtual_on()
check(slots() == NV .. "|" .. N1 .. "|none|none", "8b: a saved virtual-grid name in slot 1 is not kept as the real grid's: " .. slots())
virtual_off()
check(slots() == "none|" .. N1 .. "|none|none", "8b: after off: " .. slots())

-- M50 stage 4 (docs/port/phase-m50-4.md): the slot the virtual grid takes is a setting (1 to 4, default 1): the same rules for any slot N
local R3, R4 = {tag = "r3", rows = 16, cols = 16}, {tag = "r4", rows = 8, cols = 16}
local N3, N4 = "monome 256 m3", "monome 64 m4"
local function reset4()
  reset()
  Grid.vslot = 1
  peer_log = {}
end
local function keyed() local t = {} for _, k in ipairs(printed) do t[#t + 1] = k end return t end
-- 9. N = 2 with two real grids in slots 1 and 2: slot 1 never changes, the grid of slot 2 moves to slot 3 and comes back, no LED copy at all
reset4()
plug(1, "m1", "monome 128", R1)
plug(2, "m2", "monome 128", R2)
check(slots() == N1 .. "|" .. N2 .. "|none|none", "9 setup: " .. slots())
Grid.set_virtual_slot(2)
check(Grid.vslot == 2, "9: the setting is 2")
for round = 1, 5 do
  virtual_on()
  check(slots() == N1 .. "|" .. NV .. "|" .. N2 .. "|none", "9 on, round " .. round .. ": slot 1 is untouched, the virtual grid is in slot 2, the real grid of slot 2 is in slot 3 (" .. slots() .. ")")
  check(persist(1) == N1 and persist(2) == N2 and persist(3) == "none", "9 on, round " .. round .. ": the saved settings are the ones before (" .. persist(1) .. "|" .. persist(2) .. "|" .. persist(3) .. ")")
  check(last_peer() == "nil", "9 on, round " .. round .. ": no LED copy for another slot than 1 (the peer is " .. tostring(last_peer()) .. ")")
  check(Grid.devices[1].port == 1 and Grid.devices[2].port == 3 and Grid.devices[9].port == 2, "9 on, round " .. round .. ": ports 1, 3 and 2")
  virtual_off()
  check(slots() == N1 .. "|" .. N2 .. "|none|none", "9 off, round " .. round .. ": everything is as before (" .. slots() .. ")")
  check(Grid.devices[2].port == 2, "9 off, round " .. round .. ": the real grid is on port 2")
end
-- 10. N = 3 and slot 3 is free: nothing moves; N = 4 with all four slots taken: the real grid of slot 4 has no port until the virtual grid goes
reset4()
plug(1, "m1", "monome 128", R1)
plug(2, "m2", "monome 128", R2)
Grid.set_virtual_slot(3)
virtual_on()
check(slots() == N1 .. "|" .. N2 .. "|" .. NV .. "|none", "10 N=3, slot 3 free: nothing moves (" .. slots() .. ")")
virtual_off()
check(slots() == N1 .. "|" .. N2 .. "|none|none", "10 N=3 off: " .. slots())
reset4()
plug(1, "m1", "monome 128", R1)
plug(2, "m2", "monome 128", R2)
plug(3, "m3", "monome 256", R3)
plug(4, "m4", "monome 64", R4)
check(slots() == N1 .. "|" .. N2 .. "|" .. N3 .. "|" .. N4, "10 setup four: " .. slots())
Grid.set_virtual_slot(4)
virtual_on()
check(slots() == N1 .. "|" .. N2 .. "|" .. N3 .. "|" .. NV, "10 N=4, all taken: the real grid of slot 4 has no slot (" .. slots() .. ")")
check(Grid.devices[4].port == nil, "10 N=4: that real grid has no port")
check(persist(4) == N4, "10 N=4: the saved settings still have it in slot 4 (" .. persist(4) .. ")")
virtual_off()
check(slots() == N1 .. "|" .. N2 .. "|" .. N3 .. "|" .. N4 and Grid.devices[4].port == 4, "10 N=4 off: all four are back (" .. slots() .. ")")
-- 11. a displaced real grid is never put in slot 1 when slot 1 is free: N = 3, slot 1 free, grids in 2 and 3
reset4()
set_slots("none", N2, N3)
plug(2, "m2", "monome 128", R2)
plug(3, "m3", "monome 256", R3)
set_slots("none", N2, N3, "none")
Grid.set_virtual_slot(3)
virtual_on()
check(slots() == "none|" .. N2 .. "|" .. NV .. "|" .. N3, "11 the grid of slot 3 goes to slot 4, not into the free slot 1 (" .. slots() .. ")")
virtual_off()
check(slots() == "none|" .. N2 .. "|" .. N3 .. "|none", "11 off: " .. slots())
-- 12. the setting changed while the virtual grid is on: it goes back where it was and takes the new slot at once; the grids are announced
reset4()
plug(1, "m1", "monome 128", R1)
plug(2, "m2", "monome 128", R2)
virtual_on()
check(slots() == NV .. "|" .. N2 .. "|" .. N1 .. "|none", "12 start N=1: " .. slots())
local adds = {}
Grid.add = function(dev) adds[#adds + 1] = dev.name end
Grid.set_virtual_slot(2)
check(slots() == N1 .. "|" .. NV .. "|" .. N2 .. "|none", "12 changed to 2 while on: the real grid is in slot 1 again, the virtual grid in 2, the real grid of slot 2 in 3 (" .. slots() .. ")")
check(persist(1) == N1 and persist(2) == N2 and persist(3) == "none", "12 the saved settings are the ones before (" .. persist(1) .. "|" .. persist(2) .. "|" .. persist(3) .. ")")
check(last_peer() == "nil", "12 no LED copy for slot 2")
check(#adds >= 2, "12 the grids that changed are announced (" .. #adds .. ")")
Grid.set_virtual_slot(1)
check(slots() == NV .. "|" .. N2 .. "|" .. N1 .. "|none", "12 back to 1 while on: " .. slots())
check(last_peer() == "r1", "12 the LED copy is back for slot 1 (" .. tostring(last_peer()) .. ")")
Grid.add = nil
virtual_off()
check(slots() == N1 .. "|" .. N2 .. "|none|none", "12 off: " .. slots())
-- 13. the setting while no virtual grid is on: nothing changes in the slots; the setting is clamped
reset4()
plug(1, "m1", "monome 128", R1)
Grid.set_virtual_slot(3)
check(slots() == N1 .. "|none|none|none" and Grid.vslot == 3, "13 no virtual grid: the slots stay, the setting is 3")
Grid.set_virtual_slot(9)
check(Grid.vslot == 4, "13 9 is clamped to 4 (" .. tostring(Grid.vslot) .. ")")
Grid.set_virtual_slot("x")
check(Grid.vslot == 1, "13 something that is no number is 1 (" .. tostring(Grid.vslot) .. ")")
-- 14. the saved settings never have a virtual grid in them: hand-assigned in a slot (the old way of putting it in slot 2, which lost the real grid), or left over from an older version
reset4()
plug(1, "m1", "monome 128", R1)
virtual_on()
Grid.vports[3].name = NV -- (as the menu used to do it, in another slot than the one the virtual grid has)
check(persist(3) == "none", "14 a virtual grid's name in a slot is not saved (" .. persist(3) .. ")")
Grid.vports[3].name = "none"
virtual_off()
reset4()
Grid.vports[3].name = NV
Grid.vports[1].name = "monome 128 m1"
Grid.clean_virtual_names()
check(Grid.vports[3].name == "none" and Grid.vports[1].name == "monome 128 m1", "14 a name left over from an older version is cleared at the start, the real grid's name stays (" .. slots() .. ")")
-- 15. the setting is read from the saved state
reset4()
norns = {state = {grid_virtual_slot = 3}}
Grid.load_virtual_slot()
check(Grid.vslot == 3, "15 the saved setting is read (" .. tostring(Grid.vslot) .. ")")
Grid.set_virtual_slot(2)
check(norns.state.grid_virtual_slot == 2, "15 a change is written to the state that is saved")
norns = nil
Grid.vslot = 1

-- 16. the setting in PARAMS (M50 stage 4, after the owner's test): a plain entry (no group), there with the virtual grid closed, its default is the setting that was saved, a change is kept at once
reset4()
local added, groups, saves = {}, 0, 0
params = {lookup = {}, vals = {}}
function params:add_group() groups = groups + 1 end
function params:add_option(id, name, opts, default) added[#added + 1] = {id = id, name = name, opts = opts, default = default}; self.lookup[id] = #added; self.vals[id] = default end
function params:set_action(id, f) self.action = f end
function params:set_save(id, v) self.nosave = (v == false) end
function params:get(id) return self.vals[id] end
function params:set(id, v, silent) self.vals[id] = v; if not silent and self.action then self.action(v) end end
norns = {state = {grid_virtual_slot = 3, save_state = function() saves = saves + 1 end}}
Grid.load_virtual_slot()
Grid.add_params()
check(groups == 0 and #added == 1 and added[1].id == "virtual_grid_slot", "16 one plain entry, no group of its own (" .. groups .. " groups, " .. #added .. " entries)")
check(added[1].default == 3 and #added[1].opts == 4, "16 its default is the saved setting (3) and it has four values (" .. tostring(added[1].default) .. ")")
check(params.nosave == true, "16 it is not part of a pset")
params:set("virtual_grid_slot", 2)
check(Grid.vslot == 2 and norns.state.grid_virtual_slot == 2, "16 changing it changes the setting and the state value")
check(saves == 1, "16 the change is saved at once (system.state written " .. saves .. " time)")
Grid.set_virtual_slot(2)
check(saves == 1, "16 the same value again writes nothing")
Grid.set_virtual_slot(4)
check(saves == 2 and params.vals["virtual_grid_slot"] == 4, "16 a change from the menu is saved too and the entry follows (" .. saves .. ", " .. tostring(params.vals["virtual_grid_slot"]) .. ")")
-- the restart: a fresh Grid reads the setting from the state the way core/state.lua does and the entry comes up with it
norns.state.grid_virtual_slot = 3
Grid.vslot = 1
Grid.load_virtual_slot()
added = {}
Grid.add_params()
check(Grid.vslot == 3 and added[1].default == 3, "16 after a restart the setting is 3 and the entry says 3 (" .. tostring(Grid.vslot) .. ", " .. tostring(added[1].default) .. ")")
params, norns = nil, nil
Grid.vslot = 1

-- no error in the log
for _, l in ipairs(printed) do
  if l:find("failed") or l:find("error") or l:find("boom") then check(false, "an error in the log: " .. l) end
end
if fails > 0 then real_print("grid_slots_test: " .. fails .. " failed") os.exit(1) end
real_print("grid_slots_test: all passed (Linux desktop)")
