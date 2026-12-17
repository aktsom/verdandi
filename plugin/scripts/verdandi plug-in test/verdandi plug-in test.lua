-- verdandi plug-in test
-- shows what a DAW sends to this norns, needs no grid, no mods and no other script:
--   MIDI notes (note, channel, velocity), pressure and controllers, and the MIDI clock
--   (running / stopped, ticks, measured tempo). a note on plays a tone.
--   the virtual GRID and ARC of this plug-in instance (the GRID and ARC buttons of the window): size and port, every key press (x, y, state) and every arc turn; a key press lights an LED
--   on the grid (15 while down, 5 after: a trail), an arc turn moves a lit LED round the ring. K3 (or any grid/arc event) switches the screen between the MIDI/clock page and the grid/arc page.
-- every 10 s one line "VPT ..." goes to the log (norns-out.log) with the counts.
engine.name = 'PolyPerc'

local MAX_PORTS = 4
local last_note = "-"
local last_press = "-"
local last_cc = "-"
local last_other = "-"
local source_switched = false
local counts = {note_on = 0, note_off = 0, pressure = 0, cc = 0, other = 0, clock = 0, start = 0, stop = 0, cont = 0, spp = 0}
local run_state = "stopped"
local tick_times = {}
local bpm = 0
local first_tick_t = nil
local sum_at_last_print = ""
local alive = 0
local names = {}
local page = 1                    -- 1 midi/clock, 2 grid/arc
local page_until = 0
local grid_cnt = {keys = 0, last = "-", lit = 0, port = 0}
local arc_cnt = {turns = 0, keys = 0, last = "-", port = 0}
local arc_pos = {1, 1, 1, 1}
local gports, aports = {}, {}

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
    -- CI only (VERDANDI_P2A_SOURCE_SWITCH=1): the owner's case, the clock source goes to internal and back to midi while the host plays; the clock must follow the host again
    if counts.clock >= 150 and not source_switched and os.getenv("VERDANDI_P2A_SOURCE_SWITCH") == "1" then
      source_switched = true
      params:set("clock_source", 1)
      print("VPT source internal")
      clock.run(function()
        clock.sleep(3)
        params:set("clock_source", 2)
        print("VPT source back to midi")
      end)
    end
    if counts.clock % 96 == 0 then
      print(string.format("VPT tempo bpm=%.2f norns=%.2f", bpm, clock.get_tempo()))
      -- what the CLOCK page says it is driven by (fix round P2a-fix: with ticks coming in it must not say "no clock coming in")
      local st = _norns.midi_status and _norns.midi_status() or ""
      print("VPT clockpage " .. (st:match("\nclock_in=([^\n]*)") and "clock_in=yes" or "clock_in=NO"))
    end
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

local function show_page2()
  page = 2
  page_until = util.time() + 6
end

local function on_grid_key(port, gg, x, y, z)
  grid_cnt.keys = grid_cnt.keys + 1
  grid_cnt.port = port
  grid_cnt.last = string.format("%d,%d %s", x, y, z == 1 and "down" or "up")
  print(string.format("VPT grid key %d %d %d port %d size %dx%d", x, y, z, port, gg.cols or 0, gg.rows or 0))
  if gg.led then
    gg:led(x, y, z == 1 and 15 or 5)
    gg:refresh()
    if z == 1 then grid_cnt.lit = grid_cnt.lit + 1 end
  end
  show_page2()
  redraw_needed = true
end

local function on_arc_delta(port, aa, n, d)
  arc_cnt.turns = arc_cnt.turns + 1
  arc_cnt.port = port
  arc_pos[n] = ((arc_pos[n] - 1 + d) % 64) + 1
  arc_cnt.last = string.format("ring %d delta %d", n, d)
  print(string.format("VPT arc delta %d %d port %d pos %d", n, d, port, arc_pos[n]))
  if aa.led then
    aa:all(0)
    for r = 1, 4 do aa:led(r, arc_pos[r], r == n and 15 or 4) end
    aa:refresh()
  end
  show_page2()
  redraw_needed = true
end

local function on_arc_key(port, aa, n, z)
  arc_cnt.keys = arc_cnt.keys + 1
  arc_cnt.last = string.format("ring %d key %d", n, z)
  print(string.format("VPT arc key %d %d port %d", n, z, port))
  show_page2()
  redraw_needed = true
end

local function connect_devices()
  for i = 1, 4 do
    local gg = grid.connect(i)
    gports[i] = gg
    gg.key = function(x, y, z) on_grid_key(i, gg, x, y, z) end
    local aa = arc.connect(i)
    aports[i] = aa
    aa.delta = function(n, d) on_arc_delta(i, aa, n, d) end
    aa.key = function(n, z) on_arc_key(i, aa, n, z) end
  end
