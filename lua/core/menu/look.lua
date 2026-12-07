-- SYSTEM > LOOK (Linux desktop and Windows, M53 step C2, docs/port/phase-m53-c2.md): the two pages SCREEN (core/menu/ui.lua) and THEME (core/menu/box.lua) as one page with two sections.
--   SCREEN section: PRESET, COLOUR, BRIGHTNESS, CONTRAST, SCREENSAVER, SAVE, DELETE (while one of his own presets is in use)
--   THEME section: STYLE, PIXEL LOOK, PRESET, BOX, KEYS, ENCODERS, BUTTONS, FONT, SAVE, DELETE (while one of his own looks is in use)
-- nothing is re-implemented: the two pages keep their rows, their lists, their questions, their text entries and the colour picker, and their saved values (ui.conf, box.conf, screen-presets/, box-presets/). this page only
--   draws the rows of both under a heading each, and sends the keys to the page the selected row belongs to.
-- keys as on norns: E2 moves over the rows (from the last row of SCREEN on to the first of THEME and back), E3 changes the value, K3 does what it did on the old page (a list, a name, the colour picker, ...), K2 goes
--   back (out of a list or a question first, else to SYSTEM). while a list or a question of one of the two pages is open, that page takes the whole screen and every key, as before. the colour picker returns to this page,
--   on the same row. Ctrl+C / Ctrl+V on a colour row copy and paste a code, as before.
local ui = require 'core/menu/ui'
local box = require 'core/menu/box'
local picker = require 'core/menu/picker'

local m = {id = "LOOK", sec = "ui", top = 1, opener = nil, nudge_colours = true} -- (M53 C5: nudge_colours tells the two pages that a colour row can be nudged with E3 while this page runs them)

local VISIBLE = 5 -- lines (headings count); the strip of the 16 grey levels is below them while the SCREEN section is selected
local SUB = {ui = ui, box = box}
local HEAD = {ui = "SCREEN", box = "THEME"}

local function cur() return SUB[m.sec] end
-- the page with a list or a question open (it takes the whole screen), or nil
local function modal()
  local s = cur()
  if s.mode ~= "rows" then return s end
  return nil
end

local function dbg(s) print("LOOK page: " .. s) end

local function fit(s, w)
  if screen.text_extents(s) <= w then return s end
  local n = #s
  while n > 1 do
    n = n - 1
    if screen.text_extents(s:sub(1, n) .. "..") <= w then return s:sub(1, n) .. ".." end
  end
  return s:sub(1, 1)
end

