-- M53 step C2 (docs/port/phase-m53-c2.md): SYSTEM > LOOK, SCREEN and THEME as one page with two sections (lua/core/menu/look.lua, system.lua). the real pages SCREEN (ui.lua), THEME (box.lua), the real picker and the real
-- settings code run; the screen is recorded. run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/look_page_test.lua     (also windows)
--   NORNS_PLATFORM=macos lua5.3 linux/tests/look_page_test.lua     (the Mac: the two pages stay apart, no LOOK)
package.path = "lua/?.lua;lua/core/?.lua;lua/lib/?.lua;" .. package.path
local platform = os.getenv("NORNS_PLATFORM")
local on = platform == "linux" or platform == "windows"
local tmp = os.tmpname()
os.remove(tmp)
os.execute("mkdir -p " .. tmp)
local real_open, real_remove, real_rename, real_execute = io.open, os.remove, os.rename, os.execute
local function map(p) return (p:gsub("^/home/we", tmp)) end
io.open = function(p, m) return real_open(map(p), m) end
os.remove = function(p) return real_remove(map(p)) end
os.rename = function(a, b) return real_rename(map(a), map(b)) end
os.execute = function(cmd) return real_execute((cmd:gsub("/home/we", tmp))) end
local real_print = print
local printed = {}
print = function(...) local t = {} for i = 1, select("#", ...) do t[#t + 1] = tostring((select(i, ...))) end printed[#printed + 1] = table.concat(t, " ") end
local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; real_print("FAIL " .. what) end end
local function slurp(p) local h = real_open(map(p)); if not h then return nil end local c = h:read("a"); h:close(); return c end
local function put(p, text) real_execute("mkdir -p '" .. map(p):match("^(.*)/[^/]*$") .. "'"); local h = real_open(map(p), "w"); h:write(text); h:close() end

local texts = {}
screen = setmetatable({}, {__index = function() return function() end end})
screen.clear = function() texts = {} end
screen.text = function(s) texts[#texts + 1] = tostring(s) end
screen.text_right = function(s) texts[#texts + 1] = tostring(s) end
screen.text_extents = function(s) return #tostring(s) * 5 end
local function shown(s) for _, t in ipairs(texts) do if t:find(s, 1, true) then return true end end return false end
_norns = {ui_look = function() end, box_look = function() end, key = function() end, enc = function() end, show_control = function() end, toast = function() end, ext_list = function() return {} end}
local pushed = {}
local look
_menu = {mode = true, page = "LOOK", redraw = function() if look then look.redraw() end end, set_page = function(p) pushed[#pushed + 1] = p end, set_mode = function() end}
_path = {keyboard_layout = "/nonexistent/keyboard.layout"}
util = {clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end,
  scandir = function(dir) local out = {} local p = io.popen("ls -p '" .. map(dir) .. "' 2>/dev/null") for l in p:lines() do out[#out + 1] = l end p:close() return out end}
package.loaded.util = util
local owner_key
norns = {none = function() end, menu = {status = function() return true end, get_key = function() return owner_key end, set = function(e, k) owner_key = k end}}
package.loaded.textentry = {enter = function() end}
local picker = require 'core/menu/picker'
local picker_opts
picker.open = function(o) picker_opts = o end
local ctrl_down = false
package.loaded['core/keyboard'] = {ctrl = function() return ctrl_down end, shift = function() return false end}
local clip = {}
package.loaded['core/clipboard'] = {copy = function(t) clip.copied = t return true end, paste_colour = function(cb) clip.paste_cb = cb end}
local ui = require 'core/ui_settings'
ui.log = function() end
local box = require 'core/box_settings'
box.log = function() end

-- ---- SYSTEM's list ----
local system = dofile("lua/core/menu/system.lua")
local function has(list, s) for _, v in ipairs(list) do if v:find(s, 1, true) then return true end end return false end
if on then
  check(has(system.list, "LOOK") and not has(system.list, "SCREEN") and not has(system.list, "THEME"), "SYSTEM lists LOOK and neither SCREEN nor THEME: " .. table.concat(system.list, ","))
  local at
  for i, p in ipairs(system.pages) do if p == "LOOK" then at = i end end
  check(at ~= nil and system.pages[at] == "LOOK" and system.list[at]:find("LOOK", 1, true) ~= nil, "the entry LOOK opens the page LOOK")
  check(#system.list == #system.pages, "list and pages have the same length")
  local f
  for i, p in ipairs(system.pages) do if p == "FILES" then f = i end end
  check(f ~= nil and system.pages[f - 1] == "MIDIMAP" and system.pages[f + 1] == "RESET", "FILES (M53 C3: CLEAN UP and EXT FOLDERS) is below MIDI MAP")
else
  check(has(system.list, "SCREEN") and has(system.list, "THEME") and not has(system.list, "LOOK"), "the Mac: SCREEN and THEME stay as two entries: " .. table.concat(system.list, ","))
  check(system.pages[4] == "UI" and system.pages[5] == "BOX", "the Mac: the pages are UI and BOX")
  if fails > 0 then real_print("look_page_test: " .. fails .. " failed") os.exit(1) end
  real_print("look_page_test: all passed (the Mac: unchanged, no LOOK)")
  os.exit(0)
end

look = dofile("lua/core/menu/look.lua")
owner_key = look.key
local function fresh()
  os.execute("rm -rf '" .. tmp .. "'/ui.conf '" .. tmp .. "'/screen-presets '" .. tmp .. "'/box.conf '" .. tmp .. "'/box-presets")
  ui.load(); ui.reload_presets(); box.load()
  look.init()
  look.redraw()
end
local function press(n) look.key(n, 1); look.key(n, 0) end
local function names()
  local t = {}
  for _, l in ipairs(look.lines()) do t[#t + 1] = l.head and ("[" .. l.head .. "]") or l.row end
  return table.concat(t, ",")
end
local function sel() local s, r = look.selected() return s .. ":" .. tostring(r) end
local function goto_row(sec, name)
  look.sec = sec
  local sub = sec == "ui" and require('core/menu/ui') or require('core/menu/box')
  for i, r in ipairs(sub.rows()) do if r == name then sub.pos = i end end
  look.redraw()
end

-- ---- the rows: both pages, nothing lost ----
fresh()
check(names() == "[SCREEN],PRESET,COLOUR,BRIGHTNESS,CONTRAST,SCREENSAVER,SAVE,[THEME],GRID LEDS,GRID,ARC LEDS,ARC,STYLE,PIXEL LOOK,PRESET,NORNS,KEYS,ENCODERS,BUTTONS,FONT,SAVE,RESET WINDOWS", "the lines: " .. names())
check(sel() == "ui:PRESET", "the page opens on the first row of SCREEN: " .. sel())
check(shown("- SCREEN -") and shown("PRESET") and shown("COLOUR"), "the heading SCREEN and its first rows are drawn")

-- ---- E2 walks over every row, across the border, and back ----
local seen = {}
for i = 1, 40 do
  seen[#seen + 1] = sel()
  look.enc(2, 1)
end
local order = table.concat(seen, " ")
for _, want in ipairs({"ui:PRESET", "ui:COLOUR", "ui:BRIGHTNESS", "ui:CONTRAST", "ui:SCREENSAVER", "ui:SAVE", "box:GRID LEDS", "box:GRID", "box:ARC LEDS", "box:ARC", "box:RESET WINDOWS", "box:STYLE", "box:PIXEL LOOK", "box:PRESET", "box:NORNS", "box:KEYS", "box:ENCODERS", "box:BUTTONS", "box:FONT", "box:SAVE"}) do
  check(order:find(want, 1, true) ~= nil, "E2 reaches " .. want)
end
check(sel() == "box:RESET WINDOWS", "E2 stops at the last row (" .. sel() .. ")")
local back = {}
for i = 1, 40 do back[#back + 1] = sel(); look.enc(2, -1) end
check(sel() == "ui:PRESET", "E2 up stops at the first row (" .. sel() .. ")")
check(table.concat(back, " "):find("box:GRID LEDS ui:SAVE", 1, true) ~= nil, "E2 up goes from the first row of THEME to the last of SCREEN")
-- the heading of the section comes into view with its first row
for i = 1, 5 do look.enc(2, 1) end -- ui:SAVE
look.enc(2, 1) -- box:GRID LEDS
look.redraw()
check(sel() == "box:GRID LEDS" and shown("- THEME -") and shown("GRID LEDS"), "on the first row of THEME its heading is drawn too")

-- ---- E3 changes the value of the row, saved at once, in the same files as before ----
fresh()
goto_row("ui", "BRIGHTNESS")
local b0 = ui.state.brightness
look.enc(3, -1)
check(ui.state.brightness ~= b0, "E3 on BRIGHTNESS changes the brightness")
local conf = slurp("/home/we/ui.conf")
check(conf ~= nil and conf:find("brightness", 1, true) ~= nil, "... and ui.conf has it at once")
goto_row("ui", "CONTRAST")
local c0 = ui.state.contrast
look.enc(3, 1)
check(ui.state.contrast ~= c0, "E3 on CONTRAST changes the contrast")
goto_row("ui", "SCREENSAVER")
look.enc(3, 1)
check(ui.state.screensaver == true, "E3 right on SCREENSAVER turns it ON")
look.enc(3, -1)
check(ui.state.screensaver == false, "E3 left turns it OFF")
goto_row("ui", "PRESET")
local p0 = ui.state.preset
look.enc(3, 1)
check(ui.state.preset ~= p0, "E3 on PRESET steps the preset")
goto_row("box", "STYLE")
look.enc(3, 1)
check(box.state.style == "pixel", "E3 right on STYLE gives pixel")
check((slurp("/home/we/box.conf") or ""):find("pixel", 1, true) ~= nil, "... and box.conf has it at once")
look.enc(3, -1)
check(box.state.style == "aluminium", "E3 left on STYLE gives aluminium")
goto_row("box", "PRESET")
local l0 = box.state.preset
look.enc(3, 1)
if box.state.preset == l0 then look.enc(3, -1) end
check(box.state.preset ~= l0, "E3 on the THEME PRESET steps the look")
-- a value read from files written by an older build (the page changes nothing about the files)
put("/home/we/ui.conf", "brightness=70\n")
ui.load(); look.init()
check(ui.state.brightness ~= nil, "an older ui.conf loads")

-- ---- K3: the lists, K2 back ----
fresh()
goto_row("ui", "PRESET")
press(3)
check(require('core/menu/ui').mode == "list", "K3 on SCREEN PRESET opens the list")
look.redraw()
check(shown("in use"), "the list is drawn by the page that has it (" .. table.concat(texts, "|") .. ")")
look.enc(2, 1)
press(2)
check(require('core/menu/ui').mode == "rows" and #pushed == 0, "K2 closes the list, the page stays")
press(2)
check(pushed[#pushed] == "SYSTEM", "K2 on the rows goes back to SYSTEM")
pushed = {}
goto_row("box", "PRESET")
press(3)
check(require('core/menu/box').mode == "list", "K3 on THEME PRESET opens the list of looks")
press(2)
check(require('core/menu/box').mode == "rows", "K2 closes it")

-- ---- the colour picker: opens from LOOK, comes back to LOOK on the same row ----
fresh()
goto_row("ui", "COLOUR")
picker_opts = nil
press(3)
check(picker_opts ~= nil and picker_opts.return_page == "LOOK" and picker_opts.label == "SCREEN COLOUR", "K3 on COLOUR opens the picker and it returns to LOOK (" .. tostring(picker_opts and picker_opts.return_page) .. ")")
picker_opts.ok("FF8800")
check(ui.state.tint == "FF8800", "keeping a colour in the picker sets the screen colour")
picker.set_returning(true)
look.init()
check(sel() == "ui:COLOUR", "back from the picker the selected row is COLOUR (" .. sel() .. ")")
look.redraw()
check(shown("saved #FF8800"), "and the message says what happened")
goto_row("box", "KEYS")
picker_opts = nil
press(3)
check(picker_opts ~= nil and picker_opts.return_page == "LOOK" and picker_opts.label == "THEME KEYS", "K3 on THEME KEYS opens the picker and it returns to LOOK")
picker_opts.ok("112233")
check(box.state.colours.keys == "112233", "keeping sets the colour of the keys")
picker.set_returning(true)
look.init()
check(sel() == "box:KEYS", "back from the picker the selected row is KEYS (" .. sel() .. ")")
look.redraw()
check(shown("112233"), "and the value is drawn")
-- after the picker was left without a return (another page), the page starts from the top
picker.set_returning(false)
look.init()
check(sel() == "ui:PRESET", "a fresh start is on the first row")

-- ---- Ctrl+C / Ctrl+V on a colour row ----
fresh()
goto_row("ui", "COLOUR")
ctrl_down = true
check(look.keycode("C", 1) == true and clip.copied == "#" .. ui.state.tint, "Ctrl+C copies the screen colour")
check(look.keycode("V", 1) == true and clip.paste_cb ~= nil, "Ctrl+V asks for a code")
clip.paste_cb("00FF00")
check(ui.state.tint == "00FF00", "the pasted code is kept")
goto_row("box", "FONT")
clip.copied = nil
check(look.keycode("C", 1) == true and clip.copied == "#" .. box.state.colours.font, "Ctrl+C on a THEME colour copies it")
goto_row("ui", "BRIGHTNESS")
check(look.keycode("C", 1) == false, "on a row without a colour the keys are the menu's")
ctrl_down = false

-- ---- started by their own ids (SCREEN, THEME) the pages are not owned by LOOK: the picker comes back to them ----
local ub, bb = require('core/menu/ui'), require('core/menu/box')
ub.init(); bb.init()
picker_opts = nil
local function keys_row() for i, r in ipairs(bb.rows()) do if r == "KEYS" then return i end end end
bb.pos = keys_row(); bb.key(3, 1)
check(picker_opts ~= nil and picker_opts.return_page == "BOX", "THEME opened by its own id: the picker returns to BOX (" .. tostring(picker_opts and picker_opts.return_page) .. ")")
picker_opts = nil
ub.pos = 2; ub.key(3, 1)
check(picker_opts ~= nil and picker_opts.return_page == "UI", "SCREEN opened by its own id: the picker returns to UI")
look.init()
picker_opts = nil
look.sec = "box"; bb.pos = keys_row(); look.key(3, 1)
check(picker_opts ~= nil and picker_opts.return_page == "LOOK", "and from LOOK it returns to LOOK again")

-- ---- nothing is left over: the old page ids still work (the stress tests and the Mac use them) ----
check(package.loaded['core/menu/ui'] ~= nil and package.loaded['core/menu/box'] ~= nil, "the pages SCREEN and THEME are still there")
if fails > 0 then real_print("look_page_test: " .. fails .. " failed") os.exit(1) end
real_print("look_page_test: all passed (" .. platform .. ")")
