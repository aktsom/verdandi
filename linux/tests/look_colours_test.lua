-- M59 (docs/port/phase-m59.md), M66 (docs/port/phase-m66.md): the four colour rows GRID LEDS, GRID, ARC LEDS and ARC of SYSTEM > LOOK, section THEME (M59 had the two arc rows on SCREEN as ARC LEDS and ARC BOX): they exist (Windows and Linux only), E3 and the keys nudge the brightness like the other colour rows (saved at once, the window told),
-- K3 opens the picker, the Ctrl step and the hint line are the same, ui.conf has arc_leds and arc_box, a damaged value is the default. the real LOOK, SCREEN pages and settings code run.   NORNS_PLATFORM=linux lua5.3 linux/tests/arc_look_test.lua
-- (also windows; macos: no rows, no keys in ui.conf)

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


local platform_on = platform == "linux" or platform == "windows"
local ui_page = require('core/menu/ui')
local box_page = require('core/menu/box')
local nudge = require 'core/menu/nudge'
local clock = 100
nudge.now = function() return clock end
local arcs = {}
_norns.arc_look = function(lr, lg, lb, br, bg, bb) arcs[#arcs + 1] = {leds = string.format("%02X%02X%02X", lr, lg, lb), box = string.format("%02X%02X%02X", br, bg, bb)} end
local grids = {}
_norns.grid_look = function(lr, lg, lb, br, bg, bb) grids[#grids + 1] = {leds = string.format("%02X%02X%02X", lr, lg, lb), box = string.format("%02X%02X%02X", br, bg, bb)} end
-- the four rows: THEME row, ui.conf key, the colour of the window it is, its window's log
local CASES = {{"GRID LEDS", "grid_leds", "leds", function() return grids end}, {"GRID", "grid_box", "box", function() return grids end},
               {"ARC LEDS", "arc_leds", "leds", function() return arcs end}, {"ARC", "arc_box", "box", function() return arcs end}}
local OTHER = {grid_leds = "grid_box", grid_box = "grid_leds", arc_leds = "arc_box", arc_box = "arc_leds"}
local DEFAULT = {grid_leds = "FFC21A", grid_box = "DEDFE1", arc_leds = "FF7FB0", arc_box = "17121C"}
look = dofile("lua/core/menu/look.lua")
owner_key = look.key
local function fresh()
  os.execute("rm -rf '" .. tmp .. "'/ui.conf '" .. tmp .. "'/screen-presets '" .. tmp .. "'/box.conf '" .. tmp .. "'/box-presets")
  ui.load(); ui.reload_presets(); box.load()
  look.init()
  look.redraw()
  arcs = {}
  grids = {}
end
local function names()
  local t = {}
  for _, l in ipairs(look.lines()) do t[#t + 1] = l.head and ("[" .. l.head .. "]") or l.row end
  return table.concat(t, ",")
end
local function goto_row(name)
  look.sec = "box"
  for i, r in ipairs(box_page.rows()) do if r == name then box_page.pos = i end end
  look.redraw()
end
local function turn(d) clock = clock + 1 look.enc(3, d) end
local function lightness(hex) return (nudge.to_oklch(hex)) end

if not platform_on then
  fresh()
  check(names():find("ARC", 1, true) == nil and names():find("GRID", 1, true) == nil, "the Mac has no arc or grid rows (and no LOOK page here): " .. names())
  box_page.init()
  check(table.concat(box_page.rows(), ",") == "STYLE,PIXEL LOOK,PRESET,NORNS,KEYS,ENCODERS,BUTTONS,FONT,SAVE", "the Mac's THEME page has the NORNS row and nothing else new: " .. table.concat(box_page.rows(), ","))
  ui_page.init()
  local rows = table.concat(ui_page.rows(), ",")
  check(rows == "PRESET,COLOUR,BRIGHTNESS,CONTRAST,SAVE", "the Mac's SCREEN page is as it was: " .. rows)
  ui.save()
  local text = slurp("/home/we/ui.conf") or ""
  check(not text:find("arc_leds", 1, true) and not text:find("arc_box", 1, true) and not text:find("grid_", 1, true), "the Mac: ui.conf has no arc or grid keys")
  if fails > 0 then real_print("look_colours_test: " .. fails .. " failed") os.exit(1) end
  real_print("look_colours_test: all passed (the Mac: unchanged, no arc or grid rows)")
  os.exit(0)
end

-- ---- the rows: the first four of THEME; the SCREEN page has none of them
fresh()
check(names():find("[THEME],GRID LEDS,GRID,ARC LEDS,ARC,STYLE,PIXEL LOOK,PRESET,NORNS,KEYS,ENCODERS,BUTTONS,FONT,SAVE", 1, true) ~= nil, "GRID LEDS, GRID, ARC LEDS and ARC are the first rows of THEME: " .. names())
check(names():find("ARC BOX", 1, true) == nil and names():find("[SCREEN],PRESET,COLOUR,BRIGHTNESS,CONTRAST,SCREENSAVER,SAVE,[THEME]", 1, true) ~= nil, "the SCREEN page lost its two arc rows: " .. names())
check(names():sub(-13) == "RESET WINDOWS", "RESET WINDOWS is the last row: " .. names())
for k, v in pairs(DEFAULT) do check(ui.state[k] == v, "default " .. k .. " = " .. v .. " (" .. tostring(ui.state[k]) .. ")") end
for _, c in ipairs(CASES) do
  goto_row(c[1]); look.redraw()
  check(shown(c[1]) and shown("#" .. DEFAULT[c[2]]), c[1] .. ": the row shows its colour code")
  check(look.selected() == "box", c[1] .. ": the row is in the THEME section")
end

-- ---- E3 nudges the lightness, saved at once, the window told
for _, case in ipairs(CASES) do
  local row, key, which, log = case[1], case[2], case[3], case[4]
  fresh()
  ui.set_nudge_step("normal")
  goto_row(row)
  local before = ui.state[key]
  turn(1)
  local after = ui.state[key]
  check(after ~= before and lightness(after) > lightness(before), row .. ": E3 right is lighter (" .. before .. " -> " .. after .. ")")
  check(#log() >= 1 and log()[#log()][which] == after, row .. ": the window is told the new colour at once")
  check((slurp("/home/we/ui.conf") or ""):find(key .. "=" .. after, 1, true) ~= nil, row .. ": saved in ui.conf at once")
  turn(-1); turn(-1)
  check(lightness(ui.state[key]) < lightness(before), row .. ": E3 left is darker")
  local other = log()[#log()][which == "leds" and "box" or "leds"]
  check(other == DEFAULT[OTHER[key]], row .. ": the other colour of the window is sent as it is")
  check(ui.state.tint == "FFFFFF", row .. ": the screen colour is not touched")
  ctrl_down = true
  look.enc(3, 1)
  ctrl_down = false
  check(ui.state.nudge_step == "wide", row .. ": Ctrl + E3 changes the step (normal -> wide), saved")
  fresh(); ui.set_nudge_step("wide"); goto_row(row)
  local b2 = ui.state[key]
  turn(1)
  local wide = math.abs(lightness(ui.state[key]) - lightness(b2))
  fresh(); ui.set_nudge_step("fine"); goto_row(row)
  b2 = ui.state[key]
  turn(1)
  local fine = math.abs(lightness(ui.state[key]) - lightness(b2))
  check(wide > fine * 2, row .. ": the wide step is bigger than the fine one (" .. wide .. " vs " .. fine .. ")")
end

-- ---- the leds never go black (they would vanish); the boxes may
for _, case in ipairs({{"GRID LEDS", "grid_leds"}, {"ARC LEDS", "arc_leds"}}) do
  fresh(); ui.set_nudge_step("wide"); ui.set_look(case[2], "000001"); goto_row(case[1])
  for _ = 1, 20 do turn(-1) end
  check(ui.state[case[2]] ~= "000000", case[1] .. ": the nudge never reaches pure black: " .. ui.state[case[2]])
  local ok = ui.set_look(case[2], "000000")
  check(ok == false and ui.state[case[2]] ~= "000000", case[1] .. ": a black LED colour is refused")
end
check(ui.set_look("arc_box", "000000") == true and ui.state.arc_box == "000000", "a black arc box is fine")
check(ui.set_look("grid_box", "000000") == true and ui.state.grid_box == "000000", "a black grid plate is fine")
check(ui.set_arc("leds", "445566") == true and ui.state.arc_leds == "445566" and ui.set_arc("box", "112233") == true and ui.state.arc_box == "112233", "set_arc (the M59 call) still works")

-- ---- K3 opens the picker with the row's colour, live on its window, keep saves, K2 gives the old one back
for _, case in ipairs(CASES) do
  local row, key, which, log = case[1], case[2], case[3], case[4]
  fresh(); goto_row(row)
  picker_opts = nil
  look.key(3, 1)
  check(picker_opts ~= nil and picker_opts.label == "THEME " .. row and picker_opts.value == ui.state[key] and picker_opts.return_page == "LOOK", row .. ": K3 opens the picker on the row's colour and comes back to LOOK")
  if picker_opts then
    arcs, grids = {}, {}
    picker_opts.preview("12AB34")
    check(#log() == 1 and log()[1][which] == "12AB34" and ui.state[key] ~= "12AB34", row .. ": the preview shows on its window and stores nothing")
    local saved_before = slurp("/home/we/ui.conf")
    picker_opts.restore()
    check(log()[#log()][which] == ui.state[key], row .. ": K2 gives the old colour back")
    picker_opts.ok("12AB34")
    check(ui.state[key] == "12AB34" and (slurp("/home/we/ui.conf") or ""):find(key .. "=12AB34", 1, true) ~= nil, row .. ": K3 keeps and saves it")
    check(saved_before == nil or saved_before ~= slurp("/home/we/ui.conf"), "the file changed")
  end
end

-- ---- the hint line and Ctrl+C / Ctrl+V
fresh(); goto_row("GRID LEDS")
check(box_page.hint("GRID LEDS") == "E3 BRIGHTNESS  K3 PICKER" and box_page.hint("ARC") == "E3 BRIGHTNESS  K3 PICKER" and box_page.hint("STYLE") == nil, "the hint line is the other colour rows'")
for _, case in ipairs(CASES) do
  fresh(); goto_row(case[1])
  clip.copied = nil
  ctrl_down = true
  local used = look.keycode("C", 1)
  ctrl_down = false
  check(used == true and clip.copied == "#" .. DEFAULT[case[2]], case[1] .. ": Ctrl+C copies the row's code: " .. tostring(clip.copied))
  ctrl_down = true
  look.keycode("V", 1)
  ctrl_down = false
  if clip.paste_cb then clip.paste_cb("AABBCC") end
  check(ui.state[case[2]] == "AABBCC", case[1] .. ": Ctrl+V pastes into the row")
end

-- ---- saved in ui.conf, read back; damaged values are the defaults
fresh()
ui.set_look("arc_leds", "11AA22"); ui.set_look("arc_box", "334455"); ui.set_look("grid_leds", "AA1100"); ui.set_look("grid_box", "223344")
local text = slurp("/home/we/ui.conf")
check(text:find("arc_leds=11AA22\narc_box=334455\ngrid_leds=AA1100\ngrid_box=223344\n", 1, true) ~= nil, "ui.conf has the four keys next to each other")
ui.load()
check(ui.state.arc_leds == "11AA22" and ui.state.arc_box == "334455" and ui.state.grid_leds == "AA1100" and ui.state.grid_box == "223344", "read back")
put("/home/we/ui.conf", "arc_leds=banana\narc_box=12\ngrid_leds=zz\ngrid_box=\n")
ui.load()
for k, v in pairs(DEFAULT) do check(ui.state[k] == v, "damaged " .. k .. " is the default") end
put("/home/we/ui.conf", "arc_leds=abc\narc_box=#def\ngrid_leds=123\ngrid_box=#456\n")
ui.load()
check(ui.state.arc_leds == "AABBCC" and ui.state.arc_box == "DDEEFF" and ui.state.grid_leds == "112233" and ui.state.grid_box == "445566", "3 digits are doubled, # is accepted")
-- a file from before M59 / M66 (no such keys): the defaults, nothing logged as unknown
put("/home/we/ui.conf", "brightness=0.7\npreset=PINK\ntint=FF80B8\ncontrast=0.5\n")
ui.load()
check(ui.state.arc_leds == "FF7FB0" and ui.state.arc_box == "17121C" and ui.state.grid_leds == "FFC21A" and ui.state.grid_box == "DEDFE1" and #ui.state.extra == 0, "an old ui.conf: the defaults")
-- M66: a colour saved by M59 stays as the owner set it (the old default 231C2B too)
put("/home/we/ui.conf", "arc_leds=FF7FB0\narc_box=231C2B\n")
ui.load()
check(ui.state.arc_box == "231C2B", "a saved ARC colour stays as it was (the old default too)")
-- the colours are applied at start (load_and_apply tells both windows)
put("/home/we/ui.conf", "arc_leds=11AA22\narc_box=334455\ngrid_leds=AA1100\ngrid_box=223344\n")
arcs, grids = {}, {}
ui.load_and_apply()
check(#arcs >= 1 and arcs[#arcs].leds == "11AA22" and arcs[#arcs].box == "334455", "at start the arc window is told its colours")
check(#grids >= 1 and grids[#grids].leds == "AA1100" and grids[#grids].box == "223344", "at start the grid window is told its colours")

-- ---- presets carry the four colours; old presets load and leave them
fresh()
ui.set_look("grid_leds", "AA1100"); ui.set_look("grid_box", "223344"); ui.set_look("arc_leds", "11AA22"); ui.set_look("arc_box", "334455")
box.set_part("keys", "123456")
local okp = box.save_look("Fourcol")
check(okp == true, "a look saves with the four colours")
local pf = slurp("/home/we/box-presets/fourcol.box") or ""
check(pf:find("grid_leds=AA1100\ngrid_box=223344\narc_leds=11AA22\narc_box=334455\n", 1, true) ~= nil, "the preset file has the four colours")
ui.set_look("grid_leds", "FFC21A"); ui.set_look("grid_box", "DEDFE1"); ui.set_look("arc_leds", "FF7FB0"); ui.set_look("arc_box", "17121C")
check(box.label() == "Fourcol~", "changing one of the four marks the preset as changed: " .. box.label())
box.select_look("MAC")
box.select_look("Fourcol")
check(ui.state.grid_leds == "AA1100" and ui.state.grid_box == "223344" and ui.state.arc_leds == "11AA22" and ui.state.arc_box == "334455", "choosing the look sets the four colours")
check(box.label() == "Fourcol", "and the look is not marked as changed")
check(#grids >= 1 and grids[#grids].leds == "AA1100" and arcs[#arcs].box == "334455", "both windows were told")
check((slurp("/home/we/ui.conf") or ""):find("grid_leds=AA1100", 1, true) ~= nil, "and ui.conf has them")
-- an old preset (no four colours) loads as before and leaves them as they are
put("/home/we/box-presets/oldone.box", "verdandi-box=1\nname=Oldone\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\n")
box.reload_looks()
ui.set_look("grid_leds", "00FF00")
box.select_look("Oldone")
check(box.state.colours.box == "2C2E33" and ui.state.grid_leds == "00FF00" and ui.state.arc_box == "334455", "an old preset loads and the four colours stay as they are")
check(box.label() == "Oldone", "an old preset is not 'changed' by the four colours")
-- a damaged colour in a preset is left out (log), the rest loads
put("/home/we/box-presets/halfbad.box", "verdandi-box=1\nname=Halfbad\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\ngrid_leds=nonsense\narc_leds=00AA00\n")
local logs = {}
box.log = function(t) logs[#logs + 1] = t end
box.reload_looks()
box.select_look("Halfbad")
check(ui.state.arc_leds == "00AA00" and ui.state.grid_leds == "00FF00", "a damaged colour in a preset is left out, the others apply")
check(#logs >= 1 and logs[1]:find("grid_leds", 1, true) ~= nil, "and it is logged")
-- a preset with black LEDs is not taken for the leds (they would vanish)
put("/home/we/box-presets/blackled.box", "verdandi-box=1\nname=Blackled\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\narc_leds=000000\n")
box.reload_looks()
box.select_look("Blackled")
check(ui.state.arc_leds == "00AA00", "black leds in a preset are left out")
-- the SCREEN page's own preset has none of the four colours
fresh()
ui.set_look("grid_box", "223344")
ui.save_preset("Scr")
check(not (slurp("/home/we/screen-presets/scr.screen") or ""):find("grid_", 1, true), "a SCREEN preset does not hold the four colours")
-- the colours stay on the SCREEN page's SAVE: unchanged by choosing a screen preset
ui.select_preset("WHITE")
check(ui.state.grid_box == "223344", "choosing a SCREEN preset does not touch the four colours")

-- ---- RESET WINDOWS
fresh()
local resets = 0
_norns.windows_reset = function() resets = resets + 1 end
goto_row("RESET WINDOWS")
look.key(3, 1)
check(resets == 1, "K3 on RESET WINDOWS calls the window reset once")
check(box_page.msg ~= nil and box_page.msg:find("automatic", 1, true) ~= nil, "and says what it did: " .. tostring(box_page.msg))

if fails > 0 then real_print("look_colours_test: " .. fails .. " failed") os.exit(1) end
real_print("look_colours_test: all passed (" .. platform .. ")")
