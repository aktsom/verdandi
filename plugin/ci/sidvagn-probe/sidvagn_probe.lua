-- sidvagn probe (CI only, plugin fix round P2a-fix). It plays no sound itself. The mods sidvagn and nb_plyprc are installed in dust/code from their public repositories (pinned commits) and enabled in
-- dust/data/system.mods before norns starts, as SYSTEM > MODS does. This script then does what the owner does by hand: opens the virtual grid, gives it to slot 2 (sidvagn connects to port 2), chooses
-- the nb voice "plyprc" for sidvagn's players, and presses a note key of sidvagn's layout through the window's test hook (VERDANDI_TEST_HOOKS=1). Whatever sounds, sounds because sidvagn's note went through
-- the nb voice to SuperCollider. Lines "SVP ..." go to norns-out.log; the companion's own lines (grid key at its handler, nb voice note on, OSC to sclang) go to norns.log.
local function say(ok, what) print("SVP " .. (ok and "PASS " or "FAIL ") .. what) end

local function wait(cond, secs)
  local t = 0
  while t < secs do
    local ok, v = pcall(cond)
    if ok and v then return true end
    clock.sleep(0.25)
    t = t + 0.25
  end
  local ok, v = pcall(cond)
  return ok and v or false
end

local function run()
  clock.sleep(1)
  params:set("clock_source", 1) -- internal: sidvagn's clocks run without a host that plays
  local mods = require 'core/mods'
  say(mods.is_enabled("sidvagn") and mods.is_enabled("nb_plyprc"), "both mods are enabled (loaded: " .. table.concat(mods.loaded_mod_names(), ",") .. ")")
  say(wait(function() return params.lookup["sidv_nb_player_1"] ~= nil end, 20), "sidvagn's parameters exist (its script_post_init ran)")
  local p1 = params.lookup["sidv_nb_player_1"] and params:lookup_param("sidv_nb_player_1")
  local idx
  if p1 then for i, n in ipairs(p1.options) do if n == "plyprc" then idx = i end end end
  say(idx ~= nil, "the nb voice plyprc is in sidvagn's voice list: " .. (p1 and table.concat(p1.options, ",") or "-"))
  _norns.grid_window("grid")
  say(wait(function() return grid.vports[1].device ~= nil end, 25), "the virtual grid is a device on port 1: " .. tostring(grid.vports[1].name))
  grid.set_virtual_slot(2) -- SYSTEM > DEVICES > GRID, "virtual grid" for slot 2 (sidvagn uses grid.connect(2))
  say(wait(function() return grid.vports[2].device ~= nil end, 8), "the virtual grid is in slot 2: '" .. tostring(grid.vports[2].name) .. "'")
  if idx then
    params:set("sidv_nb_player_1", idx)
    params:set("sidv_nb_player_2", idx)
  end
  clock.sleep(2)
  local hs = params.lookup["sidv_nb_player_1_hidden_string"] and params:get("sidv_nb_player_1_hidden_string")
  say(hs == "plyprc", "sidvagn's player one is the voice plyprc ('" .. tostring(hs) .. "')")
  -- a note key of sidvagn's layout (key 8,6: the scale keys are x 3..14, y 5..8). Pressed every 2 s so that the host's meter has time to see it
  for i = 1, 8 do
    print("SVP press " .. i)
    _norns.grid_test(1, 7, 5, 1)
    clock.sleep(0.6)
    _norns.grid_test(1, 7, 5, 0)
    clock.sleep(1.4)
  end
  print("SVP done")
end

function init()
  print("SVP init")
  clock.run(function()
    local ok, err = pcall(run)
    if not ok then print("SVP FAIL the probe raised: " .. tostring(err)) end
  end)
end

function redraw()
  screen.clear()
  screen.level(15)
  screen.move(4, 20)
  screen.text("sidvagn probe")
  screen.update()
end