--- the lines as they are drawn: a heading, then the rows of its section ({head = "SCREEN"} or {sec = "ui", row = "COLOUR", i = 2})
function m.lines()
  local t = {}
  for _, sec in ipairs({"ui", "box"}) do
    t[#t + 1] = {head = HEAD[sec]}
    for i, row in ipairs(SUB[sec].rows()) do t[#t + 1] = {sec = sec, row = row, i = i} end
  end
  return t
end

--- the selected row: its section and its name (what the old page had as pos and rows()[pos])
function m.selected()
  local s = cur()
  local n = #s.rows()
  s.pos = math.max(1, math.min(s.pos, n))
  return m.sec, s.rows()[s.pos]
end

local function sel_line(lines)
  for k, l in ipairs(lines) do
    if l.sec == m.sec and l.i == cur().pos then return k end
  end
  return 1
end

local function clamp_top(lines)
  local k = sel_line(lines)
  local want = k
  if lines[k] and lines[k].i == 1 then want = k - 1 end -- the first row of a section shows its heading
  if want < m.top then m.top = want end
  if k > m.top + VISIBLE - 1 then m.top = k - VISIBLE + 1 end
  m.top = math.max(1, math.min(m.top, math.max(1, #lines - VISIBLE + 1)))
end

m.init = function()
  local back = picker.is_returning()
  -- both pages are started; the one that opened the colour picker is told it is coming back from it (it keeps its row and its message)
  for _, sec in ipairs({"ui", "box"}) do
    picker.set_returning(back and sec == m.sec)
    SUB[sec].next_owner = m -- (the page then returns from the picker to this page and takes its keys back here after a text entry)
    SUB[sec].init()
  end
  picker.set_returning(false)
  if not back then m.sec, m.top = "ui", 1 end
end

m.deinit = function()
  ui.deinit()
  box.deinit() -- (a PIXEL LOOK that was only looked at is given back)
end

-- one step of E2: inside the section the page's own handler does it; past the end of a section the selection goes on to the next one
local function move(d)
  local s = cur()
  local n = #s.rows()
  if d > 0 and s.pos >= n and m.sec == "ui" then
    ui.leave() -- (the row is left: the nudge forgets its hue and saturation)
    ui.msg, box.msg = nil, nil
    m.sec = "box"
    box.pos = 1
  elseif d < 0 and s.pos <= 1 and m.sec == "box" then
    box.leave()
    box.deinit()
    ui.msg, box.msg = nil, nil
    m.sec = "ui"
    ui.pos = #ui.rows()
  elseif (d > 0 and s.pos < n) or (d < 0 and s.pos > 1) then
    s.enc(2, d)
  end
end

m.key = function(n, z)
  m.opener = m.sec
  cur().key(n, z)
end

m.enc = function(n, delta)
  local ok, err = pcall(function()
    if modal() then cur().enc(n, delta) return end
    if n == 2 then
      for _ = 1, math.floor(math.abs(delta) + 0.5) do move(delta > 0 and 1 or -1) end
    elseif n == 3 then
      cur().enc(3, delta)
    end
  end)
  if not ok then dbg("enc " .. tostring(n) .. " " .. tostring(delta) .. " raised an error: " .. tostring(err)) end
  if norns.menu.status() then _menu.redraw() end
end

m.keycode = function(c, value)
  if modal() then return false end
  local s = cur()
  if s.keycode then return s.keycode(c, value) end
  return false
end

local function scrollbar(first, total)
  if total <= VISIBLE then return end
  local h = math.max(4, math.floor(40 * VISIBLE / total))
  local y = 8 + math.floor((40 - h) * (first - 1) / math.max(1, total - VISIBLE))
  screen.level(6)
  screen.rect(126, y, 2, h)
  screen.fill()
end

-- the rows (not a list or a question: those are drawn by the page that has them)
function m.draw_rows()
  screen.clear()
  local lines = m.lines()
  m.selected()
  clamp_top(lines)
  local selk = sel_line(lines)
  for i = 0, VISIBLE - 1 do
    local l = lines[m.top + i]
    if l then
      local y = 8 + 9 * i
      screen.move(0, y)
      if l.head then
        screen.level(2)
        screen.text("- " .. l.head .. " -")
      else
        local sub = SUB[l.sec]
        screen.level(m.top + i == selk and 15 or 4)
        screen.text(l.row)
        screen.move(124, y)
        if sub.row_dim and sub.row_dim(l.row) then screen.level(2) end
        screen.text_right(fit(sub.value_text(l.row), 124 - screen.text_extents(l.row) - 5))
      end
    end
  end
  scrollbar(m.top, #lines)
  if m.sec == "ui" then
    for lv = 0, 15 do
      screen.level(lv)
      screen.rect(lv * 8, 50, 7, 5)
      screen.fill()
    end
  end
  local msg = cur().msg
  local _, srow = m.selected()
  local own = cur().hint and cur().hint(srow)
  screen.level(msg and 15 or 2)
  screen.move(0, 62)
  screen.text(fit(msg or own or "E2 row  E3 change  K3 more", 124))
  screen.update()
end

m.redraw = function()
  local s = modal()
  if s then s.redraw() return end
  local ok, err = pcall(m.draw_rows)
  if not ok then dbg("redraw raised an error: " .. tostring(err)) end
end

return m
