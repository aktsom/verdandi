--- LIVE MAP page (PARAMS > LIVE >). Only reachable in the SINGLE plug-in's norns (core/menu/params.lua shows the row only when core/livemap says it is available).
-- Keys: E2 scroll, K3 act on the row, K1+K3 rename a mapped row, K2 back. A one-line guide at the bottom says what K3 does here.
-- @module menu.livemap

local LM = require 'core/livemap'
local textentry = require 'textentry'

local P = {}

local GUIDE_MAX = 21 -- characters of one line at font size 8
local VIEW_ROWS = 4

P.pos = 1
P.top = 1
P.alt = false
P.view = "list"     -- "list", "slots", "confirm"
P.hint = false      -- the first-time hint box is up
P.cell = 1          -- cursor in the SLOTS view
P.msg = nil

-- rows: 4 fixed actions at the top, then the params
local function rows()
  local r = {
    {kind = "mapping"},
    {kind = "send"},
    {kind = "retouch"},
    {kind = "slots"},
    {kind = "clearall"},
    {kind = "freeret"},
  }
  for _, e in ipairs(LM.eligible()) do r[#r + 1] = {kind = "param", e = e} end
  return r
end
P.rows = rows

-- the guide: what K3 does here. At most two lines of 21 characters at font size 8 (the size of every other norns page; the screen is 128 pixels wide)
function P.guide()
  local m, r, u = LM.counts()
  if P.view == "confirm" then return "K3 = yes, K2 = cancel" end
  if P.view == "slots" then
    local s = LM.slots[P.cell]
    if not s then return "slot " .. P.cell .. ": free" end
    if s.state == "R" then return P.cell .. " retired. K3: free" end
    return "slot " .. P.cell .. ": " .. s.name
  end
  local row = rows()[P.pos]
  if not row then return "" end
  if row.kind == "mapping" then
    return LM.on and "K3: mapping off" or "K3: mapping on"
  elseif row.kind == "send" then
    if LM.touch_wait then return "Touching ..." end
    if u == 0 then return (LM.status ~= "" and #LM.status <= 42) and LM.status or "Nothing is waiting" end
    return "Turn on Configure in Live, then K3"
  elseif row.kind == "retouch" then
    return "K3: touch all mapped"
  elseif row.kind == "slots" then
    return "K3: see all 128 slots"
  elseif row.kind == "clearall" then
    return m + r == 0 and "No slots in use" or "K3: clear all (asks)"
  elseif row.kind == "freeret" then
    return r == 0 and "No retired slots" or "K3: free " .. r .. " retired"
  elseif row.kind == "param" then
    if not LM.on then return "Mapping is off: turn it on to add" end
    local n = LM.slot_of(row.e.id)
    if n then return "K3: remove, K1+K3: rename" end
    local f = LM.first_free()
    if not f then return "All 128 slots used: free retired" end
    return "K3: add to slot " .. f
  end
  return ""
end

local function fit(s, n)
  if #s <= n then return s end
  return s:sub(1, n)
end

-- splits a guide into at most two lines of GUIDE_MAX characters (at a space)
function P.wrap(text)
  if #text <= GUIDE_MAX then return {text} end
  local cut = GUIDE_MAX + 1
  while cut > 1 and text:sub(cut, cut) ~= " " do cut = cut - 1 end
  if cut <= 1 then cut = GUIDE_MAX + 1 end
  return {text:sub(1, cut - 1), fit(text:sub(cut + 1), GUIDE_MAX)}
end

function P.enter()
  P.view = "list"
  P.alt = false
  P.hint = false
  P.pos = math.max(1, math.min(P.pos, #rows()))
  P.msg = nil
end

local function do_row(row)
  if row.kind == "mapping" then
    LM.set_on(not LM.on)
    if LM.on and not LM.hint then P.hint = true; LM.mark_hint() end
  elseif row.kind == "send" then
    local _, _, u = LM.counts()
    if u > 0 then LM.send_touches(false) end
  elseif row.kind == "retouch" then
    LM.send_touches(true)
  elseif row.kind == "slots" then
    P.view = "slots"
  elseif row.kind == "clearall" then
    local m, r = LM.counts()
    if m + r > 0 then P.view = "confirm" end
  elseif row.kind == "freeret" then
    LM.free_retired()
  elseif row.kind == "param" then
    local n = LM.slot_of(row.e.id)
    if P.alt and n then
      textentry.enter(function(txt) if txt and txt ~= "cancel" then LM.rename(n, txt) end; _menu.redraw() end, LM.slots[n].name, "SLOT " .. n .. " NAME (12)")
    elseif n then
      LM.remove(n)
    else
      local ns, why = LM.add(row.e.id)
      if not ns then P.msg = why == "off" and "mapping is off" or why == "full" and "no free slot" or "not added" end
    end
  end
end

--- returns "exit" when the page is left
function P.key(n, z)
  if n == 1 then P.alt = z == 1; return end
  if P.hint then
    if z == 1 then P.hint = false end
    return
  end
  if P.view == "confirm" then
    if z == 1 and n == 3 then LM.clear_all(); P.view = "list" elseif z == 1 and n == 2 then P.view = "list" end
    return
  end
  if P.view == "slots" then
    if z == 1 and n == 2 then P.view = "list"
    elseif z == 1 and n == 3 then
      local s = LM.slots[P.cell]
      if s and s.state == "R" then LM.free(P.cell) end
    end
    return
  end
  if z ~= 1 then return end
  if n == 2 then return "exit" end
  if n == 3 then
    P.msg = nil
    local row = rows()[P.pos]
    if row then do_row(row) end
  end
end

function P.enc(n, d)
  if P.hint then return end
  if P.view == "slots" then
    if n == 2 then P.cell = math.max(1, math.min(LM.SLOTS, P.cell + d))
    elseif n == 3 then P.cell = math.max(1, math.min(LM.SLOTS, P.cell + 16 * d)) end
    return
  end
  if P.view ~= "list" then return end
  if n == 2 then
    P.msg = nil
    P.pos = math.max(1, math.min(#rows(), P.pos + d))
    if P.pos < P.top then P.top = P.pos end
    if P.pos > P.top + VIEW_ROWS - 1 then P.top = P.pos - VIEW_ROWS + 1 end
  end
end

local function row_text(row)
  local m, r, u = LM.counts()
  if row.kind == "mapping" then return "MAPPING", LM.on and "ON" or "OFF" end
  if row.kind == "send" then return "SEND TOUCHES", u > 0 and ("(" .. u .. ")") or "" end
  if row.kind == "retouch" then return "RE-TOUCH ALL", "" end
  if row.kind == "slots" then return "SLOTS", m .. "/" .. r end
  if row.kind == "clearall" then return "CLEAR ALL", "" end
  if row.kind == "freeret" then return "FREE RETIRED", r > 0 and tostring(r) or "" end
  local n = LM.slot_of(row.e.id)
  return row.e.short, n and tostring(n) or "-"
end

local function draw_guide(text, y1, y2)
  screen.level(P.msg and 15 or 8)
  local lines = P.wrap(P.msg or text)
  if #lines == 1 then
    screen.move(0, y2); screen.text(lines[1])
  else
    screen.move(0, y1); screen.text(lines[1])
    screen.move(0, y2); screen.text(lines[2])
  end
end

local function draw_slots()
  screen.level(4); screen.move(0, 8); screen.text("LIVE MAP slots")
  for n = 1, LM.SLOTS do
    local c, r = (n - 1) % 16, (n - 1) // 16
    local x, y = 2 + c * 7, 13 + r * 5
    local s = LM.slots[n]
    local lvl = (n == P.cell) and 15 or (s and (s.state == "M" and 9 or 4) or 2)
    screen.level(lvl)
    if s and s.state == "M" then
      screen.rect(x, y, 5, 4); screen.fill()
    elseif s then
      screen.rect(x + 0.5, y + 0.5, 4, 3); screen.stroke()
    else
      screen.rect(x + 2, y + 1, 1, 1); screen.fill()
    end
  end
  draw_guide(P.guide(), 62, 62)
end

function P.redraw()
  screen.clear()
  screen.font_size(8)
  if P.hint then
    screen.level(15); screen.move(0, 9); screen.text("LIVE MAP is on")
    screen.level(10)
    screen.move(0, 21); screen.text("K3 on a param adds")
    screen.move(0, 31); screen.text("it to a slot.")
    screen.move(0, 41); screen.text("In Live: Configure on")
    screen.move(0, 51); screen.text("then SEND TOUCHES.")
    screen.level(5); screen.move(0, 62); screen.text("any key: ok")
    screen.update()
    return
  end
  if P.view == "confirm" then
    screen.level(15)
    screen.move(0, 9); screen.text("Clear all LIVE MAP")
    screen.move(0, 19); screen.text("slots?")
    screen.level(10)
    screen.move(0, 32); screen.text("Automation in Live")
    screen.move(0, 42); screen.text("is kept but drives")
    screen.move(0, 52); screen.text("nothing.")
    screen.level(15); screen.move(0, 62); screen.text("K3 = yes, K2 = cancel")
    screen.update()
    return
  end
  if P.view == "slots" then draw_slots(); screen.update(); return end
  screen.level(4); screen.move(0, 8); screen.text("LIVE MAP")
  local all = rows()
  for i = 0, VIEW_ROWS - 1 do
    local row = all[P.top + i]
    if row then
      local l, rt = row_text(row)
      local y = 18 + i * 9
      screen.level(P.top + i == P.pos and 15 or 6)
      screen.move(0, y); screen.text(fit(l, 14))
      screen.move(127, y); screen.text_right(rt)
    end
  end
  draw_guide(P.guide(), 54, 63)
  screen.update()
end

return P
