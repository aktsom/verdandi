-- M51: the load watchdog's metro is given back when the load finishes (lua/core/script.lua): a script has the 30 metros of upstream norns, not 29. run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/metro_watchdog_test.lua   (also windows; with NORNS_PLATFORM unset = the Mac: no watchdog metro at all)
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local fails = 0
local real_print = print
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
local printed = {}
print = function(...) local t = {} for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end printed[#printed + 1] = table.concat(t, " ") end
local function logged(part) for _, l in ipairs(printed) do if l:find(part, 1, true) then return true end end return false end
local function count_logged(part) local n = 0 for _, l in ipairs(printed) do if l:find(part, 1, true) then n = n + 1 end end return n end

local tmp = os.tmpname(); os.remove(tmp); os.execute("mkdir -p " .. tmp)
local function script(name, body) local f = io.open(tmp .. "/" .. name .. ".lua", "w") f:write(body) f:close() return tmp .. "/" .. name .. ".lua" end
local good_a = script("a", 'engine.name = "EngA"\ninit = function() INIT_LOG[#INIT_LOG + 1] = "a" end\n')
local good_b = script("b", 'engine.name = "EngB"\ninit = function() INIT_LOG[#INIT_LOG + 1] = "b" end\n')
local bad = script("bad", 'this is not lua\n')

tab = require 'tabutil'
util = {file_exists = function(p) local f = io.open(p, "r") if f then f:close() return true end return false end, make_dir = function() end,
  time = function() return NOW end, clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end, string_starts = function(s, p) return s:sub(1, #p) == p end}
package.loaded.util = util
NOW = 100
INIT_LOG = {}
local calls = {}
local function rec(n) return function(...) calls[#calls + 1] = n end end
_path = {dust = tmp .. "/", code = tmp .. "/", data = tmp .. "/data/"}
_norns = {report = {}, free_engine = rec("free_engine"), load_engine = function(name) calls[#calls + 1] = "load_engine:" .. name end, execute = function() end}
norns = {none = function() end, blank = function() end, enc = {accel = rec("enc.accel"), sens = rec("enc.sens")},
  state = {save = rec("state.save"), resume = function() end}, version = {update = 999}, crow = {init = rec("crow.init")},
  pmap = {clear = rec("pmap.clear"), read = rec("pmap.read")}, menu = {status = function() return false end}, scripterror = function(m) calls[#calls + 1] = "scripterror:" .. tostring(m) end,
  try = function(f, msg) local ok, err = pcall(f) if not ok then print("### " .. msg .. ": " .. tostring(err)) end return ok end,
  init_done = function() end, script = {}}
_norns.screen_save = function() end; _norns.screen_restore = function() end
json, _json = nil, {}
grid = {cleanup = rec("grid.cleanup")}; arc = {cleanup = rec("arc.cleanup")}; midi = {cleanup = rec("midi.cleanup")}; hid = {cleanup = rec("hid.cleanup")}; osc = {cleanup = rec("osc.cleanup")}
_norns.metro_start = function() end; _norns.metro_stop = function() end; _norns.metro_set_time = function() end
metro = require 'core/metro' -- the real one: the pool of 30 script metros
clock = {cleanup = rec("clock.cleanup"), add_params = rec("clock.add_params")}
poll = {clear_all = rec("poll.clear_all")}; softcut = {reset = rec("softcut.reset")}
audio = {routing_is_altered = function() return false end, add_params = rec("audio.add_params")}
keyboard = {clear = rec("keyboard.clear")}; gamepad = {clear = rec("gamepad.clear")}
params = {clear = rec("params.clear"), string = function() return "internal" end, name = nil}
screen = setmetatable({}, {__index = function() return function() end end})
local hook = require 'core/hook'
engine = tab.readonly{table = require 'core/engine', except = {'name'}} -- as lua/core/startup.lua makes it: only `name` can be set
local Script = require 'core/script'
norns.script = Script
local function reset() calls = {}; printed = {}; INIT_LOG = {} end
local function has(name) for _, c in ipairs(calls) do if c == name then return true end end return false end
local function n_calls(name) local n = 0 for _, c in ipairs(calls) do if c == name then n = n + 1 end end return n end


local function free_count() local n = 0 for i = 1, metro.num_script_metros do if metro.available[i] then n = n + 1 end end return n end
local mac = os.getenv("NORNS_PLATFORM") == nil
check(free_count() == 30, "before anything all 30 script metros are free (" .. free_count() .. ")")

Script.load(good_a)
if not mac then check(free_count() == 29, "while the engine is loading the watchdog holds one metro (" .. free_count() .. ")") end
_norns.report.did_engine_load()
check(INIT_LOG[#INIT_LOG] == "a", "the script started")
check(free_count() == 30, "after the load the script has all 30 metros (" .. free_count() .. " free)")
local got = {}
for i = 1, 30 do got[i] = metro.init(function() end, 1, -1) end
check(got[30] ~= nil, "the script could take 30 metros")
check(metro.init(function() end, 1, -1) == nil, "a 31st is refused (the pool is not larger than upstream's)")
-- a load that is cancelled (a second load while the first waits for its engine) gives it back too
Script.clear()
check(free_count() == 30, "after a clear all 30 are free (" .. free_count() .. ")")
Script.load(good_a)
Script.load_stop()
check(free_count() == 30, "load_stop gives the watchdog's metro back (" .. free_count() .. ")")
Script.load(good_b); _norns.report.did_engine_load()
Script.load(good_a); _norns.report.did_engine_load()
check(free_count() == 30, "after two loads one after the other all 30 are free (" .. free_count() .. ")")
-- M62: a script that is loaded or unloaded stops every wheel trail of the arc window (ARC TRAIL 64 never ends by itself: it must not run on into the next script). the call is made on every clear, an error in it never stops the load
local trail_stops = 0
_norns.arc_trail_stop = function() trail_stops = trail_stops + 1 end
Script.load(good_b); _norns.report.did_engine_load()
check(trail_stops >= 1, "loading a script stops the trails (" .. trail_stops .. ")")
trail_stops = 0
Script.clear()
check(trail_stops == 1, "unloading a script (clear) stops the trails once (" .. trail_stops .. ")")
_norns.arc_trail_stop = function() error("boom") end
Script.load(good_a); _norns.report.did_engine_load()
check(INIT_LOG[#INIT_LOG] == "a", "an error in the stop does not stop the load")
_norns.arc_trail_stop = nil
Script.load(good_b); _norns.report.did_engine_load()
check(INIT_LOG[#INIT_LOG] == "b", "a build without the call (the Mac in older builds) loads as before")
if fails == 0 then real_print("metro_watchdog: passed") else real_print("metro_watchdog: " .. fails .. " failures") end
os.exit(fails == 0 and 0 or 1)
