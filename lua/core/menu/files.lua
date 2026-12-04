-- SYSTEM > FILES (Linux desktop and Windows, M53 step C3, docs/port/phase-m53-c3.md): EXT FOLDERS (core/menu/extra.lua) and CLEAN UP (core/menu/cleanup.lua) as one page with two sections.
--   EXT FOLDERS section: ADD FOLDER, then the folders (and the old import links), as on the old page
--   CLEAN UP section: the problem lines, DISABLED, LOGS, CRASHES, SEEDED, CACHE, MI-UGENS, REMOVE >N DAYS, as on the old page
-- nothing is re-implemented: the two pages keep their rows, lists, questions, detail views, messages, the folder window, the drop of a folder and their saved values (the ext folder list and the files CLEAN UP works on).
--   this page only draws the rows of both under a heading each and sends the keys to the page the selected row belongs to.
-- keys as on norns: E2 moves over the rows (from the last row of EXT FOLDERS on to the first of CLEAN UP and back), E3 changes the value (REMOVE >N DAYS), K3 does what it did on the old page (ADD FOLDER opens the
--   folder window, a folder asks before it is removed, a CLEAN UP line opens its list or asks), K2 goes back (out of a list or a question first, else to SYSTEM). while a list, a question or the detail view of one of the two
--   pages is open, that page takes the whole screen and every key, as before.
-- the old pages stay reachable by their own ids (EXTRA, CLEANUP) and work as before; a page is "owned" by this page only when this page starts it (next_owner), so that only then its news (a folder chosen, a folder
--   dropped) redraws FILES instead of EXTRA.
local cleanup = require 'core/menu/cleanup'
local extra = _norns.ext_list ~= nil and require 'core/menu/extra' or nil -- (the same page as m["EXTRA"]; without the ext functions there is no such section)
local winui = require 'core/menu/winui'

local m = {id = "FILES", sec = "ext", top = 1}

local VISIBLE = 5 -- lines (headings count); the two lines under them are the information and the key hint
local HEAD = {ext = "EXT FOLDERS", clean = "CLEAN UP"}
local MARKS = {missing = "MISSING", blocked = "BLOCKED", nolink = "NO LINK"}
local LEGACY_MARKS = {ok = "IMPORT", missing = "IMPORT GONE"}

local function dbg(s) print("FILES page: " .. s) end

local function order()
  if extra then return {"ext", "clean"} end
  return {"clean"}
end

local function page_of(sec) return sec == "ext" and extra or cleanup end
local function cur() return page_of(m.sec) end
local function count(sec) if sec == "ext" then return #extra.rows() end return #cleanup.rows end
local function pos_of(sec) return page_of(sec).pos end
local function set_pos(sec, p) page_of(sec).pos = p end

-- the page with a question, a list or the detail view open (it takes the whole screen), or nil
local function modal()
  if m.sec == "ext" then
    if extra.confirm ~= nil then return extra end
  elseif cleanup.mode ~= "groups" then
    return cleanup
  end
  return nil
end

local function fit(s, w)
  if screen.text_extents(s) <= w then return s end
  local n = #s
  while n > 1 do
    n = n - 1
    if screen.text_extents(s:sub(1, n) .. "..") <= w then return s:sub(1, n) .. ".." end
  end
  return s:sub(1, 1)
end

--- the text of a row: what is shown at its right
function m.value_text(sec, row, i)
  if sec == "ext" then
    if row.add then return "" end
    if row.legacy then return LEGACY_MARKS[row.state] or "IMPORT" end
    return MARKS[row.state] or ""
  end
  local mid = (row.mid and row.mid ~= "") and (row.mid .. "  ") or ""
  return mid .. (row.right or "")
end

local function label_of(sec, row)
  if sec == "ext" then return row.add and "ADD FOLDER" or row.name end
  return row.label
end

