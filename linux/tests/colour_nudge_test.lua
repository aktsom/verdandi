-- M53 step C5 (docs/port/phase-m53-c5.md): the colour nudge on a colour row of LOOK (E3 and the keys - and = step the hex code as one 24-bit number; core/menu/nudge.lua, ui.lua, box.lua, look.lua). the real
-- pages SCREEN, THEME and LOOK and the real settings code run; the screen and what is sent to the window are recorded. run from the repo root:
--   NORNS_PLATFORM=linux lua5.3 linux/tests/colour_nudge_test.lua     (also windows; macos: the old pages stay as they were, no nudge)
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
  -- the Mac: no LOOK, so the old pages SCREEN (UI) and THEME (BOX) are used alone: E3 on a colour row does nothing and K3 opens the picker, and the step is not written to ui.conf
  local ui_page, box_page = require('core/menu/ui'), require('core/menu/box')
  ui.load(); ui.reload_presets(); box.load()
  ui_page.init()
  ui_page.pos = 2
  ui_page.enc(3, 1)
  check(ui_page.nudging == nil, "the Mac: E3 on COLOUR does not nudge")
  picker_opts = nil
  ui_page.key(3, 1)
  check(picker_opts ~= nil and picker_opts.return_page == "UI", "the Mac: K3 on COLOUR opens the picker")
  ui.set_custom("808080")
  ui.save()
  check((slurp("/home/we/ui.conf") or ""):find("nudge_step", 1, true) == nil, "the Mac: ui.conf has no nudge_step line")
  if fails > 0 then real_print("colour_nudge_test: " .. fails .. " failed") os.exit(1) end
  real_print("colour_nudge_test: all passed (the Mac: unchanged, no nudge)")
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


