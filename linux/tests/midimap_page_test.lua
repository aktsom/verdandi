-- SYSTEM > CONTROLS (lua/core/menu/midimap.lua, P2j): the CONTROLS list, the MIDI MAP folder, the UI BUTTONS list, the help line, RESET PUSH 2 / DELETE PRESET, preset settings, the learn cancel.
--   NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_page_test.lua   (the Mac keeps the old page: midimap_legacy_page_test.lua)
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
-- (the old sensitivity scale's speeds: this file is about the page and the walk, not about how fast a knob is; midimap_sens_test.lua has the new scale)
require('core/midimap_value')
for k = 1, 9 do package.loaded['core/midimap_value'].SENS_SPEED[k] = 2 ^ ((k - 5) / 2) end
local tmp = os.tmpname()
os.remove(tmp)
os.execute("mkdir -p " .. tmp)
local real_open, real_remove, real_rename, real_execute = io.open, os.remove, os.rename, os.execute
local function map(p) return (p:gsub("^/home/we", tmp)) end
io.open = function(p, m) return real_open(map(p), m) end
os.remove = function(p) return real_remove(map(p)) end
os.rename = function(a, b) return real_rename(map(a), map(b)) end
os.execute = function(cmd) return real_execute((cmd:gsub("/home/we", tmp))) end
local real_print = print
print = function() end

local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end

-- the screen: what the last redraw drew
local frame, shown = {}, {}
local updates = 0
screen = setmetatable({}, {__index = function() return function() end end})
screen.clear = function() frame = {} end
screen.level = function(l) frame[#frame + 1] = "V" .. tostring(l) end
screen.text = function(s) frame[#frame + 1] = "L:" .. tostring(s) end
screen.text_right = function(s) frame[#frame + 1] = "R:" .. tostring(s) end
screen.text_center = function(s) frame[#frame + 1] = "C:" .. tostring(s) end
screen.text_extents = function(s) return #tostring(s) * 4 end
screen.update = function() shown = frame; updates = updates + 1 end
local function drawn(s) for _, t in ipairs(shown) do if t:match("^[LRC]:") and t:find(s, 1, true) then return true end end return false end
local function texts() local r = {} for _, t in ipairs(shown) do if t:match("^[LRC]:") then r[#r + 1] = t:sub(3) end end return r end

util = {scandir = function(dir) local out = {} local p = io.popen("ls -p '" .. map(dir) .. "' 2>/dev/null") for l in p:lines() do out[#out + 1] = l end p:close() return out end,
  clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end, time = function() return 0 end}
package.loaded.util = util
local T = 100
local sent = {}
_norns = {midi = {}, show_control = function() end, key = function() end, enc = function() end,
  toast = function(t) sent[#sent + 1] = "toast:" .. t end, arc_turn = function(n, t) sent[#sent + 1] = "arc:" .. n .. ":" .. t; return true end, midimap_arm = function(m) sent[#sent + 1] = "arm:" .. m end, midimap_show = function(s, n) sent[#sent + 1] = "ring:" .. s .. ":" .. n end}
local set_pages = {}
local redraws = 0
local page
_menu = {mode = true, page = "MIDIMAP", set_page = function(p) set_pages[#set_pages + 1] = p end, redraw = function() redraws = redraws + 1; page.redraw() end,
  rebuild_params = function() end, keycode = function() end, keychar = function() end, set_mode = function() end}
params = {lookup = {}, lookup_param = function(self, id) return {name = id} end}
tab = require 'tabutil'
pmap = require 'core/pmap'
norns = {pmap = pmap, state = {shortname = "s"}, none = function() end, menu_midi_event = function() end,
  menu = {status = function() return true end, get_key = function() return "k" end, get_enc = function() return "e" end, get_redraw = function() return "r" end, get_refresh = function() return "f" end, set = function() end, init = function() end}}
midi = require 'core/midi'
-- a text entry that only records what it was asked
local entry
package.loaded.textentry = {enter = function(cb, default, heading, hint, opts) entry = {cb = cb, default = default, heading = heading, hint = hint, opts = opts} end}
local S = require 'core/midimap_settings'
local real_push2_device = S.push2_device
S.push2_device = function() return nil end -- P2g: this test is about the page; the device the PUSH 2 preset points at is tested in midimap_push2_p2g_test.lua
S.log = function() end
local mm = require 'core/midimap'
norns.midimap = mm
mm.clock = function() return T end
_norns.midimap_pick = function(kind, n) mm.pick(kind .. n) end

local function add(id, name) _norns.midi.add(id, name, "p" .. id) end
add(1, "virtual"); add(2, "mio"); add(3, "iii grid")

page = dofile("lua/core/menu/midimap.lua")
local function fresh()
  os.execute("rm -rf '" .. tmp .. "'/midimap.conf '" .. tmp .. "'/midimap-presets")
  S.load(); mm.load(); sent = {}; set_pages = {}; entry = nil
  page.init()
  page.redraw()
end
local function press(n, z) local before = redraws; page.key(n, z or 1); check(redraws > before, "key " .. n .. " ended with a redraw") end
local function turn(n, d) local before = redraws; page.enc(n, d); check(redraws > before, "enc " .. n .. " ended with a redraw") end
local function helpline()
  local last
  for _, t in ipairs(shown) do if t:match("^[LRC]:") then last = t:sub(3) end end
  return last
end
local function find_row(list, name) for i, r in ipairs(list) do if r == name then return i end end end

-- ---- the CONTROLS list
fresh()
eq(page.mode, "controls", "the page opens on the CONTROLS list")
eq(texts()[1], "CONTROLS", "the title")
eq(table.concat(page.crows(), ","), "MIDI MAP,ARC KEYS,ARC KEYS ACCEL,ARC DRAG,ARC ENC TRAIL LENGTH,ON CLASH", "the six rows, in the owner's order")
check(drawn("MIDI MAP") and drawn("ARC KEYS"), "the first rows are drawn")
eq(helpline(), "ASSIGN MIDI TO CONTROLS", "the help line follows the row (MIDI MAP)")
turn(2, 1); eq(helpline(), "COMPUTER KEYS ACT AS ARC", "ARC KEYS help")
turn(2, 1); eq(helpline(), "KEYS SPEED UP WHEN HELD", "ARC KEYS ACCEL help")
turn(2, 1); eq(helpline(), "MOUSE DRAG DIRECTION", "ARC DRAG help")
turn(2, 1); eq(helpline(), "FLICK KEEPS ARC TURNING", "ARC ENC TRAIL LENGTH help")
turn(2, 1); eq(helpline(), "IF A CC IS MAPPED TWICE", "ON CLASH help")
turn(2, 9); eq(page.cpos, 6, "E2 stops at the bottom"); turn(2, -9); eq(page.cpos, 1, "and at the top")
-- the settings
page.cpos = 2; eq(S.state.arc_keys, true, "ARC KEYS on"); press(3); eq(S.state.arc_keys, false, "K3 toggles ARC KEYS")
turn(3, 1); eq(S.state.arc_keys, true, "E3 up turns it on")
page.cpos = 3; eq(S.state.arc_keys_accel, false, "ARC KEYS ACCEL is off at first"); press(3); eq(S.state.arc_keys_accel, true, "K3 turns ACCEL on"); check(drawn("ON"), "shown")
turn(3, -1); eq(S.state.arc_keys_accel, false, "E3 down turns it off")
page.cpos = 4; eq(S.state.arc_drag, "updown", "ARC DRAG"); press(3); eq(S.state.arc_drag, "circle", "K3 toggles it")
page.cpos = 5; local t0 = S.state.arc_trail; turn(3, 1); eq(S.state.arc_trail, math.min(64, t0 + 1), "E3 steps the trail length")
page.cpos = 6; eq(S.state.on_clash, "params", "ON CLASH"); press(3); eq(S.state.on_clash, "both", "K3 toggles it")
press(2); eq(set_pages[#set_pages], "SYSTEM", "K2 on the list goes back to SYSTEM")

-- ---- the MIDI MAP folder
fresh()
page.cpos = 1; press(3); eq(page.mode, "rows", "K3 on MIDI MAP opens the folder")
local want = "PRESET,DEVICE,CHANNEL,LEARN,E1,E2,E3,K1,K2,K3,A1,A2,A3,A4,ARC KEY,UI BUTTONS,SAVE AS" .. (S.push2_own_allowed and ",SAVE AS PUSH 2" or "") .. ",DELETE PRESET,MIDI MONITOR"
eq(table.concat(page.rows(), ","), want, "the folder rows, in the owner's order (no ASSIGN ALL, no ON CLASH, no MIDI ACTIONS)")
eq(page.rows()[#page.rows()], "MIDI MONITOR", "MIDI MONITOR is last")
eq(texts()[1], "MIDI MAP", "the folder title")
eq(helpline(), "PICK A SAVED MAPPING", "PRESET help")
local seen = {}
for i, r in ipairs(page.rows()) do
  page.pos = i; clamp = nil; page.redraw()
  local h = helpline()
  seen[r] = h
  check(h ~= nil and #h <= 24 and h == h:upper(), "help for " .. r .. " is one line of at most 24 upper case characters: " .. tostring(h))
end
eq(seen["LEARN"], "CLICK CONTROL, MOVE MIDI", "LEARN help"); eq(seen["UI BUTTONS"], "MIDI KEYS FOR UI BUTTONS", "UI BUTTONS help"); eq(seen["MIDI MONITOR"], "SHOWS LAST MIDI PRESS", "MIDI MONITOR help")
eq(seen["DELETE PRESET"], "REMOVE IT, LOAD PUSH 2", "DELETE PRESET help (the row name is DELETE PRESET when the preset is not PUSH 2)")
press(2); eq(page.mode, "controls", "K2 in the folder goes back to the CONTROLS list")

-- ---- RESET PUSH 2 and DELETE PRESET
fresh()
S.select_preset("PUSH 2"); mm.changed()
check(find_row(page.rows(), "RESET PUSH 2") and not find_row(page.rows(), "DELETE PRESET"), "on PUSH 2 the row is RESET PUSH 2")
page.mode = "rows"; page.pos = find_row(page.rows(), "RESET PUSH 2"); page.redraw(); eq(helpline(), "BACK TO SHIPPED MAPPING", "RESET PUSH 2 help")
S.set("e1", "num", 99); mm.changed()
if S.push2_own_allowed then
  S.save_preset("PUSH 2")
  page.pos = find_row(page.rows(), "RESET PUSH 2"); press(3); eq(page.mode, "confirm", "K3 asks once")
  press(3); eq(S.state.preset, "PUSH 2", "after the reset PUSH 2 is the preset"); eq(S.state.ctl.e1.num, 15, "the shipped E1 is back (CC 15), not the owner's 99")
  check(S.preset_by_name("PUSH 2").builtin, "and the preset is the built-in one")
end
-- another preset: DELETE PRESET
S.save_preset("My Push"); mm.changed()
check(find_row(page.rows(), "DELETE PRESET") and not find_row(page.rows(), "RESET PUSH 2"), "on another preset the row is DELETE PRESET")
page.mode = "rows"; page.pos = find_row(page.rows(), "DELETE PRESET"); press(3); eq(page.mode, "confirm", "K3 asks once"); check(drawn("My Push") or drawn("MY PUSH"), "naming the preset"); press(2); eq(page.mode, "rows", "K2 says no"); check(S.preset_by_name("My Push") ~= nil, "nothing deleted")
press(3); press(3); check(S.preset_by_name("My Push") == nil, "K3 then K3 deletes it"); eq(S.state.preset, "PUSH 2", "and PUSH 2 is loaded at once")
check(find_row(page.rows(), "RESET PUSH 2") ~= nil, "and the row is RESET PUSH 2 again")

-- ---- SAVE AS stores the five settings, an older preset keeps the current values
fresh()
S.select_preset("PUSH 2")
S.set_clash("both"); S.set_arc_keys(false); S.set_arc_keys_accel(true); S.set_arc_drag("circle"); S.set_arc_trail(10)
page.mode = "rows"; page.pos = find_row(page.rows(), "SAVE AS"); press(3); check(entry ~= nil, "K3 on SAVE AS opens the name entry"); entry.cb("Five")
S.set_clash("params"); S.set_arc_keys(true); S.set_arc_keys_accel(false); S.set_arc_drag("updown"); S.set_arc_trail(42)
S.select_preset("Five")
eq(S.state.on_clash, "both", "the preset brings ON CLASH back"); eq(S.state.arc_keys, false, "ARC KEYS"); eq(S.state.arc_keys_accel, true, "ARC KEYS ACCEL"); eq(S.state.arc_drag, "circle", "ARC DRAG"); eq(S.state.arc_trail, 10, "ARC ENC TRAIL LENGTH")
-- an older preset file without the lines
local f = io.open("/home/we/midimap-presets/old.midimap", "w"); f:write("verdandi-midimap-preset=1\nname=Old\ne1.type=cc\ne1.num=20\ne1.mode=rel2c\n"); f:close(); S.reload_presets()
S.set_clash("both"); S.set_arc_drag("circle")
S.select_preset("Old"); eq(S.state.ctl.e1.num, 20, "an older preset loads"); eq(S.state.on_clash, "both", "and keeps the current ON CLASH"); eq(S.state.arc_drag, "circle", "and the current ARC DRAG")

-- ---- UI BUTTONS
fresh()
page.mode = "rows"; page.pos = find_row(page.rows(), "UI BUTTONS"); press(3); eq(page.mode, "actions", "K3 opens the UI BUTTONS list")
eq(table.concat(page.arows(), ","), "MIX,TAPE,HOME,PARAMS,GRID,ARC,PIN,MUTE,DETACH,INPUT,MAIDEN,MANUAL,FULLSCREEN,SCREENSHOT", "the 14 buttons in the owner's order, no ASSIGN ALL")
eq(texts()[1], "UI BUTTONS", "the title")
eq(helpline(), "MIDI KEY FOR MIX BUTTON", "MIX help")
for i, r in ipairs(page.arows()) do page.apos = i; page.redraw(); local h = helpline(); check(h ~= nil and #h <= 24 and h == h:upper() and h:find("^MIDI KEY FOR " .. r), "help for " .. r .. ": " .. tostring(h)) end
eq(page.help_button("SCREENSHOT"), "MIDI KEY FOR SCREENSHOT", "a long name loses BUTTON")
press(2); eq(page.mode, "rows", "K2 goes back to the folder")
eq(S.state.actions_on, true, "UI buttons are always on (no switch row)")

mm.install() -- the real handler of the window's clicks (the header put a simple one)
-- ---- LEARN: the way to cancel is on screen, K2 maps, Esc and a screen click cancel
fresh()
page.mode = "rows"; page.pos = find_row(page.rows(), "LEARN"); press(3)
eq(mm.learn.state, "pick", "K3 on LEARN starts a pick"); check(drawn("ESC/CLICK SCREEN: CANCEL") or drawn("CANCEL"), "the screen says how to cancel")
_norns.midimap_pick("c", 0); eq(mm.learn.state, "idle", "a click on the norns screen cancels a pick")
press(3); mm.pick("e1"); eq(mm.learn.state, "listen", "listen"); check(drawn("CANCEL"), "the countdown also shows the way out")
_norns.midimap_pick("c", 0); eq(mm.learn.state, "idle", "a click on the norns screen cancels a listen too")
press(3); mm.pick("k2"); _norns.midimap_pick("x", 0); eq(mm.learn.state, "listen", "a click on nothing does not end a listen (as before)")
mm.cancel()
-- the countdown stays as the fallback
press(3); mm.pick("e1"); T = T + 20; mm.tick(); eq(mm.learn.state, "idle", "the countdown still ends it")

-- ---- P2k: in the plug-in the system's MIDI ports are in the DEVICE list (CLOSED) and the ports a mapping names are the ones the companion opens
do
  local real_in_plugin = S.in_plugin
  S.in_plugin = function() return true end
  local allowed = {}
  _norns.host_midi_ports = function() return "Ableton Push 2 1\nAbleton Push 2 2\nMinilab\nmio" end -- (mio is open already: add(2, "mio") above)
  _norns.host_midi_allow = function(t) allowed[#allowed + 1] = t end
  fresh()
  S.host_allowed = nil
  mm.load()
  eq(allowed[#allowed], "*", "at load: the settings say ANY, so every port is opened (P2l, as in the standalone)")
  page.mode = "rows"; page.pos = find_row(page.rows(), "DEVICE")
  local labels = {}
  for _, c in ipairs(page.device_choices(true)) do labels[#labels + 1] = c.label end
  local txt = table.concat(labels, "|")
  check(txt:find("-ABLETON PUSH 2 2", 1, true) and txt:find("-MINILAB", 1, true), "P2m: the closed ports are listed with a mark before the name (the whole name stays readable): " .. txt)
  check(not txt:find("(CLOSED)", 1, true) and not txt:find("-MIO", 1, true) and txt:find("MIO", 1, true), "P2m: no long tag, an open port has the plain name and is not listed twice")
  eq(labels[1], "ANY", "P2l: the first choice is ANY, as in the standalone (no ANY OPEN)"); check(not txt:find("ANY OPEN", 1, true), "no ANY OPEN anywhere")
  -- P2r: a port of a device that is switched off (SYSTEM > DEVICES > MIDI) keeps its row, its text and its value, and says (OFF); nothing is tagged on Linux and the Mac (no _norns.midi_port_off)
  do
    local function labs_now() local l, v = {}, {} for _, c in ipairs(page.device_choices(true)) do l[#l + 1] = c.label; v[#v + 1] = c.value end return table.concat(l, "|"), table.concat(v, "|") end
    local plain_l, plain_v = labs_now()
    check(not plain_l:find("(OFF)", 1, true), "P2r: no (OFF) when the build has no switch")
    _norns.midi_port_off = function(n) return n == "Minilab" or n == "mio" end
    local off_l, off_v = labs_now()
    check(off_l:find("-MINILAB (OFF)", 1, true), "P2r: a closed port of a device that is off says (OFF): " .. off_l)
    check(off_l:find("MIO (OFF)", 1, true) and not off_l:find("-MIO", 1, true), "P2r: an open one too")
    check(not off_l:find("PUSH 2 2 (OFF)", 1, true) and not off_l:find("ANY (OFF)", 1, true), "P2r: a device that is on is not tagged")
    eq(off_v, plain_v, "P2r: the values (what is saved) are the same, only the label says it")
    -- P2v: "Verdandi host" has a switch for what scripts SEND; what the host sends in is not switched, so the row is never tagged (OFF)
    do
      add(40, "Verdandi host")
      _norns.midi_port_off = function(n) return n == "Verdandi host" or n == "Minilab" end
      local hl = labs_now()
      check(hl:find("VERDANDI HOST", 1, true) and not hl:find("VERDANDI HOST (OFF)", 1, true) and hl:find("-MINILAB (OFF)", 1, true), "P2v: the host device is not tagged (OFF) while another switched-off port is: " .. hl)
      _norns.midi.remove(40)
      _norns.midi_port_off = function(n) return n == "Minilab" or n == "mio" end
    end
    S.in_plugin = function() return false end
    local solo = labs_now()
    check(solo:find("MIO (ALL PORTS) (OFF)", 1, true) or solo:find("MIO (OFF)", 1, true), "P2r: the standalone's row says it too: " .. solo)
    S.in_plugin = function() return true end
    -- P2s (A2): another program switches a port: the open page draws itself again from its own timer, nobody touches it
    do
      local tm = {started = false, stopped = 0, start = function(self) self.started = true end, stop = function(self) self.stopped = self.stopped + 1; self.started = false end}
      _menu.timer = tm
      local portoff = {}
      _norns.midi_port_off = function(n) return portoff[n] == true end
      page.init()
      check(tm.started and tm.event ~= nil and tm.time == 1, "P2s: the page starts a timer of one second")
      local r0 = redraws
      tm.event()
      eq(redraws, r0, "P2s: nothing changed: no redraw")
      portoff["Minilab"] = true
      tm.event()
      eq(redraws, r0 + 1, "P2s: a port switched off elsewhere: the page redraws by itself")
      tm.event()
      eq(redraws, r0 + 1, "P2s: and only once")
      portoff["Minilab"] = nil
      tm.event()
      eq(redraws, r0 + 2, "P2s: switched on again: it redraws again")
      page.deinit()
      eq(tm.stopped, 1, "P2s: leaving the page stops the timer")
      _menu.timer = nil
    end
    _norns.midi_port_off = nil
  end
  S.set_global("dev", "Ableton Push 2 2")
  eq(allowed[#allowed], "Ableton Push 2 2", "choosing a port names it to the companion")
  S.set("e1", "dev", "=Minilab"); S.set("k1", "dev", "Verdandi host"); S.set("k2", "dev", "*")
  eq(allowed[#allowed], "*\nAbleton Push 2 2\nMinilab", "a control's port too ('=' off), the host device names none, * (any device) opens every port")
  local n = #allowed
  S.set("e2", "ch", 3)
  eq(#allowed, n, "a change that names no other port does not call the companion again")
  S.set_global("dev", "Verdandi host"); S.set("e1", "dev", "ANY"); S.set("k2", "dev", "ANY")
  eq(allowed[#allowed], "", "no port named again: the companion closes them")
  S.set_global("dev", "ANY")
  eq(allowed[#allowed], "*", "P2l: ANY on the top row opens every port (as in the standalone)")
  -- P2m: a port saved with the instance that is not among the system's ports: the NAME IS KEPT, the mapping listens to Verdandi host meanwhile, a short note (24 characters) shows, and it goes when the port is back
  S.set_global("dev", "Ableton Push 2 2"); S.set("e1", "dev", "Gone Box"); S.set("k1", "dev", "Minilab"); S.set("k2", "dev", "ANY")
  S.ports_refresh()
  eq(S.port_note(), "PORT MISSING: USING HOST", "a port that is not there: the short note"); check(#S.port_note() <= 24, "the note fits 24 characters")
  eq(S.state.ctl.e1.dev, "Gone Box", "the saved name is kept")
  eq(S.eff_dev("Gone Box"), "Verdandi host", "meanwhile the mapping listens to the host")
  eq(S.eff_dev("Minilab"), "Minilab", "a port that is there is used as it is")
  eq(S.eff_dev("ANY"), "Ableton Push 2 2", "the top row's port is there")
  local labs = {}
  page.mode = "detail"; page.ctl = "e1"
  for _, c in ipairs(page.device_choices(false)) do labs[#labs + 1] = c.label end
  check(table.concat(labs, "|"):find("?GONE BOX", 1, true) and not table.concat(labs, "|"):find("(ABSENT)", 1, true), "the missing port is marked with a ? before its name")
  page.mode = "rows"
  _norns.host_midi_ports = function() return "Ableton Push 2 1\nAbleton Push 2 2\nMinilab\nmio\nGone Box" end
  S.ports_refresh()
  eq(S.port_note(), nil, "the port is back: the note is gone"); eq(S.eff_dev("Gone Box"), "Gone Box", "and the port is used again")
  _norns.host_midi_ports = function() return "Ableton Push 2 1\nAbleton Push 2 2\nMinilab\nmio" end
  S.ports_refresh()
  S.set_global("dev", "ANY"); S.set("e1", "dev", "ANY"); S.set("k1", "dev", "ANY")
  eq(S.port_note(), nil, "ANY, * and Verdandi host are never missing")
  -- P2m: a new instance starts on the Push's second port when it is there
  S.ports_refresh()
  S.push_pending, S.push_polls = true, 0
  S.set_global("dev", "Verdandi host")
  eq(S.push_adopt(), true, "a new instance takes the Push's port"); eq(S.state.global.dev, "Ableton Push 2 2", "the second port (the user port with the host open)"); eq(S.state.ctl.ak.dev, "Ableton Push 2 2", "the ARC KEY too"); eq(S.state.actions.grid.dev, "Ableton Push 2 2", "and the grid action")
  -- fix round 4: the MIDI page's output rows are devices of norns' list too ("Ableton Push 2 1" open for its output only). A new instance must not take such a row for its Push port, and push_verify must not swap to it
  do
    local midi_mod = require 'core/midi'
    local saved = midi_mod.devices
    midi_mod.devices = {[1] = {name = "Ableton Push 2 1"}, [2] = {name = "Ableton Push 2 2"}}
    local outrows = {["Ableton Push 2 1"] = true}
    _norns.midi_port_out_only = function(n) return outrows[n] == true end
    S.set_global("dev", "Verdandi host"); S.push_pending, S.push_polls = true, 0
    local first = S.plugin_push_port()
    eq(first, "Ableton Push 2 2", "the open Push port that has an input, not the output row of port 1")
    midi_mod.devices = {[1] = {name = "Ableton Push 2 1"}}   -- only the output row is there (pairs order cannot matter)
    eq(S.plugin_push_port(), "Ableton Push 2 2", "an output row is never taken for the Push's port: the highest numbered system port is")
    -- push_verify: the chosen port is not open, the only other one is an output row: no swap
    S.set_global("dev", "Ableton Push 2 2"); S.push_check = {name = "Ableton Push 2 2", t = os.time() - 20}
    S.push_verify()
    eq(S.state.global.dev, "Ableton Push 2 2", "push_verify does not swap to an output row (it used to: DEVICE became 'Ableton Push 2 1')")
    outrows = {}
    S.set_global("dev", "Ableton Push 2 2"); S.push_check = {name = "Ableton Push 2 2", t = os.time() - 20}
    S.push_verify()
    eq(S.state.global.dev, "Ableton Push 2 1", "a real open Push port with an input is still taken (the numbering the other way round)")
    midi_mod.devices = saved
    _norns.midi_port_out_only = nil
  end
  -- fix round 5: the built-in PUSH 2 preset chosen by hand goes to the direct user port when the system has one, else to Verdandi host
  S.in_plugin = function() return true end
  S.push2_device = real_push2_device
  local midi_keep = require("core/midi").devices
  require("core/midi").devices = {}
  S.ports_refresh()
  S.set_global("dev", "ANY")
  S.select_preset("PUSH 2")
  eq(S.state.global.dev, "Ableton Push 2 2", "PUSH 2 by hand: the top DEVICE row is the Push's user port"); eq(S.state.ctl.ak.dev, "Ableton Push 2 2", "ARC KEY too"); eq(S.state.actions.grid.dev, "Ableton Push 2 2", "the grid action too")
  _norns.host_midi_ports = function() return "Minilab" end
  S.ports_refresh()
  S.select_preset("PUSH 2")
  eq(S.state.global.dev, "Verdandi host", "PUSH 2 by hand with no Push: Verdandi host")
  require("core/midi").devices = midi_keep
  S.push2_device = function() return nil end
  S.ports_refresh()
  S.set_global("dev", "Verdandi host"); S.push_pending, S.push_polls = true, 0
  eq(S.push_adopt(), false, "no Push: it stays on Verdandi host")
  S.port_poll(); S.port_poll(); S.port_poll()
  eq(S.port_note(), "PORT MISSING: USING HOST", "and says so after a few seconds")
  _norns.host_midi_ports = function() return "Minilab\nAbleton Push 2 1\nAbleton Push 2 2" end
  S.ports_refresh(); S.port_poll()
  eq(S.state.global.dev, "Ableton Push 2 2", "the Push comes: it is taken"); eq(S.port_note(), nil, "the note is gone")
  S.set_global("dev", "Verdandi host"); S.push_pending = true; S.set_global("dev", "mio"); S.port_poll()
  eq(S.push_pending, false, "a DEVICE chosen by hand ends the wait")
  S.in_plugin = function() return false end
  _norns.host_midi_allow = function() error("the standalone never calls this") end
  S.host_allowed = nil
  S.set_global("dev", "mio")
  eq(S.state.global.dev, "mio", "the standalone: nothing is called")
  S.in_plugin = real_in_plugin
  _norns.host_midi_ports, _norns.host_midi_allow = nil, nil
end

-- ---- the right order of the system list
local getenv = os.getenv
os.getenv = function(k) if k == "NORNS_PLATFORM" then return "linux" end return getenv(k) end
local sm = dofile("lua/core/menu/system.lua"); os.getenv = getenv
check(table.concat(sm.list, "|"):find("CONTROLS >", 1, true) and not table.concat(sm.list, "|"):find("MIDI MAP", 1, true), "SYSTEM lists CONTROLS, not MIDI MAP")

if fails > 0 then real_print("midimap page: " .. fails .. " FAILED") os.exit(1) end
real_print("midimap page: all passed")
