-- SYSTEM > AUDIO in the plug-in (P2y, S1; plugin/docs/phase-p2y.md): READ ONLY. In the plug-in the host (Live) owns the sound card, the sample rate and the block, so the
-- choices of the standalone's page (driver, output, input, buffer, test) did nothing here. This page only shows what runs. It writes no file (not audio.conf) and changes no audio setting: no key does anything but K2 (back).
-- The footer says whether a track feeds the Sidechain (S3: audio from Live's Sidechain chooser goes into norns' input; the input and monitor levels are on the MIX page and PARAMS > LEVELS).
local winui = require 'core/menu/winui'

local m = {}

-- the screen is 128 px wide and a character takes about 6 px: a label fits in 52 px (8 characters), a value in the 70 px after it (11 characters), a footer line in 21 characters
-- (the first version of this page ran over the right edge: "from th...", "128 (", "not wired ye...").
-- S3 (display only): the hand-over from norns to the host is shown from ONE function in C (_norns.companion_handover: the chunk the pump hands over, the delay range as text and whether a track feeds
-- the Sidechain), the same words as the plug-in's status window (cipc_handover_range_text). The earlier page showed the engine's inner block (128 frames, "~5 ms") while the window said 512 frames.
local function handover()
  if _norns.companion_handover then
    local chunk, range, live = _norns.companion_handover()
    return chunk or 0, range or "not known", live and true or false
  end
  return 0, "not known", false
end

local function lines()
  local info = _norns.audio_info and _norns.audio_info() or nil
  local l = {}
  if info then
    l[#l + 1] = {"RATE", string.format("%d Hz", info.rate or 0)}
    local host = _norns.companion_audio_host and _norns.companion_audio_host() or 0
    if host and host > 0 then l[#l + 1] = {"BLOCK", string.format("%d (host)", host)} end
    local chunk, range = handover()
    l[#l + 1] = {"CHUNK", chunk > 0 and string.format("%d frames", chunk) or "not known"}
    l[#l + 1] = {"DELAY", range}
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
  local _, _, live = handover()
  screen.text(live and "sidechain: in use" or "sidechain: silent")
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
