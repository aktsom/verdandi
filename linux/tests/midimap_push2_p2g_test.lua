-- P2g: the built-in PUSH 2 preset on Windows and Linux is the owner's own mapping (akt01); a "push 2" he saves from the menu wins over it; the plug-in starts with it; devices; the Mac is not touched (midimap_push2_test.lua)
--   NORNS_PLATFORM=windows lua5.3 linux/tests/midimap_push2_p2g_test.lua   (also linux; and with VERDANDI_COMPANION_ACTIVE=1: the plug-in's norns)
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
local fails, checks = 0, 0
local function check(ok, what) checks = checks + 1; if not ok then fails = fails + 1; print("FAIL " .. what) end end
local function eq(a, b, what) check(a == b, what .. ": got " .. tostring(a) .. ", wanted " .. tostring(b)) end
local function slurp(p) local h = real_open(map(p)); if not h then return nil end local c = h:read("a"); h:close(); return c end
util = {scandir = function(dir) local out = {} local p = io.popen("ls -p '" .. map(dir) .. "' 2>/dev/null") for l in p:lines() do out[#out + 1] = l end p:close() return out end,
  clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end}
package.loaded.util = util
local S = require 'core/midimap_settings'
local V = require 'core/midimap_value'
local logs = {}
S.log = function(s) logs[#logs + 1] = s end
local function fresh() logs = {}; os.execute("rm -rf '" .. tmp .. "'/midimap.conf '" .. tmp .. "'/midimap.conf.tmp '" .. tmp .. "'/midimap-presets") end
local PLAT = os.getenv("NORNS_PLATFORM")
local PLUGIN = os.getenv("VERDANDI_COMPANION_ACTIVE") ~= nil
local WANT_DEV = PLUGIN and "Verdandi host" or "ANY" -- (P2i: on Windows the preset picks the Push's (ALL PORTS) entry if a Push 2 is among the devices, else ANY: tested below; this part has no devices)

local function find(name) for _, q in ipairs(S.preset_list()) do if q.name == name then return q end end end
local function count(name) local n = 0 for _, q in ipairs(S.preset_list()) do if S.slug(q.name) == S.slug(name) then n = n + 1 end end return n end

-- the owner's mapping, line by line (the preset he gave as "push 2")
local function compare(where)
  local c = S.state.ctl
  for i, num in ipairs({15, 71, 72}) do
    local x = c["e" .. i]
    eq(x.type, "cc", where .. " e" .. i .. " type"); eq(x.num, num, where .. " e" .. i .. " number"); eq(x.mode, "rel2c", where .. " e" .. i .. " mode"); eq(x.sens, 2, where .. " e" .. i .. " sens"); eq(x.dev, "ANY", where .. " e" .. i .. " dev"); eq(x.ch, 0, where .. " e" .. i .. " ch")
  end
  for i, num in ipairs({9, 102, 103}) do
    local x = c["k" .. i]
    eq(x.type, "cc", where .. " k" .. i .. " type"); eq(x.num, num, where .. " k" .. i .. " number"); eq(x.threshold, 63, where .. " k" .. i .. " threshold"); eq(x.dev, "ANY", where .. " k" .. i .. " dev")
  end
  for i, num in ipairs({75, 76, 77, 78}) do
    local x = c["a" .. i]
    eq(x.type, "cc", where .. " a" .. i .. " type"); eq(x.num, num, where .. " a" .. i .. " number"); eq(x.mode, "rel2c", where .. " a" .. i .. " mode"); eq(x.gain, 14, where .. " a" .. i .. " gain"); eq(x.accel, "low", where .. " a" .. i .. " accel"); eq(x.dev, "ANY", where .. " a" .. i .. " dev")
  end
  eq(c.ak.type, "cc", where .. " ak type"); eq(c.ak.num, 105, where .. " ak number"); eq(c.ak.threshold, 0, where .. " ak threshold"); eq(c.ak.mode, "hold", where .. " ak mode"); eq(c.ak.dev, WANT_DEV, where .. " ak device")
  local steps = {mix = 20, tape = 21, home = 22, params = 23, grid = 106, arc = 24, pin = 25, mute = 27, detach = 26}
  for id, num in pairs(steps) do
    local a = S.state.actions[id]
    eq(a.type, "step", where .. " act." .. id .. " type"); eq(a.num, num, where .. " act." .. id .. " number"); eq(a.mode, "rel2c", where .. " act." .. id .. " mode"); eq(a.dir, "down", where .. " act." .. id .. " dir")
    eq(a.dev, id == "grid" and WANT_DEV or "ANY", where .. " act." .. id .. " device")
  end
  for _, id in ipairs({"input", "maiden", "manual", "fullscreen", "screenshot"}) do eq(S.state.actions[id].type, "none", where .. " act." .. id .. " is none") end
  eq(S.state.global.dev, WANT_DEV, where .. " the top DEVICE row")
end

-- ---- the shipped preset
fresh(); S.load()
if PLUGIN then
  -- a plug-in instance with no midimap.conf starts with PUSH 2 and the settings of the owner's file, saved
  eq(S.state.preset, "PUSH 2", "plug-in: a new instance has PUSH 2"); compare("plug-in, new instance:")
  eq(S.state.global.ch, 1, "plug-in: global channel 1"); eq(S.state.arc_trail, 42, "plug-in: arc trail 42"); eq(S.state.on_clash, "params", "plug-in: on clash params")
  check(S.state.arc_keys == true and S.state.arc_keys_accel == false and S.state.actions_on == true and S.state.arc_drag == "updown", "plug-in: arc keys on, no accel, actions on, drag up/down")
  local text = slurp("/home/we/midimap.conf")
  check(text ~= nil and text:find("preset=PUSH 2", 1, true) and text:find("global.dev=Verdandi host", 1, true) and text:find("global.ch=1", 1, true) and text:find("arc_trail=42", 1, true), "plug-in: midimap.conf was written with it")
  check(V.name_matches(S.state.global.dev, "Verdandi host"), "the device name the plug-in uses matches the host feed's name")
else
  eq(S.state.preset, "NONE", "standalone: a new settings file is still NONE (nothing changes by itself)")
  check(S.select_preset("PUSH 2"), "select PUSH 2"); compare("standalone, selected:")
end
local p = find("PUSH 2")
check(p ~= nil and p.builtin == true and p.akey ~= nil, "PUSH 2 is built in and carries the ARC KEY")
check(S.push2_own_allowed == true, "an own push 2 is allowed here")
eq(S.validate_name("push 2"), "push 2", "the name push 2 can be saved"); check(S.validate_name("NONE") == nil, "NONE is still reserved"); check(S.validate_name("CUSTOM") == nil, "CUSTOM is still reserved")
-- the old values of the Mac are not here
check(S.state.ctl.e1.sens ~= 5 and S.state.ctl.a1.gain ~= 29, "not the old mapping")

-- ---- the owner changes the mapping and saves it as push 2 (the menu item SAVE AS PUSH 2 calls this)
S.set("e1", "num", 20); S.set("a2", "num", 90); S.set_action("mix", "num", 33)
S.state.global.dev = "Other Device"
local ok, why, existing = S.save_preset("push 2", false)
check(ok, "save as push 2 the first time: " .. tostring(why))
local f = slurp("/home/we/midimap-presets/push-2.midimap")
check(f ~= nil, "the preset file push-2.midimap is there")
check(f and f:find("verdandi-midimap-preset=1", 1, true) and f:find("name=push 2", 1, true), "it is a preset file named push 2")
check(f and not f:find("%.dev=") and not f:find("%.ch="), "it has no device and no channel lines")
check(f and f:find("e1.num=20", 1, true) and f:find("a2.num=90", 1, true) and f:find("act.mix.num=33", 1, true) and f:find("ak.num=105", 1, true) and f:find("act.grid.num=106", 1, true), "it has the mapping as it was")
eq(count("push 2"), 1, "one push 2 in the list"); check(find("push 2") ~= nil and find("push 2").builtin == false, "it is the owner's, not the shipped one")
check(find("PUSH 2") == nil or find("PUSH 2").builtin == false, "the shipped one is hidden")
-- a second save asks first
local ok2, why2, ex2 = S.save_preset("push 2", false)
check(not ok2 and why2 == "exists" and ex2 == "push 2", "a second save asks (exists)")
check(S.save_preset("push 2", true), "and overwrites when told to")
-- choosing push 2 gives the saved mapping, and the Push devices
S.select_preset("push 2")
eq(S.state.ctl.e1.num, 20, "choosing push 2: his e1"); eq(S.state.ctl.a2.num, 90, "his a2"); eq(S.state.actions.mix.num, 33, "his mix")
-- (the Linux standalone names no Push: the top row stays as the owner had it, as every preset always did)
local keep = (PLAT == "linux" and not PLUGIN)
eq(S.state.global.dev, keep and "Other Device" or WANT_DEV, "choosing push 2 points the top DEVICE row at the Push"); eq(S.state.ctl.ak.dev, keep and "ANY" or WANT_DEV, "and the ARC KEY"); eq(S.state.actions.grid.dev, keep and "ANY" or WANT_DEV, "and the grid action")
eq(S.state.ctl.e1.dev, "ANY", "everything else stays ANY")
-- it survives reloads (and a later build never rewrites it: the file is only written by the menu)
local before = slurp("/home/we/midimap-presets/push-2.midimap")
S.load()
eq(slurp("/home/we/midimap-presets/push-2.midimap"), before, "a load does not touch the preset file")
eq(count("push 2"), 1, "still one push 2 after a load"); check(find("push 2").builtin == false, "still his")

if PLUGIN then
  -- a plug-in instance whose label is push 2 takes the mapping lines of the preset as they are now; its settings and devices are its own
  S.state.global.ch = 5; S.save()
  local e1 = S.state.ctl.e1.num
  local g = io.open("/home/we/midimap-presets/push-2.midimap", "rb"); local t = g:read("a"); g:close()
  t = t:gsub("e1.num=20", "e1.num=21"); g = io.open("/home/we/midimap-presets/push-2.midimap", "wb"); g:write(t); g:close()
  S.load()
  eq(S.state.ctl.e1.num, 21, "plug-in: an instance with the label push 2 sees the new push 2"); eq(S.state.global.ch, 5, "plug-in: its own channel stays"); eq(S.state.global.dev, WANT_DEV, "plug-in: its device stays")
  -- a changed mapping is CUSTOM and is not overwritten
  S.set("e2", "num", 44)
  eq(S.state.preset, "CUSTOM", "a changed mapping is CUSTOM"); S.load()
  eq(S.state.ctl.e2.num, 44, "plug-in: a CUSTOM mapping is left alone")
end

-- ---- delete his push 2: the shipped one is back
S.select_preset("push 2")
check(S.delete_preset("push 2"), "delete his push 2")
eq(count("push 2"), 1, "one push 2 again"); check(find("PUSH 2") ~= nil and find("PUSH 2").builtin == true, "the shipped one is back")
S.select_preset("PUSH 2"); eq(S.state.ctl.e1.num, 15, "and it is the shipped mapping"); eq(S.state.ctl.a2.num, 76, "a2 76 again")
-- old files of the Mac's name are not special any more: a preset file named push 2 loads (not "ignored")
check(#logs == 0 or not (function() for _, l in ipairs(logs) do if l:find("built%-in name") then return true end end end)(), "no 'is a built-in name' complaint")

-- P2i: the device the PUSH 2 preset picks in the Windows standalone: the Push's (ALL PORTS) entry (the name without the port number), never a numbered port; ANY when no Push 2 is among the devices
if PLAT == "windows" and not PLUGIN then
  local function devs(...) local t = {} for i, n in ipairs({...}) do t[i] = {name = n} end package.loaded['core/midi'] = {devices = t} end
  local function chosen() S.select_preset("PUSH 2"); return S.state.global.dev .. "|" .. S.state.ctl.ak.dev .. "|" .. S.state.actions.grid.dev end
  devs("Ableton Push 2 1", "Ableton Push 2 2", "loopMIDI Port 1", "UC MIDI 1")
  eq(chosen(), "Ableton Push 2|Ableton Push 2|Ableton Push 2", "both ports listed: the preset picks the ALL PORTS entry, not a numbered port")
  eq(S.push2_device(), "Ableton Push 2", "push2_device names the ALL PORTS entry")
  devs("Ableton Push 2 2", "Ableton Push 2 1") -- the other order: the same answer
  eq(chosen(), "Ableton Push 2|Ableton Push 2|Ableton Push 2", "the other order, the same")
  devs("Ableton Push 2 1")
  eq(chosen(), "Ableton Push 2|Ableton Push 2|Ableton Push 2", "one numbered port: the name without the number (it matches that port, and the other if it comes later)")
  devs("Ableton Push 2")
  eq(chosen(), "Ableton Push 2|Ableton Push 2|Ableton Push 2", "a Push named without a number")
  devs("loopMIDI Port 1", "Microsoft GS Wavetable Synth", "UC MIDI 1")
  eq(chosen(), "ANY|ANY|ANY", "no Push 2 among the devices: ANY for the DEVICE row, the ARC KEY and the grid action")
  devs()
  eq(chosen(), "ANY|ANY|ANY", "no devices at all: ANY")
  package.loaded['core/midi'] = nil
  eq(chosen(), "ANY|ANY|ANY", "no MIDI module (a test host): ANY")
  -- the name stored is read as every port of the Push by the layer
  check(V.name_matches("Ableton Push 2", "Ableton Push 2 1") and V.name_matches("Ableton Push 2", "Ableton Push 2 2"), "the stored name matches both ports")
  -- the settings file has no numbered port in it after choosing the preset
  devs("Ableton Push 2 1", "Ableton Push 2 2"); S.select_preset("PUSH 2")
  local text = slurp("/home/we/midimap.conf") or ""
  check(not text:find("Push 2 %d"), "midimap.conf holds no numbered Push port after choosing PUSH 2")
  check(text:find("Ableton Push 2\n", 1, true) ~= nil, "it holds the ALL PORTS name")
end

os.execute("rm -rf '" .. tmp .. "'")
if fails == 0 then print("midimap push2 (P2g, " .. PLAT .. (PLUGIN and ", plug-in" or "") .. "): all " .. checks .. " checks passed") end
os.exit(fails == 0 and 0 or 1)
