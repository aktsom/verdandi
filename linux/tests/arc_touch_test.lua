-- M60 (docs/port/phase-m60.md): (1) the settings that the arc window keeps (ARC TRAIL, ARC DRAG, the arc keys' acceleration) are handed to it the moment they are saved, not with the next MIDI message or at the next start;
-- (2) the TOUCH of a Push 2 encoder (note on / note off, notes 0 to 7 for the track encoders that turn as CC 71 to 78) reaches the window as the hand on, or off, the ring that the encoder drives (A1 to A4).
--   NORNS_PLATFORM=linux lua5.3 linux/tests/arc_touch_test.lua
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

-- ---- (1) a saved setting reaches the window at once (before: only with the next MIDI message or at the next start)
setup()
S.set_arc_trail(31); eq(sent():match("trail:31/") ~= nil, true, "ARC TRAIL saved: the window is told the step at once")
S.set_arc_trail(0); eq(sent():match("trail:0/") ~= nil, true, "OFF: told at once")
S.set_arc_trail(1); eq(sent():match("trail:1/") ~= nil, true, "1: told at once")
S.set_arc_drag("circle"); eq(sent():match("drag:0") ~= nil, true, "ARC DRAG saved: told at once (circle)")
S.set_arc_drag("updown"); eq(sent():match("drag:1") ~= nil, true, "ARC DRAG: told at once (up and down)")
S.set_arc_keys_accel(true); eq(sent():match("accel:1") ~= nil, true, "the arc keys' acceleration: told at once")
S.set_arc_keys_accel(false); eq(sent():match("accel:0") ~= nil, true, "and off")
-- the whole state goes with each one (every setting is handed over together), so a change cannot be missed by one of them
S.set_arc_trail(13); local all = sent(); check(all:find("trail:13/", 1, true) and all:find("drag:", 1, true) and all:find("accel:", 1, true), "every arc setting is handed over together: " .. all)
-- a preset, a clear and a set of a mapping save too: the window follows (the layer's own pass is still there)
S.select_preset("PUSH 2"); S.set_global("dev", "ANY"); check(sent() ~= "", "a preset change is handed over")
-- nothing breaks when the window's functions do not exist (the Mac: weaver registers them everywhere, but the layer checks)
local save1, save2 = _norns.arc_trail_config, _norns.arc_drag_config
_norns.arc_trail_config = nil; _norns.arc_drag_config = nil
S.set_arc_trail(23); eq(S.state.arc_trail, 23, "no window function: the setting is still saved")
_norns.arc_trail_config, _norns.arc_drag_config = save1, save2
-- an error in the hand-over never stops a save
S.on_save = function() error("boom") end
S.set_arc_trail(1); eq(S.state.arc_trail, 1, "a failing hand-over does not stop the save")
S.on_save = nil; mm.load(); S.on_save = S.on_save -- (the layer sets it again when it is loaded)

-- ---- (2) the touch of a Push 2 encoder
local function push() setup(function() S.select_preset("PUSH 2"); S.set_global("dev", "ANY") end) end
push()
eq(mm.touch_note(S.state.ctl.a1), 4, "A1 is CC 75: touch note 4"); eq(mm.touch_note(S.state.ctl.a2), 5, "A2 (CC 76): note 5")
eq(mm.touch_note(S.state.ctl.a3), 6, "A3 (CC 77): note 6"); eq(mm.touch_note(S.state.ctl.a4), 7, "A4 (CC 78): note 7")
eq(mm.touch_note(S.state.ctl.e2), 0, "E2 on CC 71 would have note 0"); eq(mm.touch_note({type = "cc", num = 70}), nil, "CC 70 is not a Push 2 track encoder"); eq(mm.touch_note({type = "cc", num = 79}), nil, "nor is CC 79 (master)")
eq(mm.touch_note({type = "note", num = 75}), nil, "a note mapping has none"); eq(mm.touch_note({type = "none"}), nil, "nor an unmapped control"); eq(mm.touch_note(nil), nil, "nil is nil")
note_on(5, 1, 4, 127); eq(took(), "1:1", "touch on of note 4: ring 1 is held")
note_off(5, 1, 4); eq(took(), "1:0", "touch off (note off): ring 1 is let go")
note_on(5, 1, 4, 127); took(); note_on(5, 1, 4, 0); eq(took(), "1:0", "a note on with velocity 0 is a touch off")
note_on(5, 1, 5, 127); eq(took(), "2:1", "note 5 is ring 2"); note_on(5, 1, 6, 127); eq(took(), "3:1", "note 6 is ring 3"); note_on(5, 1, 7, 127); eq(took(), "4:1", "note 7 is ring 4")
note_off(5, 1, 7); eq(took(), "4:0", "ring 4 let go")
note_on(5, 1, 0, 127); note_on(5, 1, 8, 127); note_on(5, 1, 3, 127); note_on(5, 1, 36, 127); eq(took(), "", "notes that no A row has (the E2 encoder's note 0, master 8, 3, a pad) do not touch a ring")
cc(5, 1, 75, 3); eq(took(), "", "a turn alone is no touch")
-- the order of a gesture: turns, then the end of the touch
reset_out(); note_on(5, 1, 4, 127); cc(5, 1, 75, 3); cc(5, 1, 75, 3); note_off(5, 1, 4)
local order = {}
for _, o in ipairs(out) do if o:match("^touch:") or o:match("^arc:") then order[#order + 1] = o:match("^touch") and o or "arc" end end
eq(table.concat(order, " "), "touch:1:1 arc arc touch:1:0", "touch on, the turns, touch off: in this order")
-- the device and the channel of the row decide
setup(function() S.select_preset("PUSH 2"); S.set_global("dev", "ANY"); S.set("a1", "dev", "mio") end)
note_on(5, 1, 4, 127); eq(took(), "", "the row is on the mio: a Push 2's touch does not count"); note_on(2, 1, 4, 127); eq(took(), "1:1", "the mio's does")
setup(function() S.select_preset("PUSH 2"); S.set_global("dev", "ANY"); S.set("a1", "ch", 3) end)
note_on(5, 1, 4, 127); eq(took(), "", "the row is on channel 3: channel 1 does not count"); note_on(5, 3, 4, 127); eq(took(), "1:1", "channel 3 does")
-- a row that is not a Push 2 encoder CC has no touch
setup(function() S.set("a1", "num", 40); S.set("a1", "mode", "rel2c") end)
note_on(5, 1, 4, 127); note_on(5, 1, 0, 127); eq(took(), "", "an A1 on CC 40: no touch note")
-- an A1 that is a CC 71 to 78 on any controller has it (the notes are the Push 2's)
setup(function() S.set("a2", "num", 73); S.set("a2", "mode", "rel2c") end)
note_on(2, 1, 2, 127); eq(took(), "2:1", "A2 on CC 73 (the third track encoder): note 2")
-- MIDI MAP off: nothing
setup(function() S.select_preset("PUSH 2"); S.set_global("dev", "ANY") end)
mm.enabled = false; note_on(5, 1, 4, 127); eq(took(), "", "the layer is off: no touch"); mm.enabled = true
-- ---- (3) M61: WATCH shows the notes, and says when one is the touch note of an A row
push()
mm.watch_start()
note_on(5, 1, 4, 127); local wv = mm.watch_view()
eq(wv.note, 4, "WATCH: the touch's note number"); eq(wv.ch, 1, "WATCH: its channel"); eq(wv.dev, "Push 2", "WATCH: its device"); eq(wv.values[1], "ON", "WATCH: ON")
eq(wv.verdict, "TOUCH NOTE OF A1", "WATCH: says it is A1's touch note"); eq(took(), "", "WATCH: the touch holds no ring while watching")
note_off(5, 1, 4); wv = mm.watch_view(); eq(wv.values[2], "OFF", "WATCH: OFF"); eq(wv.verdict, "TOUCH NOTE OF A1", "WATCH: still A1's")
note_on(5, 1, 36, 100); wv = mm.watch_view(); eq(wv.note, 36, "WATCH: a pad's note"); eq(wv.verdict, "A NOTE, NOT A CC", "WATCH: a pad is no touch note")
note_on(5, 3, 4, 127); wv = mm.watch_view(); eq(wv.ch, 3, "WATCH: the channel is shown"); eq(wv.verdict, "TOUCH NOTE OF A1", "WATCH: A1 listens on every channel here, so channel 3 is its touch too")
mm.watch_stop()
setup(function() S.select_preset("PUSH 2"); S.set_global("dev", "ANY"); S.set("a1", "ch", 3); S.set("a1", "dev", "mio") end)
mm.watch_start()
note_on(5, 3, 4, 127); wv = mm.watch_view(); eq(wv.verdict, "A NOTE, NOT A CC", "WATCH: A1 is set to the mio, a Push 2's note 4 is not its touch")
note_on(2, 1, 4, 127); wv = mm.watch_view(); eq(wv.verdict, "A NOTE, NOT A CC", "WATCH: A1 is set to channel 3, channel 1 is not its touch")
note_on(2, 3, 4, 127); wv = mm.watch_view(); eq(wv.verdict, "TOUCH NOTE OF A1", "WATCH: the row's device and channel are its touch")
mm.watch_stop(); note_on(2, 3, 4, 127); eq(took(), "1:1", "after WATCH the touch works again")
-- the mac and the device have no arc_touch
_norns.arc_touch = nil; note_on(5, 1, 4, 127); note_off(5, 1, 4)
check(true, "no arc_touch function: nothing happens and nothing breaks")

if fails == 0 then real_print("arc_touch_test: all passed") else real_print("arc_touch_test: " .. fails .. " failed") end
os.execute("rm -rf '" .. tmp .. "'")
os.exit(fails == 0 and 0 or 1)
