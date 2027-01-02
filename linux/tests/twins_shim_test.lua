-- lua/core/twins_shim.lua against a STAND-IN for twins' installer (the real one is not in this repository: twins has no licence). The stand-in asks the same three kinds of command, with the same marker strings,
-- and has the same interface (ok, busy, draw, key, check). TWINS_REAL_INSTALLER=<path> runs the same checks against the real file (done by hand, never committed).
package.path = "lua/?.lua;" .. package.path
local fails = 0
local function check(c, m) if c then print("ok   " .. m) else print("FAIL " .. m); fails = fails + 1 end end

local tmp = os.tmpname(); os.remove(tmp); os.execute("mkdir -p " .. tmp .. "/state " .. tmp .. "/script/lib/plugin/x86_64")
local function wr(p, s) local f = assert(io.open(p, "wb")); f:write(s); f:close() end
wr(tmp .. "/script/lib/plugin/Twins.cpp", "x"); wr(tmp .. "/script/lib/plugin/x86_64/Twins.so.in", "so")
local function status(t) local s = ""; for k, v in pairs(t) do s = s .. k .. "=" .. v .. "\n" end; wr(tmp .. "/state/status.txt", s) end

local STAND_IN = [=[
local I = {ok = false}
local OUT, ROOT = "/home/we/.local/share/SuperCollider/Extensions/twins", norns.state.path:gsub("/$", "")
local ARCH = {["2:62"] = "x86_64"}
local state, note, so = nil, nil, nil
local function sh(cmd) return (util.os_capture(cmd .. " 2>/dev/null", true) or "") end
local function find()
  local b = {}
  for v in sh('od -An -tu1 -N20 "$(command -v scsynth)"'):gmatch("%d+") do b[#b + 1] = v end
  local arch = #b >= 20 and ARCH[b[5] .. ":" .. b[19]]
  so = arch and ROOT .. "/lib/plugin/" .. arch .. "/Twins.so.in"
  if not so or not util.file_exists(so) then so, state, note = nil, "failed", {"Unsupported System", "no plugin for this processor"} return end
  I.ok = sh(("cmp -s '%s/lib/plugin/Twins.sc.in' '%s/Twins.sc' && cmp -s '%s' '%s/Twins.so' && echo ok"):format(ROOT, OUT, so, OUT)):match("ok") ~= nil
  if not I.ok then state = "missing" end
end
local function install()
  state = "installing"
  norns.system_cmd(([[if python3 -c 'import ctypes,sys; ctypes.CDLL(sys.argv[1])' '%s' 2>&1; then cp '%s/lib/plugin/Twins.sc.in' '%s/Twins.sc' && cp '%s' '%s/Twins.so' && echo installed; fi; echo _done_]]):format(so, ROOT, OUT, so, OUT), function(out)
    if tostring(out):match("installed") then state = "restart" else state, note = "failed", {"Install Failed", "see maiden for details"} end
  end)
end
function I.busy() return not I.ok or state ~= nil end
function I.key(n, z)
  if z ~= 1 then return end
  if n == 3 then
    if state == "missing" or (state == "failed" and so) then install()
    elseif state == "restart" then state = "restarting"; os.execute("true") return end
  end
end
function I.draw() screen.clear() screen.text_center("REAL:" .. tostring(state)) screen.update() end
function I.state() return state end
find()
return I
]=]
local ipath = tmp .. "/script/lib/installer.lua"
wr(ipath, os.getenv("TWINS_REAL_INSTALLER") and assert(io.open(os.getenv("TWINS_REAL_INSTALLER"), "rb")):read("a") or STAND_IN)

-- the norns of the test
local drawn, cmds, timers = {}, {}, {}
_G.screen = { clear = function() drawn = {} end, level = function() end, move = function() end, text_center = function(s) drawn[#drawn + 1] = s end, update = function() end }
_G.clock = { run = function(f) timers[#timers + 1] = f end, sleep = function() end }
_G.util = { file_exists = function(p) local f = io.open(p, "rb"); if f then f:close() return true end return false end, os_capture = function(c) cmds[#cmds + 1] = "REALCAPTURE " .. c; return "" end }
_G._path = { data = "/home/we/dust/data/" }
_G.norns = { state = { path = tmp .. "/script/" }, system_cmd = function(c, cb) cmds[#cmds + 1] = c; norns._cb = cb end, rerun = function() end }
local function tick() local t = timers; timers = {}; for _, f in ipairs(t) do f() end end

local shim = require("core/twins_shim")
local function setenv_none() end
-- not active without the environment
check(shim.wants("lib/installer") == false, "not active without VERDANDI_TWINS_STATE")

-- the config comes from the environment: the test sets it through a replaced os.getenv
local env = { VERDANDI_TWINS_STATE = tmp .. "/state", VERDANDI_TWINS_TOOL = "C:\\V\\twins\\twins-engine.exe", VERDANDI_TWINS_APP = "C:\\V", VERDANDI_TWINS_HOME = "C:\\H" }
local real_getenv = os.getenv
os.getenv = function(n) return env[n] or real_getenv(n) end
check(shim.wants("lib/installer") == true, "active with the environment and lib/plugin/Twins.cpp")
check(shim.wants("lib/other") == false, "only lib/installer")

-- 1. the engine is built and matches: the real installer is satisfied (I.ok) with no command run on this PC
status({ state = "ok", src = "a", built = "a" })
cmds = {}
local I = shim.load(ipath)
check(I.ok == true, "engine matches: the installer says ok")
check(#cmds == 0, "no shell command was run for the probe and the check (answered by the wrapper)")

-- 2. no engine yet, a build is running: progress message, keys do nothing
status({ state = "building", src = "a", step = "downloading the compiler (3 of 18)", time = tostring(os.time()) })
cmds = {}; timers = {}
I = shim.load(ipath)
check(I.ok == false and I.busy() == true, "not ok while the build runs")
I.draw()
check(drawn[1] == "Building Twins Engine" and drawn[2] == "downloading 3/18", "the screen shows the build progress: " .. tostring(drawn[2]))
I.key(3, 1)
check(#cmds == 0, "K3 does nothing while the build runs")
status({ state = "building", src = "a", step = "compiling the engine (a few minutes)", time = tostring(os.time()) })
tick(); I.draw()
check(drawn[2] == "compiling (a few minutes)", "the progress follows the status: " .. tostring(drawn[2]))
-- the build is done: twins' own install() is asked (K3 synthesised) and answered with "installed": the real restart path
status({ state = "built-restart", src = "a" })
tick()
check(norns._cb ~= nil or #cmds > 0, "the build ended: twins' own install was run")
if norns._cb then -- the install block was answered by the wrapper, which ran the tool (sync) first
  check(cmds[#cmds]:find("sync", 1, true) and cmds[#cmds]:find("twins-engine.exe", 1, true), "the tool was asked to sync: " .. tostring(cmds[#cmds]))
  norns._cb("sync output _done_"); tick()
end
I.draw()
check(drawn[1] == "REAL:restart" or drawn[1] == "Engine Installed", "twins' own restart screen is drawn: " .. tostring(drawn[1]))

-- 3. failure: no internet, K3 = try again runs the tool's start
status({ state = "failed", src = "a", fail_kind = "nonet", detail = "no internet", fail_src = "a" })
cmds = {}; norns._cb = nil
I = shim.load(ipath)
I.draw()
check(drawn[1] == "No Internet" and drawn[3] == "K3: Try again", "no internet: a plain message with K3 to try again")
I.key(3, 1)
check(norns._cb ~= nil and cmds[#cmds]:find(" start ", 1, true), "K3 runs twins-engine start (a new try): " .. tostring(cmds[#cmds]))
status({ state = "needs-build", src = "a", step = "starting the build", time = tostring(os.time()) })
norns._cb("x"); I.draw()
check(drawn[1] == "Building Twins Engine", "a new build: the progress is shown")

-- 3b. a failed COPY: K3 = try again runs sync (retry the copy), not start (a rebuild); every other failure still runs start
status({ state = "failed", src = "a", fail_kind = "copy", detail = "the engine could not be copied", fail_src = "" })
cmds = {}; norns._cb = nil
I = shim.load(ipath)
I.key(3, 1)
check(norns._cb ~= nil and cmds[#cmds]:find(" sync ", 1, true) and not cmds[#cmds]:find(" start ", 1, true), "a failed copy: Try again runs sync: " .. tostring(cmds[#cmds]))
for _, kind in ipairs({ "download", "nonet", "tools", "compile" }) do
  status({ state = "failed", src = "a", fail_kind = kind, detail = "x", fail_src = "a" })
  cmds = {}; norns._cb = nil
  I = shim.load(ipath); I.key(3, 1)
  check(norns._cb ~= nil and cmds[#cmds]:find(" start ", 1, true), "a failed " .. kind .. ": Try again still runs start")
end

-- 3c. the build was asked for but the worker never reported: after 20 s a clear message, not 15 minutes of "please wait"
status({ state = "needs-build", src = "a", step = "starting the build", time = tostring(os.time() - 30) })
cmds = {}; timers = {}; norns._cb = nil
I = shim.load(ipath); tick(); I.draw()
check(drawn[1] == "Engine Build Did Not Start" and drawn[3] == "K3: Try again", "no report for 20 s: " .. tostring(drawn[1]))
status({ state = "needs-build", src = "a", step = "starting the build", time = tostring(os.time()) })
timers = {}
I = shim.load(ipath); tick(); I.draw()
check(drawn[1] == "Building Twins Engine", "a build asked for a moment ago is still shown as starting: " .. tostring(drawn[1]))
-- (after "did not start" the status still says needs-build: Try again runs sync, which starts the worker again)
status({ state = "needs-build", src = "a", step = "starting the build", time = tostring(os.time() - 30) })
cmds = {}; norns._cb = nil; timers = {}
I = shim.load(ipath); tick(); I.key(3, 1)
check(norns._cb ~= nil and cmds[#cmds]:find(" sync ", 1, true), "Try again after 'did not start' asks sync to start the worker again: " .. tostring(cmds[#cmds]))

-- 4. a compile failure: the clear 'changed' message
status({ state = "failed", src = "b", fail_kind = "compile", detail = "error x", fail_src = "b" })
I = shim.load(ipath); I.draw()
check(drawn[1] == "Twins Engine Changed", "a compile failure says the engine changed")

-- 5. the installer is not recognised (a changed installer: no od probe)
wr(ipath, "local I = {ok = true}\nfunction I.busy() return false end\nfunction I.draw() end\nfunction I.key() end\nreturn I\n")
status({ state = "ok", src = "a", built = "a" })
I = shim.load(ipath)
check(I.ok == false and I.verdandi_unrecognised ~= nil, "an installer that asks nothing we know is NOT taken as ok")
I.draw()
check(drawn[1] == "Twins Installer Changed", "the screen says the installer changed")
-- 6. x86_64 file missing
wr(ipath, STAND_IN); os.remove(tmp .. "/script/lib/plugin/x86_64/Twins.so.in")
I = shim.load(ipath)
check(I.verdandi_unrecognised ~= nil and I.ok == false, "twins without its x86_64 file: a clear message, not a vague failure")
os.execute("rm -rf " .. tmp)
print()
if fails > 0 then print("twins shim test: " .. fails .. " FAILED"); os.exit(1) end
print("twins shim test: all passed")
