-- version 11 (voice outputs of the SINGLE plug-in): the two PARAMS ("voice outputs", "voice out level"), their place in the SOFTCUT group, what their actions send to C, that they are saved with the
-- instance like the MIX levels (norns.state.mix, system.state), and that every other build (no _norns.companion_voice_status) and the two older plug-ins (it says false) get the params and the file as before.
-- run from the repo root: lua5.3 plugin/tests/voice_params_test.lua
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path
inf = math.huge
local fails = 0
local function check(c, what) if not c then fails = fails + 1; print("FAIL " .. what) end end
local function read(p) local f = io.open(p); local d = f and f:read("*a"); if f then f:close() end return d end

local function run(status) -- status: nil (no such C function), false (older plug-ins), true (SINGLE)
  local sent = {}
  _norns = {}
  if status ~= nil then _norns.companion_voice_status = function() return status, 0, 0, 0 end end
  _norns.companion_voice_outputs = function(m, p) sent[#sent + 1] = {m, p} end
  setmetatable(_norns, {__index = function() return function() end end})
  _path = {code = "/c/", data = "/d/", system = "/tmp/voiceparams-" .. tostring(status) .. "/"}
  os.execute("mkdir -p " .. _path.system)
  local vp = {}; for i = 1, 16 do vp[i] = {name = "none"} end
  midi = {vports = vp, update_devices = function() end}; grid = {vports = vp, update_devices = function() end}
  arc = {vports = vp, update_devices = function() end}; hid = {vports = vp, update_devices = function() end}
  for _, k in ipairs({"core/state", "core/audio"}) do package.loaded[k] = nil end
  local st = dofile("lua/core/state.lua")
  for i = 1, 16 do st.clock.midi_out[i] = 0 end
  norns = {state = st}
  local P = {order = {}, byid = {}, groups = {}}
  params = {
    add_group = function(_, id, n) P.order[#P.order + 1] = id; P.groups[id] = n end,
    add_separator = function(_, id) P.order[#P.order + 1] = id end,
    add_control = function(_, id) P.order[#P.order + 1] = id; P.byid[id] = {} end,
    add_option = function(_, id, name, opts, default) P.order[#P.order + 1] = id; P.byid[id] = {name = name, options = opts, default = default} end,
    add_number = function(_, id) P.order[#P.order + 1] = id; P.byid[id] = {} end,
    add_taper = function(_, id) P.order[#P.order + 1] = id; P.byid[id] = {} end,
    add_binary = function(_, id) P.order[#P.order + 1] = id; P.byid[id] = {} end,
    set_action = function(_, id, f) P.byid[id].action = f end,
    set_save = function(_, id, v) P.byid[id].save = v end,
    hide = function() end,
  }
  local Audio = dofile("lua/core/audio.lua")
  Audio.add_params()
  return P, sent, st
end

-- every other build: nothing new
local P, sent, st = run(nil)
check(P.groups.SOFTCUT == 3 and not P.byid.voice_outputs and not P.byid.voice_out_level, "no C function: SOFTCUT has its 3 params and no voice params")
check(st.mix.voice_out == nil and st.mix.voice_post == nil, "no C function: no voice keys in the state")
st.save_state()
check(not read(_path.system .. "system.state"):find("voice", 1, true), "no C function: system.state has no voice line")
check(#sent == 0, "no C function: nothing is sent")
-- the two older plug-ins: the same
P, sent, st = run(false)
check(P.groups.SOFTCUT == 3 and not P.byid.voice_outputs, "older plug-ins: nothing added")
st.save_state()
check(not read(_path.system .. "system.state"):find("voice", 1, true), "older plug-ins: system.state has no voice line")
-- the SINGLE plug-in
P, sent, st = run(true)
check(P.groups.SOFTCUT == 5, "SINGLE: the SOFTCUT group has 5 params (%s)", tostring(P.groups.SOFTCUT))
local i1
for i, id in ipairs(P.order) do if id == "SOFTCUT" then i1 = i end end
check(P.order[i1 + 1] == "cut_input_adc" and P.order[i1 + 3] == "cut_input_tape" and P.order[i1 + 4] == "voice_outputs" and P.order[i1 + 5] == "voice_out_level", "SINGLE: voice outputs and voice out level come after the three softcut inputs, in this order")
local vo, vl = P.byid.voice_outputs, P.byid.voice_out_level
check(vo.name == "voice outputs" and vo.options[1] == "main mix" and vo.options[2] == "separate" and vo.options[3] == "main + out" and #vo.options == 3, "SINGLE: 'voice outputs': main mix, separate, main + out")
check(vo.default == 1, "SINGLE: the default is 'main mix' (nothing changes for anyone who does not touch it)")
check(vl.options[1] == "pre" and vl.options[2] == "post" and #vl.options == 2 and vl.default == 2, "SINGLE: pre, post; the default is post")
check(vo.save == false and vl.save == false, "SINGLE: not saved with a script's pset (like the MIX levels): they live in the instance's state")
check(#sent == 1 and sent[1][1] == 1 and sent[1][2] == 2, "SINGLE: the start values (main mix, post) are sent to C once at start-up")
vo.action(2)
check(sent[#sent][1] == 2 and sent[#sent][2] == 2, "separate -> C gets (2, 2)")
vo.action(3)
check(sent[#sent][1] == 3, "main + out -> C gets 3")
vl.action(1)
check(sent[#sent][1] == 3 and sent[#sent][2] == 1, "pre -> C gets (3, 1)")
st.save_state()
local txt = read(_path.system .. "system.state")
check(txt:find("norns.state.mix.voice_out = 3\n", 1, true) and txt:find("norns.state.mix.voice_post = 1\n", 1, true), "SINGLE: the choice is written with the instance")
-- ... and read back by the next start (system.state is a Lua file that sets the keys)
P, sent, st = run(true)
local chunk = load(txt, "state", "t", setmetatable({norns = norns}, {__index = _G}))
check(chunk ~= nil, "the saved state loads")
local env = setmetatable({}, {__index = _G}); env.norns = {state = st}
local ch2 = load(txt, "state", "t", env); ch2()
check(st.mix.voice_out == 3 and st.mix.voice_post == 1, "SINGLE: read back: separate-mode values come back (%s, %s)", tostring(st.mix.voice_out), tostring(st.mix.voice_post))
-- a state file from before this version (no voice lines) leaves the defaults
P, sent, st = run(true)
local old = txt:gsub("norns%.state%.mix%.voice_[a-z]+ = %d\n", "")
local env2 = setmetatable({}, {__index = _G}); env2.norns = {state = st}
load(old, "state", "t", env2)()
check(st.mix.voice_out == 1 and st.mix.voice_post == 2, "SINGLE: a state file without the voice lines keeps main mix / post")
-- the project's snapshot writes system.state as soon as the choice changes (it watches norns.state.mix every second), so the project carries it without waiting for a script load
do
  P, sent, st = run(true)
  local saves = 0
  st.save_state = function() saves = saves + 1 end
  _norns = {companion_snapshot_put = function() end}
  package.loaded["core/companion_snapshot"] = nil
  local snap = dofile("lua/core/companion_snapshot.lua")
  snap.mix_check(); snap.mix_check()
  check(saves == 0, "snapshot: nothing changed, nothing written")
  st.mix.voice_out = 2
  snap.mix_check()
  check(saves == 1, "snapshot: a changed 'voice outputs' is written at once")
  st.mix.voice_post = 1
  snap.mix_check()
  check(saves == 2, "snapshot: a changed pre/post is written at once")
  snap.mix_check()
  check(saves == 2, "snapshot: and only once")
end
if fails > 0 then print(fails .. " failed"); os.exit(1) end
print("voice params: all passed")
