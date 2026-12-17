-- plugin stage P2c, CI only: a script that makes the instance's settings (params and a pset, the device slots, the mixer, ui.conf, an enabled mod) and prints them again after the project is reopened.
-- VERDANDI_P2C_PHASE:  author  (makes the settings, saves them as the menus do)     check  (prints them; the script was loaded by norns' own resume, params:read() as many scripts do)
--                      restart (SYSTEM > RESTART through the menu's own code, VERDANDI_P2C_RESTARTS times: the count is in dust/data/p2c-restarts.txt)
--                      crash   (the process ends with a failure: the plug-in's one retry, then "stopped")      ok  (nothing)
engine.name = 'PolyPerc'
local phase = os.getenv("VERDANDI_P2C_PHASE") or "check"

local function say(s) print("P2C " .. s) end
local function slurp(p) local f = io.open(p, "rb"); if not f then return "(missing)" end local d = f:read("*a"); f:close(); return (d:gsub("\r", ""):gsub("\n", " / ")) end

function init()
  say("init phase=" .. phase)
  if phase == "crash" then
    say("crash: the process ends now")
    os.exit(3)
  end
  params:add_number("p2c_amount", "p2c amount", 0, 100, 10)
  local tabu = require 'tabutil'
  if phase == "restart" then
    local path = "/home/we/dust/data/p2c-restarts.txt"
    local n = tonumber(slurp(path)) or 0
    say("RESTART run " .. n)
    local want = tonumber(os.getenv("VERDANDI_P2C_RESTARTS") or "5")
    if n < want then
      local f = io.open(path, "w"); f:write(tostring(n + 1)); f:close()
      clock.run(function()
        clock.sleep(3)
        say("RESTART: SYSTEM > RESTART, K3 (menu/restart.lua)")
        local ok, m = pcall(require, 'core/menu/restart')
        if ok and m and m.key then m.key(3, 1) else _norns.restart() end
      end)
    end
    return
  end
  if phase == "author" then
    params:set("p2c_amount", 77)
    params:write(1, "p2c")
    local f = io.open(norns.state.data .. "pset-last.txt", "w"); f:write("1"); f:close() -- (what PARAMS > SAVE writes)
    grid.vports[1].name = "monome 128 m1000123"
    grid.vports[3].name = "monome 256 m1000555"
    arc.vports[2].name = "monome arc 4 m1000999"
    grid.update_devices()
    arc.update_devices()
    norns.state.mix.output = -7
    norns.state.save()
    local ui = require 'core/ui_settings'
    ui.load()
    ui.state.contrast = 0.7
    ui.save()
    local mods = require 'core/mods'
    mods.set_enabled("p2c_mod", true, true)
    say("AUTHOR DONE")
  else
    params:read() -- the last pset (pset-last.txt), as scripts do in init
  end
  say("STATE amount=" .. params:get("p2c_amount"))
  for i = 1, 4 do say("STATE grid" .. i .. "=" .. grid.vports[i].name) end
  for i = 1, 4 do say("STATE arc" .. i .. "=" .. arc.vports[i].name) end
  say("STATE mix.output=" .. string.format("%g", norns.state.mix.output))
  say("STATE ui.conf contrast=" .. tostring(slurp("/home/we/ui.conf"):match("contrast=[%d%.]+")))
  say("STATE mods=" .. slurp(_path.data .. "system.mods"))
  say("STATE script=" .. norns.state.script)
  say("STATE pset=" .. slurp(norns.state.data .. "p2c_state_test-01.pset"):sub(1, 120))
end
