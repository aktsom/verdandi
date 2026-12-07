-- M53 step C4 (docs/port/phase-m53-c4.md): SYSTEM > PORTS, one read-only page over the old GRID PORTS and MIDI ROUTES pages (Windows) and the virmidi route (Linux). rows per platform, rows that do not apply are
-- hidden, the virtual grid state, K3 opens the old page and K2 comes back, the SYSTEM list (one entry more right after DEVICES, the DEVICES list two entries fewer on Windows), the Mac untouched, nothing wider than the screen.
--   NORNS_PLATFORM=windows|linux|macos FONT_WIDTHS=<table> lua5.3 linux/tests/ports_page_test.lua
local platform = assert(os.getenv("NORNS_PLATFORM"), "NORNS_PLATFORM")
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path
local fails = 0
local function check(c, w) if not c then fails = fails + 1; print("FAIL [" .. platform .. "] " .. w) end end

local W
if os.getenv("FONT_WIDTHS") then W = dofile("linux/tests/page_width.lua"); W.load(os.getenv("FONT_WIDTHS")); W.install()
else screen = setmetatable({}, {__index = function() return function() end end}); screen.text_extents = function(s) return #s * 5 end end
local drawn = {}
local base = {}
for _, k in ipairs({"clear", "text", "text_right"}) do base[k] = screen[k] end
screen.clear = function() drawn = {}; if base.clear then base.clear() end end
screen.text = function(s) drawn[#drawn + 1] = s; if base.text then base.text(s) end end
screen.text_right = function(s) drawn[#drawn + 1] = s; if base.text_right then base.text_right(s) end end
local function shown(s) for _, t in ipairs(drawn) do if t:find(s, 1, true) then return true end end return false end
util = {clamp = function(x, a, b) return math.max(a, math.min(b, x)) end}

local grid_status, midi_status, so_status = "", "backend=WinMM\ndevices=0\ncables=0\nosc_port=9201\nroute_state=idle\n", ""
local pushed = {}
_menu = {timer = {start = function() end, stop = function() end}, redraw = function() end, set_page = function(p) pushed[#pushed + 1] = p end}
norns = {none = function() end, menu = {status = function() return true end}}
_norns = {ext_list = function() return {} end, alsa_midi_link = function() return 0, "" end}
if platform == "windows" then
  _norns.grid_status = function() return grid_status end
  _norns.midi_status = function() return midi_status end
  _norns.serialosc_status = function() return so_status end
  _norns.serialosc_stop = function() return 0 end
end
grid = {devices = {}, vports = {}, vslot = 1}
for i = 1, 4 do grid.vports[i] = {name = "none"} end

-- ---- the SYSTEM list ----
local sys = dofile("lua/core/menu/system.lua")
local function index(list, name) for i, e in ipairs(list) do if e:find(name, 1, true) == 1 then return i end end end
if platform == "macos" then
  check(index(sys.list, "PORTS") == nil, "the Mac has no PORTS entry")
  check(table.concat(sys.list, "|") == "DEVICES > |AUDIO >|MODS >|SCREEN >|THEME >|MIDI MAP >|EXT FOLDERS >|CLEAN UP >|RESET|RESTART", "the Mac list is exactly as it was: " .. table.concat(sys.list, "|"))
  for _, p in ipairs(sys.pages) do check(p ~= "PORTS", "no PORTS page id on the Mac") end
  check(sys.pages[index(sys.list, "SCREEN")] == "UI" and sys.pages[index(sys.list, "THEME")] == "BOX" and sys.pages[index(sys.list, "CLEAN UP")] == "CLEANUP", "the Mac keeps its own pages")
  print(fails == 0 and "ports page (macos): untouched" or (fails .. " failures"))
  os.exit(fails == 0)
end
check(index(sys.list, "PORTS") == index(sys.list, "DEVICES") + 1, "PORTS is right after DEVICES")
check(sys.pages[index(sys.list, "PORTS")] == "PORTS", "its page id")
for _, p in ipairs(sys.pages) do check(p ~= "GRIDWIN" and p ~= "MIDIWIN", "no extra page ids for the old pages") end
check(#sys.list == #sys.pages, "list and pages agree")
check(#sys.list == 9, "the list is the FILES list plus PORTS (8 + 1): " .. #sys.list)

-- ---- the DEVICES list ----
package.loaded["core/keyboard"] = {keymap = {us = true}, selected_map = "us"}
midi = {devices = {}, vports = {}, update_devices = function() end}
for i = 1, 16 do midi.vports[i] = {name = "none"} end
arc, hid = {devices = {}, vports = {}}, {devices = {}, vports = {}}
local V = require 'core/virmidi'
V.to = function() return "" end
local dev = dofile("lua/core/menu/devices.lua")
dev.init()
for _, e in ipairs(dev.list) do check(e ~= "grid ports" and e ~= "midi routes", "DEVICES has no " .. e .. " entry") end

-- ---- the page ----
local page = dofile("lua/core/menu/ports.lua")
local function rows_of(head)
  for _, s in ipairs(page.sections()) do if s.head == head then return s.rows end end
  return nil
end
local function labels(head) local t = {} for _, r in ipairs(rows_of(head) or {}) do t[#t + 1] = r.label end return table.concat(t, "|") end
local function heads() local t = {} for _, s in ipairs(page.sections()) do t[#t + 1] = s.head end return table.concat(t, "|") end
local function select_row(i) page.enc(2, -99); page.enc(2, i - 1) end

local so_running = "running=1\nso_note=serialosc is running as a Windows service (serialosc). It keeps the grids' serial ports.\nso_prevent=In an administrator Command Prompt: sc stop serialosc.\nso_proc=100 serialoscd.exe\nso_service=serialosc (running)\n"

if platform == "windows" then
  -- nothing connected: no serialosc row, the virtual grid closed, no cables
  page.init(); page.redraw()
  check(heads() == "GRID|MIDI ROUTES", "sections: " .. heads())
  check(labels("GRID") == "VIRTUAL GRID", "nothing connected: only the virtual grid in GRID: " .. labels("GRID"))
  check(rows_of("GRID")[1].value == "closed", "the virtual grid is closed")
  check(rows_of("GRID")[1].help:find("slot 1", 1, true), "closed: says the slot it takes")
  check(labels("MIDI ROUTES") == "CABLES" and rows_of("MIDI ROUTES")[1].value == "none", "no cable: one row that says none")
  check(shown("- GRID -") and shown("- MIDI ROUTES -") and shown("VIRTUAL GRID") and shown("closed"), "drawn with headings")
  -- serialosc not running (a stale file says nothing): no row. the old page's rule is used, not a new one
  so_status = "running=0\nso_proc=\n"
  page.init()
  check(not labels("GRID"):find("SERIALOSC", 1, true), "serialosc not running: no row")
  -- serialosc running: a warning row
  so_status = so_running
  page.init(); page.redraw()
  check(labels("GRID"):find("SERIALOSC", 1, true) == 1, "serialosc running: the first row of GRID: " .. labels("GRID"))
  check(rows_of("GRID")[1].value == "running" and rows_of("GRID")[1].help:find("Windows service", 1, true), "its state and its help")
  -- grids and problems: the same data as the old page
  so_status = ""
  grid_status = "grid=COM6\tm1234567\tmonome 128\t16\t8\nnote=COM21: a monome is on this port but did not answer (m1111111). Unplug it and plug it in again\nother=COM9: USB Serial Port: not a monome\n"
  page.init()
  local l = labels("GRID")
  check(l:find("COM21", 1, true) and l:find("monome 128", 1, true) and l:find("VIRTUAL GRID", 1, true), "the grid and the problem are rows: " .. l)
  check(not l:find("COM9", 1, true) and not l:find("AUTO STOP", 1, true) and not l:find("GRIDS", 1, true), "the old page's own rows (other ports, AUTO STOP, the count) stay on the old page: " .. l)
  -- the virtual grid open: its slot
  local vg = {name = "virtual grid"}
  grid.devices[1] = vg
  grid.vports[2].device = vg
  page.init()
  local v
  for _, r in ipairs(rows_of("GRID")) do if r.label == "VIRTUAL GRID" then v = r end end
  check(v and v.value == "open 2", "the virtual grid is open in slot 2: " .. tostring(v and v.value))
  grid.devices[1] = nil; grid.vports[2].device = nil; grid.vslot = 3
  page.init()
  for _, r in ipairs(rows_of("GRID")) do if r.label == "VIRTUAL GRID" then v = r end end
  check(v.value == "closed" and v.help:find("slot 3", 1, true), "closed again: the slot it takes is 3")
  grid.vslot = 1
  -- the MIDI routes: cables up, a held port is a warning
  midi_status = "backend=WinMM\ndevices=3\ncables=2\nosc_port=9201\ncable=loopMIDI Port 1\ncable=loopMIDI Port 2\nnote=Fireface UC MIDI: held by another program (its input)\nroute_state=idle\n"
  page.init(); page.redraw()
  local mr = rows_of("MIDI ROUTES")
  check(#mr == 3 and mr[1].label == "Fireface UC MIDI" and mr[1].value == "held" and mr[2].value == "up" and mr[3].value == "up", "held port first, then the cables up")
  check(not shown("TEST") and not shown("OSC IN"), "no tests and no OSC row on this page (they stay on the old page)")
  check(not labels("MIDI ROUTES"):find("CABLES", 1, true), "cables found: no 'none' row")
  -- no new settings: E3 and K1 change nothing, K3 on the virtual grid row opens nothing
  local before = labels("GRID") .. "|" .. labels("MIDI ROUTES")
  page.enc(3, 5); page.key(1, 1)
  check(before == labels("GRID") .. "|" .. labels("MIDI ROUTES") and page.sub == nil, "E3 and K1 do nothing")
  select_row(#rows_of("GRID")); page.key(3, 1)
  check(page.sub == nil, "K3 on the virtual grid row opens nothing")
  -- K3 on a grid row opens the old page, its own keys work there, K2 comes back here
  grid_status = "grid=COM6\tm1234567\tmonome 128\t16\t8\n"
  so_status = so_running
  page.init(); select_row(1); page.key(3, 1); page.redraw()
  check(page.sub == "grid" and shown("running") , "K3 on SERIALOSC opens the old grid page")
  page.key(3, 1); page.redraw()
  check(shown("K3 AGAIN"), "the old page's own K3 (ask once) works inside")
  page.key(2, 1)
  check(page.sub == nil, "K2 on the old page comes back to PORTS")
  check(#pushed == 0, "and does not leave PORTS")
  page.redraw()
  check(shown("- GRID -"), "the PORTS rows are drawn again")
  select_row(#rows_of("GRID") + 1); page.key(3, 1); page.redraw()
  check(page.sub == "midi", "K3 on a MIDI route opens the old midi page")
  page.key(2, 1)
  page.key(2, 1)
  check(pushed[#pushed] == "SYSTEM", "K2 on PORTS goes back to SYSTEM")
  page.deinit()
  -- the long names: nothing wider than the screen, the full name in the information area
  so_status = so_running
  grid_status = "grid=COM6\tm1234567\tmonome 128 (a very long name for a grid)\t16\t8\nnote=COM21: a monome is on this port but did not answer (m1111111). Unplug it and plug it in again; it is tried again every few seconds\n"
  midi_status = "backend=WinMM\ndevices=9\ncables=2\nosc_port=9201\ncable=loopMIDI Port 1 (very long name indeed)\ncable=Windows MIDI Services Loopback A\nnote=Fireface UC MIDI Port 1 (RME Driver): held by another program (its input)\nroute_state=idle\n"
  page.init()
  local _, total = page.lines()
  select_row(1)
  local bad, count, long_full = 0, 0, false
  for pos = 1, total do
    select_row(pos)
    for t = 0, 60, 6 do
      page.tick = t; if W then W.clear() end; page.redraw(); count = count + 1
      if W then local vio = W.violations(); if #vio > 0 then bad = bad + 1; print("   too wide: " .. table.concat(vio, "; ")) end end
    end
  end
  check(bad == 0 and count > 20, "no text wider than the screen or over another (" .. count .. " views)")
  select_row(1)
  for pos = 1, total do
    select_row(pos); page.tick = 0; page.redraw()
    if shown("very long name") then long_full = true end
  end
  check(long_full, "a name that is cut in its row is shown in the information area")
else
  -- Linux
  V.to = function() return "" end
  page.init(); page.redraw()
  check(heads() == "GRID", "no route set: only GRID (no MIDI ROUTES heading): " .. heads())
  check(labels("GRID") == "VIRTUAL GRID", "the virtual grid row, as on Windows")
  check(rows_of("GRID")[1].value == "closed", "closed")
  for _, bad in ipairs({"SERIALOSC", "CABLES", "AUTO STOP", "GRIDS", "TEST", "OSC IN"}) do
    check(not shown(bad), "no Windows-only row: " .. bad)
  end
  -- a route that works
  V.to = function() return "Virtual Raw MIDI" end
  V.loaded = function() return true end
  _norns.alsa_midi_link = function() return 1, "Virtual Raw MIDI 0-0" end
  page.init(); page.redraw()
  check(heads() == "GRID|MIDI ROUTES" and labels("MIDI ROUTES") == "VIRMIDI", "a route set: VIRMIDI under MIDI ROUTES")
  check(rows_of("MIDI ROUTES")[1].value == "working" and rows_of("MIDI ROUTES")[1].help:find("Virtual Raw MIDI 0-0", 1, true), "working, with the port in the help")
  -- the same checks as the start-up note: whatever the note calls broken, the page calls broken
  local cases = {
    {to = "Virtual Raw MIDI", count = 1, names = "Virtual Raw MIDI 0-0", loaded = true, since = 100, now = 105},
    {to = "Virtual Raw MIDI", count = 0, names = "", loaded = false},
    {to = "Virtual Raw MIDI", count = 0, names = "", loaded = true},
    {to = "Other Synth", count = 0, names = "", loaded = true},
  }
  check(V.state(cases[1]) == "working" and V.note(cases[1]) ~= nil, "case 1: a port matched: working (the note would show too, once)")
  check(V.state(cases[2]) == "not loaded" and V.note(cases[2]) ~= nil and V.note(cases[2]):find("not loaded", 1, true), "case 2: the module is not loaded: the note says it, the page says it")
  check(V.state(cases[3]) == "waiting" and V.note(cases[3]) ~= nil and V.note(cases[3]):find("waiting", 1, true), "case 3: no port yet: the note says it, the page says it")
  check(V.state(cases[4]) == "waiting" and V.note(cases[4]) == nil, "case 4: another prefix, no port: no note, the page says waiting")
  check(V.state({to = "", count = 0}) == "off", "no setting: off")
  -- not loaded
  V.loaded = function() return false end
  _norns.alsa_midi_link = function() return 0, "" end
  page.init(); page.redraw()
  check(rows_of("MIDI ROUTES")[1].value == "not loaded" and shown("not loaded"), "module not loaded: said")
  check(rows_of("MIDI ROUTES")[1].help:find("SYSTEM > DEVICES > VIRMIDI", 1, true), "and where to go")
  -- loaded, no port yet
  V.loaded = function() return true end
  page.init()
  check(rows_of("MIDI ROUTES")[1].value == "waiting", "no port yet: waiting")
  -- virtual grid open
  local vg = {name = "virtual grid"}
  grid.devices[1] = vg; grid.vports[1].device = vg
  page.init()
  check(rows_of("GRID")[1].value == "open 1", "the virtual grid open in slot 1 (the same as on Windows)")
  -- read only: K3 and E3 do nothing, K2 goes back
  local b = labels("GRID") .. labels("MIDI ROUTES")
  page.enc(3, 3); page.key(3, 1); page.key(1, 1)
  check(page.sub == nil and #pushed == 0 and b == labels("GRID") .. labels("MIDI ROUTES"), "K3, E3 and K1 do nothing")
  page.key(2, 1)
  check(pushed[#pushed] == "SYSTEM", "K2 goes back to SYSTEM")
  page.deinit()
end

-- the page has no other way to a setting
local f = assert(io.open("lua/core/menu/ports.lua")); local src = f:read("a"); f:close()
check(not src:find("save_setting", 1, true) and not src:find("norns.state", 1, true) and not src:find("serialosc_stop", 1, true), "ports.lua saves nothing and stops nothing itself")
print(fails == 0 and ("ports page (" .. platform .. "): all scenarios pass") or (fails .. " failures"))
os.exit(fails == 0)
