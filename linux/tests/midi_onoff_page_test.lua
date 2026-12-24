-- P2r: SYSTEM > DEVICES > MIDI (lua/core/menu/devices.lua) with the real lua/core/midi.lua: the word on or off on the right of every row that has a device, E3 switches the device of the row (one switch per turn
-- of the knob), the device keeps its slot while it leaves and comes back, a script that has the device connected keeps its vport (events still arrive, sends still go to the device), and a build without
-- the switch (Linux, macOS: no _norns.midi_is_off) shows nothing new and E3 does nothing. run from the repo root:
--   NORNS_PLATFORM=windows lua5.3 linux/tests/midi_onoff_page_test.lua
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end

local T = 100
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end, time = function() return T end}
package.loaded.util = util
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
norns = {none = function() end, menu_midi_event = function() end}
tab = require "tabutil"
params = {lookup = {}}
_menu = {rebuild_params = function() end, redraw = function() end, set_page = function() end}
screen = setmetatable({}, {__index = function() return function() end end})
local rows = {}          -- y -> {left = text, right = word}
local cur_y = 0
screen.clear = function() rows = {} end
screen.move = function(x, y) cur_y = y end
screen.text = function(s) rows[cur_y] = rows[cur_y] or {}; rows[cur_y].left = s end
screen.text_right = function(s) rows[cur_y] = rows[cur_y] or {}; rows[cur_y].right = s end
screen.text_extents = function(s) return #tostring(s) * 4 end
grid, arc, hid = {devices = {}, vports = {}}, {devices = {}, vports = {}}, {devices = {}, vports = {}}

