-- plugin stage P2d, CI only: a mod that does what the owner does by hand with a real script (mlre, awake), and reads everything back after the project is reopened.
-- VERDANDI_P2D_PHASE=author: when the script's init is done: set params, save pset 1 (PARAMS > PSET > SAVE: params:write(1, name) and pset-last.txt), LOAD it (params:read(1), the menu's own call), then edit more params
--                            AFTER the load (the case that was lost), and print the values.
-- VERDANDI_P2D_PHASE=check:  the project was reopened and the script loaded again by norns: print the values VERDANDI_P2D_WAIT seconds after the script's init (nothing is set by this mod).
-- VERDANDI_P2D_SCRIPT: mlre or awake (the params this probe sets and watches). The lines "P2D STATE ..." are compared by the CI step. A metro does the timing (the clock of a plug-in follows the host).
-- P2f: VERDANDI_P2D_PHASE=psets with VERDANDI_P2F_CASE = a | b | c: what the owner does with psets by hand, then the project is saved. The last USED pset must come back after the reopen (the CI reads the last "pset >> read:" line of the reopened run):
--   a  save pset 1, save pset 2, LOAD pset 1                 (the last used is 1, a lower number than the highest one saved)
--   b  save pset 1, save pset 2, never load anything         (the last used is 2: only saved)
--   c  save pset 1, LOAD pset 1, edit, save pset 2           (loaded 1, then saved 2: the last used is 2, the project had read 1)
local mod = require 'core/mods'
local phase = os.getenv("VERDANDI_P2D_PHASE") or "check"
local script = os.getenv("VERDANDI_P2D_SCRIPT") or "awake"
local wait = tonumber(os.getenv("VERDANDI_P2D_WAIT") or "30")

-- {id, value}: in the order they are set. A = before the pset is saved; B = after it was loaded (edits the pset does not have)
local LISTS = {
  awake = {
    a = {{"step_div", 7}, {"root_note", 50}, {"probability", 77}, {"note_length", 3}},
    b = {{"probability", 33}, {"scale_mode", 4}},
    watch = {"step_div", "root_note", "probability", "note_length", "scale_mode"},
  },
  mlre = {
    a = {{"time_signature", 7}, {"scale", 3}, {"rec_threshold", -20}},
    b = {{"quant_rate", 5}, {"1vol", 0.37}},
    watch = {"time_signature", "scale", "rec_threshold", "quant_rate", "1vol"},
  },
}
local L = LISTS[script] or LISTS.awake

local function say(s) print("P2D " .. s) end
local function dump()
  for _, id in ipairs(L.watch) do
    local ok, v = pcall(function() return params:get(id) end)
    say("STATE " .. id .. "=" .. (ok and string.format("%g", tonumber(v) or 0) or "(no such param)"))
  end
  say("STATE pset_last=" .. tostring(norns.state.pset_last))
  say("STATE script=" .. tostring(norns.state.script))
end
local function setp(id, v)
  local ok, err = pcall(function() params:set(id, v) end)
  if not ok then say("could not set " .. id .. ": " .. tostring(err)) end
end

local started
mod.hook.register("script_post_init", "p2d_mod", function()
  if started then return end
  started = true
  say("script init done (" .. script .. ", phase " .. phase .. ")")
  local t0 = util.time()
  local step = 0
  local m, done
  local function tick()
    local t = util.time() - t0
    if phase == "psets" then
      -- the menu's SAVE is params:write(i, name) and then pset-last.txt and norns.state.pset_last = i; its LOAD is params:read(i) and the same
      local function save(i) local ok, err = pcall(function() params:write(i, "p2f" .. i) end); local f = io.open(norns.state.data .. "pset-last.txt", "w"); if f then f:write(tostring(i)); f:close() end; norns.state.pset_last = i; say("pset " .. i .. " saved: " .. tostring(ok) .. (ok and "" or (" " .. tostring(err)))) end
      local function load(i) local ok, err = pcall(function() params:read(i) end); local f = io.open(norns.state.data .. "pset-last.txt", "w"); if f then f:write(tostring(i)); f:close() end; norns.state.pset_last = i; say("pset " .. i .. " loaded: " .. tostring(ok) .. (ok and "" or (" " .. tostring(err)))) end
      local case = os.getenv("VERDANDI_P2F_CASE") or "a"
      if step == 0 and t >= 5 then
        step = 1
        for _, kv in ipairs(L.a) do setp(kv[1], kv[2]) end
        save(1)
      elseif step == 1 and t >= 8 then
        step = 2
        if case == "c" then load(1); for _, kv in ipairs(L.b) do setp(kv[1], kv[2]) end else for _, kv in ipairs(L.b) do setp(kv[1], kv[2]) end end
      elseif step == 2 and t >= 11 then
        step = 3
        save(2)
        if case == "a" then load(1) end
      elseif step == 3 and t >= 14 then
        step = 4
        dump()
        say("PSETS DONE case " .. case .. " last used " .. tostring(norns.state.pset_last))
        done = true
      end
    elseif phase == "author" then
      if step == 0 and t >= 5 then
        step = 1
        for _, kv in ipairs(L.a) do setp(kv[1], kv[2]) end
        say("A values set")
      elseif step == 1 and t >= 7 then
        step = 2
        local ok, err = pcall(function() params:write(1, "p2d") end) -- the menu's SAVE
        say("pset 1 written: " .. tostring(ok) .. (ok and "" or (" " .. tostring(err))))
        local f = io.open(norns.state.data .. "pset-last.txt", "w"); if f then f:write("1"); f:close() end
        norns.state.pset_last = 1
      elseif step == 2 and t >= 10 then
        step = 3
        local ok, err = pcall(function() params:read(1) end) -- the menu's LOAD
        say("pset 1 loaded: " .. tostring(ok) .. (ok and "" or (" " .. tostring(err))))
      elseif step == 3 and t >= 13 then
        step = 4
        for _, kv in ipairs(L.b) do setp(kv[1], kv[2]) end
        say("B values set (after the load)")
      elseif step == 4 and t >= 16 then
        step = 5
        dump()
        say("AUTHOR DONE")
        done = true
      end
    elseif t >= wait then
      dump()
      say("CHECK DONE")
      done = true
    end
    if done and m then metro.free(m.id) end
  end
  m = metro.init()
  if m then
    m.time = 0.5
    m.event = tick
    m:start()
  else -- a script that uses all 36 metros: the clock does the timing
    say("no free metro: the clock keeps the time")
    clock.run(function() while not done do clock.sleep(0.5); tick() end end)
  end
end)
print("P2D MOD LOADED")
