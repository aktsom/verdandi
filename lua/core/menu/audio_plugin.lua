-- SYSTEM > AUDIO in the plug-in (P2y, S1; plugin/docs/phase-p2y.md): READ ONLY. In the plug-in the host (Live) owns the sound card, the sample rate and the block, so the
-- choices of the standalone's page (driver, output, input, buffer, test) did nothing here. This page only shows what runs. It writes no file (not audio.conf) and changes no audio setting: no key does anything but K2 (back).
-- The sidechain line says plainly that audio into norns is not wired yet (S3 of plugin/docs/design-plugin-audio.md).
local winui = require 'core/menu/winui'

local m = {}

local function lines()
  local info = _norns.audio_info and _norns.audio_info() or nil
  local l = {}
  if info then
    l[#l + 1] = {"RATE", string.format("%d Hz (from the host)", info.rate or 0)}
    local host = _norns.companion_audio_host and _norns.companion_audio_host() or 0
    l[#l + 1] = {"BLOCK", (host and host > 0) and string.format("%d (host) / %d (engine)", host, info.frames or 0) or string.format("%d (engine)", info.frames or 0)}
    l[#l + 1] = {"DELAY", string.format("~%.0f ms (engine)", info.engine_ms or 0)}
  else
    l[#l + 1] = {"RATE", "not known"}
  end
  l[#l + 1] = {"SIDECHAIN", "not connected"}
  return l
end
m.lines = lines

m.key = function(n, z)
  if n == 2 and z == 1 then _menu.set_page("SYSTEM") end
end

m.enc = function() end

m.redraw = winui.wrap(function()
  screen.clear()
  screen.level(15)
  screen.move(0, 10)
  screen.text("AUDIO (read only)")
  local y = 22
  for _, row in ipairs(lines()) do
    screen.level(10)
    screen.move(0, y)
    screen.text(row[1])
    screen.move(52, y)
    screen.text(row[2])
    y = y + 9
  end
  screen.level(4)
  screen.move(0, 56)
  screen.text("audio into norns: not wired yet")
  screen.move(0, 64)
  screen.text("the host owns the sound card")
  screen.update()
end)

m.init = function() end
m.deinit = function() end

-- called by lua/core/menu.lua like the standalone page's: nothing to forget here, nothing is written
m.forget_exclusive = function() return false end
-- the numbers for norns.log every ten seconds: the same line as the standalone's page (it only reads _norns.audio_info)
m.log_line = function(prev) return require('core/menu/audio_win').log_line(prev) end

return m
