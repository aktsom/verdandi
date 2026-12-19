-- plugin stage P2g, CI only: what the MIDI MAP of a real norns of the plug-in holds at its start (the preset PUSH 2, the devices, the settings), and the presets folder it shares with the standalone.
--   VERDANDI_P2G_PHASE=a   also saves the mapping as the preset "push 2" (what SYSTEM > MIDI MAP > SAVE AS PUSH 2 does) after changing E1 to CC 31
--   anything else          only reports
local phase = os.getenv("VERDANDI_P2G_PHASE") or "x"
local function say(s) print("P2G " .. s) end
local function slurp(p) local f = io.open(p, "rb"); if not f then return nil end local d = f:read("*a"); f:close(); return d end
function init()
  local S = require 'core/midimap_settings'
  local st = S.state
  say("STATE label=" .. tostring(st.preset) .. " e1=" .. tostring(st.ctl.e1.num) .. " e1sens=" .. tostring(st.ctl.e1.sens) .. " a1gain=" .. tostring(st.ctl.a1.gain) .. " a1accel=" .. tostring(st.ctl.a1.accel) .. " ak=" .. tostring(st.ctl.ak.num) .. " gridact=" .. tostring(st.actions.grid.num))
  say("DEVICES global=" .. tostring(st.global.dev) .. " ak=" .. tostring(st.ctl.ak.dev) .. " grid=" .. tostring(st.actions.grid.dev) .. " ch=" .. tostring(st.global.ch) .. " e1=" .. tostring(st.ctl.e1.dev))
  say("SETTINGS trail=" .. tostring(st.arc_trail) .. " arc_keys=" .. tostring(st.arc_keys) .. " accel=" .. tostring(st.arc_keys_accel) .. " drag=" .. tostring(st.arc_drag) .. " actions=" .. tostring(st.actions_on) .. " clash=" .. tostring(st.on_clash))
  for _, p in ipairs(S.preset_list()) do if S.slug(p.name) == "push-2" then say("LIST name=" .. p.name .. " builtin=" .. tostring(p.builtin)) end end
  local names = {}
  for _, n in ipairs(util.scandir("/home/we/midimap-presets/") or {}) do names[#names + 1] = n end
  say("FILES " .. table.concat(names, ","))
  say("MATCH " .. tostring(require('core/midimap_value').name_matches(st.global.dev, "Verdandi host")))
  if phase == "a" then
    S.set("e1", "num", 31)
    local ok, why = S.save_preset("push 2", true)
    say("SAVED " .. tostring(ok) .. " " .. tostring(why))
  end
  say("DONE " .. phase)
end