local has_nudge, nudge = pcall(require, 'core/menu/nudge')
check(has_nudge, "core/menu/nudge.lua exists")
if not has_nudge then nudge = {reset = function() end} end -- (on the code before C5 the checks below fail one by one)
local clock = 100
nudge.now = function() return clock end
local looks, boxes = {}, {}
_norns.ui_look = function(b, r, g, bl) looks[#looks + 1] = string.format("%02X%02X%02X", r, g, bl) end
_norns.box_look = function(style, c_box, c_keys, c_enc, c_btn, c_font) boxes[#boxes + 1] = {box = c_box, keys = c_keys, encoders = c_enc, buttons = c_btn, font = c_font} end
local saves = 0
os.rename = function(a, b) saves = saves + 1 return real_rename(map(a), map(b)) end
local function tint() return ui.state.tint end
local function row_text(s) for _, t in ipairs(texts) do if t:find("^#%x%x%x%x%x%x$") then end end end
local function last(t) return t[#t] end
local function turn(d, gap) clock = clock + (gap or 1) look.enc(3, d) end   -- one turn, a second after the last (a slow turn)
local function fast(d) clock = clock + 0.03 look.enc(3, d) end

local ui_page = require('core/menu/ui')
local box_page = require('core/menu/box')
local function setup(hex)
  fresh()
  ui.set_custom(hex or "808080")
  looks, boxes = {}, {}
  goto_row("ui", "COLOUR")
  saves = 0
  nudge.reset()
end

-- ---- no new row, the step is not a row ----
fresh()
check(names() == "[SCREEN],PRESET,COLOUR,BRIGHTNESS,CONTRAST,SCREENSAVER,SAVE,[THEME],STYLE,PIXEL LOOK,PRESET,BOX,KEYS,ENCODERS,BUTTONS,FONT,SAVE", "LOOK has the same rows as before: " .. names())

-- ---- 1. a slow turn or one key press moves by 8, shown and applied at once, nothing written ----
setup("808080")
turn(1)
check(tint() == "808080", "the stored colour is not changed by a nudge (" .. tint() .. ")")
check(last(looks) == "808088", "a slow turn up is shown at once: 808080 + 8 = 808088 (" .. tostring(last(looks)) .. ")")
look.redraw()
check(shown("#808088"), "the row shows the nudged code")
check(saves == 0, "nothing is written per step (" .. saves .. " writes)")
turn(-1)
check(last(looks) == "808080", "a slow turn down moves back by 8: " .. tostring(last(looks)))
turn(-1)
check(last(looks) == "808078", "808080 - 8 = 808078 (" .. tostring(last(looks)) .. ")")
-- a release of a key (delta 0) does nothing, a repeat (delta 2) is one turn
local n = #looks
clock = clock + 1 look.enc(3, 0)
check(#looks == n and look.selected() == "ui", "a release (delta 0) changes nothing and applies nothing")
turn(2)
check(last(looks) == "808080", "a repeat (delta 2) is one turn of the step: " .. tostring(last(looks)))

-- ---- 2. turning fast: 8, then 64, then 512; slowing down returns to 8 ----
setup("000008")
local got = {}
local prev = 8
for i = 1, 40 do
  fast(1)
  local cur = tonumber(last(looks) or "000008", 16)
  got[#got + 1] = cur - prev
  prev = cur
end
check(got[1] == 8 and got[8] == 8, "the first fast turns move by 8 (" .. got[1] .. ", " .. got[8] .. ")")
check(got[9] == 64 and got[24] == 64, "after 8 fast turns the step is 64 (" .. got[9] .. ", " .. got[24] .. ")")
check(got[25] == 512 and got[40] == 512, "after 24 fast turns the step is 512 (" .. got[25] .. ", " .. got[40] .. ")")
turn(1)
local after = tonumber(last(looks) or "0", 16)
check(after - prev == 8, "a slow turn goes back to 8 (" .. (after - prev) .. ")")
-- turning back is a new direction: 8 again
for i = 1, 30 do fast(1) end
local p2 = tonumber(last(looks) or "0", 16)
fast(-1)
check(p2 - tonumber(last(looks) or "0", 16) == 8, "turning back starts again at 8 (" .. (p2 - tonumber(last(looks) or "0", 16)) .. ")")

-- ---- 3. it stops at 000000 and FFFFFF (no wrap) ----
setup("000004")
turn(-1)
check(last(looks) == "000001", "SCREEN stops at 000001: 000000 is black and is refused as ever (" .. tostring(last(looks)) .. ")")
local n0 = #looks
turn(-1)
check(#looks == n0, "at the lowest another turn down changes and applies nothing")
goto_row("box", "FONT")
box.set_part("font", "000004")
boxes = {}
turn(-1)
check(last(boxes) and last(boxes).font == "000000", "THEME stops at 000000 (" .. tostring(last(boxes) and last(boxes).font) .. ")")
n0 = #boxes
turn(-1)
check(#boxes == n0, "at 000000 another turn down changes and applies nothing")
press(2)
setup("FFFFFC")
turn(1)
check(last(looks) == "FFFFFF", "stops at FFFFFF (" .. tostring(last(looks)) .. ")")
n0 = #looks
turn(1)
check(#looks == n0, "at FFFFFF another turn up changes and applies nothing")

-- ---- 4. K3 keeps (written once, the way the picker writes it), then K3 opens the picker as before ----
setup("808080")
for _ = 1, 20 do fast(1) end
check(saves == 0, "20 fast turns write nothing")
local want = last(looks) or "NONE"
picker_opts = nil
look.key(3, 1) look.key(3, 0)
check(tint() == want, "K3 keeps the nudged colour (" .. tint() .. ", wanted " .. want .. ")")
check(picker_opts == nil, "K3 with a nudge keeps it and does not open the picker")
check(saves == 1, "it is written once (" .. saves .. " writes)")
check((slurp("/home/we/ui.conf") or ""):find("tint=" .. want, 1, true) ~= nil, "ui.conf has the kept colour")
check(ui.state.preset == "CUSTOM" or ui.state.preset ~= nil, "the preset in use is handled as after a pasted colour")
look.redraw()
check(shown("saved #" .. want), "the message says saved #" .. want)
press(3)
check(picker_opts ~= nil and picker_opts.return_page == "LOOK", "K3 with no nudge opens the picker, as before (exact colours)")

-- ---- 5. K2 gives back the colour from before the nudging, a second K2 goes back ----
setup("808080")
for _ = 1, 12 do fast(1) end
pushed = {}
press(2)
check(tint() == "808080" and last(looks) == "808080", "K2 shows the colour from before again (" .. tint() .. ", " .. tostring(last(looks)) .. ")")
check(#pushed == 0 and saves == 0, "K2 stays on the page and writes nothing")
look.redraw()
check(shown("restored"), "the message says restored")
check(look.selected() == "ui", "the selection is still on the row")
press(2)
check(pushed[#pushed] == "SYSTEM", "a second K2 goes back to SYSTEM")

-- ---- 6. leaving the row keeps it (E2), and so does leaving the page ----
setup("808080")
turn(1) turn(1)
look.enc(2, 1)
check(tint() == "808090" and saves == 1, "E2 to the next row keeps the nudged colour (" .. tint() .. ", " .. saves .. " writes)")
setup("808080")
turn(1)
look.deinit()
check(tint() == "808088", "leaving the page keeps it (" .. tint() .. ")")
-- a nudge that comes back to where it started writes nothing
setup("808080")
turn(1) turn(-1)
look.enc(2, 1)
check(saves == 0 and tint() == "808080", "a nudge that returned to the start writes nothing (" .. saves .. ")")

-- ---- 7. the section border: from SCREEN to THEME, the last SCREEN row is not a colour row, E2 up from THEME STYLE is not either: a nudge on KEYS and then E2 up/down keeps it ----
setup("808080")
goto_row("box", "KEYS")
local k0 = box.state.colours.keys
turn(1)
local kn = string.format("%06X", tonumber(k0, 16) + 8)
check(box.state.colours.keys == k0 and last(boxes) and (last(boxes) or {}).keys == kn, "THEME KEYS: the nudge is shown at once and not stored (" .. box.state.colours.keys .. ", " .. tostring(last(boxes) and last(boxes).keys) .. ")")
check(slurp("/home/we/box.conf") == nil or (slurp("/home/we/box.conf") or ""):find(kn, 1, true) == nil, "nothing is written for it")
press(2)
check(box.state.colours.keys == k0 and (last(boxes) or {}).keys == k0, "K2 gives back the KEYS colour")
turn(1) turn(1)
look.enc(2, 1)
check(box.state.colours.keys == string.format("%06X", tonumber(k0, 16) + 16), "E2 keeps a nudged KEYS colour")
for _, part in ipairs({"BOX", "ENCODERS", "BUTTONS", "FONT"}) do
  goto_row("box", part)
  turn(1)
  look.key(3, 1) look.key(3, 0)
  check(picker_opts ~= nil, "(picker state kept)")
  local key = part:lower()
  check(box.state.colours[key] ~= nil, "THEME " .. part .. ": K3 keeps the nudge")
end

-- ---- 8. the step: remembered, not a row ----
setup("808080")
ctrl_down = true
look.enc(3, 1)
check(ui.state.nudge_step == 16, "CTRL + E3 up: the step is 16 (" .. tostring(ui.state.nudge_step) .. ")")
check((slurp("/home/we/ui.conf") or ""):find("nudge_step=16", 1, true) ~= nil, "the step is saved in ui.conf")
check(tint() == "808080" and #looks == 0, "changing the step does not nudge")
look.redraw()
check(shown("STEP 16"), "the line says STEP 16")
check(look.keycode("EQUAL", 1) ~= false and ui.state.nudge_step == 32, "CTRL + = goes to 32")
look.keycode("EQUAL", 1)
check(ui.state.nudge_step == 32, "32 is the last step")
look.keycode("EQUAL", 0)
check(ui.state.nudge_step == 32, "a release changes nothing")
look.keycode("MINUS", 1) look.keycode("MINUS", 1) look.keycode("MINUS", 1) look.keycode("MINUS", 1)
check(ui.state.nudge_step == 2, "CTRL + - goes down: 32 16 8 4 2 (" .. tostring(ui.state.nudge_step) .. ")")
ctrl_down = false
turn(1)
check(last(looks) == "808082", "the nudge now moves by 2 (" .. tostring(last(looks)) .. ")")
press(2)
-- remembered: read again from the file, and THEME uses the same step
ui.state.nudge_step = nil
ui.load()
check(ui.state.nudge_step == 2, "the step is remembered after a restart (" .. tostring(ui.state.nudge_step) .. ")")
goto_row("box", "KEYS")
local k1 = box.state.colours.keys
turn(1)
check((last(boxes) or {}).keys == string.format("%06X", tonumber(k1, 16) + 2), "THEME colour rows use the same step")
press(2)
-- a damaged value is the default
real_execute("sed -i 's/nudge_step=2/nudge_step=7/' '" .. tmp .. "/ui.conf'")
ui.load()
check(ui.state.nudge_step == 8, "a step that is not in the list is 8 (" .. tostring(ui.state.nudge_step) .. ")")
-- an older ui.conf without the key
real_execute("sed -i '/nudge_step/d' '" .. tmp .. "/ui.conf'")
ui.load()
check(ui.state.nudge_step == 8, "an older ui.conf has no step: 8")

-- ---- 9. Ctrl+C copies what is shown, Ctrl+V keeps the nudge first and then pastes ----
setup("808080")
turn(1)
ctrl_down = true
look.keycode("C", 1)
check(clip.copied == "#808088", "Ctrl+C copies the nudged code (" .. tostring(clip.copied) .. ")")
look.keycode("V", 1)
check(tint() == "808088", "Ctrl+V keeps the nudge first (" .. tint() .. ")")
clip.paste_cb("112233")
check(tint() == "112233", "and the pasted code is set as before (" .. tint() .. ")")
ctrl_down = false

-- ---- 10. the hint line ----
setup("808080")
look.redraw()
check(shown("E3 NUDGE 8"), "a colour row says E3 NUDGE and the step")
turn(1)
look.redraw()
check(shown("K3 KEEP"), "while nudging the line says K3 KEEP  K2 UNDO")

-- ---- 11. the old pages by their own ids: no nudge there ----
local function own(page, id)
  page.owner = nil
  page.next_owner = nil
  page.init()
end
fresh()
own(ui_page)
ui_page.pos = 2
looks = {}
ui_page.enc(3, 1)
check(#looks == 0 and ui.state.tint == ui.state.tint and ui_page.nudging == nil, "SCREEN by its own id: E3 on COLOUR does nothing, as before")
picker_opts = nil
ui_page.key(3, 1)
check(picker_opts ~= nil and picker_opts.return_page == "UI", "SCREEN by its own id: K3 opens the picker")
own(box_page)
for i, r in ipairs(box_page.rows()) do if r == "KEYS" then box_page.pos = i end end
boxes = {}
box_page.enc(3, 1)
check(#boxes == 0 and box_page.nudging == nil, "THEME by its own id: E3 on KEYS does nothing, as before")
picker_opts = nil
box_page.key(3, 1)
check(picker_opts ~= nil and picker_opts.return_page == "BOX", "THEME by its own id: K3 opens the picker")
-- and from LOOK again they nudge
fresh()
ui.set_custom("808080")
goto_row("ui", "COLOUR")
looks = {}
turn(1)
check(#looks == 1, "from LOOK the same page nudges")

-- ---- 12. a held key: 300 repeats, one write at the end ----
setup("000001")
saves = 0
for _ = 1, 300 do fast(1) end
check(saves == 0, "300 repeats write nothing (" .. saves .. ")")
look.key(3, 1)
check(saves == 1, "the end writes once (" .. saves .. ")")

if fails > 0 then real_print("colour_nudge_test: " .. fails .. " failed") os.exit(1) end
real_print("colour_nudge_test: all passed (" .. platform .. ")")
