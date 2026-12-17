-- plug-in companion only (required from core/startup.lua when _norns.companion_note exists, never in the standalone, on the Mac or on the device): lines in norns.log for what a mod or a script does that
-- nothing outside Lua can see. an nb voice that is played ("nb: voice 'plyprc' note on 60 vel 0.8") shows that the note reached the voice; the OSC it sends to sclang is logged by matron itself (osc.cc: "osc: a
-- script sent /nb_plyprc/trig ..."), and a grid key at its handler by core/grid.lua. together they show at which hop a note is lost. the first eight notes of a voice, then every two hundredth. nothing is
-- changed for the script: the voice's own note_on runs as before with the same arguments and gives back what it gave back.
local note = _norns.companion_note
if not note then return end

local wrapped = setmetatable({}, {__mode = "k"})
local counts = {}

local function wrap(name, player)
  if type(player) ~= "table" or wrapped[player] then return end
  local on = rawget(player, "note_on")
  if type(on) ~= "function" then return end
  wrapped[player] = true
  player.note_on = function(self, n, vel, ...)
    local c = (counts[name] or 0) + 1
    counts[name] = c
    if c <= 8 or c % 200 == 0 then
      note(string.format("nb: voice '%s' note on %s vel %s (#%d of this voice)", tostring(name), tostring(n), tostring(vel), c))
    end
    return on(self, n, vel, ...)
  end
end

local function install()
  if note_players == nil then note_players = {} end
  local mt = getmetatable(note_players)
  if mt == nil then
    setmetatable(note_players, {__newindex = function(t, k, v) wrap(k, v); rawset(t, k, v) end})
  end
  for k, v in pairs(note_players) do wrap(k, v) end
end

-- before the mods' own script_pre_init hooks (they run in the order of their names: a digit comes first), which is where an nb voice joins note_players
local hook = require 'core/hook'
hook.script_pre_init:register("0 companion nb log", install)
install()
