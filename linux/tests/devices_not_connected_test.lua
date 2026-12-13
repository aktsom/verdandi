-- SYSTEM > DEVICES (M70): an entry that is saved or mapped to a slot but whose device is not connected reads "(not connected)" after its name (Linux desktop and Windows); a connected device is never marked,
-- an empty slot ("none") is not marked, the mark follows a device that is plugged in or removed while the list is open (a timer looks at the slots), and the Mac keeps the old list. run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/devices_not_connected_test.lua      (also windows, macos)
package.path = "lua/lib/?.lua;" .. package.path
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
package.loaded["core/virmidi"] = {configured = function() return false end}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
local platform = os.getenv("NORNS_PLATFORM") or "linux"
local function mk(n, first) local t = {devices = {}, vports = {}, update_devices = function() end} for i = 1, n do t.vports[i] = {name = "none"} end return t end
midi, grid, arc, hid = mk(16), mk(4), mk(4), mk(4)
local texts = {}
screen = {clear = function() texts = {} end, level = function() end, move = function() end, aa = function() end,
  update = function() end, text_extents = function(s) return #s * 5 end, text = function(s) table.insert(texts, s) end, text_right = function(s) table.insert(texts, s) end}
local timer = {time = 0, count = 0, started = false, start = function(self) self.started = true end, stop = function(self) self.started = false end}
_norns = {}
local redraws = 0
_menu = {redraw = function() redraws = redraws + 1 end, set_page = function() end, timer = timer}
local function shown(s) for _, t in ipairs(texts) do if t:find(s, 1, true) then return true end end return false end
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL", what) end end
local marks = platform ~= "macos"

local m = dofile("lua/core/menu/devices.lua")
local function open_list(i) m.init(); m.pos = i; m.key(3, 1); m.redraw() end

-- grid: slot 1 saved and connected, slot 2 saved and not connected, slot 3 empty
grid.vports[1].name, grid.vports[1].device = "mono 1", {}
grid.vports[2].name = "mono 2"
open_list(2) -- the list of the types: midi, grid, arc, hid, keyboard layout
check(shown("mono 1") and not shown("mono 1 (not connected)"), "a connected grid is not marked")
check(shown("mono 2 (not connected)") == marks, "a saved grid that is not connected is marked" .. (marks and "" or " (not on the Mac)"))
check(not shown("none (not connected)"), "an empty slot is not marked")
check(timer.started == marks, "the list is watched while it is open (not on the Mac)")

-- the device is plugged in: the mark goes at the next look of the timer
grid.vports[2].device = {}
local before = redraws
if marks then timer.event() end
check(not marks or redraws == before + 1, "a plugged-in device makes the list redraw")
m.redraw()
check(shown("mono 2") and not shown("(not connected)"), "plugged in: the mark is gone")
-- and removed again
grid.vports[1].device = nil
if marks then timer.event() end
m.redraw()
check(shown("mono 1 (not connected)") == marks, "removed: the mark is back")
before = redraws
if marks then timer.event() end
check(redraws == before, "nothing changed: no redraw")

-- a long name keeps its mark (the name is cut)
grid.vports[3].name = "a very long grid name that does not fit on the screen at all"
m.redraw()
check(shown("(not connected)") == marks and (not marks or shown("..")), "a long name is cut and the mark stays")

-- M71: the mark is whole for every name length, in every list, with an 8 pixel margin (the name is shortened, the mark never)
for len = 1, 70 do
  local nm = string.rep("A", len)
  grid.vports[4].name, grid.vports[4].device = nm, nil
  midi.vports[3].name, midi.vports[3].device = nm, nil
  m.mode = "type"; m.pos = 2; m.key(3, 1); m.redraw()
  local okg = false
  for _, t in ipairs(texts) do if t:find(nm:sub(1, 1) .. ".*%(not connected%)$") and screen.text_extents(t) <= 119 - (marks and 8 or 0) + (marks and 8 or 1000) then okg = true end end
  if marks and not okg then check(false, "grid, name of " .. len .. " letters: the whole mark is drawn") break end
end
grid.vports[4].name = "none"; midi.vports[3].name = "none"
-- M71: a grid that is shared with another program is not in the list of devices (scripts do not get it): its slot reads "(shared)", never "(not connected)", and only while it is shared
local SH = {state = "off"}
_norns.share_real_list = function() return "m1\tsg1\t16\t8\t" .. SH.state .. "\t1\tCOM6\n" end
grid.vports[4].name, grid.vports[4].device = "sg1 m1", nil
m.mode = "type"; m.pos = 2; m.key(3, 1); m.redraw()
check(shown("sg1 m1 (not connected)") == marks, "M71: a grid that is not shared and not connected is (not connected)")
SH.state = "on"
m.redraw()
check(not marks or (shown("sg1 m1 (shared)") and not shown("sg1 m1 (not connected)")), "M71: a shared grid reads (shared)")
SH.state = "blocked: other"
m.redraw()
check(shown("sg1 m1 (not connected)") == marks, "M71: a blocked switch is not shared: (not connected)")
_norns.share_real_list = nil
grid.vports[4].name = "none"
-- midi: the entry of the slot, connected and not
m.mode = "type"; m.pos = 1; m.key(3, 1)
midi.vports[1].name, midi.vports[1].device = "virtual", {}
midi.vports[2].name = "mio"
m.pos = 2; m.redraw()
check(shown("2. mio (not connected)") == marks, "midi: the second slot is marked")
m.pos = 1; m.redraw()
check(shown("1. virtual") and not shown("1. virtual (not"), "midi: a connected port is not marked")
-- leaving the list: the timer stops by itself at its next look
m.key(2, 1)
if marks then timer:start(); timer.event() end
check(not timer.started, "the watch ends when the list is left")

if fails == 0 then print("devices not connected: all passed (" .. platform .. ")") else print("devices not connected: " .. fails .. " failed") os.exit(1) end
