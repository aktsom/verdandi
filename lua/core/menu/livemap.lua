--- LIVE MAP page (PARAMS > LIVE >). Only reachable in the SINGLE plug-in's norns (core/menu/params.lua shows the row only when core/livemap says it is available).
-- Keys: E2 scroll, K3 act on the row, K1+K3 rename a mapped row, K2 back. The two guide lines at the bottom say what the selected row is and what the keys do (they do not repeat the row's name).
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
P.msg = nil         -- a message for the guide lines: a string, or {line1, line2}
P.cur = nil         -- where in the tree the list is: nil = the top, "sys" = norns' own params, a number = the index of a group of the script
P.title = ""        -- the name of that group
P.stack = {}        -- the places above it: {cur, title, pos, top}

local function fit(s, n)
  if #s <= n then return s end
  return s:sub(1, n)
end

-- a name that does not fit: the start and the END are kept ("more pres~sensitivity"), so that two names that begin alike can be told apart
local function keep_end(s, n)
  if #s <= n then return s end
  local tail = (n - 1) // 2
  local head = n - 1 - tail
  return s:sub(1, head) .. "~" .. s:sub(-tail)
end

-- the guide line for a name of more than GUIDE_MAX characters: the whole name, moving (one character every 0.25 s, a pause of one second at the start and at the end). t = seconds since the row was selected
function P.window(name, t)
  if #name <= GUIDE_MAX then return name end
  local over = #name - GUIDE_MAX
  local step = math.floor(((t or 0) - 1.0) / 0.25)
  if step < 0 then step = 0 end
  step = step % (over + 8)   -- (the end stays 4 steps = one second, then it starts again)
  if step > over then step = over end
  return name:sub(1 + step, GUIDE_MAX + step)
end

-- the clock of the page (seconds); the test sets its own
function P.now()
  local ok, t = pcall(function() return util.time() end)
  return ok and tonumber(t) or os.time()
end
P.sel_key, P.sel_t0 = nil, 0
local function since_selected()
  local key = tostring(P.cur) .. ":" .. tostring(P.pos) .. ":" .. tostring(P.view)
  if key ~= P.sel_key then P.sel_key, P.sel_t0 = key, P.now() end
  return P.now() - P.sel_t0
end

-- rows. The top has the actions, then SYSTEM > (norns' own params, available in every script), then the script's own params as in PARAMS > EDIT; a group opens with K3, K2 goes back
local function rows()
  local r = {}
  if P.cur == nil then
    r = {
      {kind = "mapping"},
      {kind = "send"},
      {kind = "retouch"},
      {kind = "slots"},
    }
    if LM.missing_counts().n > 0 then r[#r + 1] = {kind = "missing"} end
    r[#r + 1] = {kind = "clearall"}
    r[#r + 1] = {kind = "freeret"}
    r[#r + 1] = {kind = "sysgroup"}
    for _, e in ipairs(LM.children(nil)) do r[#r + 1] = {kind = e.kind, e = e} end
  elseif P.cur == "sys" then
    for _, e in ipairs(LM.eligible()) do r[#r + 1] = {kind = "param", e = e} end
  else
    for _, e in ipairs(LM.children(P.cur)) do r[#r + 1] = {kind = e.kind, e = e} end
  end
  return r
end
P.rows = rows

local WHY = {option = "option", file = "file", trigger = "trigger", text = "text", button = "button", group = "group", type = "this type", gone = "gone"}

-- the guide: what K3 does here. Two lines of at most 21 characters at font size 8 (the size of every other norns page; the screen is 128 pixels wide). Returns line 1 and, when it is a two-line guide, line 2
function P.guide()
  local m, r, u = LM.counts()
  if P.view == "confirm" then return "K3 = yes, K2 = cancel" end
  if P.view == "slots" then
    local s = LM.slots[P.cell]
    if not s then return "slot " .. P.cell .. ": free" end
    if s.state == "R" then return P.cell .. " retired. K3: free" end
    if LM.missing(P.cell) then
      return fit(P.cell .. ": " .. s.name, 21), fit("missing: " .. (s.scope ~= LM.cur_scope() and s.scope or "param gone") .. ". K3: remove", 21)
    end
    return "slot " .. P.cell .. ": " .. s.name
  end
  local row = rows()[P.pos]
  if not row then return "" end
  local k = row.kind
  if k == "mapping" then
    return LM.on and "K3: mapping off" or "K3: mapping on"
  elseif k == "send" then
    if LM.touch_wait then return "Touching ..." end
    if u == 0 then return (LM.status ~= "" and #LM.status <= 42) and LM.status or "Nothing is waiting" end
    return "Turn on Configure in Live, then K3"
  elseif k == "retouch" then
    return "K3: touch all mapped"
  elseif k == "slots" then
    return "K3: see all 128 slots"
  elseif k == "missing" then
    local c = LM.missing_counts()
    if c.script > 0 and c.param == 0 then return "script not loaded:", c.script .. " slots missing" end
    if c.param > 0 and c.script == 0 then return "script has no param:", c.param .. " slots missing" end
    return c.n .. " slots missing", "K3: see them"
  elseif k == "clearall" then
    return m + r == 0 and "No slots in use" or "K3: clear all (asks)"
  elseif k == "freeret" then
    return r == 0 and "No retired slots" or "K3: free " .. r .. " retired"
  elseif k == "sysgroup" then
    return "K3: norns' own params"
  end
  -- a group or a param. The row already shows the name, so the guide does not repeat it: line 1 says what the row is (where it stands), line 2 what the keys do. A name that the row had to cut is given in full on line 1
  -- (a name of more than 21 characters moves, see P.window), because nothing else shows it; line 2 is then the short form of the hint
  local e = row.e
  local name = e.name or e.short or e.id or ""
  local cut = (k == "grp" and 17) or (k == "np" and 20) or 14
  local long = #name > cut
  local first = function() return P.window(name, since_selected()) end
  if k == "grp" then
    return long and first() or "Group of params", "K3: open"
  elseif k == "np" then
    return long and first() or "Cannot be mapped", "Type: " .. (WHY[e.why] or "this type")
  end
  local n = LM.slot_of(e.id)
  if not LM.on then return long and first() or "Mapping is off", "Turn it on at the top" end
  if n then
    if long then return first(), "Slot " .. n .. ". K3: remove" end
    return "Slot " .. n .. ". K3: remove", "K1+K3: rename"
  end
  local f = LM.first_free()
  if long then return first(), f and ("K3: add to slot " .. f) or "All 128 slots used" end
  if not f then return "Not in a slot", "All 128 slots used" end
  return "Not in a slot", "K3: add to slot " .. f
end

-- splits a one-line guide into at most two lines of GUIDE_MAX characters (at a space)
function P.wrap(text)
  if #text <= GUIDE_MAX then return {text} end
  local cut = GUIDE_MAX + 1
  while cut > 1 and text:sub(cut, cut) ~= " " do cut = cut - 1 end
  if cut <= 1 then cut = GUIDE_MAX + 1 end
  return {text:sub(1, cut - 1), fit(text:sub(cut + 1), GUIDE_MAX)}
end

local function goto_group(cur, title)
  P.stack[#P.stack + 1] = {P.cur, P.title, P.pos, P.top}
  P.cur, P.title = cur, title or ""
  P.pos, P.top = 1, 1
end

local function go_back()
  local e = table.remove(P.stack)
  if not e then P.cur, P.title, P.pos, P.top = nil, "", 1, 1; return false end
  P.cur, P.title, P.pos, P.top = e[1], e[2], e[3], e[4]
  return true
end

function P.enter()
  P.view = "list"
  P.alt = false
  P.hint = false
  P.cur, P.title, P.stack = nil, "", {}
  P.pos = math.max(1, math.min(P.pos, #rows()))
  P.top = math.max(1, math.min(P.top, P.pos))
  P.msg = nil
  local c = LM.missing_counts()
  if c.script > 0 then P.msg = {"script not loaded:", c.script .. " slots missing"}
  elseif c.param > 0 then P.msg = {"script has no param:", c.param .. " slots missing"} end
end

local function first_missing()
  for n = 1, LM.SLOTS do if LM.missing(n) then return n end end
  return 1
end

local ADD_MSG = {off = "mapping is off", full = "no free slot", text = "map text is full", already = "already added"}

local function do_row(row)
  local k = row.kind
  if k == "mapping" then
    LM.set_on(not LM.on)
    if LM.on and not LM.hint then P.hint = true; LM.mark_hint() end
  elseif k == "send" then
    local _, _, u = LM.counts()
    if u > 0 then LM.send_touches(false) end
  elseif k == "retouch" then
    LM.send_touches(true)
  elseif k == "slots" then
    P.view = "slots"
  elseif k == "missing" then
    P.view = "slots"
    P.cell = first_missing()
  elseif k == "clearall" then
    local m, r = LM.counts()
    if m + r > 0 then P.view = "confirm" else P.msg = "Nothing to clear" end
  elseif k == "freeret" then
    local _, r = LM.counts()
    if r > 0 then LM.free_retired() else P.msg = "Nothing to free" end
  elseif k == "sysgroup" then
    goto_group("sys", "SYSTEM")
  elseif k == "grp" then
    goto_group(row.e.idx, row.e.name)
  elseif k == "np" then
    P.msg = {keep_end(row.e.name or "", 21), "Not offered: " .. (WHY[row.e.why] or "type")}
  elseif k == "param" or k == "sp" then
    local id = row.e.id
    local n = LM.slot_of(id)
    if P.alt and n then
      textentry.enter(function(txt) if txt and txt ~= "cancel" then LM.rename(n, txt) end; _menu.redraw() end, LM.slots[n].name, "SLOT " .. n .. " NAME (12)")
    elseif n then
      LM.remove(n)
    else
      local ns, why = LM.add(id)
      if not ns then P.msg = ADD_MSG[why] or "not added" end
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
      if s and s.state == "R" then LM.free(P.cell)
      elseif s and LM.missing(P.cell) then LM.remove(P.cell) end
    end
    return
  end
  if z ~= 1 then return end
  if n == 2 then
    P.msg = nil
    if P.cur ~= nil then go_back(); return end
    return "exit"
  end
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

-- what a row shows: its name on the left (cut so that the number on the right stays readable; the guide line shows the whole name of the row the cursor is on) and a number or mark on the right
-- the text of every param row of a list: the first 14 characters, or, where two rows would read the same, the start and the end of the name (so "more pressure sensitivity" and "more pressure curve" differ)
local function param_labels(all)
  local lab, count = {}, {}
  for i, row in ipairs(all) do
    if row.kind == "param" or row.kind == "sp" then
      local nm = row.e.short or row.e.name or row.e.id or ""
      lab[i] = fit(nm, 14)
      count[lab[i]] = (count[lab[i]] or 0) + 1
    end
  end
  for i, row in ipairs(all) do
    if lab[i] and count[lab[i]] > 1 then
      local nm = row.e.short or row.e.name or row.e.id or ""
      lab[i] = keep_end(nm, 14)
    end
  end
  return lab
end

P.labels = param_labels -- (the test)
local function row_text(row, label)
  local m, r, u = LM.counts()
  local k = row.kind
  if k == "mapping" then return "MAPPING", LM.on and "ON" or "OFF" end
  if k == "send" then return "SEND TOUCHES", u > 0 and ("(" .. u .. ")") or "" end
  if k == "retouch" then return "RE-TOUCH ALL", "" end
  if k == "slots" then return "SLOTS", m .. "/" .. r end
  if k == "missing" then return "MISSING", tostring(LM.missing_counts().n) end
  if k == "clearall" then return "CLEAR ALL", "" end
  if k == "freeret" then return "FREE RETIRED", r > 0 and tostring(r) or "" end
  if k == "sysgroup" then return "SYSTEM", ">" end
  if k == "grp" then return fit(row.e.name or "", 17), ">" end
  if k == "np" then return fit(row.e.name or "", 20), "" end
  local n = LM.slot_of(row.e.id)
  local nm = row.e.short or row.e.name or row.e.id or ""
  return label or fit(nm, 14), n and tostring(n) or "-"
end

local function draw_guide(l1, l2, y1, y2)
  screen.level(P.msg and 15 or 8)
  if P.msg then
    if type(P.msg) == "table" then l1, l2 = P.msg[1], P.msg[2] else l1, l2 = P.msg, nil end
  end
  if l2 then
    screen.move(0, y1); screen.text(fit(l1, GUIDE_MAX))
    screen.move(0, y2); screen.text(fit(l2, GUIDE_MAX))
    return
  end
  local lines = P.wrap(l1)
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
    local miss = LM.missing(n)
    local lvl = (n == P.cell) and 15 or (s and (s.state == "M" and (miss and 7 or 9) or 4) or 2)
    screen.level(lvl)
    if n == P.cell then screen.level(15); screen.rect(x - 1.5, y - 1, 8, 6); screen.stroke(); screen.level(lvl) end -- the marker of the selected slot: a box around it
    if s and s.state == "M" and not miss then
      screen.rect(x, y, 5, 4); screen.fill()
    elseif s and miss then -- (missing: an open box with a dot, so that it can be told from a retired slot)
      screen.rect(x + 0.5, y + 0.5, 4, 3); screen.stroke()
      screen.rect(x + 2, y + 1, 1, 1); screen.fill()
    elseif s then
      screen.rect(x + 0.5, y + 0.5, 4, 3); screen.stroke()
    else
      screen.rect(x + 2, y + 1, 1, 1); screen.fill()
    end
  end
  local l1, l2 = P.guide()
  draw_guide(l1, l2, 54, 63)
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
  screen.level(4); screen.move(0, 8)
  screen.text(P.cur == nil and "LIVE MAP" or fit(P.title, 21))
  local all = rows()
  local labels = param_labels(all)
  for i = 0, VIEW_ROWS - 1 do
    local row = all[P.top + i]
    if row then
      local l, rt = row_text(row, labels[P.top + i])
      local y = 18 + i * 9
      local sel = P.top + i == P.pos
      if sel then   -- the marker of the selected row: a filled bar at the left edge (all rows are indented the same, so the text does not jump)
        screen.level(15); screen.rect(0, y - 7, 2, 9); screen.fill()
      end
      screen.level(sel and 15 or (row.kind == "np" and 3 or 6))
      screen.move(5, y); screen.text(l)
      screen.move(127, y); screen.text_right(rt)
    end
  end
  local l1, l2 = P.guide()
  draw_guide(l1, l2, 54, 63)
  screen.update()
end

return P
