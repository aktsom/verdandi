-- M58 (docs/port/phase-m58.md): the GAIN scale of the mapped arc encoders A1 to A4 (1 to 64; 16 is the old 1, 64 the old 64, 17 to 63 geometric, 1 to 15 each step 0.8 times the one above), the conversion of saved
-- values (midimap.conf and presets, once, marked by gain_scale=2), the fraction that is carried so that slow turns add up, and the ARC TRAIL setting (saved, pushed to the window).
--   NORNS_PLATFORM=linux lua5.3 linux/tests/arc_gain_test.lua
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
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end
local function near(a, b, tol, what) check(math.abs(a - b) <= tol, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end
local function slurp(p) local h = real_open(map(p)); if not h then return nil end local c = h:read("a"); h:close(); return c end
local function put(p, text) real_execute("mkdir -p '" .. map(p):match("^(.*)/[^/]*$") .. "'"); local h = real_open(map(p), "w"); h:write(text); h:close() end
util = {scandir = function(dir) local out = {} local p = io.popen("ls -p '" .. map(dir) .. "' 2>/dev/null") for l in p:lines() do out[#out + 1] = l end p:close() return out end,
  clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
package.loaded.util = util
local V = require 'core/midimap_value'
local S = require 'core/midimap_settings'
local logs = {}
S.log = function(s) logs[#logs + 1] = s end
local function fresh() logs = {}; os.execute("rm -rf '" .. tmp .. "'/midimap.conf '" .. tmp .. "'/midimap.conf.tmp '" .. tmp .. "'/midimap-presets") end

-- ---- the scale
eq(V.gain_factor(16), 1, "16 is exactly the old 1")
eq(V.gain_factor(64), 64, "64 is exactly the old 64")
for g = 17, 63 do near(V.gain_factor(g), 64 ^ ((g - 16) / 48), 1e-9, "17 to 63 are 64^((g-16)/48): " .. g) end
for g = 1, 15 do near(V.gain_factor(g) / V.gain_factor(g + 1), 0.8, 1e-9, "1 to 15: each step is 0.8 times the one above: " .. g) end
near(V.gain_factor(1), 0.8 ^ 15, 1e-12, "1 is 0.8^15")
check(V.gain_factor(1) > 1 / 30 and V.gain_factor(1) < 1 / 27, "1 is about 1/30 of the old 1: " .. V.gain_factor(1))
for g = 1, 63 do check(V.gain_factor(g + 1) > V.gain_factor(g), "the scale rises: " .. g) end
eq(V.GAIN_DEFAULT, 16, "the default is 16")
eq(V.gain_factor(0), V.gain_factor(1), "held at 1"); eq(V.gain_factor(99), 64, "and at 64")
-- the old numbers on the new scale: n -> the nearest step to 16 + 48 ln(n) / ln(64)
eq(V.gain_from_old(1), 16, "old 1 is 16"); eq(V.gain_from_old(8), 40, "old 8 is 40"); eq(V.gain_from_old(64), 64, "old 64 is 64"); eq(V.gain_from_old(3), 29, "old 3 is 29")
for n = 1, 64 do
  local want = math.floor(16 + 48 * math.log(n) / math.log(64) + 0.5)
  eq(V.gain_from_old(n), want, "old " .. n .. " is the nearest step to the formula")
  -- and the feel is the same to within half a step of the scale (a step is at most 9 percent)
  check(math.abs(math.log(V.gain_factor(V.gain_from_old(n)) / n)) < 0.05, "old " .. n .. " feels the same: factor " .. V.gain_factor(V.gain_from_old(n)))
end

-- ---- a fraction is carried: slow turns add up (gain 1: 0.035 ticks a unit)
local function run(gain, units)
  local st, total, exact = V.arc_new(), 0, 0
  for i, u in ipairs(units) do
    total = total + V.arc_step(st, u, gain, "off", i)
    exact = exact + u * V.gain_factor(gain)
  end
  return total, exact
end
do
  local ones = {}
  for i = 1, 100 do ones[i] = 1 end
  local total, exact = run(1, ones)
  eq(total, 3, "gain 1: a hundred slow units add up to 3 ticks (3.5 exact), nothing is lost one unit at a time")
  check(math.abs(total - exact) < 1, "and the sent ticks are within one tick of the exact sum")
  -- one unit at a time: the first tick comes after 29 units
  local st, first = V.arc_new(), nil
  for i = 1, 40 do if V.arc_step(st, 1, 1, "off", i) ~= 0 and not first then first = i end end
  eq(first, 29, "gain 1: the first tick after 29 units (1 / 0.0352 = 28.4)")
  -- back and forth: the fraction is signed, nothing sticks
  local mixed = {}
  for i = 1, 400 do mixed[i] = (i % 7 < 4) and 1 or -1 end
  local t2, e2 = run(5, mixed)
  check(math.abs(t2 - e2) < 1, "gain 5 back and forth: sent " .. t2 .. " of " .. e2)
  local neg = {}
  for i = 1, 100 do neg[i] = -1 end
  local tn = run(1, neg)
  eq(tn, -3, "the other direction is the mirror")
  -- a long random run at every gain: never more than a tick away from the exact sum
  math.randomseed(58)
  for g = 1, 64, 3 do
    local u = {}
    for i = 1, 2000 do u[i] = math.random(-3, 3) end
    local t, e = run(g, u)
    check(math.abs(t - e) < 1, "gain " .. g .. ": sent " .. t .. " of " .. e)
  end
  -- 16 is today's 1: whole ticks, no change at all
  local t16 = run(16, {1, -1, 2, 5, -3})
  eq(t16, 4, "gain 16 is whole ticks as the old gain 1")
  eq((run(64, {1})), 64, "gain 64 is 64 ticks a unit as the old 64")
end

-- ---- a fresh file: defaults, saved with the scale
fresh()
local st = S.load()
for _, id in ipairs({"a1", "a2", "a3", "a4"}) do eq(st.ctl[id].gain, 16, id .. " default gain") end
eq(st.arc_trail, 0, "ARC TRAIL is off (0) by default")
S.set("a1", "num", 76)
local text = slurp("/home/we/midimap.conf")
check(text:find("gain_scale=2", 1, true), "saved with gain_scale=2")
check(text:find("arc_trail=off", 1, true), "and arc_trail=off")

-- ---- an old file (no gain_scale): converted once, written again with the line, never converted twice
fresh()
put("/home/we/midimap.conf", "verdandi-midimap=1\nsens_scale=2\npreset=CUSTOM\na1.type=cc\na1.num=76\na1.mode=rel2c\na1.gain=8\na2.type=cc\na2.num=77\na2.gain=1\na3.type=cc\na3.num=78\na3.gain=64\na4.type=cc\na4.num=79\na4.gain=3\n")
st = S.load()
eq(st.ctl.a1.gain, 40, "old 8 -> 40"); eq(st.ctl.a2.gain, 16, "old 1 -> 16 (nothing changes for it)"); eq(st.ctl.a3.gain, 64, "old 64 -> 64"); eq(st.ctl.a4.gain, 29, "old 3 -> 29")
text = slurp("/home/we/midimap.conf")
check(text:find("gain_scale=2", 1, true) and text:find("a1.gain=40", 1, true) and text:find("a2.gain=16", 1, true), "the file is written again on the new scale")
local logged = false
for _, l in ipairs(logs) do if l:find("converted once", 1, true) then logged = true end end
check(logged, "the conversion is logged")
logs = {}
st = S.load()
eq(st.ctl.a1.gain, 40, "the second load does not convert again"); eq(#logs, 0, "and says nothing")
-- a row with other lines but no gain line had the old default 8 (now 40); a row that is not in the file is new (16)
fresh()
put("/home/we/midimap.conf", "verdandi-midimap=1\nsens_scale=2\na1.type=cc\na1.num=76\n")
st = S.load()
eq(st.ctl.a1.gain, 40, "a mapped row with no gain line had 8: now 40 (it feels as it did)"); eq(st.ctl.a2.gain, 16, "a row that is not in the file: the new default 16")
-- no arc rows at all: nothing to convert, nothing rewritten
fresh()
local plain = "verdandi-midimap=1\nsens_scale=2\ne1.type=cc\ne1.num=9\n"
put("/home/we/midimap.conf", plain)
S.load()
eq(slurp("/home/we/midimap.conf"), plain, "a file with no arc rows is left as it is")
-- a file that already has the scale is not touched
fresh()
put("/home/we/midimap.conf", "verdandi-midimap=1\nsens_scale=2\ngain_scale=2\na1.type=cc\na1.num=76\na1.gain=8\n")
st = S.load()
eq(st.ctl.a1.gain, 8, "gain_scale=2: 8 is 8 (a very fine step), not converted")
-- a damaged number in an old file is the old default
fresh()
put("/home/we/midimap.conf", "verdandi-midimap=1\nsens_scale=2\na1.type=cc\na1.num=76\na1.gain=900\n")
st = S.load()
eq(st.ctl.a1.gain, 40, "a damaged number in an old file: the old default 8, now 40")

-- ---- presets
fresh()
put("/home/we/midimap-presets/old.midimap", "verdandi-midimap-preset=1\nname=Old\nsens_scale=2\na1.type=cc\na1.num=60\na1.gain=8\na2.type=cc\na2.num=61\n")
put("/home/we/midimap-presets/new.midimap", "verdandi-midimap-preset=1\nname=New\nsens_scale=2\ngain_scale=2\na1.type=cc\na1.num=60\na1.gain=8\n")
S.load(); S.reload_presets()
local old, new = S.preset_by_name("Old"), S.preset_by_name("New")
check(old and old.arcs and old.arcs.a1.gain == 40, "a preset on the old scale: 8 -> 40")
check(old and old.arcs and old.arcs.a2.gain == 40, "and a row with no gain line: the old default")
check(new and new.arcs and new.arcs.a1.gain == 8, "a preset with gain_scale=2 is read as it is")
local b = S.preset_by_name("PUSH 2")
if b and b.arcs then for _, id in ipairs({"a1", "a2", "a3", "a4"}) do eq(b.arcs[id].gain, 29, "the built-in PUSH 2 preset: " .. id .. " is the old 3 on the new scale (29)") end end

-- ---- ARC TRAIL (M62): OFF and the numbers 1 to 64
fresh()
S.load()
eq(S.state.arc_trail, 0, "off")
for _, v in ipairs({1, 2, 13, 32, 63, 64, 0}) do
  check(S.set_arc_trail(v), "set " .. v)
  eq(S.load().arc_trail, v, "saved and read back: " .. v)
end
check(S.set_arc_trail(5) and slurp("/home/we/midimap.conf"):find("arc_trail=5\n", 1, true), "saved as arc_trail=5")
check(S.set_arc_trail(0) and slurp("/home/we/midimap.conf"):find("arc_trail=off\n", 1, true), "and OFF as arc_trail=off")
for _, bad in ipairs({"forever", 65, -1, 2.5, "0x10", ""}) do check(S.set_arc_trail(bad) == false, "refused: " .. tostring(bad)) end
-- a text number as typed in a file
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=40\n"); eq(S.load().arc_trail, 40, "arc_trail=40 in a file")
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=64\n"); eq(S.load().arc_trail, 64, "arc_trail=64 in a file")
-- the old names (M58) become the numbers of nearly the same time constant, OFF stays OFF
local OLD_TAU = {short = 0.035, medium = 0.09, long = 0.20, longest = 0.40}
local NEWN = {short = 1, medium = 13, long = 23, longest = 31}
for name, n in pairs(NEWN) do
  put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=" .. name .. "\n")
  eq(S.load().arc_trail, n, "the old " .. name .. " is read as " .. n)
  local t = S.trail_tau(n)
  check(math.abs(t / OLD_TAU[name] - 1) < 0.04, name .. ": the same time constant within 4% (" .. t .. " against " .. OLD_TAU[name] .. ")")
end
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=off\n"); eq(S.load().arc_trail, 0, "off stays off")
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=SHORT\n"); eq(S.load().arc_trail, 1, "an old name in capitals")
-- the old file is written again with the number the next time anything is saved
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=long\n"); S.load(); S.set("a1", "num", 76)
check(slurp("/home/we/midimap.conf"):find("arc_trail=23\n", 1, true), "an old file is written with arc_trail=23 at the next save")
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=sideways\n")
logs = {}
eq(S.load().arc_trail, 0, "a damaged value is off"); check(#logs >= 1, "and logged")
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\narc_trail=65\n"); logs = {}; eq(S.load().arc_trail, 0, "65 is damaged: off"); check(#logs >= 1, "and logged")
put("/home/we/midimap.conf", "verdandi-midimap=1\ngain_scale=2\n")
eq(S.load().arc_trail, 0, "a file without the line: off")

-- ---- the scale: each number a longer trail than the one below, even steps of feel (the same ratio), 1 = 0.035 s, 63 = TRAIL_TAU_MAX, 64 and 0 have none
eq(S.trail_tau(0), 0, "OFF has no time constant"); eq(S.trail_tau(64), 0, "64 has none (no friction)")
check(math.abs(S.trail_tau(1) - 0.035) < 1e-9, "1 is 0.035 s"); check(math.abs(S.trail_tau(63) - S.TRAIL_TAU_MAX) < 1e-9, "63 is TRAIL_TAU_MAX")
local ratio = S.trail_tau(2) / S.trail_tau(1)
for n = 2, 63 do
  check(S.trail_tau(n) > S.trail_tau(n - 1), "each number is longer than the one below: " .. n)
  check(math.abs(S.trail_tau(n) / S.trail_tau(n - 1) - ratio) < 1e-9, "the same ratio each step: " .. n)
end
check(S.trail_tau(63) * math.log(6000 / 6) > 20, "a hard flick at 63 lasts tens of seconds (" .. S.trail_tau(63) * math.log(6000 / 6) .. ")")
check(S.trail_tau(32) > S.trail_tau(1) * 5 and S.trail_tau(32) < S.trail_tau(63) / 5, "32 is in the middle in feel")
-- the info text: plain words, every number has one
eq(S.trail_info(0), "OFF: NO TRAIL", "OFF info"); eq(S.trail_info(64), "64: NO FRICTION, UNTIL TOUCHED", "64 info")
eq(S.trail_info(1), "1: A FLICK STOPS IN 0.2 S", "1 info"); eq(S.trail_info(63), "63: A FLICK STOPS IN 31 S", "63 info")
for n = 1, 64 do check(#S.trail_info(n) <= 32, "the info text is short: " .. n) end

-- ---- the number reaches the window, with its time constant
_norns = {}
local sent, taus = {}, {}
_norns.arc_trail_config = function(n, tau) sent[#sent + 1] = n; taus[#taus + 1] = tau end
_norns.arc_drag_config = function() end
_norns.arc_keys_config = function() end
_norns.midi_actions_menu = function() end
_norns.midi = {}
local ok2, mm = pcall(require, 'core/midimap')
if ok2 and type(mm) == "table" and mm.load then
  fresh(); S.load(); S.set_arc_trail(23)
  pcall(mm.load)
  check(sent[#sent] == 23, "23 in the window: " .. tostring(sent[#sent])); eq(taus[#taus], math.floor(S.trail_tau(23) * 1e6 + 0.5), "with its time constant in microseconds")
  S.set_arc_trail(64); pcall(mm.changed); check(sent[#sent] == 64 and taus[#taus] == 0, "64: no friction, no time constant")
  S.set_arc_trail(0); pcall(mm.changed)
  check(sent[#sent] == 0, "off is 0: " .. tostring(sent[#sent]))
end

os.execute("rm -rf '" .. tmp .. "'")
print(fails == 0 and "arc gain: all passed" or (fails .. " failures"))
os.exit(fails == 0)
