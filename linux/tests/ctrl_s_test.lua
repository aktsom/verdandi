-- P2h: Ctrl+S in the plug-in's norns window. run from the repo root:
--   NORNS_PLATFORM=windows NORNS_HARDWARE_KEYS=1 VERDANDI_COMPANION_ACTIVE=1 lua5.3 linux/tests/ctrl_s_test.lua      (the plug-in: the hint, Ctrl+letter does not turn knobs)
--   NORNS_PLATFORM=windows NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/ctrl_s_test.lua                                   (the standalone: nothing changes: Ctrl+S still turns E2, no hint)
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local PLUGIN = os.getenv("VERDANDI_COMPANION_ACTIVE") ~= nil
local fails, n = 0, 0
local function check(ok, what) n = n + 1; if not ok then fails = fails + 1; print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end
screen = setmetatable({text_extents = function(t) return #tostring(t) * 5 end}, {__index = function() return function() end end})
local log, hints = {}, {}
_norns = {key = function(a, z) log[#log + 1] = "key:" .. a .. ":" .. z end, enc = function(a, d) log[#log + 1] = "enc:" .. a .. ":" .. d end, show_control = function() end}
_menu = {mode = false, redraw = function() end, set_page = function() end, set_mode = function() end, goto_panel = function() end, keycode = function() end, keychar = function() end}
_path = {keyboard_layout = "/nonexistent/keyboard.layout"}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
package.loaded.util = util
norns = {none = function() end}
if PLUGIN then norns.companion_hint = function(lines, secs) hints[#hints + 1] = table.concat(lines, " ") .. "|" .. secs end end
require 'core/keyboard'
local function code(name) for k, v in pairs(keyboard.codes) do if v == name then return k end end error("no code " .. name) end
local function send(name, value) keyboard.process(1, code(name), value) end
local function run(fn) log = {}; fn(); return table.concat(log, " ") end
keyboard.clear(); keyboard.hardware_keys = true

-- no Ctrl: the keys are as always, in both
eq(run(function() send("S", 1) end), "enc:2:1", "S turns E2"); send("S", 0)
eq(#hints, 0, "no hint without Ctrl")
for _, k in ipairs({"Q", "W", "A", "Z", "X"}) do
  eq(run(function() send(k, 1) end) ~= "", true, k .. " turns a knob without Ctrl"); send(k, 0)
end
eq(run(function() send("2", 1) end), "key:2:1", "2 is K2"); send("2", 0)

send("LEFTCTRL", 1)
if PLUGIN then
  eq(run(function() send("S", 1) end), "", "plug-in: Ctrl+S does not turn E2")
  eq(#hints, 1, "plug-in: Ctrl+S shows the box once")
  eq(hints[1], "NOT SAVED. CLICK IN LIVE, THEN PRESS CTRL+S|5", "plug-in: the text and 5 seconds")
  send("S", 2); send("S", 0)
  eq(#hints, 1, "plug-in: a repeat or a release does not show it again")
  for _, k in ipairs({"Q", "W", "A", "Z", "X"}) do
    eq(run(function() send(k, 1) end), "", "plug-in: Ctrl+" .. k .. " does not turn a knob"); send(k, 0)
  end
  eq(run(function() send("2", 1) end), "key:2:1", "plug-in: Ctrl+2 is still K2 (only the letter knob keys are Live's)"); send("2", 0)
  eq(run(function() send("UP", 1) end), "enc:2:-1", "plug-in: Ctrl+Up is still E2"); send("UP", 0)
  send("RIGHTCTRL", 1); send("LEFTCTRL", 0)
  eq(run(function() send("S", 1) end), "", "plug-in: the right Ctrl too"); send("S", 0)
  eq(#hints, 2, "plug-in: the right Ctrl shows the box")
  send("RIGHTCTRL", 0)
  eq(run(function() send("S", 1) end), "enc:2:1", "plug-in: without Ctrl S turns E2 again"); send("S", 0)
else
  eq(run(function() send("S", 1) end), "enc:2:1", "standalone: Ctrl+S still turns E2 (the standalone's keys are unchanged)"); send("S", 0)
  eq(#hints, 0, "standalone: no hint")
  eq(run(function() send("Q", 1) end), "enc:1:-1", "standalone: Ctrl+Q still turns E1"); send("Q", 0)
end
print(string.format("ctrl_s_test (%s): %d checks, %d failed", PLUGIN and "plug-in" or "standalone", n, fails))
os.exit(fails == 0 and 0 or 1)
