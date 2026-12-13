-- SYSTEM > PORTS (Linux desktop and Windows, M53 step C4, docs/port/phase-m53-c4.md): what is connected, on one page, read only. A thin page over the pages that were there: the old GRID PORTS page (core/menu/gridwin.lua)
-- and MIDI ROUTES page (core/menu/midiwin.lua) on Windows, and the virmidi route (core/virmidi.lua) on Linux. nothing is re-implemented and nothing is saved here.
--   GRID           Windows: SERIALOSC (a row only while a live process or a Running service holds the ports: the rule of the old page), the grids found, the ports with a problem; both: VIRTUAL GRID (open and its slot, or closed)
--   MIDI ROUTES    Windows: the virtual MIDI cables (up = found) and the ports another program holds; Linux: VIRMIDI (working, waiting, not loaded), the ALSA route to the virtual raw MIDI card for Reaper
-- rows that do not apply on this machine are not there (a section without a row has no heading either). keys as on norns: E2 moves over the rows, K2 goes back; K3 on a Windows row opens the old page for it (the settings
-- and tests are still there: SERIALOSC stop and AUTO STOP, the route tests), K2 there comes back here.
-- M57 (Windows, docs/port/phase-m57.md): two switch rows, SHARE GRID (last row of GRID) and SHARE ARC (in the new ARC section, under VIRTUAL ARC). K3 on one turns the switch at once: while it is on the virtual
-- device belongs to the other programs on this computer (serialosc on 127.0.0.1:12002), norns scripts do not get it. "off", "on" or "blocked" (the port is held; M70: the program that holds it is named in the line under the rows, the row is kept short so that its name is not cut). both are off at every start; nothing is saved.
local winui = require 'core/menu/winui'

local m = {id = "PORTS", pos = 1, top = 1, tick = 0, sub = nil}

local VISIBLE = 5 -- lines (headings count); the two lines under them are the information and the key hint
local PAGE_TICKS = 12
local VIRTUAL = "^virtual grid"

local SHARE = {grid = 0, arc = 1} -- the kinds of _norns.share_set

local function dbg(s) print("PORTS page: " .. s) end

local function windows() return os.getenv("NORNS_PLATFORM") == "windows" end

--- the virtual grid: open (and the slot it has) or closed (and the slot it takes when it is opened). nil without a grid module (a test without one)
function m.virtual_grid()
  local g = _G.grid
  if type(g) ~= "table" then return nil end
  local open
  for _, d in pairs(g.devices or {}) do
    if type(d) == "table" and type(d.name) == "string" and d.name:find(VIRTUAL) then open = d end
  end
  local slot
  if open then
    for i = 1, 4 do
      local v = g.vports and g.vports[i]
      if v and v.device == open then slot = i end
    end
  end
  return open ~= nil, slot or g.vslot or 1
end

