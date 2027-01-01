-- STARTUP

tab = require 'tabutil'
util = require 'util'

require 'help'
require 'math'
math.randomseed(os.time()) -- more random
inf = math.huge

-- globals
audio = require 'core/audio'
screen = require 'core/screen'
crow = require 'core/crow'
grid = require 'core/grid'
arc = require 'core/arc'
hid = require 'core/hid'
metro = require 'core/metro'
clock = require "core/clock"
midi = require 'core/midi'
osc = require 'core/osc'
keyboard = require 'core/keyboard'
gamepad = require 'core/gamepad'
poll = require 'core/poll'
engine = tab.readonly{table = require 'core/engine', except = {'name'}}
softcut = require 'core/softcut'
wifi = require 'core/wifi'
serial = require 'core/serial'
controlspec = require 'core/controlspec'
paramset = require 'core/paramset'
params = paramset.new()
norns.pmap = require 'core/pmap'

-- embedded global modules
json = _json

-- load menu
require 'core/menu'

-- wire tape callbacks to audio.tape
_norns.tape_status = function(ps, pp, pl, rs, rp, loop)
  audio.tape._on_status(ps, pp, pl, rs, rp, loop)
end
_norns.tape_play_file = function(path)
  audio.tape._on_play_file(path)
end
_norns.tape_rec_file = function(path)
  audio.tape._on_rec_file(path)
end

-- the script twins: its installer runs unchanged inside the wrapper lua/core/twins_shim.lua on Windows (inactive unless VERDANDI_TWINS_STATE is set)
local twins_shim_env = os.getenv("VERDANDI_TWINS_STATE")
local function twins_shim_active(file)
  if not twins_shim_env or file ~= "lib/installer" then return false end
  return require('core/twins_shim').wants(file)
end

-- global include function
function include(file)
  local dirs = {norns.state.path, _path.code, _path.extn}
  for _, dir in ipairs(dirs) do
    local p = dir..file..'.lua'
    if util.file_exists(p) then
      print("including "..p)
      if twins_shim_active(file) then
        return require('core/twins_shim').load(p)
      end
      return dofile(p)
    end
  end

  -- didn't find anything
  print("### MISSING INCLUDE: "..file)
  error("MISSING INCLUDE: "..file,2)
end

-- monome device management
_norns.monome = {}
_norns.monome.add = function(id, serial, name, dev)
  if util.string_starts(name, "monome arc") then
    _norns.arc.add(id, serial, name, dev)
  else _norns.grid.add(id, serial, name, dev) end
end
_norns.monome.remove = function(id)
  if arc.devices[id] then _norns.arc.remove(id)
  else _norns.grid.remove(id) end
end

-- start/restart cycle test of the Windows CI: inactive unless VERDANDI_TEST_CYCLES is set (lua/core/test_cycles.lua)
local test_cycles = os.getenv("VERDANDI_TEST_CYCLES") and require('core/test_cycles') or nil

-- sc init callbacks
_norns.startup_status.ok = function()
  print("norns.startup_status.ok")
  -- resume last loaded script
  norns.state.resume()
  -- turn on VU
  _norns.poll_start_vu()
  -- start tape state polling
  _norns.poll_start_tape()
  -- report engines
  _norns.report_engines()
  wifi.init()
  -- plugin stage P1 (CI only): a script that makes sound from MIDI notes is loaded when this variable names it (the plug-in's full-chain test plays a note and listens)
  local test_script = os.getenv("VERDANDI_COMPANION_TEST_SCRIPT")
  if test_script and test_script ~= "" then
    print("VERDANDI_COMPANION_TEST_SCRIPT: loading " .. test_script)
    norns.script.load(test_script)
  end
  if test_cycles then test_cycles.after_startup("ok") end
end

_norns.startup_status.timeout = function()
  norns.script.clear()
  print("norns.startup_status.timeout")
  local cmd="find ~/dust -name *.sc -type f -printf '%p %f\n' | sort -k2 | uniq -f1 --all-repeated=separate"
  local results = _norns.listdir and "" or util.os_capture(cmd,true) -- (no find/sort/uniq in the Windows build)
  if results ~= "" then
    print("DUPLICATE ENGINES:\n" .. results)
    norns.scripterror("DUPLICATE ENGINES")
  else
    -- Linux desktop: a class SuperCollider could not find or found twice, from logs/sclang.log (read only): the lines say which folder and what to do
    local plat = os.getenv("NORNS_PLATFORM")
    if plat == "linux" or plat == "windows" then
      local okc, C = pcall(require, 'core/sc_class_check')
      if okc then
        local home = os.getenv("NORNS_HOME") or "/home/we"
        local okm, M = pcall(require, 'core/mi_ugens')
        local ctx = {home = home, pack = okm and M.info(home).state or nil, ext = plat == "windows" and (home .. "/extensions") or nil}
        local found = C.scan(home .. "/logs/sclang.log", ctx)
        for _, x in ipairs(found) do print(x.line) end
        local one = plat == "windows" and C.summary(found) or nil
        if one then print(one) end
      end
    end
    norns.scripterror("SUPERCOLLIDER FAIL")
    -- M7 round 4: say WHY in plain words (the log line and the screen), when sclang's class library did not compile
    local okc2, C2 = pcall(require, 'core/sc_class_check')
    if okc2 and os.getenv("NORNS_PLATFORM") ~= nil then
      local home = os.getenv("NORNS_HOME") or "/home/we"
      local why = C2.compile_failure(C2.tail(home .. "/logs/sclang.log"))
      if why then
        print("### " .. why.line)
        if _menu then _menu.errordetail = why.detail; if _menu.redraw then pcall(_menu.redraw) end end
      end
    end
  end
  -- plugin stage P1: the plug-in's companion writes the reason why its sound engine is not there (logs/engine-reason.txt); the standalone never has that file
  do
    local f = io.open((os.getenv("NORNS_HOME") or "") .. "/logs/engine-reason.txt", "rb")
    if f then
      local r = f:read("a") or ""
      f:close()
      if r ~= "" then
        print("### sound engine: " .. r)
        if _menu and not _menu.errordetail then
          local lines, cur = {"SOUND ENGINE FAILED"}, ""
          for w in r:gmatch("%S+") do
            if #cur + #w + 1 > 26 then lines[#lines + 1] = cur; cur = w else cur = (cur == "") and w or (cur .. " " .. w) end
          end
          if cur ~= "" then lines[#lines + 1] = cur end
          while #lines > 5 do table.remove(lines) end
          _menu.errordetail = lines
          if _menu.redraw then pcall(_menu.redraw) end
        end
      end
    end
  end
  if test_cycles then test_cycles.after_startup("timeout") end
end

-- initial screen state
_norns.screen_save()

-- ensure supercollider connections on restart
audio.with_change_tracking_disabled(function()
  audio.supercollider_connect()
end)

print("start_audio(): ")
-- start the process of syncing with crone boot
_norns.start_audio()

-- plug-in companion only: lines in norns.log for what nb voices and grid keys do (core/companion_log.lua; _norns.companion_note exists only in norns-companion.exe)
if _norns.companion_note then require 'core/companion_log' end

-- load matron mods and invoke system hooks
local mods = require 'core/mods'
mods.load_enabled()
mods.load(mods.scan() or {}, true) -- only load enabled mods
