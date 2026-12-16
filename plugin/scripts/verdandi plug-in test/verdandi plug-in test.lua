-- verdandi plug-in test
-- shows what a DAW sends to this norns, needs no grid, no mods and no other script:
--   MIDI notes (note, channel, velocity), pressure and controllers, and the MIDI clock
--   (running / stopped, ticks, measured tempo). a note on plays a tone.
-- every 10 s one line "VPT ..." goes to the log (norns-out.log) with the counts.
engine.name = 'PolyPerc'

local MAX_PORTS = 4
local last_note = "-"
local last_press = "-"
local last_cc = "-"
local last_other = "-"
local counts = {note_on = 0, note_off = 0, pressure = 0, cc = 0, other = 0, clock = 0, start = 0, stop = 0, cont = 0, spp = 0}
local run_state = "stopped"
local tick_times = {}
local bpm = 0
local first_tick_t = nil
local sum_at_last_print = ""
local alive = 0
local names = {}

local function measure(now)
  tick_times[#tick_times + 1] = now
  if #tick_times > 49 then table.remove(tick_times, 1) end
  local n = #tick_times
  if n >= 25 then
    local dt = (tick_times[n] - tick_times[1]) / (n - 1)
    if dt > 0 then bpm = 60 / (24 * dt) end
  end
end

local function on_event(port, data)
  local msg = midi.to_msg(data)
  local t = msg.type
  if t == "note_on" then
    counts.note_on = counts.note_on + 1
    last_note = string.format("on %d ch%d v%d", msg.note, msg.ch, msg.vel)
    print(string.format("VPT note_on %d ch %d vel %d port %d", msg.note, msg.ch, msg.vel, port))
    engine.hz(440 * 2 ^ ((msg.note - 69) / 12))
  elseif t == "note_off" then
    counts.note_off = counts.note_off + 1
    last_note = string.format("off %d ch%d", msg.note, msg.ch)
    print(string.format("VPT note_off %d ch %d port %d", msg.note, msg.ch, port))
  elseif t == "key_pressure" or t == "channel_pressure" then
    counts.pressure = counts.pressure + 1
    last_press = string.format("ch%d %s%d", msg.ch, msg.note and ("n" .. msg.note .. " ") or "", msg.val)
    if msg.val < 0 or msg.val > 127 then print("VPT BAD pressure value " .. msg.val) end
  elseif t == "cc" then
    counts.cc = counts.cc + 1
    last_cc = string.format("%d=%d ch%d", msg.cc, msg.val, msg.ch)
    print(string.format("VPT cc %d = %d ch %d port %d", msg.cc, msg.val, msg.ch, port))
  elseif t == "clock" then
    counts.clock = counts.clock + 1
    measure(util.time())
    if counts.clock % 96 == 0 then print(string.format("VPT tempo bpm=%.2f norns=%.2f", bpm, clock.get_tempo())) end
  elseif t == "start" then
    counts.start = counts.start + 1
    run_state = "RUNNING"
    tick_times = {}
    print("VPT clock start")
  elseif t == "continue" then
    counts.cont = counts.cont + 1
    run_state = "RUNNING"
    print("VPT clock continue")
  elseif t == "stop" then
    counts.stop = counts.stop + 1
    run_state = "stopped"
    print("VPT clock stop")
  elseif t == "song_position" then
    counts.spp = counts.spp + 1
    print(string.format("VPT song position %d", (msg.lsb or 0) + ((msg.msb or 0) << 7)))
  else
    counts.other = counts.other + 1
    last_other = t or "?"
  end
  redraw_needed = true
end

local function summary()
  local line = string.format("VPT summary notes_on=%d notes_off=%d pressure=%d cc=%d clock=%d start=%d continue=%d stop=%d spp=%d other=%d bpm=%.2f norns_tempo=%.2f source=%s",
    counts.note_on, counts.note_off, counts.pressure, counts.cc, counts.clock, counts.start, counts.cont, counts.stop, counts.spp, counts.other, bpm, clock.get_tempo(), params:string("clock_source"))
  print(line)
end

function init()
  print("VPT init")
  for i = 1, MAX_PORTS do
    local m = midi.connect(i)
    names[i] = m.name or "none"
    m.event = function(data) on_event(i, data) end
  end
  engine.release(1.5)
  clock.transport.start = function() print("VPT clock.transport.start") end
  clock.transport.stop = function() print("VPT clock.transport.stop") end
  local screen_metro = metro.init()
  screen_metro.time = 1 / 15
  screen_metro.event = function() redraw() end
  screen_metro:start()
  local log_metro = metro.init()
  log_metro.time = 10
  log_metro.event = function() summary() end
  log_metro:start()
end

function redraw()
  screen.clear()
  screen.font_size(8)
  screen.level(15)
  screen.move(0, 7)
  screen.text("VERDANDI PLUG-IN TEST")
  screen.level(10)
  screen.move(0, 16)
  screen.text("note  " .. last_note)
  screen.move(0, 24)
  screen.text("press " .. last_press)
  screen.move(0, 32)
  screen.text("cc    " .. last_cc)
  screen.level(15)
  screen.move(0, 41)
  screen.text("clock " .. run_state .. "  ticks " .. counts.clock)
  screen.move(0, 49)
  screen.text(string.format("bpm %.1f  norns %.1f", bpm, clock.get_tempo()))
  screen.level(8)
  screen.move(0, 57)
  screen.text(string.format("st %d sp %d co %d  on %d off %d", counts.start, counts.stop, counts.cont, counts.note_on, counts.note_off))
  screen.move(0, 64)
  screen.text("port1: " .. (names[1] or "?"))
  screen.update()
end

function cleanup()
  summary()
end