end

local function device_text()
  local t = {}
  for i = 1, 4 do
    local gg = gports[i]
    if gg and gg.device then t[#t + 1] = string.format("grid port %d: %dx%d %s", i, gg.cols or 0, gg.rows or 0, tostring(gg.name)) end
  end
  for i = 1, 4 do
    local aa = aports[i]
    if aa and aa.device then t[#t + 1] = string.format("arc port %d: %s", i, tostring(aa.name)) end
  end
  return t
end

local function summary()
  local line = string.format("VPT summary notes_on=%d notes_off=%d pressure=%d cc=%d clock=%d start=%d continue=%d stop=%d spp=%d other=%d bpm=%.2f norns_tempo=%.2f source=%s",
    counts.note_on, counts.note_off, counts.pressure, counts.cc, counts.clock, counts.start, counts.cont, counts.stop, counts.spp, counts.other, bpm, clock.get_tempo(), params:string("clock_source"))
  print(line)
  local dt = device_text()
  print(string.format("VPT grid/arc keys=%d lit=%d arc_turns=%d arc_keys=%d devices=%d", grid_cnt.keys, grid_cnt.lit, arc_cnt.turns, arc_cnt.keys, #dt))
end

-- CI only (the plug-in's full-chain test sets VERDANDI_P2A_SELFTEST=1 and VERDANDI_TEST_HOOKS=1; nobody else has these): the virtual grid and arc are opened and driven like a mouse would, through the
-- functions the window's mouse events call, and the answers are printed as "VPT SELFTEST PASS/FAIL ...". Each step is guarded, so that one failure shows up next to the others in one run.
local function selftest()
  local function say(ok, what) print("VPT SELFTEST " .. (ok and "PASS " or "FAIL ") .. what) end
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
  local function step(name, f)
    local ok, err = pcall(f)
    if not ok then print("VPT SELFTEST FAIL " .. name .. " raised: " .. tostring(err)) end
  end
  local function vgrid_port()
    for i = 1, 4 do if gports[i] and gports[i].device and tostring(gports[i].name):find("^virtual grid") then return i end end
    return nil
  end
  local function varc_port()
    for i = 1, 4 do if aports[i] and aports[i].device then return i end end
    return nil
  end
  clock.sleep(1)
  step("open grid", function()
    _norns.grid_window("grid")
    local found = wait(function() return vgrid_port() ~= nil end, 25)
    local port = vgrid_port()
    say(found, "the virtual grid is a device in a port list: port " .. tostring(port) .. " " .. (port and (tostring(gports[port].name) .. " " .. gports[port].cols .. "x" .. gports[port].rows) or "-"))
    say(port == 1, "it took port 1 by itself (as in the standalone)")
  end)
  step("key and LED", function()
    local before = grid_cnt.keys
    say(_norns.grid_test(1, 3, 2, 1), "the window took a click on key 4,3 (down)")
    clock.sleep(0.4)
    _norns.grid_test(1, 3, 2, 0)
    wait(function() return grid_cnt.keys >= before + 2 end, 5)
    say(grid_cnt.keys >= before + 2 and grid_cnt.last == "4,3 up", "the script got key 4,3 down and up from the window: keys " .. grid_cnt.keys .. " last " .. grid_cnt.last)
    clock.sleep(0.5)
    local n, txt = _norns.test_vgrid_leds()
    print("VPT SELFTEST window LEDs: " .. tostring(n) .. " " .. tostring(txt))
    say(n ~= nil and n >= 1, "the LED the script lit is lit in the window (" .. tostring(n) .. " lit)")
    say(_norns.grid_test(4, 0, 0, 1), "the window's picture was saved (grid_window_1.png)")
  end)
  step("slot", function()
    -- what SYSTEM > DEVICES > GRID does when "virtual grid" is chosen for slot 2
    grid.set_virtual_slot(2)
    local ok = wait(function() return tostring(grid.vports[2].name):find("^virtual grid") ~= nil and grid.vports[2].device ~= nil end, 8)
    say(ok, "the virtual grid takes slot 2 when it is chosen for slot 2: slot 1 '" .. tostring(grid.vports[1].name) .. "', slot 2 '" .. tostring(grid.vports[2].name) .. "'")
    local before = grid_cnt.keys
    _norns.grid_test(1, 5, 1, 1)
    clock.sleep(0.3)
    _norns.grid_test(1, 5, 1, 0)
    wait(function() return grid_cnt.keys >= before + 2 end, 5)
    say(grid_cnt.port == 2 and grid_cnt.keys >= before + 2, "keys of the window reach a script on port 2: port " .. grid_cnt.port)
    grid.set_virtual_slot(1)
    wait(function() return tostring(grid.vports[1].name):find("^virtual grid") ~= nil end, 8)
  end)
  step("sizes", function()
    for _, w in ipairs({{1, 8, 8}, {3, 16, 16}, {2, 16, 8}}) do
      _norns.grid_test(3, w[1], 0, 0)
      local ok = wait(function()
        local p = vgrid_port()
        return p ~= nil and gports[p].cols == w[2] and gports[p].rows == w[3]
      end, 12)
      say(ok, "size button " .. w[1] .. ": the virtual grid is " .. w[2] .. "x" .. w[3])
    end
  end)
  step("arc", function()
    _norns.grid_window("arc")
    local found = wait(function() return varc_port() ~= nil end, 25)
    local port = varc_port()
    say(found, "the virtual arc is a device in a port list: port " .. tostring(port) .. " " .. (port and tostring(aports[port].name) or "-"))
    local before = arc_cnt.turns
    say(_norns.arc_test(1, 1, 300), "the arc window took a wheel turn on ring 1")
    wait(function() return arc_cnt.turns > before end, 5)
    say(arc_cnt.turns > before, "the script got an arc delta: " .. arc_cnt.last)
    _norns.arc_test(3, 1, 1)
    clock.sleep(0.2)
    _norns.arc_test(3, 1, 0)
    wait(function() return arc_cnt.keys >= 1 end, 5)
    say(arc_cnt.keys >= 1, "the script got an arc key press: " .. arc_cnt.last)
    clock.sleep(0.5)
    say(_norns.arc_test(4, 1, 1), "the arc window's picture was saved (arc_window_1.png)")
    -- what SYSTEM > DEVICES > ARC does when the arc is chosen for slot 2
    local p1 = varc_port()
    if p1 then
      local nm = arc.vports[p1].name
      arc.vports[2].name = nm
      if p1 ~= 2 then arc.vports[p1].name = "none" end
      arc.update_devices()
      before = arc_cnt.turns
      _norns.arc_test(1, 1, 300)
      wait(function() return arc_cnt.turns > before end, 5)
      say(arc_cnt.turns > before and arc_cnt.port == 2, "after choosing the arc for slot 2 the turn reaches port 2: port " .. arc_cnt.port)
    end
  end)
  print("VPT SELFTEST done")
end

function init()
  print("VPT init")
  for i = 1, MAX_PORTS do
    local m = midi.connect(i)
    names[i] = m.name or "none"
    m.event = function(data) on_event(i, data) end
  end
  engine.release(1.5)
  connect_devices()
  for _, line in ipairs(device_text()) do print("VPT " .. line) end
  local prev_add, prev_remove = grid.add, arc.add
  grid.add = function(dev)
    print(string.format("VPT grid added %s %dx%d", tostring(dev.name), dev.cols or 0, dev.rows or 0))
    if prev_add then prev_add(dev) end
  end
  arc.add = function(dev)
    print(string.format("VPT arc added %s", tostring(dev.name)))
    if prev_remove then prev_remove(dev) end
  end
  if os.getenv("VERDANDI_P2A_SELFTEST") == "1" and _norns.grid_test and _norns.arc_test and _norns.grid_window then clock.run(selftest) end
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

local function redraw_grid_page()
  screen.clear()
  screen.font_size(8)
  screen.level(15)
  screen.move(0, 7)
  screen.text("PLUG-IN TEST: GRID / ARC")
  local t = device_text()
  screen.level(10)
  if #t == 0 then
    screen.move(0, 18)
    screen.text("no grid or arc yet: press")
    screen.move(0, 26)
    screen.text("GRID / ARC in the window")
  else
    for i = 1, math.min(#t, 3) do
      screen.move(0, 15 + (i - 1) * 8)
      screen.text(string.sub(t[i], 1, 30))
    end
  end
  screen.level(15)
  screen.move(0, 43)
  screen.text("key  " .. grid_cnt.last .. "  n=" .. grid_cnt.keys)
  screen.move(0, 51)
  screen.text("arc  " .. arc_cnt.last)
  screen.level(8)
  screen.move(0, 59)
  screen.text(string.format("turns %d  pushes %d  lit %d", arc_cnt.turns, arc_cnt.keys, grid_cnt.lit))
  screen.update()
end

function key(n, z)
  if n == 3 and z == 1 then
    page = page == 1 and 2 or 1
    page_until = 0
    redraw()
  end
end

function redraw()
  if page == 2 and page_until > 0 and util.time() > page_until then page = 1 end
  if page == 2 then redraw_grid_page() return end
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
