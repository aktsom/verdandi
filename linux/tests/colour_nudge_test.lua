-- M55 step A (docs/port/phase-m55-brightness-nudge.md; M53 C5 made the first nudge): E3 and the keys - and = on a colour row of LOOK make the colour lighter or darker in even steps of OKLab lightness, hue and saturation kept, applied and saved at once
-- (core/menu/nudge.lua, ui.lua, box.lua, look.lua). the real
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
local function goto_row(sec, name)
  look.sec = sec
  local sub = sec == "ui" and require('core/menu/ui') or require('core/menu/box')
  for i, r in ipairs(sub.rows()) do if r == name then sub.pos = i end end
  look.redraw()
end

local has_nudge, nudge = pcall(require, 'core/menu/nudge')
check(has_nudge, "core/menu/nudge.lua exists")
if not has_nudge then nudge = {reset = function() end} end
local clock = 100
nudge.now = function() return clock end
local looks, boxes = {}, {}
_norns.ui_look = function(b, r, g, bl) looks[#looks + 1] = string.format("%02X%02X%02X", r, g, bl) end
_norns.box_look = function(style, c_box, c_keys, c_enc, c_btn, c_font) boxes[#boxes + 1] = {box = c_box, keys = c_keys, encoders = c_enc, buttons = c_btn, font = c_font} end
local saves = 0
os.rename = function(a, b) saves = saves + 1 return real_rename(map(a), map(b)) end
local function tint() return ui.state.tint end
local function last(t) return t[#t] end
local function turn(d, gap) clock = clock + (gap or 1) look.enc(3, d) end   -- one turn, a second after the last (a slow turn)
local function fast(d) clock = clock + 0.03 look.enc(3, d) end
local function lightness(hex) return (nudge.to_oklch and (nudge.to_oklch(hex))) or 0 end
local function hue_chroma(hex) if not nudge.to_oklch then return 0, 0 end local _, c, h = nudge.to_oklch(hex) return h, c end

-- M70: the SCREEN colour never reaches pure black and never turns into another colour near black: it stops at the last dim code of its own hue (it used to be given 000001, which is pure blue)
local function dim_end(t, h0)
  local n = tonumber(t, 16)
  if n == nil or n == 0 then return false end
  if math.max(n >> 16, (n >> 8) & 255, n & 255) > 24 then return false end
  if h0 ~= nil then
    local h, c = hue_chroma(t)
    local d = math.abs(h - h0) % (2 * math.pi)
    if d > math.pi then d = 2 * math.pi - d end
    if c > 0.012 and d > 0.25 then return false end
  end
  return true
end
local function cur_part(part) return box.state.colours[part] end

local ui_page = require('core/menu/ui')
local box_page = require('core/menu/box')
local function setup(hex)
  fresh()
  ui.set_custom(hex or "808080")
  ui.set_nudge_step("normal")
  looks, boxes = {}, {}
  goto_row("ui", "COLOUR")
  saves = 0
  nudge.reset()
end

-- ---- no new row, the step is not a row ----
fresh()
check(names() == "[SCREEN],PRESET,COLOUR,BRIGHTNESS,CONTRAST,SCREENSAVER,SAVE,[THEME],GRID LEDS,GRID,ARC LEDS,ARC,STYLE,PIXEL LOOK,PRESET,NORNS,KEYS,ENCODERS,BUTTONS,FONT,SAVE,RESET WINDOWS", "LOOK has the same rows as before: " .. names())

-- ---- 1. even steps: one slow turn changes the lightness by 1 % (normal), on a grey, a blue and a yellow alike ----
for _, start in ipairs({"808080", "336699", "FFCC00"}) do
  setup(start)
  local prev = lightness(start)
  local worst_lo, worst_hi = 1, 0
  for i = 1, 12 do
    turn(-1)
    local l = lightness(tint())
    local d = prev - l
    worst_lo, worst_hi = math.min(worst_lo, d), math.max(worst_hi, d)
    prev = l
  end
  check(worst_lo > 0.006 and worst_hi < 0.014, start .. ": 12 steps down are even: each moves the lightness by 1 % (" .. string.format("%.4f .. %.4f", worst_lo, worst_hi) .. ")")
end

-- ---- 2. hue and saturation are kept ----
setup("336699")
local h0, c0 = hue_chroma("336699")
for _ = 1, 10 do turn(1) end
local h1, c1 = hue_chroma(tint())
check(math.abs(h1 - h0) < 0.05, "the hue stays while going lighter (" .. string.format("%.3f -> %.3f", h0, h1) .. ")")
check(math.abs(c1 - c0) < 0.02, "the saturation (chroma) stays (" .. string.format("%.3f -> %.3f", c0, c1) .. ")")
check(tint() ~= "336699" and lightness(tint()) > lightness("336699"), "E3 up makes it lighter")
for _ = 1, 25 do turn(-1) end
local h2, c2 = hue_chroma(tint())
check(math.abs(h2 - h0) < 0.06 and lightness(tint()) < lightness("336699"), "and going darker keeps the hue too (" .. string.format("%.3f", h2) .. ")")

-- ---- 3. applied and saved at once, nothing kept or undone ----
setup("808080")
saves = 0
turn(1)
check(tint() == last(looks) and tint() ~= "808080", "a step is applied and stored at once (" .. tint() .. ", " .. tostring(last(looks)) .. ")")
check(saves == 1 and (slurp("/home/we/ui.conf") or ""):find("tint=" .. tint(), 1, true) ~= nil, "and saved at once: ui.conf has it (" .. saves .. " writes)")
look.redraw()
check(shown("#" .. tint()), "the hex code on the row follows")
local before = tint()
turn(1)
check(saves == 2 and tint() ~= before, "every step writes (like every other menu value)")
-- a release does nothing, a repeat is one turn
local n = #looks
clock = clock + 1 look.enc(3, 0)
check(#looks == n and tint() == last(looks), "a release (delta 0) changes nothing")
before = tint()
turn(2)
local mid = lightness(tint()) - lightness(before)
check(mid > 0.006 and mid < 0.014, "a repeat (delta 2) is one turn of the step")

-- ---- 4. stops at white and at black (SCREEN: just above black) ----
setup("808080")
for _ = 1, 150 do turn(1) end
check(tint() == "FFFFFF", "going up ends at FFFFFF (" .. tint() .. ")")
n = #looks
turn(1)
check(#looks == n and tint() == "FFFFFF", "at FFFFFF another turn up changes nothing")
for _ = 1, 150 do turn(-1) end
check(dim_end(tint()), "SCREEN going down ends just above black, never pure black (" .. tint() .. ")")
n = #looks
turn(-1)
check(#looks == n, "at the lowest another turn down changes nothing")
goto_row("box", "FONT")
box.set_part("font", "808080")
for _ = 1, 150 do turn(-1) end
check(cur_part("font") == "000000", "THEME reaches 000000 (" .. tostring(cur_part("font")) .. ")")
n = #boxes
turn(-1)
check(#boxes == n, "at 000000 another turn down changes nothing")
for _ = 1, 150 do turn(1) end
check(cur_part("font") == "FFFFFF", "and white at the top (" .. tostring(cur_part("font")) .. ")")
press(2)

-- ---- 5. no dead steps: every turn changes the 8-bit code, near black and near white ----
for _, start in ipairs({"000001", "010101", "FEFEFE", "FFFFF0"}) do
  setup(start)
  local dir = (start == "000001" or start == "010101") and 1 or -1
  local seen, dead = {[start] = true}, 0
  local prev = start
  for _ = 1, 12 do
    turn(dir)
    if tint() == prev then dead = dead + 1 end
    prev = tint()
  end
  check(dead == 0, start .. ": no dead step in 12 turns toward the middle (" .. dead .. " dead)")
end
setup("101010")
local dead = 0
local pv = tint()
for _ = 1, 40 do turn(-1) if tint() == pv then dead = dead + 1 end pv = tint() end
check(dead <= 0 or dim_end(tint()), "going down through the dark: no dead step before black (" .. dead .. ")")

-- ---- 6. the hue is remembered through black and white ----
setup("336699")
local start_h, start_c = hue_chroma("336699")
local ups = 0
for _ = 1, 120 do turn(1) end
check(tint() == "FFFFFF", "to white")
for _ = 1, 120 do turn(-1) end
check(dim_end(tint(), start_h), "and on to black (SCREEN): the last dim code of the same hue (" .. tint() .. ")")
for _ = 1, 52 do turn(1) end
local bh, bc = hue_chroma(tint())
check(bc > 0.05 and math.abs(bh - start_h) < 0.1, "coming back up from black the colour has its hue and saturation again (" .. tint() .. ", " .. string.format("%.3f vs %.3f, chroma %.3f", bh, start_h, bc) .. ")")
goto_row("box", "KEYS")
box.set_part("keys", "336699")
for _ = 1, 120 do turn(-1) end
check(cur_part("keys") == "000000", "THEME KEYS to black")
for _ = 1, 50 do turn(1) end
bh, bc = hue_chroma(cur_part("keys"))
check(bc > 0.04 and math.abs(bh - start_h) < 0.1, "THEME: back from black the hue is the same (" .. cur_part("keys") .. ")")
-- leaving the row forgets the start colour: the hue of what is shown now is the new start
look.enc(2, 1)
press(2)

-- ---- 7. acceleration: 1 %, then 3 %, then 8 % per fast turn; slowing down returns to 1 % ----
setup("808080")
local prevL = lightness("808080")
local got = {}
for i = 1, 40 do
  fast(1)
  local l = lightness(tint())
  got[#got + 1] = l - prevL
  prevL = l
end
local function near(x, y) return math.abs(x - y) < 0.006 end
check(near(got[1], 0.01) and near(got[8], 0.01), "the first fast turns move by 1 % (" .. string.format("%.4f %.4f", got[1], got[8]) .. ")")
check(got[9] and near(got[9], 0.03) or tint() == "FFFFFF", "after 8 fast turns 3 times as much (" .. string.format("%.4f", got[9] or 0) .. ")")
setup("808080")
turn(1)
check(near(lightness(tint()) - lightness("808080"), 0.01), "a slow turn is 1 % again")
setup("808080")
for i = 1, 6 do fast(1) end
local p = lightness(tint())
fast(-1)
check(near(p - lightness(tint()), 0.01), "turning back starts again at 1 %")

-- ---- 8. the three steps: fine, normal (default), wide; cycled with Ctrl+E3 and Ctrl+= / -; remembered; the old setting is converted ----
setup("808080")
check(ui.state.nudge_step == "normal", "the default is the middle one: normal (" .. tostring(ui.state.nudge_step) .. ")")
ctrl_down = true
look.enc(3, -1)
check(ui.state.nudge_step == "fine", "CTRL + E3 down: fine (" .. tostring(ui.state.nudge_step) .. ")")
check((slurp("/home/we/ui.conf") or ""):find("nudge_step=fine", 1, true) ~= nil, "saved in ui.conf as the word")
check(tint() == "808080" and #looks == 0, "changing the step does not nudge")
look.redraw()
check(shown("STEP 0.5x"), "the line says STEP 0.5x (the labels are 0.5x, 1x, 2x)")
check(nudge.LABEL and nudge.LABEL.fine == "0.5x" and nudge.LABEL.normal == "1x" and nudge.LABEL.wide == "2x", "the three labels are 0.5x, 1x and 2x")
look.keycode("EQUAL", 1)
check(ui.state.nudge_step == "normal", "CTRL + = goes to normal")
look.keycode("EQUAL", 1)
check(ui.state.nudge_step == "wide", "and wide")
look.keycode("EQUAL", 1)
check(ui.state.nudge_step == "wide", "wide is the last (the ends stay)")
look.keycode("EQUAL", 0)
check(ui.state.nudge_step == "wide", "a release changes nothing")
look.keycode("MINUS", 1) look.keycode("MINUS", 1) look.keycode("MINUS", 1)
check(ui.state.nudge_step == "fine", "CTRL + - goes down: wide normal fine")
ctrl_down = false
turn(1)
local d_fine = lightness(tint()) - lightness("808080")
check(near(d_fine, 0.005) or math.abs(d_fine - 0.005) < 0.004, "fine moves by about 0.5 % (" .. string.format("%.4f", d_fine) .. ")")
ui.set_nudge_step("wide")
local b4 = tint()
turn(1)
local d_wide = lightness(tint()) - lightness(b4)
check(math.abs(d_wide - 0.02) < 0.006, "wide moves by about 2 % (" .. string.format("%.4f", d_wide) .. ")")
press(2)
ui.state.nudge_step = nil
ui.load()
check(ui.state.nudge_step == "wide", "the step is remembered after a restart (" .. tostring(ui.state.nudge_step) .. ")")
goto_row("box", "KEYS")
local k1 = cur_part("keys")
turn(1)
check(math.abs((lightness(cur_part("keys")) - lightness(k1)) - 0.02) < 0.006, "THEME colour rows use the same step")
press(2)
-- the old saved number (M53 C5, hex amounts) is converted: 1, 2 fine; 4, 8 normal; 16, 32 wide; a number that was never valid, or a word that is not one, is normal
local function conf_step(v)
  real_execute("sed -i '/nudge_step/d' '" .. tmp .. "/ui.conf'")
  real_execute("echo 'nudge_step=" .. v .. "' >> '" .. tmp .. "/ui.conf'")
  ui.state.nudge_step = nil
  ui.load()
  return ui.state.nudge_step
end
for old, want in pairs({["1"] = "fine", ["2"] = "fine", ["4"] = "normal", ["8"] = "normal", ["16"] = "wide", ["32"] = "wide", ["7"] = "normal", ["banana"] = "normal"}) do
  local got = conf_step(old)
  check(got == want, "an old nudge_step=" .. old .. " is " .. want .. " (" .. tostring(got) .. ")")
end
real_execute("sed -i '/nudge_step/d' '" .. tmp .. "/ui.conf'")
ui.state.nudge_step = nil
ui.load()
check(ui.state.nudge_step == "normal", "an older ui.conf without the key: normal")
ui.save()
check((slurp("/home/we/ui.conf") or ""):find("nudge_step=normal", 1, true) ~= nil, "and it is written back in the new form")


-- ---- M55 follow-up 1: darkening keeps the hue (no blue toward black): a pink, a yellow, a green (and more) going down to black ----
local function gap(a, b) local d = math.abs(a - b) % (2 * math.pi); if d > math.pi then d = 2 * math.pi - d end return d end
for _, start in ipairs({"FF69B4", "FFCC00", "33CC33", "C040FF", "E91E63", "FF8000", "00CCCC"}) do
  setup(start)
  local h_start = hue_chroma(start)
  local worst, at, count, last_t = 0, nil, 0, nil
  for _ = 1, 130 do
    turn(-1)
    count = count + 1
    local t = tint()
    if t == last_t then break end
    last_t = t
    local h, c = hue_chroma(t)
    if c > 0.012 then
      local g = gap(h, h_start)
      if g > worst then worst, at = g, t end
    end
  end
  check(worst < 0.25, start .. " darkened: the hue stays within 0.25 rad all the way to black (worst " .. string.format("%.2f", worst) .. " at " .. tostring(at) .. ")")
  check(dim_end(tint(), h_start), start .. " ends at the last dim code of its hue, not pure black and not blue (" .. tint() .. ")")
end
-- M70: pink stepped darker on the SCREEN colour row: the hue is the same at every step, the last code is a dim pink and not blue (the colour used to turn blue on the last steps, 000001)
for _, start in ipairs({"FF7FB0", "FF69B4", "FF1493", "FFC0CB"}) do
  setup(start)
  local h0 = hue_chroma(start)
  local worst, steps, bad = 0, 0, nil
  for _ = 1, 200 do
    local before = tint()
    turn(-1)
    if tint() == before then break end
    steps = steps + 1
    local h, c = hue_chroma(tint())
    local d = math.abs(h - h0) % (2 * math.pi)
    if d > math.pi then d = 2 * math.pi - d end
    if c > 0.006 and d > worst then worst, bad = d, tint() end
  end
  check(steps > 20 and worst < 0.25, start .. " pink darker: the hue stays at every one of " .. steps .. " steps (worst " .. string.format("%.2f", worst) .. " rad at " .. tostring(bad) .. ")")
  check(tint() ~= "000001" and dim_end(tint(), h0), start .. " pink darker ends at a dim pink, not blue (" .. tint() .. ")")
end
-- the same on a THEME colour (it can reach 000000), and every step still changes the code
goto_row("box", "ENCODERS")
box.set_part("encoders", "FF69B4")
local hp = hue_chroma("FF69B4")
local bad_h, same = 0, 0
local pc = cur_part("encoders")
for _ = 1, 130 do
  turn(-1)
  local t = cur_part("encoders")
  if t == pc then same = same + 1 end
  pc = t
  local h, c = hue_chroma(t)
  if c > 0.012 and gap(h, hp) > bad_h then bad_h = gap(h, hp) end
end
check(bad_h < 0.25 and cur_part("encoders") == "000000", "THEME pink darkened: hue kept (" .. string.format("%.2f", bad_h) .. ") and black reached (" .. tostring(cur_part("encoders")) .. ")")
press(2)
-- and from black back up: the first colour shown has the hue again (no blue first step)
setup("FF69B4")
for _ = 1, 130 do turn(-1) end
turn(1) turn(1) turn(1)
local ch, cc = hue_chroma(tint())
check(cc < 0.012 or gap(ch, hue_chroma("FF69B4")) < 0.25, "going up from black the first colours have the hue (" .. tint() .. ")")

-- ---- M55 follow-up 4: switching the step size during nudging leaves no stale state: every turn changes the colour ----
for _, sw in ipairs({"keys", "enc"}) do
  setup("808080")
  local prev = tint()
  local stale = 0
  local order = {"fine", "wide", "normal", "fine", "normal", "wide", "wide", "fine"}
  for i = 1, 40 do
    -- every few turns the size is switched (Ctrl+= / Ctrl+- or Ctrl+E3), then the nudge goes on, slow or fast
    if i % 3 == 0 then
      ctrl_down = true
      local want = order[(i // 3 - 1) % #order + 1]
      local at = ui.state.nudge_step
      if sw == "keys" then
        for _ = 1, 3 do if ui.state.nudge_step ~= want then look.keycode((want == "fine" or (want == "normal" and at == "wide")) and "MINUS" or "EQUAL", 1) end end
      else
        for _ = 1, 3 do if ui.state.nudge_step ~= want then look.enc(3, (want == "fine" or (want == "normal" and at == "wide")) and -1 or 1) end end
      end
      ctrl_down = false
    end
    local dir = ((i - 1) // 6) % 2 == 0 and -1 or 1 -- (six down, six up: it stays between the ends)
    if i % 2 == 0 then fast(dir) else turn(dir) end
    if tint() == prev then stale = stale + 1 end
    prev = tint()
  end
  check(stale == 0, "switching the size (" .. sw .. ") while nudging: every turn changes the colour (" .. stale .. " did not)")
end
-- a switch in the middle of a fast run: the speed is not carried over, and the colour keeps changing
setup("808080")
for _ = 1, 30 do fast(1) end
local before_sw = tint()
ctrl_down = true
look.keycode("MINUS", 1)
ctrl_down = false
fast(-1)
check(tint() ~= before_sw, "a size switch in the middle of a fast run: the next turn changes the colour")
local d1 = lightness(before_sw) - lightness(tint())
check(d1 > 0 and d1 < 0.012, "and it is a step of the new size, not the speed of the run before (" .. string.format("%.4f", d1) .. ")")
-- the hue is not lost by a size switch
setup("336699")
local hs = hue_chroma("336699")
for _ = 1, 10 do turn(-1) end
ctrl_down = true
look.keycode("EQUAL", 1) look.keycode("EQUAL", 1)
ctrl_down = false
for _ = 1, 10 do turn(-1) end
local h_after = hue_chroma(tint())
check(gap(h_after, hs) < 0.1, "the remembered hue survives a size switch (" .. string.format("%.2f", gap(h_after, hs)) .. ")")

-- ---- 9. K3 always opens the picker, K2 goes back, nothing says keep or undo ----
setup("808080")
turn(1) turn(1)
picker_opts = nil
look.key(3, 1) look.key(3, 0)
check(picker_opts ~= nil and picker_opts.return_page == "LOOK", "K3 after a nudge opens the picker (no keep)")
local stored = tint()
setup("808080")
for _ = 1, 5 do turn(1) end
stored = tint()
pushed = {}
press(2)
check(pushed[#pushed] == "SYSTEM" and tint() == stored, "K2 goes back as on every other page and keeps the colour (" .. tint() .. ")")
look.redraw()
check(not shown("restored") and not shown("KEEP") and not shown("UNDO"), "no restored, keep or undo text")
setup("808080")
turn(1)
look.redraw()
check(not shown("K2 UNDO") and not shown("K3 KEEP"), "no keep or undo hint while nudging")

-- ---- 10. leaving the row or the page: the colour is already saved ----
setup("808080")
turn(1) turn(1)
local saved = tint()
look.enc(2, 1)
check(tint() == saved and (slurp("/home/we/ui.conf") or ""):find("tint=" .. saved, 1, true) ~= nil, "E2 to the next row: the colour is as saved")
look.deinit()
check(tint() == saved, "leaving the page too")

-- ---- 11. Ctrl+C and Ctrl+V ----
setup("808080")
turn(1)
ctrl_down = true
look.keycode("C", 1)
check(clip.copied == "#" .. tint(), "Ctrl+C copies the shown code (" .. tostring(clip.copied) .. ")")
look.keycode("V", 1)
clip.paste_cb("112233")
check(tint() == "112233", "Ctrl+V pastes as before (" .. tint() .. ")")
ctrl_down = false
-- the nudge goes on from the pasted colour
turn(1)
check(lightness(tint()) > lightness("112233"), "a nudge after a paste starts from the pasted colour")

-- ---- 12. the hint line ----
setup("808080")
look.redraw()
check(shown("E3 BRIGHTNESS") and shown("K3 PICKER"), "a colour row says E3 BRIGHTNESS  K3 PICKER")
goto_row("box", "KEYS")
look.redraw()
check(shown("E3 BRIGHTNESS"), "the THEME colour rows too")

-- ---- 13. the old pages by their own ids: no nudge there ----
local function own(page)
  page.owner = nil
  page.next_owner = nil
  page.init()
end
fresh()
own(ui_page)
ui_page.pos = 2
looks = {}
ui_page.enc(3, 1)
check(#looks == 0 and ui_page.nudging == nil, "SCREEN by its own id: E3 on COLOUR does nothing, as before")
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

-- ---- 14. a held key: 300 repeats go one way, never back, end at white without an error ----
setup("000001")
local mono = true
local pl = -1
for _ = 1, 300 do
  fast(1)
  local l = lightness(tint())
  if l < pl - 1e-6 then mono = false end
  pl = l
end
check(mono and tint() == "FFFFFF", "300 held repeats rise without stepping back and end at white (" .. tint() .. ")")

if fails > 0 then real_print("colour_nudge_test: " .. fails .. " failed") os.exit(1) end
real_print("colour_nudge_test: all passed (" .. platform .. ")")
