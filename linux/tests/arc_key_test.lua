-- M62 (docs/port/phase-m62.md): ARC KEY: a MIDI button (a CC above 0 or a note on) is the arc's round button, key 1. the row, its learn, its device and channel, HOLD and LATCH, saving and loading.
--   NORNS_PLATFORM=linux lua5.3 linux/tests/arc_key_test.lua
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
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
local printed = {}
print = function(...) local a = ... printed[#printed + 1] = tostring(a) end

local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end
local function logged(part) for _, l in ipairs(printed) do if l:find(part, 1, true) then return true end end return false end

tab = require 'tabutil'
util = {scandir = function(dir) local out = {} local p = io.popen("ls -p '" .. map(dir) .. "' 2>/dev/null") for l in p:lines() do out[#out + 1] = l end p:close() return out end,
  clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end, time = function() return 0 end}
package.loaded.util = util

-- the world: what the layer sends out, and the pieces of norns it listens to
local out = {}
local function reset_out() out = {} end
local T = 100 -- the clock
_norns = {midi = {},
  show_control = function(kind, n, v) out[#out + 1] = "show:" .. kind .. ":" .. n .. ":" .. v end,
  key = function(n, z) out[#out + 1] = "key:" .. n .. ":" .. z end,
  enc = function(n, d) out[#out + 1] = "enc:" .. n .. ":" .. d end,
  toast = function(t) out[#out + 1] = "toast:" .. t end,
  midimap_arm = function(m) out[#out + 1] = "arm:" .. m end,
  midimap_show = function(s, n) out[#out + 1] = "ring:" .. s .. ":" .. n end,
  arc_drag_config = function(m) _G.DRAG_SENT = (_G.DRAG_SENT or "") .. "drag:" .. m .. " " end,
  arc_turn = function(n, ticks) out[#out + 1] = "arc:" .. n .. ":" .. ticks; return _G.ARC_OPEN ~= false end}
local function acts() local r = {} for _, o in ipairs(out) do if o:match("^key:") or o:match("^enc:") then r[#r + 1] = o end end return table.concat(r, " ") end
params = {lookup = {}, lookup_param = function(self, id) return {name = "Param " .. tostring(id)} end}
_menu = {rebuild_params = function() end, page = "MIDIMAP", mode = true, redraw = function() end}
pmap = require 'core/pmap'
local pmap_calls = {}
norns = {pmap = pmap, state = {shortname = "testscript"}, none = function() end,
  menu_midi_event = function(data, dev) pmap_calls[#pmap_calls + 1] = {data[1], data[2], data[3], dev} end}
midi = require 'core/midi'
local V = require 'core/midimap_value'
-- these tests are about what the layer does with messages (filters, clashes, learn, held keys): they were written with the speeds of the OLD sensitivity scale (sens 5 = one step per unit); the new scale's own numbers are in midimap_sens_test.lua
for k = 1, 9 do V.SENS_SPEED[k] = 2 ^ ((k - 5) / 2) end
local S = require 'core/midimap_settings'
S.log = function() end
local mm = require 'core/midimap'
norns.midimap = mm
mm.clock = function() return T end
mm.load()

local function add(id, name) _norns.midi.add(id, name, "ptr" .. id) end
add(1, "virtual"); add(2, "mio"); add(3, "iii grid"); add(4, "Verdandi keys"); add(5, "Push 2")
local function send(id, bytes) _norns.midi.event(id, bytes) end
local function cc(id, ch, num, val) send(id, {0xB0 + ch - 1, num, val}) end
local function note_on(id, ch, n, vel) send(id, {0x90 + ch - 1, n, vel}) end
local function note_off(id, ch, n) send(id, {0x80 + ch - 1, n, 0}) end
local config, touches = {}, {}
_norns.arc_trail_config = function(s, tau) config[#config + 1] = "trail:" .. s .. "/" .. tostring(tau) end
_norns.arc_keys_config = function(s) config[#config + 1] = "accel:" .. s end
_norns.arc_drag_config = function(s) config[#config + 1] = "drag:" .. s end
_norns.arc_touch = function(n, d) touches[#touches + 1] = n .. ":" .. d; out[#out + 1] = "touch:" .. n .. ":" .. d; return true end
local function took() local r = table.concat(touches, " "); touches = {}; return r end
local function sent() local r = table.concat(config, " "); config = {}; return r end
local function setup(fn)
  S.load(); S.select_preset("NONE"); S.set_clash("params")
  for _, a in ipairs(S.ARC_IDS) do S.clear(a) end
  S.set_arc_keys(true); S.set_arc_keys_accel(false)
  if fn then fn() end
  mm.load(); reset_out(); T = T + 100; touches = {}; config = {}
end


local keys = {}
_G.ARC_OPEN = true
_norns.arc_key = function(op) keys[#keys + 1] = op; return _G.ARC_OPEN end
local function got() local r = table.concat(keys, " "); keys = {}; return r end
local function fresh()
  S.load(); S.select_preset("NONE"); S.set_clash("params")
  for _, a in ipairs(S.ARC_IDS) do S.clear(a) end
  S.clear("ak")
  mm.load(); reset_out(); keys = {}; T = T + 100
end
local function map_ak(type_, num, mode, dev, ch)
  S.assign("ak", type_, num, dev or "ANY"); if mode then S.set("ak", "mode", mode) end
  if ch then S.set("ak", "ch", ch) end
  mm.changed(); keys = {}
end

-- ---- the row: defaults, fields, saving
fresh()
local c = S.state.ctl.ak
eq(c.type, "none", "ARC KEY starts empty"); eq(c.dev, "ANY", "any device"); eq(c.ch, 0, "any channel"); eq(c.mode, "hold", "HOLD by default"); eq(c.threshold, 0, "a CC above 0 is down")
check(S.set("ak", "mode", "latch"), "mode latch"); eq(S.state.ctl.ak.mode, "latch", "set")
check(not S.set("ak", "mode", "toggle"), "an unknown mode is refused"); check(not S.set("ak", "mode", "rel2c"), "an encoder mode is refused"); eq(S.state.ctl.ak.mode, "latch", "and nothing changed")
check(S.set("ak", "mode", "hold"), "back to hold")
check(S.assign("ak", "note", 36, "ANY"), "a note is allowed (a note cannot turn an arc encoder, but it can press a key)"); eq(S.state.ctl.ak.type, "note", "note")
check(S.assign("ak", "cc", 9, "ANY"), "and a CC"); eq(S.state.ctl.ak.num, 9, "CC 9")
check(not S.set("a1", "mode", "latch"), "an arc encoder has no latch mode")
eq(S.name("ak"), "ARC KEY", "its name"); eq(S.id_of_row("ARC KEY"), "ak", "its row"); eq(S.id_of_row("A1"), "a1", "other rows as before")
-- midimap.conf
S.assign("ak", "cc", 40, "mio"); S.set("ak", "mode", "latch"); S.set("ak", "ch", 3); S.set("ak", "threshold", 10)
local f = io.open("/home/we/midimap.conf", "r"); local text = f:read("*a"); f:close()
check(text:find("ak.type=cc", 1, true) and text:find("ak.num=40", 1, true) and text:find("ak.dev=mio", 1, true) and text:find("ak.ch=3", 1, true) and text:find("ak.mode=latch", 1, true) and text:find("ak.threshold=10", 1, true), "saved in midimap.conf: " .. text:gsub("\n", " "))
local st = S.load()
eq(st.ctl.ak.type, "cc", "read back: type"); eq(st.ctl.ak.num, 40, "number"); eq(st.ctl.ak.dev, "mio", "device"); eq(st.ctl.ak.ch, 3, "channel"); eq(st.ctl.ak.mode, "latch", "mode"); eq(st.ctl.ak.threshold, 10, "threshold")
S.assign("ak", "note", 60, "ANY"); st = S.load(); eq(st.ctl.ak.type, "note", "a note is saved and read"); eq(st.ctl.ak.num, 60, "its number")
-- a damaged value falls back to its own default, with a log line
do
  local out = io.open("/home/we/midimap.conf", "w"); out:write("verdandi-midimap=1\nak.type=cc\nak.num=12\nak.mode=sideways\nak.threshold=500\n"); out:close()
  local keep = S.log; S.log = function(m) printed[#printed + 1] = m end
  st = S.load(); S.log = keep
  eq(st.ctl.ak.mode, "hold", "a damaged mode is HOLD"); eq(st.ctl.ak.threshold, 0, "a damaged threshold is 0"); eq(st.ctl.ak.num, 12, "the rest is read"); check(logged("ak.mode"), "and logged")
end
-- a file from before ARC KEY has none: empty
do
  local out = io.open("/home/we/midimap.conf", "w"); out:write("verdandi-midimap=1\ne1.type=cc\ne1.num=7\n"); out:close()
  st = S.load(); eq(st.ctl.ak.type, "none", "an old file: ARC KEY is empty"); eq(st.ctl.ak.mode, "hold", "HOLD")
end
-- presets: the built-in ones carry none and leave the mapping alone; the owner's own carry it (no device, as the others)
fresh()
S.assign("ak", "cc", 44, "mio"); S.set("ak", "mode", "latch")
check(S.select_preset("GENERIC REL 2S"), "select GENERIC REL 2S"); eq(S.state.ctl.ak.num, 44, "a preset with no ARC KEY (P2g: the PUSH 2 of Windows and Linux has one, this one has not): the mapping stays"); eq(S.state.ctl.ak.mode, "latch", "and its mode"); eq(S.state.ctl.ak.dev, "mio", "and its device")
check(S.select_preset("NONE") and S.select_preset("GENERIC REL 2S"), "the other built-in ones too"); eq(S.state.ctl.ak.num, 44, "stay too")
for _, p in ipairs(S.builtin_presets and S.builtin_presets() or {}) do check(p.akey == nil, "no built-in preset has an ARC KEY") end
S.assign("ak", "note", 52, "mio"); S.set("ak", "mode", "latch"); S.set("ak", "ch", 5)
check(S.save_preset("My Keys"), "save a preset")
local pf = io.open("/home/we/midimap-presets/my-keys.midimap", "r"); local ptext = pf:read("*a"); pf:close()
check(ptext:find("ak.type=note", 1, true) and ptext:find("ak.num=52", 1, true) and ptext:find("ak.mode=latch", 1, true), "the preset file has the row")
check(not ptext:find("ak.dev", 1, true) and not ptext:find("ak.ch", 1, true), "but no device and no channel")
S.clear("ak"); eq(S.state.ctl.ak.type, "none", "cleared"); eq(S.state.ctl.ak.mode, "hold", "back to HOLD")
check(S.select_preset("My Keys"), "select it"); eq(S.state.ctl.ak.type, "note", "the preset sets ARC KEY"); eq(S.state.ctl.ak.num, 52, "its number"); eq(S.state.ctl.ak.mode, "latch", "its mode"); eq(S.state.ctl.ak.dev, "ANY", "any device"); eq(S.state.ctl.ak.ch, 0, "any channel")
-- clear
fresh(); S.assign("ak", "cc", 10, "ANY"); S.set("ak", "mode", "latch"); S.clear("ak"); eq(S.state.ctl.ak.type, "none", "CLEAR"); eq(S.state.ctl.ak.mode, "hold", "CLEAR: HOLD again")

-- ---- learn: a CC above 0 or a note on, the same as a key; no turning of a knob is asked for
fresh()
mm.start_listen("ak"); eq(mm.learn.state, "listen", "LEARN listens"); eq(mm.learn.target, "ak", "for ARC KEY")
cc(2, 1, 9, 0); eq(mm.learn.state, "listen", "a CC of value 0 is the release: not learned")
cc(2, 1, 9, 127); eq(mm.learn.state, "idle", "a CC press is learned at once (no 'turn it both ways')"); eq(S.state.ctl.ak.type, "cc", "a CC"); eq(S.state.ctl.ak.num, 9, "CC 9"); eq(S.state.ctl.ak.dev, "mio", "on the mio")
check(mm.learn.msg ~= nil and mm.learn.msg:find("ARC KEY = CC 9", 1, true), "the message names it ARC KEY: " .. tostring(mm.learn.msg))
mm.start_listen("ak"); note_on(2, 1, 36, 100); eq(S.state.ctl.ak.type, "note", "a note on is learned"); eq(S.state.ctl.ak.num, 36, "note 36"); check(mm.learn.msg:find("ARC KEY = NOTE 36", 1, true), "named: " .. tostring(mm.learn.msg))
-- a message that another control has: the question is asked, naming ARC KEY
fresh(); S.assign("k1", "cc", 9, "ANY"); mm.changed()
mm.start_listen("ak"); cc(2, 1, 9, 127); eq(mm.learn.state, "ask", "the CC of K1: the question"); check(mm.ask_text():find("MOVE IT TO ARC KEY?", 1, true), "ask: " .. mm.ask_text())
mm.answer(false); eq(S.state.ctl.ak.type, "none", "no leaves it")
-- ... and the same message for ARC KEY and a note of the same number is not the same message
fresh(); S.assign("k1", "note", 9, "ANY"); mm.changed(); mm.start_listen("ak"); cc(2, 1, 9, 127); eq(mm.learn.state, "idle", "a CC and a note of one number are two messages")

-- ---- the layer: HOLD
fresh(); map_ak("cc", 40, "hold")
cc(2, 1, 40, 127); eq(got(), "1", "HOLD, CC: down at the press"); cc(2, 1, 40, 0); eq(got(), "0", "up at the release")
cc(2, 1, 40, 1); eq(got(), "1", "any value above 0 is down (the threshold is 0)"); cc(2, 1, 40, 64); eq(got(), "", "a second value while held sends nothing more"); cc(2, 1, 40, 0); eq(got(), "0", "up")
cc(2, 1, 41, 127); eq(got(), "", "another CC does nothing")
map_ak("note", 36, "hold")
note_on(2, 1, 36, 100); eq(got(), "1", "HOLD, note on: down"); note_off(2, 1, 36); eq(got(), "0", "note off: up")
note_on(2, 1, 36, 100); note_on(2, 1, 36, 0); eq(got(), "1 0", "a note on with velocity 0 is the release")
note_on(2, 1, 37, 100); cc(2, 1, 36, 127); eq(got(), "", "another note, and a CC of the same number: nothing")
-- ---- the layer: LATCH
map_ak("cc", 40, "latch")
cc(2, 1, 40, 127); eq(got(), "2", "LATCH: the first press toggles (down)"); cc(2, 1, 40, 0); eq(got(), "", "the release is ignored")
cc(2, 1, 40, 127); eq(got(), "2", "the next press toggles again (up)"); cc(2, 1, 40, 0); eq(got(), "", "its release is ignored too")
cc(2, 1, 40, 127); cc(2, 1, 40, 127); eq(got(), "2", "a repeated press while held is one press")
cc(2, 1, 40, 0); got()
map_ak("note", 36, "latch")
note_on(2, 1, 36, 100); note_off(2, 1, 36); note_on(2, 1, 36, 100); note_off(2, 1, 36); eq(got(), "2 2", "LATCH with a note: each note on toggles, the note off is ignored")
-- ---- device and channel, as the A rows
map_ak("cc", 40, "hold", "mio")
cc(3, 1, 40, 127); eq(got(), "", "the row is on the mio: another device does not count"); cc(2, 1, 40, 127); eq(got(), "1", "the mio does"); cc(2, 1, 40, 0); got()
map_ak("cc", 40, "hold", "ANY", 3)
cc(2, 1, 40, 127); eq(got(), "", "channel 3: channel 1 does not count"); cc(2, 3, 40, 127); eq(got(), "1", "channel 3 does"); cc(2, 3, 40, 0); got()
-- the top DEVICE and CHANNEL rows
fresh(); S.set_global("dev", "mio"); map_ak("cc", 40, "hold")
cc(3, 1, 40, 127); eq(got(), "", "the top DEVICE row is the mio: another device does not count"); cc(2, 1, 40, 127); eq(got(), "1", "the mio does"); cc(2, 1, 40, 0); got()
S.set_global("dev", "ANY")
-- ---- the window is closed: said once, nothing is pretended
fresh(); map_ak("cc", 40, "hold"); _G.ARC_OPEN = false
cc(2, 1, 40, 127); eq(got(), "1", "closed window: the call is made"); check((function() for _, o in ipairs(out) do if o:find("ARC WINDOW IS CLOSED", 1, true) then return true end end end)(), "and said once: ARC WINDOW IS CLOSED")
reset_out(); cc(2, 1, 40, 0); cc(2, 1, 40, 127); check(not (function() for _, o in ipairs(out) do if o:find("CLOSED", 1, true) then return true end end end)(), "not said twice"); cc(2, 1, 40, 0); got()
_G.ARC_OPEN = true
-- ---- nothing else is touched: no key, no encoder, no arc turn
fresh(); map_ak("cc", 40, "hold"); reset_out(); cc(2, 1, 40, 127); cc(2, 1, 40, 0)
eq(acts(), "", "ARC KEY presses no norns key and turns no encoder")
-- ---- letting go: what a mapped press holds is let go when the mapping goes
fresh(); map_ak("cc", 40, "hold"); cc(2, 1, 40, 127); got()
S.clear("ak"); mm.changed(); eq(got(), "0", "HOLD held, the row cleared: the key is let go")
map_ak("cc", 40, "latch"); cc(2, 1, 40, 127); got()
S.clear("ak"); mm.changed(); eq(got(), "0", "LATCH down, the row cleared: let go (a latch must not be left down with nothing to release it)")
map_ak("cc", 40, "hold"); cc(2, 1, 40, 127); got(); S.set("ak", "mode", "latch"); mm.changed(); eq(got(), "0", "the mode changed while held: let go")
cc(2, 1, 40, 0); eq(got(), "", "and the late release adds nothing")
map_ak("cc", 40, "latch"); cc(2, 1, 40, 127); cc(2, 1, 40, 0); got(); S.set("ak", "mode", "hold"); mm.changed(); eq(got(), "0", "the mode changed while latched: let go")
map_ak("cc", 40, "latch"); cc(2, 1, 40, 127); cc(2, 1, 40, 0); got(); mm.load(); eq(got(), "0", "a reload lets a latch go")
map_ak("cc", 40, "hold"); cc(2, 1, 40, 127); got(); mm.device_removed({id = 2}); eq(got(), "0", "the device removed: let go")
map_ak("cc", 40, "latch"); cc(2, 1, 40, 127); got(); mm.device_removed({id = 3}); eq(got(), "", "another device removed: nothing"); mm.device_removed({id = 2}); eq(got(), "0", "the right one: let go")
-- leaving the page: a held button is let go, a latch is a key and stays
map_ak("cc", 40, "hold"); cc(2, 1, 40, 127); got(); mm.leave(); eq(got(), "0", "leaving the page lets a held button go")
map_ak("cc", 40, "latch"); cc(2, 1, 40, 127); got(); mm.leave(); eq(got(), "", "leaving the page leaves a latch alone"); cc(2, 1, 40, 127); eq(got(), "2", "and the next press unlatches it")
-- a learn begins: everything is let go
map_ak("cc", 40, "latch"); cc(2, 1, 40, 127); got(); mm.start_pick(); eq(got(), "0", "a learn lets a latch go"); mm.cancel()
-- ---- WATCH and a text entry: nothing acts
fresh(); map_ak("cc", 40, "hold"); mm.watch_start(); cc(2, 1, 40, 127); eq(got(), "", "while WATCH is open nothing acts"); mm.watch_stop()
package.loaded['textentry'] = {active = true}; cc(2, 1, 40, 127); eq(got(), "", "while a text entry is open the mapped key does nothing (as K1)"); package.loaded['textentry'] = nil
-- the layer off
mm.enabled = false; cc(2, 1, 40, 127); eq(got(), "", "MIDI MAP off: nothing"); mm.enabled = true
-- no arc_key function (the Mac): nothing breaks
local ak_fn = _norns.arc_key; _norns.arc_key = nil; cc(2, 1, 40, 0); cc(2, 1, 40, 127); cc(2, 1, 40, 0); _norns.arc_key = ak_fn
check(true, "no arc_key function: nothing happens and nothing breaks")
-- a clash with the params MAP: the params MAP wins, as for the other rows
fresh(); map_ak("cc", 40, "hold"); eq(#mm.clashes(), 0, "no clash without a params MAP")

if fails == 0 then real_print("arc_key_test: all passed") else real_print("arc_key_test: " .. fails .. " failed") end
os.execute("rm -rf '" .. tmp .. "'")
os.exit(fails == 0 and 0 or 1)
