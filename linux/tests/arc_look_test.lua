-- M59 (docs/port/phase-m59.md): the two colour rows ARC LEDS and ARC BOX of SYSTEM > LOOK: they exist (under COLOUR, Windows and Linux only), E3 and the keys nudge the brightness like the other colour rows (saved at once, the window told),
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
local nudge = require 'core/menu/nudge'
local clock = 100
nudge.now = function() return clock end
local arcs = {}
_norns.arc_look = function(lr, lg, lb, br, bg, bb) arcs[#arcs + 1] = {leds = string.format("%02X%02X%02X", lr, lg, lb), box = string.format("%02X%02X%02X", br, bg, bb)} end
look = dofile("lua/core/menu/look.lua")
owner_key = look.key
local function fresh()
  os.execute("rm -rf '" .. tmp .. "'/ui.conf '" .. tmp .. "'/screen-presets '" .. tmp .. "'/box.conf '" .. tmp .. "'/box-presets")
  ui.load(); ui.reload_presets(); box.load()
  look.init()
  look.redraw()
  arcs = {}
end
local function names()
  local t = {}
  for _, l in ipairs(look.lines()) do t[#t + 1] = l.head and ("[" .. l.head .. "]") or l.row end
  return table.concat(t, ",")
end
local function goto_row(name)
  look.sec = "ui"
  for i, r in ipairs(ui_page.rows()) do if r == name then ui_page.pos = i end end
  look.redraw()
end
local function turn(d) clock = clock + 1 look.enc(3, d) end
local function lightness(hex) return (nudge.to_oklch(hex)) end

if not platform_on then
  fresh()
  check(names():find("ARC", 1, true) == nil, "the Mac has no arc rows (and no LOOK page here): " .. names())
  ui_page.init()
  local rows = table.concat(ui_page.rows(), ",")
  check(rows == "PRESET,COLOUR,BRIGHTNESS,CONTRAST,SAVE", "the Mac's SCREEN page is as it was: " .. rows)
  ui.save()
  local text = slurp("/home/we/ui.conf") or ""
  check(not text:find("arc_leds", 1, true) and not text:find("arc_box", 1, true), "the Mac: ui.conf has no arc keys")
  if fails > 0 then real_print("arc_look_test: " .. fails .. " failed") os.exit(1) end
  real_print("arc_look_test: all passed (the Mac: unchanged, no arc rows)")
  os.exit(0)
end

-- ---- the rows, under COLOUR and together with it
fresh()
check(names():find("PRESET,COLOUR,ARC LEDS,ARC BOX,BRIGHTNESS", 1, true) ~= nil, "ARC LEDS and ARC BOX sit right under COLOUR: " .. names())
check(ui.state.arc_leds == "FF7FB0" and ui.state.arc_box == "231C2B", "defaults: the Verdandi pink and #231C2B")
goto_row("ARC LEDS"); look.redraw()
check(shown("ARC LEDS") and shown("#FF7FB0"), "the row shows its colour code")
goto_row("ARC BOX"); look.redraw()
check(shown("ARC BOX") and shown("#231C2B"), "ARC BOX shows its colour code")
check(look.selected() == "ui", "the rows are in the SCREEN section")

-- ---- E3 nudges the lightness, saved at once, the window told
for _, case in ipairs({{"ARC LEDS", "arc_leds", "leds"}, {"ARC BOX", "arc_box", "box"}}) do
  local row, key, which = case[1], case[2], case[3]
  fresh()
  ui.set_nudge_step("normal")
  goto_row(row)
  local before = ui.state[key]
  arcs = {}
  turn(1)
  local after = ui.state[key]
  check(after ~= before and lightness(after) > lightness(before), row .. ": E3 right is lighter (" .. before .. " -> " .. after .. ")")
  check(#arcs >= 1 and arcs[#arcs][which] == after, row .. ": the arc window is told the new colour at once")
  check((slurp("/home/we/ui.conf") or ""):find(key .. "=" .. after, 1, true) ~= nil, row .. ": saved in ui.conf at once")
  turn(-1); turn(-1)
  check(lightness(ui.state[key]) < lightness(before), row .. ": E3 left is darker")
  if which == "leds" then check(arcs[#arcs].box == "231C2B", "the other colour is sent as it is") else check(arcs[#arcs].leds == "FF7FB0", "the other colour is sent as it is") end
  check(ui.state.tint == "FFFFFF", row .. ": the screen colour is not touched")
  -- the Ctrl step sizes: the same for every colour row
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

-- ---- the leds never go black (they would vanish); the box may
fresh(); ui.set_nudge_step("wide"); ui.set_arc("leds", "000001"); goto_row("ARC LEDS")
for _ = 1, 20 do turn(-1) end
check(ui.state.arc_leds ~= "000000", "the leds' nudge never reaches pure black: " .. ui.state.arc_leds)
local ok = ui.set_arc("leds", "000000")
check(ok == false and ui.state.arc_leds ~= "000000", "a black LED colour is refused")
check(ui.set_arc("box", "000000") == true and ui.state.arc_box == "000000", "a black box is fine")

-- ---- K3 opens the picker with the row's colour, live on the arc window, keep saves, K2 gives the old one back
for _, case in ipairs({{"ARC LEDS", "arc_leds", "leds"}, {"ARC BOX", "arc_box", "box"}}) do
  local row, key, which = case[1], case[2], case[3]
  fresh(); goto_row(row)
  picker_opts = nil
  look.key(3, 1)
  check(picker_opts ~= nil and picker_opts.label == row and picker_opts.value == ui.state[key] and picker_opts.return_page == "LOOK", row .. ": K3 opens the picker on the row's colour and comes back to LOOK")
  if picker_opts then
    arcs = {}
    picker_opts.preview("12AB34")
    check(#arcs == 1 and arcs[1][which] == "12AB34" and ui.state[key] ~= "12AB34", row .. ": the preview shows on the arc window and stores nothing")
    local saved_before = slurp("/home/we/ui.conf")
    picker_opts.restore()
    check(arcs[#arcs][which] == ui.state[key], row .. ": K2 gives the old colour back")
    picker_opts.ok("12AB34")
    check(ui.state[key] == "12AB34" and (slurp("/home/we/ui.conf") or ""):find(key .. "=12AB34", 1, true) ~= nil, row .. ": K3 keeps and saves it")
    check(saved_before == nil or saved_before ~= slurp("/home/we/ui.conf"), "the file changed")
  end
end

-- ---- the hint line and Ctrl+C / Ctrl+V
fresh(); goto_row("ARC LEDS")
check(ui_page.hint("ARC LEDS") == "E3 BRIGHTNESS  K3 PICKER" and ui_page.hint("ARC BOX") == "E3 BRIGHTNESS  K3 PICKER" and ui_page.hint("BRIGHTNESS") == nil, "the hint line is the other colour rows'")
ctrl_down = true
local used = look.keycode("C", 1)
ctrl_down = false
check(used == true and clip.copied == "#FF7FB0", "Ctrl+C copies the row's code: " .. tostring(clip.copied))
ctrl_down = true
look.keycode("V", 1)
ctrl_down = false
if clip.paste_cb then clip.paste_cb("AABBCC") end
check(ui.state.arc_leds == "AABBCC", "Ctrl+V pastes into the row")

-- ---- saved in ui.conf, read back; damaged values are the defaults
fresh()
ui.set_arc("leds", "11AA22"); ui.set_arc("box", "334455")
local text = slurp("/home/we/ui.conf")
check(text:find("arc_leds=11AA22\narc_box=334455\n", 1, true) ~= nil, "ui.conf has arc_leds and arc_box next to each other")
ui.load()
check(ui.state.arc_leds == "11AA22" and ui.state.arc_box == "334455", "read back")
put("/home/we/ui.conf", "arc_leds=banana\narc_box=12\n")
ui.load()
check(ui.state.arc_leds == "FF7FB0" and ui.state.arc_box == "231C2B", "damaged values are the defaults")
put("/home/we/ui.conf", "arc_leds=abc\narc_box=#def\n")
ui.load()
check(ui.state.arc_leds == "AABBCC" and ui.state.arc_box == "DDEEFF", "3 digits are doubled, # is accepted")
-- a file from before M59 (no arc keys): the defaults, nothing logged as unknown
put("/home/we/ui.conf", "brightness=0.7\npreset=PINK\ntint=FF80B8\ncontrast=0.5\n")
ui.load()
check(ui.state.arc_leds == "FF7FB0" and ui.state.arc_box == "231C2B" and #ui.state.extra == 0, "an old ui.conf: the defaults")
-- the colours are applied at start (load_and_apply tells the window)
put("/home/we/ui.conf", "arc_leds=11AA22\narc_box=334455\n")
arcs = {}
ui.load_and_apply()
check(#arcs >= 1 and arcs[#arcs].leds == "11AA22" and arcs[#arcs].box == "334455", "at start the arc window is told its colours")

if fails > 0 then real_print("arc_look_test: " .. fails .. " failed") os.exit(1) end
real_print("arc_look_test: all passed (" .. platform .. ")")
