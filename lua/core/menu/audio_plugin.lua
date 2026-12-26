-- SYSTEM > AUDIO in the plug-in (P2y, S1; plugin/docs/phase-p2y.md): READ ONLY. In the plug-in the host (Live) owns the sound card, the sample rate and the block, so the
-- choices of the standalone's page (driver, output, input, buffer, test) did nothing here. This page only shows what runs. It writes no file (not audio.conf) and changes no audio setting: no key does anything but K2 (back).
-- The footer says plainly that audio into norns (the sidechain) is not wired yet (S3 of plugin/docs/design-plugin-audio.md).
local winui = require 'core/menu/winui'

local m = {}

-- the screen is 128 px wide and a character takes about 6 px: a label fits in 52 px (8 characters), a value in the 70 px after it (11 characters), a footer line in 21 characters
-- (the first version of this page ran over the right edge: "from th...", "128 (", "not wired ye...").
local function delay_text(info)
  -- what the engine adds on the way out: between one engine block (the bridge between crone and scsynth: info.engine_ms) and two (the same plus the wait for the next block
  -- boundary). The window shows the larger one as "engine delay N frames" (2 blocks), because it is the most a note can wait; measured on the owner's machine: 8 ms on average.
  local rate = info.rate or 0
  local lo = info.engine_ms or 0
  local hi = (rate > 0) and 2000.0 * (info.frames or 0) / rate or lo
  if hi < lo then hi = lo end
  local a, b = math.floor(lo + 0.5), math.floor(hi + 0.5)
  if a == b then return string.format("~%d ms", a) end
  return string.format("%d-%d ms", a, b)
end

local function lines()
  local info = _norns.audio_info and _norns.audio_info() or nil
  local l = {}
  if info then
    l[#l + 1] = {"RATE", string.format("%d Hz", info.rate or 0)}
    local host = _norns.companion_audio_host and _norns.companion_audio_host() or 0
    if host and host > 0 then l[#l + 1] = {"BLOCK", string.format("%d (host)", host)} end
    l[#l + 1] = {"ENGINE", string.format("%d frames", info.frames or 0)}
    l[#l + 1] = {"DELAY", delay_text(info)}
  else
    l[#l + 1] = {"RATE", "not known"}
  end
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
  local y = 19
  for _, row in ipairs(lines()) do
    screen.level(10)
    screen.move(0, y)
    screen.text(row[1])
    screen.move(52, y)
    screen.text(row[2])
    y = y + 8
  end
  screen.level(4)
  screen.move(0, 56)
  screen.text("sidechain: not wired")
  screen.move(0, 64)
  screen.text("host owns sound card")
  screen.update()
end)

m.init = function() end
m.deinit = function() end

-- called by lua/core/menu.lua like the standalone page's: nothing to forget here, nothing is written
m.forget_exclusive = function() return false end
-- the numbers for norns.log every ten seconds: the same line as the standalone's page (it only reads _norns.audio_info)
m.log_line = function(prev) return require('core/menu/audio_win').log_line(prev) end

return m
