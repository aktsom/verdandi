-- P2j: a lone relative encoder message (rel2c, the Push's slow turn) in the layer: how many encoder steps one message, a slow series (200 ms apart) and a burst give. The numbers are the same in the standalone and in the
-- plug-in (the same Lua); what differs between them is only how many messages arrive. run from the repo root:   NORNS_PLATFORM=windows lua5.3 linux/tests/push_slow_turn_test.lua
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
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
local function setup(fn) S.load(); S.select_preset("NONE"); S.set_clash("params"); for _, a in ipairs(S.ARC_IDS) do S.clear(a) end; S.set_arc_keys(true); S.set_arc_keys_accel(false); mm.load(); reset_out(); T = T + 100; if fn then fn() end; mm.changed() end
local function add(id, name) _norns.midi.add(id, name, "ptr" .. id) end
add(5, "Verdandi host")
local function cc(val) _norns.midi.event(5, {0xB0, 71, val}) end
local function steps() local n = 0 for _, o in ipairs(out) do local d = o:match("^enc:2:(-?%d+)$") if d then n = n + tonumber(d) end end return n end
local function setup(sens)
  S.load(); S.select_preset("NONE"); S.set("e2", "num", 71); S.set("e2", "mode", "rel2c"); S.set("e2", "sens", sens); S.set("e2", "dev", "ANY"); mm.load(); reset_out()
end
local real = {}
for k = 1, 9 do real[k] = V.SENS_SPEED[k] end

-- the owner's PUSH 2 mapping: SENS 2 is the speed 0.201 steps per unit: ONE message is a fifth of a step, five messages are a step (the rest is kept between messages, also over a pause)
for k = 1, 9 do V.SENS_SPEED[k] = real[k] end
setup(2)
eq(math.floor(V.speed(2) * 1000), 201, "sens 2 is 0.201 steps per unit")
cc(1); eq(steps(), 0, "one lone message at sens 2: no step yet (a fifth of one)")
T = T + 0.2; cc(1); T = T + 0.2; cc(1); T = T + 0.2; cc(1); eq(steps(), 0, "four messages 200 ms apart: still no step")
T = T + 0.2; cc(1); eq(steps(), 1, "the fifth message, 200 ms after the fourth, makes the step")
for i = 1, 5 do T = T + 3.0; cc(1) end -- very slow: 3 s apart; the pause does not forget what was collected
eq(steps(), 2, "five more messages, 3 s apart: one more step (a long pause does not lose a fifth)")
setup(2); for i = 1, 5 do cc(1) end
eq(steps(), 1, "a burst of five at the same moment: the same one step")
setup(2); for i = 1, 20 do T = T + 0.2; cc(1) end
eq(steps(), 4, "20 messages 200 ms apart: four steps (the count matches: floor(20 x 0.201))")
setup(2); for i = 1, 20 do cc(127) end
eq(steps(), -4, "20 messages the other way: minus four")
-- the count of steps is the same however the messages are spread over time (the time-based acceleration is in norns, after the layer)
local function run(spacing, n) setup(2); for i = 1, n do T = T + spacing; cc(1) end return steps() end
eq(run(0.2, 50), run(0.0001, 50), "50 messages: the same number of steps 200 ms apart and 0.1 ms apart")
eq(run(0.2, 50), 10, "that number is 10")

-- a speed of exactly 1 (the way the layer's own tests are written): every lone message is one step, in any spacing, in bursts, and in both directions
for k = 1, 9 do V.SENS_SPEED[k] = 1 end
setup(2); for i = 1, 10 do T = T + 0.2; cc(1) end
eq(steps(), 10, "speed 1: ten lone messages 200 ms apart are ten steps")
setup(2); for i = 1, 10 do cc(1) end
eq(steps(), 10, "speed 1: a burst of ten is ten steps")
setup(2); for i = 1, 3 do T = T + 0.2; cc(1); cc(1); cc(127) end
eq(steps(), 3, "speed 1: groups (two up, one down) give the net count")
setup(2); T = T + 30; cc(1); eq(steps(), 1, "speed 1: a lone message after 30 s of nothing is a step")

os.execute("rm -rf '" .. tmp .. "'")
if fails == 0 then real_print("push slow turn: all checks passed") end
os.exit(fails == 0 and 0 or 1)