-- the C side, as far as the page and the MIDI module see it
local off = {}           -- device handle -> true when off
local sent, set_calls = {}, {}
local released = {}      -- handles that left (closed)
_norns = {midi = {}, midi_send = function(dev, data) sent[#sent + 1] = {dev = dev, data = data} end}
local with_switch = true
local function install_switch()
  _norns.midi_is_off = function(dev) if off[dev] == nil then return nil end return off[dev] end
  _norns.midi_set_off = function(dev, want) set_calls[#set_calls + 1] = {dev = dev, want = want}; return true end
end
install_switch()

midi = dofile("lua/core/midi.lua")
local function fresh() for i = 1, 16 do midi.vports[i].name = "none" end for k in pairs(midi.devices) do midi.devices[k] = nil end rows = {}; set_calls = {}; sent = {} end
fresh()
-- the real devices: a BeatStep (slot 1), the Midronome with three ports (slots 2 to 4), the OSC input (not a device that can be switched)
off["d_beat"] = false
off["d_mid1"], off["d_mid2"], off["d_mid3"] = false, false, false
_norns.midi.add(1, "Arturia BeatStep Pro", "d_beat")
_norns.midi.add(2, "Midronome 1", "d_mid1")
_norns.midi.add(3, "Midronome 2", "d_mid2")
_norns.midi.add(4, "Midronome 3", "d_mid3")
_norns.midi.add(5, "osc", "d_osc")   -- off["d_osc"] stays nil: not a driver's device

local m = dofile("lua/core/menu/devices.lua")
m.init()
m.key(3, 1)              -- the first entry of the list: midi
local function row_at(slot_pos) -- the four rows drawn: the selected one at y = 30, the next ones 40, 50, 60
  m.redraw()
  return rows[30 + 10 * (slot_pos - 1)] or {}
end
-- the page: the word on every row that has a device
eq(row_at(1).left, "1. Arturia BeatStep Pro", "row 1 text")
eq(row_at(1).right, "on", "row 1 says on")
eq(row_at(2).right, "on", "row 2 says on")
m.pos = 5
eq(row_at(1).left, "5. osc", "the OSC input row")
check(row_at(1).right == nil, "the OSC input is not switched: no word")
m.pos = 6
eq(row_at(1).left, "6. none", "an empty slot")
check(row_at(1).right == nil, "an empty slot has no word")
m.pos = 2

-- E3 switches the device of the row: one switch for one turn of the knob (the ticks that follow in 0.35 s do not)
m.enc(3, 1)
eq(#set_calls, 1, "E3: one switch")
eq(set_calls[1] and set_calls[1].dev, "d_mid1", "E3: the device of the row (the first port of the Midronome)")
eq(set_calls[1] and set_calls[1].want, true, "E3: on to off")
eq(row_at(1).right, "off", "the word says off at once (before the device is back)")
T = T + 0.05; m.enc(3, 1); T = T + 0.05; m.enc(3, 1)
eq(#set_calls, 1, "E3: the rest of the same turn is not another switch")
-- the monitor does its part: all three ports leave and come back in the same slots, now off
local script_got, script_m = {}, nil
-- a script connected to the second port of the Midronome (slot 3) before the switch
script_m = midi.connect(3)
script_m.event = function(d) script_got[#script_got + 1] = d end
for id = 2, 4 do _norns.midi.remove(id) end
eq(midi.vports[3].name, "Midronome 2", "the slot keeps its name while the device is away")
check(midi.vports[3].device == nil, "and has no device meanwhile")
check(row_at(1).right == "off", "the word asked for stays until the device is back")
off["d_mid1b"], off["d_mid2b"], off["d_mid3b"] = true, true, true
_norns.midi.add(2, "Midronome 1", "d_mid1b")
_norns.midi.add(3, "Midronome 2", "d_mid2b")
_norns.midi.add(4, "Midronome 3", "d_mid3b")
eq(midi.vports[2].name .. "|" .. midi.vports[3].name .. "|" .. midi.vports[4].name, "Midronome 1|Midronome 2|Midronome 3", "the three rows are in the same slots")
eq(midi.vports[3].device and midi.vports[3].device.dev, "d_mid2b", "the slot has the new device (no port open)")
eq(row_at(1).right, "off", "the device says off")
m.pos = 3
eq(row_at(1).right, "off", "the other ports say off too")
-- the script that was connected: same vport, same table, still gets events and its sends reach the device
eq(script_m.device and script_m.device.dev, "d_mid2b", "the script's vport has the device again")
_norns.midi.event(3, {0x90, 60, 100})
eq(#script_got, 1, "an event of the device reaches the script after the switch")
script_m:note_on(60, 100, 1)
eq(sent[#sent] and sent[#sent].dev, "d_mid2b", "the script's send goes to the device (it does nothing there: no port is open)")
-- other rows and the OSC input did not change
m.pos = 1
eq(row_at(1).right, "on", "the BeatStep is still on")
-- E3 again, after a pause: the Midronome comes back on
m.pos = 2
T = T + 1
m.enc(3, -1)
eq(#set_calls, 2, "a second turn after a pause switches again")
eq(set_calls[2].want, false, "off to on")
eq(row_at(1).right, "on", "the word says on at once")
-- a turn while the device is away (no device in the slot): nothing happens, no error
for id = 2, 4 do _norns.midi.remove(id) end
T = T + 1
m.enc(3, 1)
eq(#set_calls, 2, "no device in the slot: E3 does nothing")
off["d_mid1c"], off["d_mid2c"], off["d_mid3c"] = false, false, false
_norns.midi.add(2, "Midronome 1", "d_mid1c")
_norns.midi.add(3, "Midronome 2", "d_mid2c")
_norns.midi.add(4, "Midronome 3", "d_mid3c")
eq(row_at(1).right, "on", "back on")
-- K3 still chooses the device of the slot (select mode), E2 still moves
m.key(3, 1)
eq(m.mode, "select", "K3 opens the choice of the device of the slot")
m.key(2, 1)
eq(m.mode, "list", "K2 goes back")
-- E3 is not for anything in select mode
local before = #set_calls
m.key(3, 1); T = T + 1; m.enc(3, 1); m.key(2, 1)
eq(#set_calls, before, "E3 in the choice of a device does not switch")

-- a build that has no switch (Linux, macOS): no word, E3 does nothing, the page draws as before
_norns.midi_is_off, _norns.midi_set_off = nil, nil
m.pos = 1
local r = row_at(1)
eq(r.left, "1. Arturia BeatStep Pro", "no switch: the row as before")
check(r.right == nil, "no switch: no word")
local n = #set_calls
T = T + 1; m.enc(3, 1)
eq(#set_calls, n, "no switch: E3 does nothing")

print(fails == 0 and "midi on/off page: all scenarios pass" or (fails .. " failures"))
os.exit(fails == 0)
