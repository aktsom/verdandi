-- M51: a script that wraps _norns.midi.event (cheat codes 2's passthrough) leaves nothing behind (lua/core/script.lua). run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/midi_event_restore_test.lua   (also windows; with NORNS_PLATFORM unset = the Mac: unchanged)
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
local metros = {}
metro = {free_all = function() metros = {} calls[#calls + 1] = "metro.free_all" end,
  init = function(f, t, n) local m = {f = f, t = t, running = false, start = function(self) self.running = true end, stop = function(self) self.running = false end} metros[#metros + 1] = m return m end}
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


local mac = os.getenv("NORNS_PLATFORM") == nil
-- the handler as midi.lua defines it, and a script that wraps it like the passthrough library (its wrapper uses a global of the script, nil after the clear)
BASE_CALLS = 0
_norns.midi = {event = function(id, data) BASE_CALLS = BASE_CALLS + 1 end}
local base = _norns.midi.event
local wrapper = script("wrapper", [[
engine.name = "EngA"
PT = {passed = 0}
local prev = _norns.midi.event
_norns.midi.event = function(id, data)
  prev(id, data)
  PT.passed = PT.passed + 1   -- PT is the script's global: nil once the script is closed
end
]])
local function send(n)
  local errs = 0
  for i = 1, n do
    local ok = pcall(_norns.midi.event, 1, {144, 60, 100})
    if not ok then errs = errs + 1 end
  end
  return errs
end

Script.load(wrapper)
_norns.report.did_engine_load()
check(_norns.midi.event ~= base, "the script's wrapper is not installed while it runs (the test setup is wrong)")
BASE_CALLS = 0
check(send(5) == 0 and BASE_CALLS == 5, "while the script runs the events pass through its wrapper")
Script.clear() -- the script is closed
if mac then
  check(_norns.midi.event ~= base, "the Mac: nothing changed, the wrapper stays (as upstream)")
else
  check(_norns.midi.event == base, "after the close the handler is not the one from before the script")
  BASE_CALLS = 0
  check(send(100) == 0, "MIDI events after the close raise errors (the flood on the matron list)")
  check(BASE_CALLS == 100, "the events do not reach the handler that was there before")
  -- reopen twice: the wrappers do not stack
  Script.load(wrapper); _norns.report.did_engine_load()
  Script.clear()
  Script.load(wrapper); _norns.report.did_engine_load()
  BASE_CALLS = 0
  check(send(1) == 0 and BASE_CALLS == 1 and PT.passed >= 1, "after opening it twice an event reaches the base handler " .. BASE_CALLS .. " times")
  -- one wrapper only: count how deep it is by the script's own counter
  PT.passed = 0
  send(3)
  check(PT.passed == 3, "stacked wrappers: the script's wrapper counted " .. PT.passed .. " for 3 events")
  -- a failed load (a script that wraps and then fails) leaves nothing either
  local failing = script("failing", 'local prev = _norns.midi.event\n_norns.midi.event = function(id, data) prev(id, data) NOPE.x = 1 end\nerror("boom after the wrapper")\n')
  Script.clear()
  Script.load(failing)
  check(_norns.midi.event == base, "a load that fails after wrapping leaves its wrapper behind")
  check(send(10) == 0, "events after a failed load raise errors")
  -- a mod that wrapped the handler at start (before any script ran) is part of "before": it is kept
  Script.clear()
  Script.midi_event_pre = nil -- as at a fresh start
  local mod_calls = 0
  local before_mod = _norns.midi.event
  _norns.midi.event = function(id, data) mod_calls = mod_calls + 1 return before_mod(id, data) end
  local mod_handler = _norns.midi.event
  Script.load(wrapper); _norns.report.did_engine_load()
  Script.clear()
  check(_norns.midi.event == mod_handler, "a handler that was in place before the script (a mod) is not kept")
  check(send(4) == 0 and mod_calls == 4, "the mod's handler no longer works after a close")
end
if fails == 0 then real_print("midi_event_restore: passed") else real_print("midi_event_restore: " .. fails .. " failures") end
os.exit(fails == 0 and 0 or 1)
