-- S3 (D-S3-1): the monitor level of the plug-in's norns. Default -inf in the plug-in only (VERDANDI_COMPANION_ACTIVE); a level that was saved wins on load; -inf survives a save and a load (startup.lua defines inf); the standalone/hardware text of system.state is unchanged. Run: lua5.3 plugin/tests/monitor_state_test.lua (from the repository root)
inf = math.huge -- (lua/core/startup.lua defines it: the file writes -inf)
local fails = 0
local function check(c, what) if not c then fails = fails + 1; print("FAIL " .. what) end end

local function fresh(env)
  local real = os.getenv
  os.getenv = function(k) if k == "VERDANDI_COMPANION_ACTIVE" then return env and "1" or nil end return real(k) end
  _path = {code = "/c/", data = "/d/", system = "/tmp/monstate-" .. (env and "p" or "s") .. "/"}
  os.execute("mkdir -p " .. _path.system)
  local vp = {}; for i = 1, 16 do vp[i] = {name = "none"} end
  midi = {vports = vp, update_devices = function() end}
  grid = {vports = vp, update_devices = function() end}
  arc = {vports = vp, update_devices = function() end}
  hid = {vports = vp, update_devices = function() end}
  package.loaded["core/state"] = nil
  local st = dofile("lua/core/state.lua")
  for i = 1, 16 do st.clock.midi_out[i] = 0 end -- (the clock module fills these on a real norns)
  norns = {state = st}
  os.getenv = real
  return st
end
local function fill(s) for i = 1, 16 do s.clock.midi_out[i] = 0 end return s end
local function read(p) local f = io.open(p); local d = f and f:read("*a"); if f then f:close() end return d end

-- the standalone / hardware: 0 dB, and the file says 0 as before
local st = fresh(false)
check(st.mix.monitor == 0, "standalone: monitor default is 0")
os.getenv = (function(real) return function(k) if k == "VERDANDI_COMPANION_ACTIVE" then return nil end return real(k) end end)(os.getenv)
st.mix.monitor = -math.huge
st.save_state()
local txt = read(_path.system .. "system.state")
check(txt and txt:find("norns.state.mix.monitor = -inf", 1, true), "standalone: the file text is exactly what it always was (-inf is written as before)")
st.mix.monitor = -6
st.save_state()
check(read(_path.system .. "system.state"):find("norns.state.mix.monitor = -6\n", 1, true), "standalone: -6 is written as -6")

-- the plug-in
local real_getenv = os.getenv
os.getenv = function(k) if k == "VERDANDI_COMPANION_ACTIVE" then return "1" end return real_getenv(k) end
package.loaded["core/state"] = nil
st = fill(dofile("lua/core/state.lua")); norns = {state = st}
check(st.mix.monitor == -math.huge, "plug-in: a new instance starts with the monitor at -inf")
st.save_state()
txt = read(_path.system .. "system.state")
check(txt:find("norns.state.mix.monitor = -inf", 1, true), "plug-in: -inf is written the way norns always writes it")
-- loads back: still -inf
st.mix.monitor = 0
dofile(_path.system .. "system.state")
check(st.mix.monitor == -math.huge, "plug-in: the file loads and gives -inf back")
-- the owner set -9 dB: saved, and a fresh instance (a loaded project) reads -9, not -inf
st.mix.monitor = -9
st.save_state()
package.loaded["core/state"] = nil
local st2 = fill(dofile("lua/core/state.lua")); norns = {state = st2}
check(st2.mix.monitor == -math.huge, "plug-in: a fresh module starts at -inf ...")
dofile(_path.system .. "system.state")
check(st2.mix.monitor == -9, "plug-in: ... and the saved -9 dB wins when the project's state is read (state.resume does this dofile)")
-- the owner set 0 dB: also kept
st2.mix.monitor = 0
st2.save_state()
local st3 = (function() package.loaded["core/state"] = nil; return fill(dofile("lua/core/state.lua")) end)(); norns = {state = st3}
dofile(_path.system .. "system.state")
check(st3.mix.monitor == 0, "plug-in: a monitor set to 0 dB on purpose is kept as 0 dB")
-- every level that can be -inf loads
for _, k in ipairs({"output", "input", "engine", "cut", "tape"}) do st3.mix[k] = -math.huge end
st3.save_state()
local st4 = (function() package.loaded["core/state"] = nil; return fill(dofile("lua/core/state.lua")) end)(); norns = {state = st4}
check(pcall(dofile, _path.system .. "system.state") and st4.mix.output == -math.huge and st4.mix.tape == -math.huge, "plug-in: other levels at -inf load too (the file is not lost)")

-- the snapshot's watcher writes system.state when a level changes (and not when nothing changed)
package.loaded["core/state"] = nil
st = dofile("lua/core/state.lua"); norns = {state = st}
local saves = 0
st.save_state = function() saves = saves + 1 end
_norns = {companion_snapshot_put = function() end}
package.loaded["core/companion_snapshot"] = nil
local ok, snap = pcall(dofile, "lua/core/companion_snapshot.lua")
if ok and type(snap) == "table" and snap.mix_check then
  snap.mix_check(); check(saves == 0, "snapshot: the first look only remembers the levels")
  snap.mix_check(); check(saves == 0, "snapshot: nothing changed, nothing is written")
  st.mix.monitor = -12
  snap.mix_check(); check(saves == 1, "snapshot: a changed level is written at once")
  snap.mix_check(); check(saves == 1, "snapshot: and only once")
else
  print("(snapshot module not loadable here: " .. tostring(snap) .. ")"); fails = fails + 1
end

if fails > 0 then print(fails .. " failed"); os.exit(1) end
print("monitor_state_test: all passed")