--- the lines as they are drawn: a heading, then the rows of its section ({head = "EXT FOLDERS"} or {sec = "ext", row = <the row of the page>, i = 2})
function m.lines()
  local t = {}
  for _, sec in ipairs(order()) do
    t[#t + 1] = {head = HEAD[sec]}
    local rows = sec == "ext" and extra.rows() or cleanup.rows
    for i, row in ipairs(rows) do t[#t + 1] = {sec = sec, row = row, i = i} end
  end
  return t
end

--- the selected row: its section and the row of the old page (what the old page had as rows[pos])
function m.selected()
  local n = count(m.sec)
  set_pos(m.sec, math.max(1, math.min(pos_of(m.sec), math.max(1, n))))
  local rows = m.sec == "ext" and extra.rows() or cleanup.rows
  return m.sec, rows[pos_of(m.sec)]
end

local function sel_line(lines)
  for k, l in ipairs(lines) do
    if l.sec == m.sec and l.i == pos_of(m.sec) then return k end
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
  -- both pages are started; this page is their owner while it runs (a page started by its own id has none)
  if extra then
    extra.next_owner = m
    extra.init()
    extra.pos = 1
  end
  cleanup.init()
  m.sec = order()[1]
  m.top = 1
end

m.deinit = function()
  if extra then extra.deinit() end -- (the timer of the marquee)
  cleanup.deinit()
end

local function clear_msgs()
  if extra then extra.msg = nil end
  cleanup.msg = nil
end

-- one step of E2: inside the section the page's own handler does it; past the end of a section the selection goes on to the next one
local function move(d)
  local secs = order()
  local at = 1
  for i, s in ipairs(secs) do if s == m.sec then at = i end end
  local n, p = count(m.sec), pos_of(m.sec)
  if d > 0 and p >= n then
    if secs[at + 1] then
      clear_msgs()
      m.sec = secs[at + 1]
      set_pos(m.sec, 1)
    end
  elseif d < 0 and p <= 1 then
    if at > 1 then
      clear_msgs()
      m.sec = secs[at - 1]
      set_pos(m.sec, math.max(1, count(m.sec)))
    end
  else
    cur().enc(2, d)
  end
end

m.key = function(n, z)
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

local function scrollbar(first, total)
  if total <= VISIBLE then return end
  local h = math.max(4, math.floor(40 * VISIBLE / total))
  local y = 8 + math.floor((40 - h) * (first - 1) / math.max(1, total - VISIBLE))
  screen.level(6)
  screen.rect(126, y, 2, h)
  screen.fill()
end

-- a text that is too wide for its place, moved along by the page's own tick (as the old page did for the folder of the selected row); one that fits stays
local function marquee(s, w, tick)
  if screen.text_extents(s) <= w then return s end
  local n = utf8.len(s) or #s
  local at = (math.floor((tick or 0) / 2) % (n + 3)) + 1
  if at > n then at = 1 end
  local from = utf8.offset(s, at) or 1
  local part = s:sub(from)
  while #part > 1 and screen.text_extents(part) > w do
    part = part:sub(1, (utf8.offset(part, -1) or #part) - 1)
  end
  return part
end

-- what K3 does for the selected row: the line that stands under the list
local function hint(sec, row)
  if sec == "ext" then
    if row and row.add then return "K3 ADD A FOLDER  K2 BACK" end
    return "K3 REMOVE  K2 BACK"
  end
  if row and row.remove then return "E3 DAYS  K3 REMOVE  K2 BACK" end
  if row and (row.name == "PROBLEM" or row.name == "CLASS") then return "K3 MOVE AWAY  K2 BACK" end
  if row and row.name == "MIUGENS" then return "K3 DETAILS  K2 BACK" end
  return "K3 OPEN  K2 BACK"
end

-- the rows (not a list, a question or the detail view: those are drawn by the page that has them)
function m.draw_rows()
  screen.clear()
  local lines = m.lines()
  local _, srow = m.selected()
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
        local label = label_of(l.sec, l.row)
        local value = m.value_text(l.sec, l.row, l.i)
        local lw = 124 - screen.text_extents(value) - 5
        screen.level(m.top + i == selk and 15 or 4)
        screen.text(fit(label, math.max(20, lw)))
        screen.move(124, y)
        screen.text_right(value)
      end
    end
  end
  scrollbar(m.top, #lines)
  -- under the rows: the last message of the section, else (EXT FOLDERS) the folder of the selected row, and the keys
  local sub = cur()
  local tick = extra and extra.tick or 0
  if m.sec == "ext" and sub.msg then
    -- a long answer (an add, a remove) turns to its next two lines every three seconds, as on the old page
    local pages = winui.help_pages(sub.msg, tick - (sub.msg_at or 0), 12)
    screen.level(15)
    if #pages >= 2 then
      screen.move(0, 53) screen.text(pages[1])
      screen.move(0, 62) screen.text(pages[2])
    else
      screen.move(0, 53) screen.text(pages[1] or "")
      screen.level(2)
      screen.move(0, 62) screen.text(fit(hint(m.sec, srow), 124))
    end
  else
    screen.level(sub.msg and 15 or 6)
    screen.move(0, 53)
    if sub.msg then
      screen.text(fit(sub.msg, 124))
    elseif m.sec == "ext" and srow and not srow.add then
      screen.text(marquee(tostring(srow.path or ""), 124, tick))
    end
    screen.level(2)
    screen.move(0, 62)
    screen.text(fit(hint(m.sec, srow), 124))
  end
  screen.update()
end

m.redraw = function()
  local s = modal()
  if s then s.redraw() return end
  local ok, err = pcall(m.draw_rows)
  if not ok then dbg("redraw raised an error: " .. tostring(err)) end
end

return m
