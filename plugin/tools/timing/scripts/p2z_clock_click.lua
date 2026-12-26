-- p2z_clock_click.lua: TEST 2 of phase P2z (clock path). A short click from norns' own engine on EVERY BEAT, locked to Live's clock (clock.sync(1)). Live plays its own click on the same
-- beats (a short drum sound in a clip on the grid). Both are recorded as one stereo audio file (Live's click on the left, norns on the right) and
-- plugin/tools/timing/p2z_timing.py audio reads the file and prints how late norns' click is. It changes nothing in the plug-in.
--
-- Needs the engine PolyPerc (part of norns). The click is a very short pulse: attack at once, 20 ms decay, so that its start is easy to find in the file.
-- The script also writes dust/data/p2z/click.csv: norns' beat and tempo at the moment each click was triggered (written once a second).

engine.name = "PolyPerc"

local log = {}
local out_path = _path.data .. "p2z/click.csv"

local function flush()
  if #log == 0 then return end
  util.make_dir(_path.data .. "p2z")
  local new = io.open(out_path, "r") == nil
  local f = io.open(out_path, "a")
  if not f then return end
  if new then f:write("event,wall,beat,tempo\n") end
  for _, l in ipairs(log) do f:write(l, "\n") end
  f:close()
  log = {}
end

function init()
  engine.release(0.02)
  engine.cutoff(9000)
  engine.pw(0.5)
  engine.amp(0.8)
  os.remove(out_path)
  clock.run(function()
    while true do
      clock.sync(1)                       -- the next beat of Live's clock
      engine.hz(1500)
      log[#log + 1] = string.format("click,%.6f,%.6f,%.4f", util.time(), clock.get_beats(), clock.get_tempo())
    end
  end)
  clock.run(function()
    while true do
      clock.sleep(1)
      flush()
    end
  end)
  -- the screen shows the beat and the tempo, so it is drawn again by itself (4 times a second): the tempo norns says is what the test is about
  clock.run(function()
    while true do
      clock.sleep(0.25)
      redraw()
    end
  end)
end

function redraw()
  screen.clear()
  screen.level(15)
  screen.move(0, 12); screen.text("p2z clock click")
  screen.level(8)
  screen.move(0, 26); screen.text("one click on every beat")
  screen.move(0, 36); screen.text("locked to Live's clock")
  screen.move(0, 52); screen.text(string.format("beat %.2f  tempo %.1f", clock.get_beats(), clock.get_tempo()))
  screen.update()
end

function enc() end
function key() end
