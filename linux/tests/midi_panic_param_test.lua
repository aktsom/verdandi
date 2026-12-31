-- MIDI PANIC as a norns system param (the plug-in's norns only): "MIDI PANIC" sits directly below the CLOCK group, is a trigger-type param, K3 (params:delta) fires _norns.midi_panic once,
-- it can be mapped (allow_pmap), is never saved, and without _norns.midi_panic (macOS, Linux, the standalone) the param is not there at all. Run from the repo root:  lua5.3 linux/tests/midi_panic_param_test.lua
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end

local function fresh(with_panic, fired)
  for _, k in ipairs({"core/clock", "core/paramset", "paramset", "clock"}) do package.loaded[k] = nil end
  util = dofile("lua/lib/util.lua")
  package.loaded.util = util
  tab = dofile("lua/lib/tabutil.lua")
  package.loaded.tabutil = tab
  midi = {vports = {}, update_clock_receive = function() end}
  for i = 1, 16 do midi.vports[i] = {name = "none", connected = false, clock = function() end} end
  norns = {pmap = {data = {}, rev = {}}, state = {clock = {source = 1, tempo = 90, link_quantum = 4, link_start_stop_sync = 1, midi_out = {}, midi_in = 1, crow_out = 1, crow_out_div = 4, crow_in_div = 4}}}
  _norns = {clock = {}}
  setmetatable(_norns, {__index = function(_, k) if k == "midi_panic" then return with_panic and function() fired[#fired + 1] = true end or nil end return function() end end})
  _menu = {rebuild_params = function() end, binarystates = {triggered = {}, on = {}}}
  crow = {output = {}}
  local paramset = dofile("lua/core/paramset.lua")
  params = paramset.new()
  clock = dofile("lua/core/clock.lua")
  clock.run = function() return 1 end
  clock.link = clock.link or {}
  clock.internal = clock.internal or {}
  clock.add_params()
end

local fired = {}
fresh(true, fired)
local i = params.lookup["midi_panic"]
check(i ~= nil, "the param exists in the plug-in")
-- directly below the CLOCK group: the group's own count says where it ends
local g = params.lookup["clock_source"] - 1
check(params.params[g].t == params.tGROUP and params.params[g].name == "CLOCK", "the CLOCK group is where it was")
check(i == g + params.params[g].n + 1, "MIDI PANIC is the row right after the group's last param (" .. tostring(i) .. " vs " .. tostring(g + params.params[g].n + 1) .. ")")
check(params.params[i].t == params.tBINARY and params.params[i].behavior == "trigger", "a trigger-type param")
check(params:get_name(i) == "MIDI PANIC", "its name")
check(params:get_allow_pmap(i) == true, "it can be mapped in PARAMS > MAP")
check(params.params[i].save == false, "it is never saved with a pset")
check(not params.hidden[i], "it is visible")
params:delta(i, 1)
check(#fired == 1, "K3 (delta) fires the panic once (" .. #fired .. ")")
params:set("midi_panic", 1)
check(#fired == 2, "a mapped controller (set) fires it too")
params:set("midi_panic", 0)
check(#fired == 2, "a value of 0 does nothing")
check(params:get("midi_panic") == 0, "the value goes back to 0 after a press")

-- no _norns.midi_panic (macOS, Linux, the standalone): no such param, the CLOCK group is as it was
local fired2 = {}
fresh(false, fired2)
check(params.lookup["midi_panic"] == nil, "without the function there is no param")
check(#fired2 == 0, "and nothing fired")

print(fails == 0 and "midi_panic_param_test: all passed" or ("midi_panic_param_test: " .. fails .. " FAILED"))
os.exit(fails == 0 and 0 or 1)
