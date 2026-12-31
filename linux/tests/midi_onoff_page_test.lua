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
local timer = {started = false, start = function(self) self.started = true end, stop = function(self) self.started = false end}
_menu = {rebuild_params = function() end, redraw = function() end, set_page = function() end, timer = timer}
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
local file_off = {}  -- the shared file as the monitor reads it: label -> true when off (nil: as the device says)
_norns.midi_port_off = function(label)   -- the file; where nothing was written it agrees with the device of the slot (the monitor made the device from the file)
  if file_off[label] ~= nil then return file_off[label] end
  for i = 1, 16 do local vp = midi.vports[i]; if vp.name == label and vp.device and off[vp.device.dev] ~= nil then return off[vp.device.dev] end end
  return false
end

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

-- E3 switches the device of the row: ONE row, one switch per turn of the knob (the ticks that follow in 0.35 s do not)
-- a script is connected to the second Midronome port (slot 3) before anything is switched
local script_got, script_m = {}, nil
script_m = midi.connect(3)
script_m.event = function(d) script_got[#script_got + 1] = d end
m.enc(3, 1)
eq(#set_calls, 1, "E3: one switch")
eq(set_calls[1] and set_calls[1].dev, "d_mid1", "E3: the device of the row (the first Midronome port)")
eq(set_calls[1] and set_calls[1].want, true, "E3: on to off")
eq(row_at(1).right, "off", "the word says off at once (before the device is back)")
T = T + 0.05; m.enc(3, 1); T = T + 0.05; m.enc(3, 1)
eq(#set_calls, 1, "E3: the rest of the same turn is not another switch")
-- the monitor does its part: ONLY this port leaves and comes back, in the same slot, now off
_norns.midi.remove(2)
eq(midi.vports[2].name, "Midronome 1", "the slot keeps its name while the port is away")
check(midi.vports[2].device == nil, "and has no device meanwhile")
check(midi.vports[3].device ~= nil and midi.vports[3].device.dev == "d_mid2" and midi.vports[4].device.dev == "d_mid3", "the other two ports of the device were not touched")
eq(row_at(1).right, "off", "the word asked for stays until the port is back")
off["d_mid1b"] = true
_norns.midi.add(2, "Midronome 1", "d_mid1b")
eq(midi.vports[2].device and midi.vports[2].device.dev, "d_mid1b", "the slot has the new device (no port open)")
eq(row_at(1).right, "off", "this row says off")
m.pos = 3
eq(row_at(1).right, "on", "the second Midronome row still says on: not what was switched")
m.pos = 4
eq(row_at(1).right, "on", "the third too")
-- the script that is connected to row 3 did not notice anything
_norns.midi.event(3, {0x90, 60, 100})
eq(#script_got, 1, "an event of the untouched port reaches the script")
-- now the script's own port is switched: same vport, same table, events and sends still work
m.pos = 3
T = T + 1
m.enc(3, 1)
eq(set_calls[2] and set_calls[2].dev, "d_mid2", "E3 on the third row switches that port")
_norns.midi.remove(3)
off["d_mid2b"] = true
_norns.midi.add(3, "Midronome 2", "d_mid2b")
eq(script_m.device and script_m.device.dev, "d_mid2b", "the script's vport has the port again")
_norns.midi.event(3, {0x90, 62, 100})
eq(#script_got, 2, "an event reaches the script after its own port was switched")
script_m:note_on(60, 100, 1)
eq(sent[#sent] and sent[#sent].dev, "d_mid2b", "the script's send goes to the port (it does nothing there: no port is open)")
m.pos = 2
eq(row_at(1).right, "off", "row 1 is still off")
-- the BeatStep and the OSC input did not change
m.pos = 1
eq(row_at(1).right, "on", "the BeatStep is still on")
-- E3 again, after a pause: the first Midronome port comes back on
m.pos = 2
T = T + 1
m.enc(3, -1)
eq(#set_calls, 3, "a second turn after a pause switches again")
eq(set_calls[3].dev, "d_mid1b", "the same row")
eq(set_calls[3].want, false, "off to on")
eq(row_at(1).right, "on", "the word says on at once")
-- a turn while the port is away (no device in the slot): nothing happens, no error
_norns.midi.remove(2)
T = T + 1
m.enc(3, 1)
eq(#set_calls, 3, "no device in the slot: E3 does nothing")
off["d_mid1c"] = false
_norns.midi.add(2, "Midronome 1", "d_mid1c")
eq(row_at(1).right, "on", "back on")
-- K3 still chooses the device of the slot (select mode), E2 still moves
m.key(3, 1)
eq(m.mode, "select", "K3 opens the choice of the device of the slot")
m.key(2, 1)
eq(m.mode, "list", "K2 goes back")
local before = #set_calls
m.key(3, 1); T = T + 1; m.enc(3, 1); m.key(2, 1)
eq(#set_calls, before, "E3 in the choice of a device does not switch")

-- A2 (P2s): the file says a port is off, the device of the slot has not been replaced yet (the scan takes up to 2 s): the word and the poll already follow the file
do
  local redraws = 0
  _menu.redraw = function() redraws = redraws + 1; m.redraw() end
  m.init(); m.key(3, 1)
  m.pos = 1
  redraws = 0
  file_off["Arturia BeatStep Pro"] = true
  timer.event()
  eq(redraws, 1, "the file changed: the open list redraws within the poll, before the device is replaced")
  eq(row_at(1).right, "off", "and the word says off")
  file_off["Arturia BeatStep Pro"] = nil
  timer.event()
  eq(redraws, 2, "the file back: it redraws again")
  eq(row_at(1).right, "on", "and says on")
end

-- A2: a port is switched in ANOTHER program (the file): the monitor takes the port out and puts it back, the open page redraws by itself within the poll, nobody touches it
do
  local redraws = 0
  _menu.redraw = function() redraws = redraws + 1 end
  m.init(); m.key(3, 1)          -- the page is opened again: the poll starts
  m.pos = 3
  check(timer.event ~= nil and timer.started, "the page starts its poll")
  _menu.redraw = function() redraws = redraws + 1; m.redraw() end
  redraws = 0
  timer.event()
  eq(redraws, 0, "nothing changed: no redraw")
  _norns.midi.remove(4)
  off["d_mid3b"] = true
  _norns.midi.add(4, "Midronome 3", "d_mid3b")
  timer.event()
  eq(redraws, 1, "another program switched a port: the page redraws by itself")
  m.pos = 4
  eq(row_at(1).right, "off", "and now says off")
  timer.event()
  eq(redraws, 1 + 0, "nothing more changed: no more redraws")
end

-- MIDI PORTS step 1: a port that is on but did not open has no device: the row says why, in the words of the MIDI layer (held / fail n), and E3 switches it off by its name
do
  local statusline = "backend=WinMM\nnote=loopMIDI: held by another program (its output) (WinMM code 4)\nnote=loop 02: output did not open (WinMM code 2)\n"
  _norns.midi_status = function() return statusline end
  local labels = {}
  _norns.midi_set_off_label = function(label, off) labels[#labels + 1] = label .. ":" .. tostring(off); return true end
  midi.vports[5].name = "loopMIDI"; midi.vports[5].device = nil
  midi.vports[6].name = "loop 02"; midi.vports[6].device = nil
  m.pos = 5
  eq(row_at(1).right, "held", "a port that is held by another program: the row says held")
  eq(row_at(2).right, "fail 2", "a port that did not open: the row says fail and the code WinMM answered")
  local nn = #labels
  T = T + 1; m.enc(3, 1)
  eq(labels[nn + 1], "loopMIDI:true", "E3 on a row without a device switches it off by its name")
  midi.vports[5].name = "none"; midi.vports[6].name = "none"
  _norns.midi_status = nil
end

-- MIDI PANIC (the plug-in's norns only: _norns.midi_panic exists there): a row PANIC above slot 1. E2 up from slot 1 reaches it, K3 and E3 fire it, no confirmation; without the function the row is not there
do
  local fired, calls0 = 0, #set_calls
  _norns.midi_panic = function() fired = fired + 1 end
  m.mode = "list"; m.section = "midi"; m.len = 16; m.pos = 1
  m.redraw()
  check(rows[10] and rows[10].right == "E2 UP: PANIC", "the title line says where the panic row is: " .. tostring(rows[10] and rows[10].right))
  T = T + 1; m.enc(2, -1)
  eq(m.pos, 0, "E2 up from slot 1 reaches the PANIC row")
  eq(row_at(1).left, "PANIC", "the first row says PANIC")
  eq(row_at(2).left, "1. Arturia BeatStep Pro", "slot 1 is below it")
  eq(row_at(1).right, "K3", "and what presses it")
  T = T + 1; m.key(3, 1)
  eq(fired, 1, "K3 on the PANIC row fires the panic")
  eq(row_at(1).right, "SENT", "the row says SENT for a moment")
  T = T + 5; eq(row_at(1).right, "K3", "and then K3 again")
  T = T + 1; m.enc(3, 1)
  eq(fired, 2, "E3 on the PANIC row fires it too")
  T = T + 0.1; m.enc(3, 1)
  eq(fired, 2, "one turn of the knob fires it once")
  eq(#set_calls, calls0, "no port was switched by it")
  T = T + 1; m.enc(2, 1)
  eq(m.pos, 1, "E2 down goes to slot 1 again")
  eq(row_at(1).left, "1. Arturia BeatStep Pro", "slot 1 as before")
  m.key(3, 1)
  eq(m.mode, "select", "K3 on slot 1 still opens its choice (not the panic)")
  eq(fired, 2, "and fires nothing")
  m.key(2, 1)
  -- without the function (the standalone, Linux, macOS): E2 stops at slot 1 and the title has no hint
  _norns.midi_panic = nil
  m.mode = "list"; m.pos = 1
  T = T + 1; m.enc(2, -1)
  eq(m.pos, 1, "without the function there is no row above slot 1")
  m.redraw()
  check(not (rows[10] and rows[10].right == "E2 UP: PANIC"), "and no hint in the title")
end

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
