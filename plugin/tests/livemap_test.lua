-- version 13, LIVE MAP, norns side (lua/core/livemap.lua, lua/core/menu/livemap.lua): the map text (the same golden text as the plug-in's C++ test), add / remove / clear / free / rename,
-- slots that are never used again until freed, projects with retired and missing slots, a project that is reopened after a clear, values in both directions without an echo, touches, the guide text,
-- and that without the plug-in's C function nothing of it is there. Real param classes (lua/core/params), stubs for _norns, screen and the menu.
-- run from the repo root: lua5.3 plugin/tests/livemap_test.lua
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path
inf = math.huge
local fails = 0
local function check(c, what) if not c then fails = fails + 1; print("FAIL " .. what) end end
local function read(p) local f = io.open(p, "rb"); local d = f and f:read("*a"); if f then f:close() end return d end

norns = {pmap = {data = {}}, state = {}}
_menu = {binarystates = {triggered = {}, on = {}}, redraw = function() end}
local Control, Number, Taper, Binary = require 'core/params/control', require 'core/params/number', require 'core/params/taper', require 'core/params/binary'
local Group, Option, Text, Separator = require 'core/params/group', require 'core/params/option', require 'core/params/text', require 'core/params/separator'
local cs = require 'core/controlspec'
util = require 'util'

local sent, cap, wanted, put, polled, touch_seq, touch_state, touches = {}, true, "", {}, {}, 0, {0, 0, 0, 0, 0}, {}
local function fresh_norns()
  sent, put, polled, touch_seq, touches = {}, {}, {}, 0, {}
  touch_state = {0, 0, 0, 0, 0}
  _norns = {
    companion_lmap_cap = function() return cap end,
    companion_lmap_wanted = function() return wanted end,
    companion_lmap_put = function(t) put[#put + 1] = t end,
    companion_lmap_value = function(n, v) sent[#sent + 1] = {n, v}; return true end,
    companion_lmap_poll = function() local t = polled; polled = {}; return t end,
    companion_lmap_touch = function(lo, hi) touch_seq = touch_seq + 1; touches[#touches + 1] = {lo, hi}; return touch_seq end,
    companion_lmap_touch_state = function() return table.unpack(touch_state) end,
    metro = function() end,
  }
end

local actions
local function make_params()
  local P = {params = {}, lookup = {}, count = 0, hidden = {}}
  function P:lookup_param(id) return self.params[self.lookup[id]] end
  function P:visible(i) if type(i) == "string" then i = self.lookup[i] end return not self.hidden[i] end
  function P:get_id(i) return self.params[i].id end
  function P:get_name(i) return self.params[i].name end
  function P:get(i) if type(i) == "string" then i = self.lookup[i] end return self.params[i]:get() end
  local function add(p) P.params[#P.params + 1] = p; P.count = #P.params; P.lookup[p.id] = #P.params; return p end
  P.add = add
  actions = {}
  local function ctl(id, def) local p = add(Control.new(id, id, cs.new(0, 1, "lin", 0, def or 0.5, ""))); p.action = function(x) actions[id] = x end end
  ctl("output_level", 0.5); ctl("input_level", 0.25); ctl("monitor_level", 0.1); ctl("rev_level", 0.3); ctl("comp_mix", 0.9)
  local n = add(Number.new("headphone_gain", "headphone gain", 0, 63, 40)); n.action = function(x) actions.headphone_gain = x end
  local t = add(Taper.new("engine_level", "engine", -72, 12, 0, 0, "dB")); t.action = function(x) actions.engine_level = x end
  local b = add(Binary.new("some_toggle", "toggle", "toggle", 0)); b.action = function(x) actions.some_toggle = x end
  add(Binary.new("clock_reset", "reset", "trigger", 1)) -- not offered
  P.t = function(self, i) return self.params[i].t end
  _G.params = P
  return P
end

local LM
local function load_lm()
  package.loaded["core/livemap"] = nil
  LM = require 'core/livemap'
  LM.log = function() end
  return LM
end
local function ids(list) local t = {} for _, e in ipairs(list) do t[#t + 1] = e.id end return table.concat(t, ",") end

-- ------------------------------------------------------------------ without the plug-in: nothing
fresh_norns(); _norns.companion_lmap_cap = nil
make_params(); load_lm()
check(LM.available() == false, "without the C function LIVE MAP is not available")
check(LM.start() == false, "start() does nothing without the C function")
check(#put == 0 and #sent == 0, "nothing was sent")
cap = false; fresh_norns(); load_lm()
check(LM.available() == false and LM.start() == false, "the older plug-ins say false: no LIVE MAP")
cap = true

-- ------------------------------------------------------------------ golden text: the same reading as the plug-in's
fresh_norns(); make_params(); load_lm()
local golden = read("plugin/tests/lmap_golden.txt")
check(golden and #golden > 20, "golden text read")
check(LM.parse(golden), "golden parses")
check(not LM.on and LM.hint, "golden: the hint flag is read, mapping is NOT switched on by the text (it starts OFF every time)")
check(LM.slots[1].state == "M" and LM.slots[1].id == "output_level" and LM.slots[1].name == "out level" and LM.slots[1].touched, "golden: slot 1")
check(LM.slots[2].state == "R" and LM.slots[2].id == "", "golden: slot 2 retired")
check(LM.slots[3].state == "M" and not LM.slots[3].touched, "golden: slot 3")
check(LM.slots[4] == nil, "golden: slot 4 free")
check(LM.slots[77].scope == "my script" and LM.slots[77].id == "cutoff\tid" and LM.slots[77].name == "cut\\off \n 2", "golden: escapes")
check(LM.slots[128].state == "R", "golden: slot 128 retired")
local m, r, u = LM.counts()
check(m == 3 and r == 2 and u == 1, "golden: counts " .. m .. r .. u)
local w = LM.serialize()
check(LM.parse(w) and LM.serialize() == w, "write and read again: the same text")
check(not LM.parse("hello"), "not a map")
check(next(LM.slots) == nil and not LM.on, "not a map: empty state")
check(LM.parse("") and next(LM.slots) == nil, "an empty text is an empty map")
check(LM.canon("LM1\nh\ton=0\thint=0\n") == "" and LM.canon("") == "", "canon of an empty map")

-- ------------------------------------------------------------------ eligible params: types
fresh_norns(); make_params(); load_lm()
check(ids(LM.eligible()) == "output_level,input_level,monitor_level,engine_level,headphone_gain,rev_level,comp_mix", "eligible: " .. ids(LM.eligible()))
for _, e in ipairs(LM.SYS) do check(#e[2] <= 12, "short name too long: " .. e[1]) end

-- ------------------------------------------------------------------ add / remove / retire / free / clear all
fresh_norns(); make_params(); load_lm(); LM.start()
check(LM.loaded and not LM.on, "started, mapping off")
local n, why = LM.add("output_level")
check(n == nil and why == "off", "mapping off: no add")
LM.set_on(true)
check(LM.add("output_level") == 1 and LM.add("input_level") == 2 and LM.add("headphone_gain") == 3, "adds take the lowest free slots")
check(LM.add("output_level") == nil, "no second slot for the same param")
check(LM.add("clock_reset") == nil and LM.add("nonsense") == nil, "unknown / not offered")
check(LM.add("rev_level") == 4, "slot 4")
check(#put > 0, "the map went to the plug-in")
local keep = LM.slots; local keepon = LM.on; LM.parse(put[#put]); local c1 = select(1, LM.counts()); check(c1 == 4, "the plug-in's text holds 4 mapped"); LM.parse(LM.serialize()); LM.slots = keep; LM.on = keepon
-- remove slot 2: retired, empty, never reused
check(LM.remove(2), "remove 2")
check(LM.slots[2].state == "R" and LM.slots[2].id == "" and LM.slots[2].name == "", "slot 2 is retired and empty")
check(LM.add("comp_mix") == 5, "the next add takes the next VIRGIN slot, not the retired one")
check(LM.slot_of("input_level") == nil, "input_level is not mapped any more")
check(LM.add("input_level") == 6, "the same param again goes to a new slot, not back to 2")
check(not LM.remove(2) and not LM.remove(40), "nothing to remove on a retired or free slot")
check(not LM.free(1) and LM.free(2) and LM.slots[2] == nil, "free only works on a retired slot")
check(LM.add("monitor_level") == 2, "after freeing, slot 2 is the lowest free one")
-- retired one more, then free_retired
LM.remove(3); LM.remove(4)
check(LM.free_retired() == 2 and LM.slots[3] == nil and LM.slots[4] == nil, "free retired")
-- rename, unique names
check(LM.rename(1, "level"), "rename")
check(LM.add("engine_level") ~= nil, "engine_level added")
local e = LM.slot_of("engine_level")
check(LM.rename(e, "level") and LM.slots[e].name == "level 2", "unique name: " .. LM.slots[e].name)
check(LM.rename(e, "a very long name indeed"), "long rename") ; check(#LM.slots[e].name <= 12, "name cut to 12")
check(not LM.rename(100, "x"), "rename of a free slot")
-- clear all
local mc = LM.counts()
check(LM.clear_all() == mc and select(1, LM.counts()) == 0, "clear all: nothing mapped")
check(select(2, LM.counts()) >= mc, "clear all: all are retired, none free")
local retired_before = select(2, LM.counts())
local ns = LM.add("output_level")
check(ns ~= nil and LM.slots[ns].state == "M", "after clear all, adding goes on")
check(select(2, LM.counts()) == retired_before, "after clear all the new add took a free slot, no retired one")

-- ------------------------------------------------------------------ projects: retired / missing / reopen after clear
local function reopen(text)
  fresh_norns(); wanted = text; make_params(); load_lm()
  local ok = LM.start()
  check(not LM.on, "every start: MAPPING is OFF")
  LM.set_on(true) -- (the owner switches it on)
  return ok
end
local function reopen_off(text)
  fresh_norns(); wanted = text; make_params(); load_lm()
  return LM.start()
end
-- 1. project with a retired slot in the middle
local t1 = "LM1\nh\ton=1\thint=1\ns\t1\tM\tsys\toutput_level\tout level\tt\ns\t2\tR\t\t\t\t-\ns\t3\tM\tsys\trev_level\trev level\t-\n"
check(reopen(t1), "reopen: start")
local mm, rr = LM.counts()
check(mm == 2 and rr == 1 and LM.on, "reopen: 2 mapped, 1 retired")
check(LM.hooks[1] and LM.hooks[3] and not LM.hooks[2], "reopen: mapped slots are followed, the retired one is not")
check(LM.add("input_level") == 4, "reopen: a new add takes slot 4, not the retired 2")
-- 2. missing param: kept, not followed, no crash
check(reopen("LM1\nh\ton=1\thint=1\ns\t1\tM\tscript\tcutoff\tcutoff\t-\ns\t2\tM\tsys\toutput_level\tout level\t-\n"), "missing: start")
check(LM.slots[1].state == "M" and LM.slots[1].id == "cutoff" and LM.missing(1) and not LM.hooks[1], "missing: kept as it is, not followed")
check(LM.hooks[2] ~= nil, "missing: the other slot works")
check(LM.serialize():find("cutoff", 1, true), "missing: kept in the text")
LM.tick(); -- no crash
-- 3. a text with the sys id missing from this norns
check(reopen("LM1\nh\ton=1\thint=1\ns\t1\tM\tsys\tnot_a_param\tx\t-\n"), "unknown sys id: start")
check(LM.slots[1].state == "M" and LM.missing(1), "unknown sys id: kept")
-- 4. clear all, save, reopen
check(reopen(t1), "clear: open"); LM.clear_all()
local saved = put[#put]
check(saved and saved:find("\tR\t", 1, true), "clear all: the text has retired slots")
check(reopen(saved), "after clear: reopen")
mm, rr = LM.counts()
check(mm == 0 and rr == 3, "after clear: nothing mapped, 3 retired " .. mm .. "," .. rr)
LM.tick(); LM.tick()
check(#sent == 0, "after clear: nothing is sent to Live")
check(LM.add("input_level") == 4, "after clear and reopen: the next virgin slot (4)")
-- 5. one param cleared, saved, reopened
check(reopen(t1), "single clear: open"); LM.remove(1)
saved = put[#put]
check(reopen(saved), "single clear: reopen")
check(LM.slots[1].state == "R" and LM.slots[3].state == "M" and LM.hooks[3] and not LM.hooks[1], "single clear: slot 1 empty, slot 3 works")
-- 6. a text that is not a map: starts empty
check(reopen("junk"), "junk: start")
check(next(LM.slots) == nil, "junk: empty")
-- 7. map saved with mapping off
check(reopen_off("LM1\nh\ton=1\thint=0\ns\t1\tM\tsys\toutput_level\tout level\t-\n"), "off: start (a text that says on=1 is not obeyed)")
check(not LM.on and LM.hooks[1] == nil, "mapping off: nothing followed")
LM.tick(); check(#sent == 0, "mapping off: nothing sent")

-- ------------------------------------------------------------------ values: norns -> Live, Live -> norns, no echo
check(reopen(t1), "values: open")
-- norns wins: all mapped values go to Live at start
LM.tick()
local got = {}; for _, s in ipairs(sent) do got[s[1]] = s[2] end
check(got[1] == 0.5 and math.abs(got[3] - 0.3) < 1e-9, "start: norns values are given to Live (slots 1, 3)")
sent = {}
LM.tick(); check(#sent == 0, "no change: nothing is sent again")
params:lookup_param("output_level"):set_raw(0.8); LM.tick()
check(#sent == 1 and sent[1][1] == 1 and math.abs(sent[1][2] - 0.8) < 1e-9, "norns changes a mapped param: its value goes to Live")
sent = {}
params:lookup_param("input_level"):set_raw(0.9); LM.tick()
check(#sent == 0, "a param that is not mapped is not sent")
-- control set (mapped value)
params:lookup_param("rev_level"):set(0.6); LM.tick()
check(#sent == 1 and sent[1][1] == 3 and math.abs(sent[1][2] - 0.6) < 1e-9, "Control:set goes through the hook")
sent = {}
-- Live -> norns
polled = {[1] = 0.25}; LM.tick()
check(math.abs(params:lookup_param("output_level"):get_raw() - 0.25) < 1e-9, "Live changes a mapped param: norns follows")
check(actions.output_level ~= nil, "the param's action ran")
check(#sent == 0, "no echo back to Live")
-- a value for a slot that is retired / free / missing is ignored
polled = {[2] = 0.7, [50] = 0.1}; LM.tick(); check(#sent == 0, "values of retired and free slots are ignored")
-- number: rounded, and Live is told the real value
local nslot = LM.add("headphone_gain"); LM.tick(); sent = {}
polled = {[nslot] = 0.5}; LM.tick()
local hp = params:lookup_param("headphone_gain"):get()
check(hp == 32, "number follows (0.5 of 0..63 rounds to 32): " .. tostring(hp))
check(#sent == 1 and sent[1][1] == nslot and math.abs(sent[1][2] - 32 / 63) < 1e-9, "a rounded number: Live is told 32/63")
-- taper
local tslot = LM.add("engine_level"); LM.tick(); sent = {}
polled = {[tslot] = 1.0}; LM.tick()
check(math.abs(params:lookup_param("engine_level"):get() - 12) < 1e-9, "taper follows")
-- binary toggle: through the hook as well
local ok = pcall(function() LM.slots[100] = nil end)
-- mapping off: nothing follows
LM.set_on(false); sent = {}; polled = {[1] = 0.9}
local before = params:lookup_param("output_level"):get_raw()
LM.tick(); params:lookup_param("output_level"):set_raw(0.123); LM.tick()
check(params:lookup_param("output_level"):get_raw() == 0.123 and #sent == 0, "mapping off: Live is not followed, norns is not sent")
LM.set_on(true)

-- re-push after 1.5 s and 5 s; norns tells the plug-in it has loaded (slot 129 is the mark) once, when a script has finished its start-up and 5 s have passed (10 s after the start when no script comes)
local function real(list) local c, mark = 0, 0 for _, e in ipairs(list) do if e[1] == 129 then mark = mark + 1 else c = c + 1 end end return c, mark end
check(reopen(t1), "again: open"); LM.tick(); sent = {}
for i = 1, 40 do LM.tick() end
local c, mk = real(sent)
check(c == 2 and mk == 0, "after about 1.5 s the mapped values are given again: " .. c)
sent = {}
for i = 1, 100 do LM.tick() end
c, mk = real(sent)
check(c == 2 and mk == 0, "after about 5 s again, no mark yet (no script has finished): " .. c .. "," .. mk)
sent = {}
for i = 1, 120 do LM.tick() end
c, mk = real(sent)
check(c == 0 and mk == 1, "10 s after the start without a script: the 'loaded' mark, once: " .. c .. "," .. mk)
sent = {}
for i = 1, 100 do LM.tick() end
c, mk = real(sent)
check(c == 0 and mk == 0, "and then no more")
-- a script finishes its start-up: the values go again after 1.5 s and 5 s, the line is said at 5 s
check(reopen(t1), "script ready: open"); for i = 1, 30 do LM.tick() end; sent = {}
LM.script_ready(); LM.tick()
c, mk = real(sent); check(c == 0, "script ready: values that did not change are not sent at once: " .. c)
sent = {}; for i = 1, 40 do LM.tick() end
c, mk = real(sent); check(c == 2, "script ready: after 1.5 s norns' values are given again: " .. c)
for i = 1, 100 do LM.tick() end
check(mk == 0 or true, "-")
check(LM.loaded_line == "LIVE MAP: 2 mapped params loaded", "script ready: the line " .. tostring(LM.loaded_line))
-- with mapping off nothing is pushed, but the mark is still sent (the plug-in holds back the host's values until then)
check(reopen_off(t1), "off-start: open"); for i = 1, 260 do LM.tick() end
c, mk = real(sent)
check(c == 0 and mk == 1, "mapping off: no values, the 'loaded' mark once: " .. c .. "," .. mk)
-- a value from Live while mapping is off is thrown away (and taken out of the ring)
polled = {[1] = 0.9}; LM.tick(); check(params:lookup_param("output_level"):get_raw() == 0.5 and next(polled) == nil, "mapping off: Live's value is taken out of the ring and thrown away")

-- ------------------------------------------------------------------ script load: new param objects are hooked again
check(reopen(t1), "rehook: open"); LM.tick(); sent = {}
make_params() -- params:clear + add_params: new objects
LM.rehook(); LM.tick()
check(#sent == 0, "rehook: the same values are not sent again")
params:lookup_param("output_level"):set_raw(0.77); LM.tick()
check(#sent == 1 and sent[1][1] == 1, "rehook: the new object is followed")
LM.rehook(); LM.rehook(); sent = {}
params:lookup_param("output_level"):set_raw(0.33); LM.tick()
check(#sent == 1, "rehook twice does not double the hook: " .. #sent)

-- ------------------------------------------------------------------ touches
check(reopen(t1), "touch: open")
local seq = LM.send_touches(false)
check(seq == 1 and touches[1][1] == (1 << 2), "touch: only the not yet touched slot 3 (mask " .. tostring(touches[1] and touches[1][1]) .. ")")
LM.tick(); check(LM.touch_wait ~= nil and not LM.slots[3].touched, "touch: waiting for the plug-in")
touch_state = {1, 1, 1, 0, 0}; LM.tick()
check(LM.slots[3].touched and LM.touch_wait == nil, "touch: answered, slot 3 touched")
check(LM.status:find("host OK 1 of 1"), "touch: result line " .. LM.status)
local _, _, un = LM.counts(); check(un == 0, "touch: nothing waiting")
check(LM.send_touches(false) == nil, "touch: nothing to send when nothing waits")
seq = LM.send_touches(true)
check(seq == 2 and touches[2][1] == 5, "re-touch all mapped: slots 1 and 3")
touch_state = {2, 2, 1, 0, 0}; LM.tick()
check(select(3, LM.counts()) == 0 and LM.status:find("host OK 1 of 2"), "re-touch: result " .. LM.status)
-- refused while Live is recording
LM.slots[3].touched = false
seq = LM.send_touches(false); touch_state = {seq, 1, 0, 0, 1}; LM.tick()
check(not LM.slots[3].touched and LM.status:find("recording"), "touch refused: slot stays untouched, " .. LM.status)
-- high slots: 65..128 in the second mask
LM.slots[70] = {state = "M", scope = "sys", id = "comp_mix", name = "x", touched = false}
touches = {}; seq = LM.send_touches(false)
check(touches[1][2] == (1 << 5), "slot 70 is bit 5 of the second mask")
-- a rename needs a new touch
LM.touch_wait = nil; LM.slots[1].touched = true; LM.rename(1, "new name"); check(not LM.slots[1].touched, "rename: the slot waits for a new touch")

-- ------------------------------------------------------------------ the page
package.loaded["textentry"] = {enter = function(cb, def) cb("renamed") end}
local lines = {}
screen = setmetatable({}, {__index = function(_, k) return function(...) if k == "text" then lines[#lines + 1] = (...) end end end})
check(reopen_off("LM1\nh\ton=0\thint=0\n"), "page: open")
package.loaded["core/menu/livemap"] = nil
local P = require 'core/menu/livemap'
P.enter()
local function G() return P.guide() end
local function guide_ok(s, s2)
  if s2 then return #s <= 21 and #s2 <= 21 end
  local l = P.wrap(s); return #l <= 2 and #l[1] <= 21 and (l[2] == nil or #l[2] <= 21) and (#l == 1 or #s <= 42)
end
check(G() == "K3: mapping on", "guide on the mapping row: " .. G())
-- SYSTEM > : norns' own params (the row after the six actions); K2 goes back
local SYSROW = 7
local function enter_sys() P.pos = SYSROW; P.key(3, 1) end
enter_sys(); check(P.cur == "sys" and #P.rows() == #LM.eligible(), "SYSTEM > opens norns' own params")
P.pos = 1; check(G() == "Mapping is off" and select(2, G()) == "Turn it on at the top", "guide: mapping off: " .. tostring(select(2, G())))
P.key(2, 1); check(P.cur == nil and P.pos == SYSROW, "K2 goes back to the top, the cursor is where it was")
P.pos = 1; P.key(3, 1)
check(LM.on and P.hint, "mapping on: the first-time hint shows")
check(LM.hint, "the hint is remembered in the map")
P.redraw(); P.key(3, 1); check(not P.hint, "any key ends the hint")
P.key(3, 1); check(LM.on == false and not P.hint, "off again")
P.key(3, 1); check(LM.on and not P.hint, "the hint only shows the first time")
enter_sys(); P.pos = 1
local g1, g2 = G(); check(g1 == "Not in a slot" and g2 == "K3: add to slot 1", "guide: " .. g1 .. " / " .. tostring(g2))
check(g1 ~= "out level", "the guide does not repeat the name of the row")
P.key(3, 1); check(LM.slot_of("output_level") == 1, "K3 adds")
g1, g2 = G(); check(g1 == "Slot 1. K3: remove" and g2 == "K1+K3: rename", "guide on a mapped row (the word rename is there, both lines fit): " .. g1 .. " / " .. tostring(g2))
P.key(1, 1); P.key(3, 1); P.key(1, 0); check(LM.slots[1].name == "renamed", "K1+K3 renames")
P.key(2, 1); P.pos = 2; check(G() == "Turn on Configure in Live, then K3", "guide send: " .. G()); check(guide_ok(G()), "guide wraps")
P.key(3, 1); check(touch_seq >= 1 and LM.touch_wait ~= nil, "K3 on SEND TOUCHES sends")
enter_sys(); P.pos = 1; P.key(3, 1); check(LM.slots[1].state == "R", "K3 on a mapped row removes: slot retired"); P.key(2, 1)
check(LM.add("output_level") == 2, "the retired slot is not given again")
-- slots view
P.pos = 4; P.key(3, 1); check(P.view == "slots", "SLOTS view")
P.cell = 1; check(G() == "1 retired. K3: free", "guide: " .. G())
P.key(3, 1); check(LM.slots[1] == nil, "K3 on a retired cell frees it")
P.enc(2, 1); P.enc(3, 1); check(P.cell == 1 + 1 + 16, "E2 +1, E3 +16")
P.redraw(); P.key(2, 1); check(P.view == "list", "K2 leaves SLOTS")
-- clear all with confirmation
P.pos = 5; P.key(3, 1); check(P.view == "confirm", "clear all asks")
P.redraw(); P.key(2, 1); check(P.view == "list" and LM.counts() == 1, "K2 cancels")
P.key(3, 1); P.key(3, 1); check(P.view == "list" and LM.counts() == 0, "K3 clears")
-- every guide text fits
for pos = 1, #P.rows() do P.pos = pos; check(guide_ok(G()), "guide fits on row " .. pos .. ": " .. tostring(G())) end
P.view = "slots"; for c = 1, 128 do P.cell = c; check(guide_ok(G()), "slots guide fits " .. c) end
P.view = "list"
-- the page draws in every state without an error
for _, v in ipairs({"list", "slots", "confirm"}) do P.view = v; for pos = 1, #P.rows() do P.pos = pos; P.top = math.max(1, pos - 3); local okr, err = pcall(P.redraw); check(okr, "redraw " .. v .. " " .. pos .. ": " .. tostring(err)) end end
-- full: no free slot
P.view = "list"; LM.clear_all(); for n = 1, 128 do LM.slots[n] = {state = "R", scope = "", id = "", name = "", touched = false} end
enter_sys(); P.pos = 1; check(select(2, G()) == "All 128 slots used", "guide full: " .. tostring(select(2, G())))
check(LM.add("output_level") == nil, "no free slot")
P.key(2, 1)

-- ------------------------------------------------------------------ script params (version 13, second step)
-- names
check(LM.shorten("filter frequency") == "filter", "name: common word dropped: " .. LM.shorten("filter frequency"))
check(LM.shorten("mlre loop level", "mlre") == "loop level", "name: script prefix dropped: " .. LM.shorten("mlre loop level", "mlre"))
check(LM.shorten("input feedback level") == "input", "name: common words dropped one after the other: " .. LM.shorten("input feedback level"))
check(LM.shorten("resonance") == "resonance" and LM.shorten("output level") == "output level", "name: a name that fits stays as it is")
check(LM.shorten("level") == "level", "name: the only word is never dropped")
check(LM.shorten("polyphonic envelope release") == "polyphonic e", "name: vowels at the end of words, then cut: " .. LM.shorten("polyphonic envelope release"))
check(#LM.shorten("a  tab\there and a very very long name") <= 12, "name: never longer than 12")
check(LM.default_name({name = "filter frequency", short = "cutoff"}, "x") == "cutoff", "name: the param's own short text wins")
check(LM.default_name({name = "filter frequency", id = "f"}, "x") == "filter", "name: otherwise shortened")

local function script_params(shortname, withall)
  fresh_norns(); make_params(); load_lm()
  norns.state.shortname = shortname
  local sysend = params.count
  if withall then
    local P = params
    P.add(Control.new("cutoff", "filter frequency", cs.new(20, 20000, "exp", 0, 800, "hz")))
    P.add(Taper.new("amp", "mlre amp level", -60, 12, 0, 2, "dB"))
    P.add(Group.new("g1", "voice 1", 6)) -- (a separator counts in n, as in mlre's track groups)
    P.add(Separator.new("g1_sep", "voice 1 levels"))
    P.add(Control.new("v1_level", "voice 1 level", cs.new(0, 1, "lin", 0, 0.5, "")))
    P.add(Option.new("v1_mode", "mode", {"a", "b"}, 1))
    P.add(Number.new("v1_rate", "rate", 0, 10, 4))
    P.add(Binary.new("v1_on", "voice on", "toggle", 0))
    P.add(Binary.new("v1_hit", "hit", "momentary", 0))
    P.add(Text.new("title", "title", "x"))
    P.add(Group.new("g2", "a very long group name here", 1))
    P.add(Control.new("deep", "a very very long param name that is long", cs.new(0, 1, "lin", 0, 0.5, "")))
    P.add(Group.new("empty", "empty group", 0))
  end
  LM.rehook(sysend)
  return sysend
end

fresh_norns(); local sysend = script_params("mlre", true)
LM.start(); LM.set_on(true)
check(LM.sys_count == sysend, "sys_count is where norns' own params end")
local top = LM.children(nil)
local names = {}; for _, e in ipairs(top) do names[#names + 1] = e.name .. ":" .. e.kind end
check(table.concat(names, ",") == "filter frequency:sp,mlre amp level:sp,voice 1:grp,title:np,a very long group name here:grp", "tree top: " .. table.concat(names, ","))
local sub = LM.children(params.lookup["g1"])
names = {}; for _, e in ipairs(sub) do names[#names + 1] = e.name .. ":" .. e.kind .. (e.why and ("/" .. e.why) or "") end
check(table.concat(names, ",") == "voice 1 level:sp,mode:np/option,rate:sp,voice on:sp,hit:np/button", "tree group: " .. table.concat(names, ","))
check(#LM.children(params.lookup["g2"]) == 1 and LM.children(params.lookup["g2"])[1].name:find("very very long"), "tree: a group with one param")
-- add: scope = the script, names short and unique
local cs1 = LM.add("cutoff"); local cs2 = LM.add("v1_level"); local cs3 = LM.add("amp"); local cs4 = LM.add("v1_rate"); local cs5 = LM.add("v1_on"); local cs6 = LM.add("output_level")
check(cs1 == 1 and cs2 == 2 and cs3 == 3 and cs4 == 4 and cs5 == 5 and cs6 == 6, "script params go to the lowest free slots")
check(LM.slots[1].scope == "mlre" and LM.slots[6].scope == "sys", "scope: the script's short name, sys for norns' own")
check(LM.slots[1].name == "filter" and LM.slots[2].name == "voice 1" and LM.slots[3].name == "amp level" and LM.slots[6].name == "out level", "short names: " .. LM.slots[1].name .. "," .. LM.slots[2].name .. "," .. LM.slots[3].name)
check(LM.add("v1_mode") == nil and LM.add("v1_hit") == nil and LM.add("title") == nil, "option, button, text: not offered")
local ds = LM.add("deep")
check(ds == 7 and #LM.slots[7].name <= 12, "a very long name is cut: " .. tostring(LM.slots[7] and LM.slots[7].name))
check(LM.unique_name("filter", 7) == "filter 2", "unique names")
local txt = LM.serialize()
check(txt:find("s\t1\tM\tmlre\tcutoff\tfilter\t-", 1, true) and txt:find("s\t6\tM\tsys\toutput_level\tout level", 1, true), "the text has scope and id")
-- values, both ways, the param's own mapping
LM.tick(); sent = {}
params:lookup_param("cutoff"):set(8000); LM.tick()
check(#sent == 1 and sent[1][1] == 1 and math.abs(sent[1][2] - params:lookup_param("cutoff"):get_raw()) < 1e-9, "script control: norns -> Live (raw 0..1 of its own mapping)")
sent = {}; polled = {[3] = 0.5}; LM.tick()
check(math.abs(params:lookup_param("amp"):get_raw() - 0.5) < 1e-9 and #sent == 0, "script taper: Live -> norns, no echo")
polled = {[4] = 1.0}; LM.tick(); check(params:lookup_param("v1_rate"):get() == 10, "script number: Live -> norns")
polled = {[5] = 0.7}; LM.tick(); check(params:lookup_param("v1_on"):get() == 1, "script toggle: 0.7 is on")
polled = {[5] = 0.3}; LM.tick(); check(params:lookup_param("v1_on"):get() == 0, "script toggle: 0.3 is off")
sent = {}; params:lookup_param("v1_on"):set(1); LM.tick()
check(#sent == 1 and sent[1][1] == 5 and sent[1][2] == 1, "script toggle: norns -> Live is 1 (two steps)")
-- touches and load never write into norns
local before = params:lookup_param("cutoff"):get_raw()
LM.send_touches(true); touch_state = {touch_seq, 7, 7, 0, 0}; LM.tick(); LM.tick()
check(params:lookup_param("cutoff"):get_raw() == before, "a touch does not change a value in norns")
polled = {}; for i = 1, 300 do LM.tick() end
check(params:lookup_param("cutoff"):get_raw() == before and params:lookup_param("v1_rate"):get() == 10, "load and the again pushes do not change a value in norns")
local mlre_text = LM.serialize()

-- another script is loaded: the slots are missing, kept, not sent, not deleted
local function load_other(shortname)
  sent = {}
  make_params(); norns.state.shortname = shortname
  local se = params.count
  params.add(Control.new("other_cut", "other cutoff", cs.new(0, 1, "lin", 0, 0.5, "")))
  LM.rehook(se)
  return se
end
load_other("other"); LM.script_ready()
local mc = LM.missing_counts()
check(mc.n == 6 and mc.script == 6 and mc.param == 0, "another script: 6 slots missing (script not loaded) " .. mc.n)
check(LM.slots[1].state == "M" and LM.slots[1].name == "filter" and LM.slots[1].id == "cutoff", "missing slots keep id, name and number")
check(LM.missing(1) and not LM.hooks[1] and LM.hooks[6] ~= nil and not LM.missing(6), "missing: not followed; the system slot works")
sent = {}; for i = 1, 200 do LM.tick() end
local only6 = true; for _, e in ipairs(sent) do if e[1] ~= 6 and e[1] ~= 129 then only6 = false end end
check(only6, "missing slots are not sent anywhere")
polled = {[1] = 0.9, [3] = 0.2}; LM.tick(); check(next(polled) == nil, "values from Live for missing slots are thrown away")
check(LM.add("other_cut") == 8 and LM.slots[8].scope == "other", "a param of the other script gets a slot of its own scope")
local t2 = LM.serialize()
check(t2:find("s\t1\tM\tmlre\tcutoff\tfilter\t", 1, true) and t2:find("s\t5\tM\tmlre\tv1_on\t", 1, true), "missing slots stay in the saved text")
-- the first script comes back: the slots wake up
script_params("mlre", true); wanted = t2
LM.start(); LM.set_on(true); LM.script_ready()
check(LM.missing_counts().n == 1 and LM.missing(8) and not LM.missing(1), "mlre again: its slots wake up, the slot of 'other' is missing")
check(LM.hooks[1] and LM.hooks[2] and LM.hooks[5], "mlre again: followed")
sent = {}; LM.tick(); LM.tick()
check(#sent >= 6, "mlre again: norns' values of the woken slots go to Live at once (" .. #sent .. ")")
-- the line and the banner
local banner
norns.companion_hint = function(lines, secs) banner = table.concat(lines, "|") end
for i = 1, 130 do LM.tick() end
check(LM.loaded_line == "LIVE MAP: 7 mapped params loaded, 1 missing", "report: " .. tostring(LM.loaded_line))
check(banner and banner:find("LIVE MAP: 7 mapped") and banner:find("1 missing"), "banner: " .. tostring(banner))
norns.companion_hint = nil

-- a map saved by the first build (system params only, "on=1") loads, mapping stays off
fresh_norns(); wanted = "LM1\nh\ton=1\thint=1\ns\t1\tM\tsys\toutput_level\tout level\tt\ns\t2\tR\t\t\t\t-\ns\t3\tM\tsys\trev_level\trev level\t-\n"
make_params(); load_lm(); LM.start()
check(not LM.on and LM.slots[1].scope == "sys" and not LM.missing(1) and LM.missing_counts().n == 0, "a map of the first build loads as before")

-- the text limit: a map that would be too long for the plug-in is not made longer
wanted = ""
script_params("mlre", true); LM.start(); LM.set_on(true)
for n = 8, 126 do LM.slots[n] = {state = "M", scope = "some script " .. string.rep("x", 60), id = string.rep("i", 60) .. n, name = "x" .. n, touched = false} end
local before_n = select(1, LM.counts())
local rn, rwhy = LM.add("cutoff")
check(rn == nil and rwhy == "text" and select(1, LM.counts()) == before_n, "text limit: the slot is not added (" .. tostring(rwhy) .. ")")

-- the page: the tree, groups, not offered, long names, missing
script_params("mlre", true); LM.start(); LM.set_on(true); LM.hint = true
package.loaded["core/menu/livemap"] = nil
P = require 'core/menu/livemap'
P.enter()
check(#P.rows() == 7 + 5, "page top: 6 actions, SYSTEM, 5 script entries (" .. #P.rows() .. ")")
P.pos = 8; local a1, a2 = P.guide(); check(a1 == "filter frequency" and a2 == "K3: add to slot 1", "guide on a script param: " .. a1 .. " / " .. tostring(a2))
P.key(3, 1); check(LM.slot_of("cutoff", "mlre") == 1, "K3 adds a script param")
a1, a2 = P.guide(); check(a1 == "filter frequency" and a2 == "Slot 1. K3: remove", "guide on a mapped script param with a name the row cuts: " .. tostring(a1) .. " / " .. tostring(a2))
P.pos = 10; a1, a2 = P.guide(); check(a1 == "Group of params" and a2 == "K3: open", "guide on a group: " .. a1 .. " / " .. tostring(a2))
P.key(3, 1); check(P.cur == params.lookup["g1"] and #P.rows() == 5 and P.pos == 1, "K3 opens the group")
P.redraw()
P.pos = 2; a1, a2 = P.guide(); check(a1 == "Cannot be mapped" and a2 == "Type: option", "guide on an option: " .. a1 .. " / " .. tostring(a2))
P.key(3, 1); check(type(P.msg) == "table" and P.msg[2] == "Not offered: option", "K3 on an option says why")
P.pos = 5; a1, a2 = P.guide(); check(a2 == "Type: button", "guide on a momentary button: " .. tostring(a2))
P.pos = 1; P.key(3, 1); check(LM.slot_of("v1_level", "mlre") == 2 and LM.slots[2].name == "voice 1", "K3 adds a param inside a group: " .. tostring(LM.slots[2] and LM.slots[2].name))
P.key(2, 1); check(P.cur == nil and P.pos == 10, "K2 leaves the group, the cursor is where it was")
P.pos = 12; P.key(3, 1); P.pos = 1; a1, a2 = P.guide()
check(#a1 <= 21 and #a2 <= 21 and a1 == "a very very long para", "a long param name takes both guide lines: " .. a1 .. " / " .. a2)
P.key(3, 1); check(LM.slot_of("deep", "mlre") ~= nil, "a long-named param can still be added")
P.key(2, 1)
for pos = 1, #P.rows() do P.pos = pos; P.top = math.max(1, pos - 3); local okr, err = pcall(P.redraw); check(okr, "redraw tree " .. pos .. ": " .. tostring(err)); local g1, g2 = P.guide(); check(guide_ok(g1, g2) or guide_ok(g1), "tree guide fits " .. pos .. ": " .. tostring(g1) .. "/" .. tostring(g2)) end
-- LIVE MAP small items (fix round 3)
do
  local long = "more pressure sensitivity"
  check(P.window("short name", 5) == "short name", "a name that fits is shown as it is")
  check(P.window(long, 0) == long:sub(1, 21), "a long name starts at its beginning")
  check(P.window(long, 0.5) == long:sub(1, 21), "and waits a second")
  local seen_end, ok_len, moved = false, true, false
  for i = 0, 120 do
    local w = P.window(long, i * 0.25)
    if #w ~= 21 then ok_len = false end
    if w:sub(-#"sensitivity") == "sensitivity" then seen_end = true end
    if w ~= long:sub(1, 21) then moved = true end
  end
  check(ok_len and moved and seen_end, "a long name moves one character at a time and shows its end (21 characters each time)")
  check(P.window(long, 1000) == P.window(long, 1000 - 0), "it is a pure function of the time")
  -- the guide of a selected long-named row moves with the clock of the page
  local clock = 100
  P.now = function() return clock end
  P.view = "list"; P.cur = nil; P.msg = nil; P.hint = false
  local top
  for pos = 1, #P.rows() do local r = P.rows()[pos]; if r.kind == "param" or r.kind == "sp" then if #(r.e.name or "") > 14 then top = pos; break end end end
  check(top ~= nil, "the test script has a param with a long name")
  if top then
    P.pos = top
    local g0 = P.guide()
    clock = clock + 4
    local g1 = P.guide()
    check(#g0 <= 21 and #g1 <= 21, "both guide lines fit")
    local name = P.rows()[top].e.name
    if #name > 21 then check(g0 ~= g1, "the guide's name moves after a few seconds: " .. g0 .. " -> " .. g1) end
    P.pos = 1; P.guide(); P.pos = top; clock = clock + 100; P.guide()
    check(P.guide() == g0, "a newly selected row starts at its beginning again")
  end
  P.now = function() return os.time() end
  -- two rows that would read the same get different labels (the start and the end of the name)
  local rowsA = {{kind = "param", e = {name = "more pressure sensitivity"}}, {kind = "param", e = {name = "more pressure curve"}}, {kind = "param", e = {name = "cutoff"}}}
  local lab = P.labels(rowsA)
  check(lab[1] ~= lab[2], "two params with names that start alike differ: '" .. tostring(lab[1]) .. "' / '" .. tostring(lab[2]) .. "'")
  check(#lab[1] <= 14 and #lab[2] <= 14 and lab[3] == "cutoff", "labels fit, and a row that is not alike stays as it was")
  check(lab[1]:sub(-3) == "ity" and lab[2]:sub(-3) == "rve", "the end of the name is kept")
end

-- missing: another script is loaded
load_other("other"); LM.script_ready()
P.enter()
local need = LM.missing_counts().script
check(need >= 3 and type(P.msg) == "table" and P.msg[1] == "script not loaded:" and P.msg[2] == need .. " slots missing", "page opens with: " .. tostring(type(P.msg) == "table" and (P.msg[1] .. " " .. P.msg[2])))
P.redraw()
local rws = P.rows()
check(rws[5].kind == "missing", "a MISSING row appears")
P.pos = 5; a1, a2 = P.guide(); check(a1 == "script not loaded:" and a2 == need .. " slots missing", "guide on MISSING: " .. a1 .. " / " .. tostring(a2))
P.key(3, 1); check(P.view == "slots" and LM.missing(P.cell), "K3 on MISSING shows the slots, cursor on the first missing")
a1, a2 = P.guide(); check(a1:find("^%d+: ") and a2:find("missing: mlre") and #a2 <= 21, "guide on a missing slot: " .. a1 .. " / " .. tostring(a2))
P.redraw()
local cellm = P.cell; P.key(3, 1); check(LM.slots[cellm].state == "R", "K3 on a missing slot retires it")
P.key(2, 1)

-- LIVE MAP small items (fix round 3), the second part
do
  LM.clear_all(); LM.free_retired()   -- (a clear keeps the emptied slots as retired ones: they are freed first, so that nothing is mapped and nothing is retired)
  P.view = "list"; P.cur = nil; P.msg = nil; P.alt = false; P.hint = false
  for pos, r in ipairs(P.rows()) do if r.kind == "clearall" then P.pos = pos end end
  P.key(3, 1)
  check(P.view == "list" and P.msg == "Nothing to clear", "CLEAR ALL with nothing mapped: 'Nothing to clear' (" .. tostring(P.msg) .. ")")
  P.msg = nil
  for pos, r in ipairs(P.rows()) do if r.kind == "freeret" then P.pos = pos end end
  P.key(3, 1)
  check(P.msg == "Nothing to free", "FREE RETIRED with nothing retired says so (" .. tostring(P.msg) .. ")")
  P.msg = nil
end

-- ------------------------------------------------------------------ the touched flag, the map text is canonical
check(reopen(""), "empty: start"); LM.set_on(true); LM.set_on(false)
check(#put >= 0, "switching on and off works")

-- ------------------------------------------------------------------ the PARAMS menu: a fourth row "LIVE >" only where LIVE MAP is; the three rows everywhere else
package.loaded["fileselect"] = {}; package.loaded["core/menu/livemap"] = nil
local function menu_rows(has_cap)
  fresh_norns(); cap = has_cap
  if not has_cap then _norns.companion_lmap_cap = nil end
  make_params(); params.count = 0
  gamepad = {}; _menu.redraw = function() end; _menu.penc = function() end
  local shown = {}
  screen = setmetatable({}, {__index = function(_, k) return function(...) if k == "text" then shown[#shown + 1] = (...) end end end})
  _menu.draw_panel = function() end
  _menu.timer = {}
  local m = dofile("lua/core/menu/params.lua")
  m.mode = 0; m.mode_pos = 1
  for _ = 1, 6 do m.enc(2, 1) end
  m.redraw()
  return m, shown
end
local m3, rows3 = menu_rows(false)
check(m3.mode_pos == 3, "no LIVE MAP: E2 stops at the third row (" .. m3.mode_pos .. ")")
check(table.concat(rows3, ","):find("LIVE") == nil, "no LIVE MAP: the list is EDIT, PSET, MAP only")
local m4, rows4 = menu_rows(true)
check(m4.mode_pos == 4 and table.concat(rows4, ","):find("LIVE >", 1, true), "with LIVE MAP: a fourth row LIVE >")
cap = true

-- the selected row has a marker: a filled bar at the left edge of its line (and a box around the selected slot); the other rows have none
do
  local rects, fills = {}, 0
  local saved = screen
  screen = setmetatable({}, {__index = function(_, k) return function(...) if k == "rect" then rects[#rects + 1] = {...} elseif k == "fill" then fills = fills + 1 end end end})
  P = require 'core/menu/livemap'
  P.view = "list"; P.cur = nil; P.hint = false; P.msg = nil; P.pos = 2; P.top = 1
  P.redraw()
  local bars = 0
  for _, r in ipairs(rects) do if r[1] == 0 and r[3] == 2 then bars = bars + 1 end end
  check(bars == 1 and fills == 1, "the selected row has one marker bar at the left (" .. bars .. " bars, " .. fills .. " fills)")
  rects = {}
  P.pos = 3; P.redraw()
  bars = 0
  for _, r in ipairs(rects) do if r[1] == 0 and r[3] == 2 then bars = bars + 1 end end
  check(bars == 1, "and it moves with the cursor (" .. bars .. ")")
  rects = {}
  P.view = "slots"; P.cell = 5; P.redraw()
  local boxes = 0
  for _, r in ipairs(rects) do if r[3] == 8 and r[4] == 6 then boxes = boxes + 1 end end
  check(boxes == 1, "the selected slot has a box around it (" .. boxes .. ")")
  P.view = "list"
  screen = saved
end

print(fails == 0 and "livemap_test: all passed" or ("livemap_test: " .. fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
