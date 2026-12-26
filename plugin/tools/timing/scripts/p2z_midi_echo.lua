-- p2z_midi_echo.lua: TEST 1 of phase P2z (MIDI-out path, loopback). A norns script that does ONE thing: every note that reaches it from Live is sent back out at once to the device
-- "Verdandi host", which leaves the plug-in as MIDI out. It changes nothing in the plug-in. Live plays a clip exactly on the grid into the Verdandi track; a second Live track (MIDI From = the
-- Verdandi track, the plug-in as the second box) records what comes out. plugin/tools/timing/p2z_timing.py reads the saved Live set and prints the offset.
--
-- Set up: SYSTEM > DEVICES > MIDI: put "Verdandi host" in slot 1 (the script uses slot 1, or change the PARAM "midi slot"). The clock source is "midi" in the plug-in already.
-- The script also writes a small log (dust/data/p2z/echo.csv) of what it saw: for every note, norns' own beat and tempo at the moment the note arrived. The log is for the analysis tool
-- (--echo-log) and costs nothing in time: it is written once a second, not per note.

local m
local log = {}
local last_flush = 0
local out_path = _path.data .. "p2z/echo.csv"

local function connect()
  m = midi.connect(params:get("p2z_slot"))
  m.event = function(data)
    local msg = midi.to_msg(data)
    if msg.type == "note_on" then
      -- first the echo, then the bookkeeping: nothing is done before the note goes out
      m:note_on(msg.note, msg.vel, msg.ch)
      log[#log + 1] = string.format("note_in,%.6f,%.6f,%.4f,%d", util.time(), clock.get_beats(), clock.get_tempo(), msg.note)
    elseif msg.type == "note_off" then
      m:note_off(msg.note, msg.vel, msg.ch)
    end
  end
end

local function flush()
  if #log == 0 then return end
  util.make_dir(_path.data .. "p2z")
  local new = io.open(out_path, "r") == nil
  local f = io.open(out_path, "a")
  if not f then return end
  if new then f:write("event,wall,beat,tempo,note\n") end
  for _, l in ipairs(log) do f:write(l, "\n") end
  f:close()
  log = {}
end

function init()
  params:add_number("p2z_slot", "midi slot", 1, 16, 1)
  params:set_action("p2z_slot", function() connect() end)
  os.remove(out_path) -- a fresh log for every run
  connect()
  clock.run(function()
    while true do
      clock.sleep(1)
      flush()
    end
  end)
end

function redraw()
  screen.clear()
  screen.level(15)
  screen.move(0, 12); screen.text("p2z midi echo")
  screen.level(8)
  screen.move(0, 26); screen.text("every note in is sent")
  screen.move(0, 36); screen.text("to Verdandi host out")
  screen.move(0, 52); screen.text(string.format("beat %.2f  tempo %.1f", clock.get_beats(), clock.get_tempo()))
  screen.update()
end

function enc() end
function key() end
