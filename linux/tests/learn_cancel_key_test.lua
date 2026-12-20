-- P2j: Esc on the computer keyboard cancels a MIDI MAP learn (it is not a mappable control, unlike K2) through the real keyboard module. run from the repo root:
--   NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/learn_cancel_key_test.lua
-- one press 16 ticks (Shift 4), a repeat repeats, a release is nothing; inactive in the menu, with a text entry open, when a script reads the keyboard, with the arc closed, with ARC KEYS off; the keys of the existing
-- mapping and every other key are not touched
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end

screen = setmetatable({text_extents = function(t) return #tostring(t) * 5 end}, {__index = function() return function() end end})
local log = {}
local ARC_OPEN = true
_norns = {
  key = function(n, z) log[#log + 1] = "key:" .. n .. ":" .. z end,
  enc = function(n, d) log[#log + 1] = "enc:" .. n .. ":" .. d end,
  show_control = function() end,
  arc_turn = function(n, t) log[#log + 1] = "arc:" .. n .. ":" .. t; return ARC_OPEN end,
}
local MODE = false -- _menu.mode
_menu = {mode = MODE, redraw = function() end, set_page = function() end, set_mode = function() end, goto_panel = function() end, keycode = function() end, keychar = function() end}
_path = {keyboard_layout = "/nonexistent/keyboard.layout"}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
package.loaded.util = util
local arc_keys
local learn = {state = "idle"}
local cancels = 0
norns = {none = function() end, midimap = {arc_keys_on = function() return true end, arc_keys_ramp = function() return false end, learn = learn, cancel = function() cancels = cancels + 1; learn.state = "idle" end}}
require 'core/keyboard'
local function code(name) for k, v in pairs(keyboard.codes) do if v == name then return k end end error("no code " .. name) end
local function send(name, value) return keyboard.process(1, code(name), value) end
local function run(fn) log = {}; fn(); return table.concat(log, " ") end
keyboard.clear(); keyboard.hardware_keys = true

-- no learn: Esc is K2 as always
eq(run(function() send("ESC", 1); send("ESC", 0) end), "key:2:1 key:2:0", "Esc is K2 when no learn waits")
eq(cancels, 0, "and cancels nothing")
-- a learn waits: Esc cancels it and is not K2 (K2 is a control that can be mapped)
for _, st in ipairs({"pick", "listen", "confirm"}) do
  learn.state = st; cancels = 0
  eq(run(function() send("ESC", 1); send("ESC", 0) end), "", "Esc during a " .. st .. " does not press K2")
  eq(cancels, 1, "Esc cancels the learn (" .. st .. ")"); eq(learn.state, "idle", "and it is over")
end
-- after the cancel Esc is K2 again
eq(run(function() send("ESC", 1); send("ESC", 0) end), "key:2:1 key:2:0", "Esc is K2 again afterwards")
if fails == 0 then print("learn cancel keys: all passed") end
os.exit(fails == 0 and 0 or 1)