-- the old pages' data (their parsers are theirs: the pages are asked, not copied). a page without data gives no rows
local function grid_rows()
  local gw = require 'core/menu/gridwin'
  local r = {}
  local ok, rows = pcall(gw.rows)
  if not ok then dbg("the grid page raised an error: " .. tostring(rows)) return r end
  for _, row in ipairs(rows) do
    -- the problems, SERIALOSC (only when it is running: gridwin builds it only then) and the grids; its own GRIDS count and AUTO STOP and the other ports are in the old page
    if row.kind == "note" or row.kind == "serialosc" or row.kind == "grid" then
      local value = row.value
      if row.kind == "serialosc" then value = "running" end -- (the old row's value is a question or an answer: it belongs to the old page)
      r[#r + 1] = {label = row.label, value = value, help = row.help, opens = "grid", warn = row.kind ~= "grid"}
    end
  end
  return r
end

local function midi_rows()
  local mw = require 'core/menu/midiwin'
  local r = {}
  local ok, rows = pcall(mw.rows)
  if not ok then dbg("the midi page raised an error: " .. tostring(rows)) return r end
  for _, row in ipairs(rows) do
    if row.kind == "note" then
      r[#r + 1] = {label = row.label, value = "held", help = row.help, opens = "midi", warn = true}
    end
  end
  for _, c in ipairs(mw.st and mw.st.cable_list or {}) do
    r[#r + 1] = {label = c, value = "up", opens = "midi",
      help = c .. " is a virtual MIDI port that is up. Give it a vport on SYSTEM > DEVICES > MIDI; the other program uses the same port."}
  end
  if #(mw.st and mw.st.cable_list or {}) == 0 then
    r[#r + 1] = {label = "CABLES", value = "none", opens = "midi",
      help = "No virtual MIDI port found. To connect another program install loopMIDI (free) and add a port. K3 shows the details."}
  end
  return r
end

local function virmidi_rows()
  local V = require 'core/virmidi'
  if not V.configured() then return {} end
  local count, names = 0, ""
  if _norns and _norns.alsa_midi_link then count, names = _norns.alsa_midi_link() end
  local state, matched = V.state({to = V.to(), count = count, names = names, loaded = V.loaded()})
  if state == "working" then
    return {{label = "VIRMIDI", value = "working", help = "ALSA MIDI: VERDANDI OUT -> " .. ((matched or ""):match("^[^,]+") or V.to()) .. ". In Reaper enable this port as an input. SYSTEM > DEVICES > VIRMIDI has the guide."}}
  elseif state == "not loaded" then
    return {{label = "VIRMIDI", value = "not loaded", warn = true, help = "ALSA MIDI: snd-virmidi is not loaded. SYSTEM > DEVICES > VIRMIDI loads it."}}
  end
  return {{label = "VIRMIDI", value = "waiting", warn = true, help = "ALSA MIDI: no port named " .. V.to() .. " yet. SYSTEM > DEVICES > VIRMIDI has the guide."}}
end

-- the switches (_norns.share_status: "grid=off|on|blocked: <program>", "arc=...", "grid_open=0|1", "arc_open=0|1"). nil where there is no such thing (the Mac build)
local function share_status()
  if not (_norns and _norns.share_status) then return nil end
  local ok, text = pcall(_norns.share_status)
  if not ok or type(text) ~= "string" then return nil end
  local t = {}
  for k, v in text:gmatch("([%w_]+)=([^\n]*)") do t[k] = v end
  return t
end

-- Linux (M71): Verdandi never stops a program or a service of the system; SYSTEM > DEVICES shows how to stop serialosc
local function blocked_help(blocked)
  if windows() then
    return "Blocked by " .. blocked .. ": it holds UDP port 12002 (a serialosc?). Close it, then press K3 to try again."
  end
  return "Blocked by " .. blocked .. ": it holds UDP port 12002 (a serialosc?). Verdandi does not stop it. SYSTEM > DEVICES shows how to stop serialosc. Then press K3 to try again."
end

-- the real grids (_norns.share_real_list: one line each, tab separated: serial, name, cols, rows, state, plugged, path)
local function real_grids()
  local r = {}
  if not (_norns and _norns.share_real_list) then return r end
  local ok, text = pcall(_norns.share_real_list)
  if not ok or type(text) ~= "string" then return r end
  for line in text:gmatch("[^\n]+") do
    local f = {}
    for part in (line .. "\t"):gmatch("([^\t]*)\t") do f[#f + 1] = part end
    if #f >= 7 then
      r[#r + 1] = {serial = f[1], name = f[2], cols = tonumber(f[3]) or 0, rows = tonumber(f[4]) or 0, state = f[5], plugged = f[6] == "1", path = f[7]}
    end
  end
  return r
end

-- "COM6" from \\.\COM6, "ttyUSB0" from /dev/ttyUSB0: the port as the owner knows it
local function port_name(path)
  local p = tostring(path or ""):match("([^/\\]+)$") or ""
  return p
end

function m.real_label(g)
  local keys = (g.cols or 0) * (g.rows or 0)
  local port = port_name(g.path)
  local label = "SHARE " .. (keys > 0 and tostring(keys) or "GRID")
  if port:lower():match("^com%d") then port = port:upper() end
  if #port > 10 then port = "#" .. tostring(g.serial or ""):sub(-4) end -- (a long port name would cut the row: the end of the serial names the grid then)
  if port ~= "" then label = label .. " " .. port end
  return label
end

local function real_row(g)
  local on = g.state == "on"
  local blocked = g.state and g.state:match("^blocked: (.*)$")
  local what = g.name ~= "" and g.name or "grid"
  local label = m.real_label(g)
  if on then
    local gone = g.plugged and "" or " It is unplugged now: it is shared again when it is plugged in."
    return {label = label, value = "on", real = g.serial, on = true,
      help = "On: other programs on this computer use " .. what .. " (OSC, 127.0.0.1 port 12002). Scripts do not get it now. K3 turns it off and gives it back." .. gone}
  elseif blocked then
    return {label = label, value = "blocked", real = g.serial, warn = true, program = blocked, help = blocked_help(blocked)}
  end
  return {label = label, value = "off", real = g.serial,
    help = "Off. K3 lets other programs on this computer, such as a Max for Live device, use " .. what .. ". Scripts do not get it while it is on."}
end

local function share_row(what, state)
  local on = state == "on"
  local blocked = state and state:match("^blocked: (.*)$")
  local label = "SHARE " .. what:upper()
  local dev = "virtual " .. what
  if on then
    return {label = label, value = "on", share = SHARE[what], on = true,
      help = "On: other programs on this computer use the " .. dev .. " (OSC, 127.0.0.1 port 12002). Scripts do not get it now. K3 turns it off and gives it back."}
  elseif blocked then
    return {label = label, value = "blocked", share = SHARE[what], warn = true, program = blocked,
      help = blocked_help(blocked)}
  end
  return {label = label, value = "off", share = SHARE[what],
    help = "Off. K3 lets other programs on this computer, such as a Max for Live device, use the " .. dev .. ". Scripts do not get it while it is on."}
end

--- the sections: {{head = "GRID", rows = {{label, value, help, opens, warn}}}, ...}. a section without a row is not there
function m.sections()
  local secs = {}
  local g = {}
  if windows() then for _, r in ipairs(grid_rows()) do g[#g + 1] = r end end
  local st = share_status()
  local open, slot = m.virtual_grid()
  if st and st.grid_open == "1" then open = true end -- (shared: open, but not in norns' list)
  if open ~= nil then
    if st and st.grid == "on" and open then
      g[#g + 1] = {label = "VIRTUAL GRID", value = "shared", help = "The virtual grid is open and shared with other programs. Scripts do not get it until SHARE GRID is off."}
    elseif open then
      g[#g + 1] = {label = "VIRTUAL GRID", value = "open " .. slot, help = "The virtual grid is open, in slot " .. slot .. ". Choose its slot on SYSTEM > DEVICES > GRID."}
    else
      g[#g + 1] = {label = "VIRTUAL GRID", value = "closed", help = "The virtual grid is closed. When it is opened it takes slot " .. slot .. " (SYSTEM > DEVICES > GRID)."}
    end
  end
  if st then g[#g + 1] = share_row("grid", st.grid) end
  for _, rg in ipairs(real_grids()) do g[#g + 1] = real_row(rg) end -- (M71) one SHARE row for every real grid
  if #g > 0 then secs[#secs + 1] = {head = "GRID", rows = g} end
  if st then
    local a = {}
    local aopen = st.arc_open == "1"
    if st.arc == "on" and aopen then
      a[#a + 1] = {label = "VIRTUAL ARC", value = "shared", help = "The virtual arc is open and shared with other programs. Scripts do not get it until SHARE ARC is off."}
    elseif aopen then
      a[#a + 1] = {label = "VIRTUAL ARC", value = "open", help = "The virtual arc is open. Open or close it with the ARC button of the window."}
    else
      a[#a + 1] = {label = "VIRTUAL ARC", value = "closed", help = "The virtual arc is closed. Switching SHARE ARC on opens it."}
    end
    a[#a + 1] = share_row("arc", st.arc)
    secs[#secs + 1] = {head = "ARC", rows = a}
  end
  local mid = windows() and midi_rows() or virmidi_rows()
  if #mid > 0 then secs[#secs + 1] = {head = "MIDI ROUTES", rows = mid} end
  return secs
end

--- the lines as drawn: a heading, then its rows ({head = "GRID"} or {row = <row>, i = <the number of the row among all rows>})
function m.lines()
  local t, i = {}, 0
  for _, s in ipairs(m.sections()) do
    t[#t + 1] = {head = s.head}
    for _, row in ipairs(s.rows) do
      i = i + 1
      t[#t + 1] = {row = row, i = i}
    end
  end
  return t, i
end

local function selected(lines, n)
  m.pos = math.max(1, math.min(m.pos, math.max(1, n)))
  for _, l in ipairs(lines) do if l.i == m.pos then return l.row end end
  return nil
end

local function sel_line(lines)
  for k, l in ipairs(lines) do if l.i == m.pos then return k end end
  return 1
end

local function clamp_top(lines)
  local k = sel_line(lines)
  local want = k
  if lines[k] and lines[k].row and (k == 2) then want = 1 end -- the first row shows its heading
  if want < m.top then m.top = want end
  if k > m.top + VISIBLE - 1 then m.top = k - VISIBLE + 1 end
  m.top = math.max(1, math.min(m.top, math.max(1, #lines - VISIBLE + 1)))
end

local function fit(s, w) return winui.fit(s, w) end

local SUB = {grid = 'core/menu/gridwin', midi = 'core/menu/midiwin'}

local function stop_timer() if _menu and _menu.timer then _menu.timer:stop() end end
local function start_timer()
  _menu.timer.time = 0.5
  _menu.timer.count = -1
  _menu.timer.event = function() m.timer() end
  _menu.timer:start()
end

local function refresh()
  if not windows() then return end
  for _, id in pairs(SUB) do
    local ok, err = pcall(function() require(id).refresh() end)
    if not ok then dbg("reading " .. id .. " raised an error: " .. tostring(err)) end
  end
end

m.init = function()
  m.pos, m.top, m.tick, m.sub = 1, 1, 0, nil
  refresh()
  start_timer()
end

m.deinit = function()
  if m.sub then require(SUB[m.sub]).deinit() m.sub = nil end
  stop_timer()
end

m.timer = function()
  m.tick = m.tick + 1
  refresh()
  _menu.redraw()
end

m.key = function(n, z)
  if m.sub then
    local page = require(SUB[m.sub])
    if page.key(n, z) == "back" then
      page.deinit()
      m.sub = nil
      start_timer()
    end
    _menu.redraw()
    return
  end
  if z ~= 1 then return end
  if n == 2 then
    _menu.set_page("SYSTEM")
  elseif n == 3 then
    local lines, total = m.lines()
    local row = selected(lines, total)
    if row and row.real then
      local ok, r = pcall(_norns.share_real_set, row.real, not row.on)
      if not ok then dbg("share_real_set raised an error: " .. tostring(r)) end
      _menu.redraw()
    elseif row and row.share then
      -- the switch turns at once; blocked, off: on (tried), on: off
      local ok, r = pcall(_norns.share_set, row.share, not row.on)
      if not ok then dbg("share_set raised an error: " .. tostring(r)) end
      _menu.redraw()
    elseif windows() and row and row.opens then
      stop_timer()
      m.sub = row.opens
      require(SUB[m.sub]).init()
      _menu.redraw()
    end
  end
end

m.enc = function(n, delta)
  if m.sub then require(SUB[m.sub]).enc(n, delta) return end
  if n == 2 then
    local _, total = m.lines()
    m.pos = util.clamp(m.pos + (delta > 0 and 1 or -1) * math.max(1, math.floor(math.abs(delta) + 0.5)), 1, math.max(1, total))
    m.tick = 0
    _menu.redraw()
  end
end

local function scrollbar(first, total)
  if total <= VISIBLE then return end
  local h = math.max(4, math.floor(40 * VISIBLE / total))
  local y = 8 + math.floor((40 - h) * (first - 1) / math.max(1, total - VISIBLE))
  screen.level(6)
  screen.rect(126, y, 2, h)
  screen.fill()
end

local function hint(row)
  if row and (row.share or row.real) then return row.on and "K3 OFF  K2 BACK" or "K3 ON  K2 BACK" end
  if windows() and row and row.opens then return "K3 DETAILS  K2 BACK" end
  return "K2 BACK"
end

-- the rows (the old pages draw themselves while one is open)
function m.draw_rows()
  screen.clear()
  local lines, total = m.lines()
  local row = selected(lines, total)
  clamp_top(lines)
  local selk = sel_line(lines)
  if #lines == 0 then
    screen.level(4)
    screen.move(0, 8)
    screen.text("NOTHING TO SHOW")
  end
  for i = 0, VISIBLE - 1 do
    local l = lines[m.top + i]
    if l then
      local y = 8 + 9 * i
      screen.move(0, y)
      if l.head then
        screen.level(2)
        screen.text("- " .. l.head .. " -")
      else
        local value = l.row.value or ""
        local lw = 124 - screen.text_extents(value) - 5
        screen.level(m.top + i == selk and 15 or 4)
        screen.text(fit(l.row.label, math.max(20, lw)))
        screen.move(124, y)
        screen.text_right(value)
      end
    end
  end
  scrollbar(m.top, #lines)
  -- under the rows: the full text of the selected row (its name too, when it was cut), over two lines when it is long, and the keys
  local text = ""
  if row then
    text = row.help or ""
    local lw = 124 - screen.text_extents(row.value or "") - 5
    if screen.text_extents(row.label) > math.max(20, lw) then text = row.label .. ": " .. text end
  end
  local pages = winui.help_pages(text, m.tick, PAGE_TICKS)
  screen.level(6)
  if #pages >= 2 then
    screen.move(0, 53) screen.text(pages[1])
    screen.move(0, 62) screen.text(pages[2])
  else
    screen.move(0, 53) screen.text(pages[1] or "")
    screen.level(2)
    screen.move(0, 62) screen.text(fit(hint(row), 124))
  end
  screen.update()
end

m.redraw = function()
  if m.sub then require(SUB[m.sub]).redraw() return end
  local ok, err = pcall(m.draw_rows)
  if not ok then dbg("redraw raised an error: " .. tostring(err)) end
end

return m
