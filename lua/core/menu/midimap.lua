-- SYSTEM > MIDI MAP (computers only, see core/menu/system.lua): which MIDI controls turn E1-E3 and press K1-K3. docs/port/midi-map-plan.md 2.6. the mappings live in core/midimap_settings.lua
-- (file: midimap.conf in the norns home, presets in midimap-presets/), the layer that acts on messages and the learn flow are core/midimap.lua. every change is saved at once.
--   rows: DEVICE and CHANNEL (M32: for every mapping with no device or channel of its own), PRESET, LEARN, E1 E2 E3 K1 K2 K3, ON CLASH, SAVE AS, and DELETE only while one of his own presets is in use
--   E2 row, E3 change (PRESET: browse the presets, K3 applies), K3: LEARN starts a pick (click a control in the window, then move the controller), a control opens its view, SAVE AS asks for a name,
--   DELETE asks once. K2 goes back (out of a learn, a view or the question, else to SYSTEM). a view has LEARN, NUMBER, DEVICE, CHANNEL, MODE and SENS (encoders), TYPE and THRESHOLD (keys), CLEAR
-- while a learn is on the screen shows an inverted banner, the target row and the seconds left; the window rings the control (core/midimap.lua)

local S = require 'core/midimap_settings'
local mm = require 'core/midimap'
local V = require 'core/midimap_value'

local m = {pos = 1, top = 1, cpos = 1, ctop = 1, mode = "controls", dpos = 1, dtop = 1, apos = 1, atop = 1, act = nil, ctl = nil, msg = nil, confirm = nil, browse = nil}

local VISIBLE = 5
local CTLS = {"e1", "e2", "e3", "k1", "k2", "k3"}

local function is_enc(id) return id:sub(1, 1) == "e" end
local function is_arc(id) return id:match("^a%d$") ~= nil end -- A1 to A4 ("ak" is ARC KEY, M62)
local function is_knob(id) return id:match("^[ea]%d$") ~= nil end

--- P2j: SYSTEM > CONTROLS is a short list: the folder MIDI MAP and the settings of the arc and of a clash. The folder (mode "rows") holds everything a MIDI control can be mapped to.
function m.crows()
  return {"MIDI MAP", "ARC KEYS", "ARC KEYS ACCEL", "ARC DRAG", "ARC ENC TRAIL LENGTH", "ON CLASH"}
end

--- the rows of the MIDI MAP folder, in order. The row before the last changes its name: RESET PUSH 2 while the preset in use is PUSH 2, else DELETE PRESET
function m.rows()
  local r = {"PRESET", "DEVICE", "CHANNEL", "LEARN", "E1", "E2", "E3", "K1", "K2", "K3", "A1", "A2", "A3", "A4", "ARC KEY", "UI BUTTONS", "SAVE AS"}
  if S.push2_own_allowed then r[#r + 1] = "SAVE AS PUSH 2" end -- P2g (Windows and Linux): the mapping as it is now becomes the preset "push 2"
  r[#r + 1] = S.slug(S.state.preset or "") == "push-2" and "RESET PUSH 2" or "DELETE PRESET"
  r[#r + 1] = "MIDI MONITOR"
  return r
end

--- the rows of the view of the control in `m.ctl`
function m.drows()
  local id = m.ctl or "e1"
  local c = S.state.ctl[id]
  if is_enc(id) then return {"LEARN", "NUMBER", "DEVICE", "CHANNEL", "MODE", "SENS", "CLEAR"} end
  if is_arc(id) then return {"LEARN", "NUMBER", "DEVICE", "CHANNEL", "MODE", "GAIN", "ACCEL", "ONE TURN", "CLEAR"} end
  local r = {"LEARN", "TYPE", "NUMBER", "DEVICE", "CHANNEL"}
  if c.type == "cc" then r[#r + 1] = "THRESHOLD" end
  if id == "ak" then r[#r + 1] = "MODE" end -- M62: ARC KEY: HOLD or LATCH
  r[#r + 1] = "CLEAR"
  return r
end

--- the UI BUTTONS list (the old "actions"): the 14 buttons, in the owner's order. No ASSIGN ALL, no CLEAR ALL: each button has its own row (E3 left clears it)
m.ACTION_ORDER = {"mix", "tape", "home", "params", "grid", "arc", "pin", "mute", "detach", "input", "maiden", "manual", "fullscreen", "screenshot"}
function m.arows()
  local r = {}
  for _, id in ipairs(m.ACTION_ORDER) do
    if S.state.actions[id] ~= nil then r[#r + 1] = id:upper() end
  end
  for _, id in ipairs(S.ACTION_IDS) do -- (an action that is not in the list above would still be reachable)
    local up = id:upper()
    local have = false
    for _, x in ipairs(r) do if x == up then have = true end end
    if not have then r[#r + 1] = up end
  end
  return r
end

--- the rows of the view of the action in `m.act`
function m.adrows()
  local a = S.state.actions[m.act or "mix"]
  local r = {"LEARN", "KIND", "NUMBER", "DEVICE", "CHANNEL"}
  if a.type == "ccbutton" then r[#r + 1] = "THRESHOLD"
  elseif a.type == "step" then r[#r + 1] = "FORMAT"; r[#r + 1] = "DIRECTION" end
  r[#r + 1] = "CLEAR"
  return r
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

--- like fit, but a name that is too wide loses its START (".." and the last characters), so that the port number at its end can still be read
local function fit_end(s, w)
  if screen.text_extents(s) <= w then return s end
  local n = #s
  while n > 1 do
    n = n - 1
    if screen.text_extents(".." .. s:sub(#s - n + 1)) <= w then return ".." .. s:sub(#s - n + 1) end
  end
  return s:sub(-1)
end

local function dbg(s) print("MIDI MAP page: " .. s) end

-- ---------------------------------------------------------------- the devices
--- the choices of a control's DEVICE row: ANY, every device by name, the name of an interface with several ports (`mio` for `mio 1`, `mio 2`), and a remembered name that is not there
function m.device_choices(for_global)
  local names, seen = {}, {}
  for _, d in pairs(midi.devices or {}) do
    if d.name and not seen[d.name] then seen[d.name] = true; names[#names + 1] = d.name end
  end
  -- P2k (the plug-in): the MIDI ports of the system that the companion has not opened yet are in the list too ("CLOSED"): choosing one opens it (the ports a mapping names are the ones that are opened)
  local closed = {}
  if S.in_plugin() and _norns ~= nil and _norns.host_midi_ports ~= nil then
    local ok, text = pcall(_norns.host_midi_ports)
    if ok and type(text) == "string" then
      for line in text:gmatch("[^\n]+") do
        local have = false
        for _, n in ipairs(names) do if V.norm_name(n) == V.norm_name(line) then have = true end end
        if not have then closed[#closed + 1] = line end
      end
    end
  end
  local bases = {}
  for _, n in ipairs(names) do
    local base = n:match("^(.-) %d+$")
    if base and base ~= "" then bases[base] = (bases[base] or 0) + 1 end
  end
  local list = {}
  -- P2m (the plug-in): the DEVICE row is short, so the tag of a port is ONE mark before the name and the whole name stays readable: - closed (choosing it opens it), ? saved but missing, + all ports, = this port only.
  -- an open port has the plain name. (The standalone keeps the words after the name.)
  local pl = S.in_plugin()
  local function lab_plain(n, kind)
    local u = n:upper()
    if not pl then
      return kind == "closed" and u .. " (CLOSED)" or kind == "all" and u .. " (ALL PORTS)" or kind == "only" and u .. " (THIS PORT ONLY)" or kind == "absent" and u .. " (ABSENT)" or kind == "onlyabsent" and u .. " (THIS PORT ONLY, ABSENT)" or u
    end
    local mark = kind == "closed" and "-" or kind == "all" and "+" or kind == "only" and "=" or kind == "absent" and "?" or kind == "onlyabsent" and "?=" or ""
    return mark .. u
  end
  -- P2r (Windows): a device that is switched off (SYSTEM > DEVICES > MIDI) keeps its row and its text and says so: (OFF). Nothing of it is opened, so a mapping that names it hears nothing until it is on
  local function off_tag(n)
    -- P2v: the device "Verdandi host" has a switch for what scripts SEND to it; what the host sends in is not switched, so a mapping that reads it keeps working: no (OFF) here
    if type(n) == "string" and n:lower() == "verdandi host" then return "" end
    if _norns ~= nil and _norns.midi_port_off ~= nil and _norns.midi_port_off(n) then return " (OFF)" end
    return ""
  end
  local function lab(n, kind)
    return lab_plain(n, kind) .. off_tag(n)
  end
  for _, n in ipairs(names) do list[#list + 1] = {value = n, label = lab(n, "open")} end
  for _, n in ipairs(closed) do list[#list + 1] = {value = n, label = lab(n, "closed")} end
  for base, count in pairs(bases) do
    if count >= 2 and not seen[base] then list[#list + 1] = {value = base, label = lab(base, "all")} end
  end
  table.sort(list, function(a, b) return a.value:lower() < b.value:lower() end)
  table.insert(list, 1, {value = "ANY", label = "ANY"}) -- (P2l, the plug-in too: every port of the system and 'Verdandi host')
  -- M32: in the view of a control or an action the first choice is GLOBAL (stored as ANY: follow the top DEVICE row) and the second is ANY (stored as *: any device even when the top row names one)
  if not for_global then
    list[1] = {value = "ANY", label = "GLOBAL"}
    table.insert(list, 2, {value = "*", label = "ANY"})
  end
  local c
  if for_global then c = S.state.global
  else c = (m.mode == "aview" and m.act) and S.state.actions[m.act] or (m.ctl and S.state.ctl[m.ctl]) end
  if c and c.dev ~= "ANY" and c.dev ~= "*" and c.dev:sub(1, 1) == "=" then
    -- "=Name": the port LEARN stored when another listed device's name would also have matched: this port and no other
    local plain = c.dev:sub(2)
    local have = false
    for _, e in ipairs(list) do
      if V.norm_name(e.value) == V.norm_name(plain) then e.value, e.label, have = c.dev, lab(plain, "only"), true end
    end
    if not have then list[#list + 1] = {value = c.dev, label = lab(plain, "onlyabsent")} end
  elseif c and c.dev ~= "ANY" and c.dev ~= "*" then
    local have = false
    for _, e in ipairs(list) do if V.norm_name(e.value) == V.norm_name(c.dev) then have = true end end
    if not have then
      local present = false
      for _, n in ipairs(names) do if V.name_matches(c.dev, n) then present = true end end
      if present then list[#list + 1] = {value = c.dev, label = lab(c.dev, "all")}
      else list[#list + 1] = {value = c.dev, label = lab(c.dev, "absent")} end
    end
  end
  return list
end

local function device_index(list, c)
  for i, e in ipairs(list) do if e.value == c.dev then return i end end -- (an exact "=Name" port is in the list under that value)
  for i, e in ipairs(list) do if V.norm_name(e.value) == V.norm_name(c.dev) then return i end end
  return 1
end

-- M32: the channel choices of a control's or an action's view: GLOBAL (0: follow the top CHANNEL row), ANY (17: any channel even when the top row names one), then 1 to 16
local function ch_pos(ch) if ch == 0 then return 1 elseif ch == S.CH_ANY then return 2 else return ch + 2 end end
local function ch_at(i) if i <= 1 then return 0 elseif i == 2 then return S.CH_ANY else return i - 2 end end
local function ch_label(ch) if ch == 0 then return "GLOBAL" elseif ch == S.CH_ANY then return "ANY" else return tostring(ch) end end

-- M33: a choice on a DEVICE or CHANNEL row (the top rows, a control's view, an action's view) is only SHOWN while E3 scrolls: it waits, in square brackets, until K3 applies it (saved at once, as a change was before).
-- m.wait = {scope = "global" | "ctl" | "act", id = the control or action, field = "dev" | "ch", value = the choice}. nothing is applied or saved while it waits. it is dropped by K2, by moving to another row, leaving the view or the page
local function wait_target()
  if m.mode == "rows" then
    local row = m.rows()[m.pos]
    if row == "DEVICE" then return "global", nil, "dev" elseif row == "CHANNEL" then return "global", nil, "ch" end
  elseif m.mode == "detail" and m.ctl then
    local row = m.drows()[m.dpos]
    if row == "DEVICE" then return "ctl", m.ctl, "dev" elseif row == "CHANNEL" then return "ctl", m.ctl, "ch" end
  elseif m.mode == "aview" and m.act then
    local row = m.adrows()[m.dpos]
    if row == "DEVICE" then return "act", m.act, "dev" elseif row == "CHANNEL" then return "act", m.act, "ch" end
  end
  return nil
end

--- drop a waiting choice that does not belong to the row the selection is on now
local function sync_wait()
  if m.wait == nil then return end
  local scope, id, field = wait_target()
  if scope ~= m.wait.scope or id ~= m.wait.id or field ~= m.wait.field then m.wait = nil end
end

local function applied_value(scope, id, field)
  if scope == "global" then return S.state.global[field] end
  if scope == "ctl" then return S.state.ctl[id][field] end
  return S.state.actions[id][field]
end

--- the choices of a DEVICE or CHANNEL row: a list of {value, label}
local function wait_choices(scope, field)
  if field == "dev" then return m.device_choices(scope == "global") end
  local list = {}
  if scope == "global" then
    for v = 0, 16 do list[#list + 1] = {value = v, label = v == 0 and "ANY" or tostring(v)} end
  else
    for i = 1, 18 do local v = ch_at(i); list[#list + 1] = {value = v, label = ch_label(v)} end
  end
  return list
end

local function choice_index(list, field, value)
  if field == "dev" then return device_index(list, {dev = value}) end
  for i, e in ipairs(list) do if e.value == value then return i end end
  return 1
end

--- the label a row shows: the value in use, or the waiting choice in square brackets
local function choice_label(scope, id, field)
  local list = wait_choices(scope, field)
  local w = m.wait
  if w ~= nil and w.scope == scope and w.id == id and w.field == field then
    return "[" .. list[choice_index(list, field, w.value)].label .. "]"
  end
  return list[choice_index(list, field, applied_value(scope, id, field))].label
end

local function waiting_here()
  sync_wait()
  return m.wait ~= nil
end

--- E3 on a DEVICE or CHANNEL row: scroll the choices, apply nothing
local function wait_step(scope, id, field, delta)
  sync_wait()
  local list = wait_choices(scope, field)
  local cur = m.wait ~= nil and m.wait.value or applied_value(scope, id, field)
  local i = math.max(1, math.min(#list, choice_index(list, field, cur) + delta))
  if i == choice_index(list, field, applied_value(scope, id, field)) then m.wait = nil
  else m.wait = {scope = scope, id = id, field = field, value = list[i].value} end
end

--- K3 on a DEVICE or CHANNEL row: apply the waiting choice (nothing waiting: nothing happens)
local function wait_apply(scope, id, field)
  sync_wait()
  local w = m.wait
  if w == nil then return end
  m.wait = nil
  if scope == "global" then S.set_global(field, w.value)
  elseif scope == "ctl" then S.set(id, field, w.value); m.msg = mm.overlap_text(id)
  else S.set_action(id, field, w.value); m.msg = mm.overlap_text(id) end
end

-- ---------------------------------------------------------------- texts
local function clash_map()
  local out = {}
  for _, item in ipairs(mm.clashes()) do out[item.id] = item end
  return out
end

local overlap = {} -- id -> the other control that answers to the same message (set at every redraw)

local function ctl_text(id, clash)
  local c = S.state.ctl[id]
  if c.type == "none" or c.num == nil then return "-----" end
  local t
  if id == "ak" then t = (c.type == "note" and "NOTE " or "CC") .. c.num .. " " .. c.mode:upper() -- M62: ARC KEY: the message and HOLD or LATCH
  elseif c.type == "note" then t = "NOTE " .. c.num
  elseif is_knob(id) then t = "CC" .. c.num .. " " .. mm.MODE_NAMES[c.mode] .. (mm.guess[id] and "?" or "")
  else t = "CC" .. c.num .. " >" .. c.threshold end
  if (clash and clash[id]) or overlap[id] then t = t .. " !" end
  return t
end

local TYPE_NAMES = {none = "NONE", note = "NOTE", ccbutton = "CC BUTTON", step = "ENCODER STEP"}
local SHORT_MODE = {rel2c = "2S", relsm = "SIGN", relob = "OFS"}

local function action_text(id)
  local a = S.state.actions[id]
  if a.type == "none" or a.num == nil then return "-----" end
  local t
  if a.type == "note" then t = "NOTE " .. a.num
  elseif a.type == "ccbutton" then t = "CC" .. a.num .. " >" .. a.threshold
  else t = "CC" .. a.num .. " " .. a.dir:upper() .. " " .. SHORT_MODE[a.mode] end
  if overlap[id] then t = t .. " !" end
  return t
end

local function preset_text()
  local name = m.browse or S.state.preset
  local p = S.preset_by_name(name)
  local text = p and p.label or name
  if p and not p.builtin then text = "* " .. text end
  return text
end

local function row_text(row, clash)
  if row == "DEVICE" then return choice_label("global", nil, "dev")
  elseif row == "CHANNEL" then return choice_label("global", nil, "ch")
  elseif row == "PRESET" then return preset_text()
  elseif row == "LEARN" then return "CLICK A CONTROL"
  elseif row == "ON CLASH" then return S.state.on_clash == "both" and "BOTH" or "PARAMS MAP"
  elseif row == "MIDI MONITOR" then return ""
  elseif row == "MIDI MAP" then return ">"
  elseif row == "UI BUTTONS" then return S.count_actions() .. " OF " .. #S.ACTION_IDS
  elseif row == "ARC KEYS" then return S.state.arc_keys and "ON" or "OFF"
  elseif row == "ARC KEYS ACCEL" then return S.state.arc_keys_accel and "ON" or "OFF"
  elseif row == "ARC DRAG" then return S.state.arc_drag == "updown" and "UP/DOWN" or "CIRCLE"
  elseif row == "ARC ENC TRAIL LENGTH" then return S.state.arc_trail == 0 and "OFF" or tostring(S.state.arc_trail) -- M62: OFF or 1 to 64
  elseif row == "SAVE AS" then return "NAME..."
  elseif row == "SAVE AS PUSH 2" or row == "RESET PUSH 2" then return "K3"
  elseif row == "DELETE PRESET" then local p = S.preset_by_name(S.state.preset) return (p and not p.builtin) and ("* " .. p.name) or ""
  else return ctl_text(S.id_of_row(row), clash) end
end

local function detail_text(row)
  local id = m.ctl
  local c = S.state.ctl[id]
  if row == "LEARN" then return "K3"
  elseif row == "TYPE" then return c.type:upper()
  elseif row == "NUMBER" then
    if c.num == nil then return "-" end
    return (c.type == "note" and "NOTE " or "CC ") .. c.num
  elseif row == "DEVICE" then return choice_label("ctl", id, "dev")
  elseif row == "CHANNEL" then return choice_label("ctl", id, "ch")
  elseif row == "MODE" and id == "ak" then return c.mode:upper()
  elseif row == "MODE" then return mm.MODE_NAMES[c.mode] .. (mm.guess[id] and "?" or "")
  elseif row == "SENS" then return tostring(c.sens)
  elseif row == "GAIN" then return tostring(c.gain)
  elseif row == "ACCEL" then return c.accel:upper()
  elseif row == "ONE TURN" then return "K3"
  elseif row == "THRESHOLD" then return ">" .. c.threshold
  end
  return ""
end

local function adetail_text(row)
  local id = m.act
  local a = S.state.actions[id]
  if row == "LEARN" then return "K3"
  elseif row == "KIND" then return TYPE_NAMES[a.type]
  elseif row == "NUMBER" then
    if a.num == nil then return "-" end
    return (a.type == "note" and "NOTE " or "CC ") .. a.num
  elseif row == "DEVICE" then return choice_label("act", id, "dev")
  elseif row == "CHANNEL" then return choice_label("act", id, "ch")
  elseif row == "THRESHOLD" then return ">" .. a.threshold
  elseif row == "FORMAT" then return mm.MODE_NAMES[a.mode]
  elseif row == "DIRECTION" then return a.dir:upper()
  end
  return ""
end

-- ---------------------------------------------------------------- selection
local function clamp_rows()
  local n = #m.rows()
  m.pos = math.max(1, math.min(n, m.pos))
  if m.pos < m.top then m.top = m.pos end
  if m.pos > m.top + VISIBLE - 1 then m.top = m.pos - VISIBLE + 1 end
  m.top = math.max(1, math.min(m.top, math.max(1, n - VISIBLE + 1)))
end

local function clamp_controls()
  local n = #m.crows()
  m.cpos = math.max(1, math.min(n, m.cpos))
  if m.cpos < m.ctop then m.ctop = m.cpos end
  if m.cpos > m.ctop + VISIBLE - 1 then m.ctop = m.cpos - VISIBLE + 1 end
  m.ctop = math.max(1, math.min(m.ctop, math.max(1, n - VISIBLE + 1)))
end

local function clamp_actions()
  local n = #m.arows()
  m.apos = math.max(1, math.min(n, m.apos))
  if m.apos < m.atop then m.atop = m.apos end
  if m.apos > m.atop + VISIBLE - 1 then m.atop = m.apos - VISIBLE + 1 end
  m.atop = math.max(1, math.min(m.atop, math.max(1, n - VISIBLE + 1)))
end

local function clamp_detail()
  local n = #(m.mode == "aview" and m.adrows() or m.drows())
  m.dpos = math.max(1, math.min(n, m.dpos))
  if m.dpos < m.dtop then m.dtop = m.dpos end
  if m.dpos > m.dtop + VISIBLE - 1 then m.dtop = m.dpos - VISIBLE + 1 end
  m.dtop = math.max(1, math.min(m.dtop, math.max(1, n - VISIBLE + 1)))
end

local function reclaim()
  if norns.menu.status() and norns.menu.get_key() ~= m.key then
    norns.menu.set(m.enc, m.key, m.redraw, m.refresh)
  end
end

local function learning() return mm.learn.state ~= "idle" end

function m.changed()
  if _menu.page == "MIDIMAP" and norns.menu.status() then _menu.redraw() end
end

-- P2s (Windows): a MIDI port that is switched on or off in another program or instance (the shared file) changes the (OFF) mark of a choice of the DEVICE row. A timer of one second looks at the marks and draws the page
-- again when one changed, so that an open page is right without being touched. Only where the layer can say it (_norns.midi_port_off); a page of the Mac or Linux has no timer
local off_sig
local function off_signature()
  local parts = {}
  for _, c in ipairs(m.device_choices(false)) do parts[#parts + 1] = tostring(c.label) end
  return table.concat(parts, "|")
end
function m.off_poll_tick()
  if _norns == nil or _norns.midi_port_off == nil then return end
  local sig = off_signature()
  if sig ~= off_sig then
    off_sig = sig
    if _menu ~= nil and _menu.page == "MIDIMAP" and norns.menu.status() and _menu.redraw then _menu.redraw() end
  end
end
local function off_poll_start()
  if _norns == nil or _norns.midi_port_off == nil or _menu == nil or _menu.timer == nil then return end
  off_sig = off_signature()
  _menu.timer.time = 1
  _menu.timer.count = -1
  _menu.timer.event = m.off_poll_tick
  _menu.timer:start()
end

m.init = function()
  mm.load()
  pcall(off_poll_start)
  mm.on_change = m.changed
  m.mode, m.confirm, m.msg, m.browse, m.ctl, m.wait = "controls", nil, nil, nil, nil, nil
  m.cpos, m.ctop = 1, 1
  clamp_rows()
end

m.deinit = function()
  if _norns ~= nil and _norns.midi_port_off ~= nil and _menu ~= nil and _menu.timer ~= nil and _menu.timer.stop then _menu.timer:stop() end
  m.wait = nil
  mm.leave()
  mm.on_change = nil
end

-- ---------------------------------------------------------------- names and numbers (the text entry)
local function name_accept(text)
  if #text > S.MAX_NAME then return false, S.MAX_NAME .. " characters max" end
  if text:find("[^%w _%.%-]") then return false, "letters, digits, - _ . only" end
  return true
end

local function name_hint(text)
  local t = tostring(text or "")
  if t:match("^%s*$") then return "" end
  local v, why = S.validate_name(t)
  return v and "" or why
end

local function name_done(text)
  reclaim()
  if text ~= nil then
    local ok, why, existing = S.save_preset(text)
    if ok then
      m.msg = "saved: " .. S.state.preset
    elseif why == "exists" then
      m.mode = "confirm"
      m.confirm = {kind = "overwrite", name = existing, typed = text, text = "OVERWRITE " .. existing .. "?"}
    else
      m.msg = why
    end
  end
  clamp_rows()
  _menu.redraw()
end

local function number_done(text)
  reclaim()
  if text ~= nil then
    local n = tonumber(text)
    local c = S.state.ctl[m.ctl]
    if n == nil or n ~= math.floor(n) or n < 0 or n > 127 then
      m.msg = "0 TO 127"
    else
      -- a CC that another control answers to: ask first
      local type_ = c.type == "note" and "note" or "cc"
      local other = mm.find_overlap(m.ctl, type_, n, c.dev, c.ch)
      if other then
        m.mode = "confirm"
        m.confirm = {kind = "move", id = m.ctl, other = other, num = n, back = "detail",
          text = string.format("%s %d IS %s. MOVE IT?", type_ == "note" and "NOTE" or "CC", n, S.name(other))}
      elseif not S.set(m.ctl, "num", n) then
        m.msg = "0 TO 127"
      end
    end
  end
  _menu.redraw()
end

local function anumber_done(text)
  reclaim()
  if text ~= nil then
    local n = tonumber(text)
    local a = S.state.actions[m.act]
    if n == nil or n ~= math.floor(n) or n < 0 or n > 127 then
      m.msg = "0 TO 127"
    else
      local type_ = a.type == "note" and "note" or "cc"
      local other = mm.find_overlap(m.act, type_, n, a.dev, a.ch)
      if other then
        m.mode = "confirm"
        m.confirm = {kind = "amove", id = m.act, other = other, num = n, back = "aview",
          text = string.format("%s %d IS %s. MOVE IT?", type_ == "note" and "NOTE" or "CC", n, S.name(other))}
      elseif not S.set_action(m.act, "num", n) then
        m.msg = "0 TO 127"
      end
    end
  end
  _menu.redraw()
end

local function number_accept(text)
  if not text:find("^%d*$") then return false, "digits only" end
  if #text > 3 then return false, "0 to 127" end
  return true
end

local function number_hint(text)
  local n = tonumber(text)
  if n and n > 127 then return "0 to 127" end
  return ""
end

-- ---------------------------------------------------------------- keys and encoders
local TYPES = {"none", "cc", "note"}
local function step_in(list, value, d)
  local idx = 1
  for i, v in ipairs(list) do if v == value then idx = i end end
  return list[math.max(1, math.min(#list, idx + d))]
end

local function after_preset()
  local list = mm.clashes()
  if #list > 0 then m.msg = mm.clash_short(list[1]) end
  local t = mm.overlap_notice() -- a preset can put two things on one message
  if t then m.msg = t end
end

--- the settings rows of the CONTROLS list: K3 steps them (the same as E3)
local function key_setting(row)
  if row == "ON CLASH" then S.set_clash(S.state.on_clash == "params" and "both" or "params")
  elseif row == "ARC KEYS" then S.set_arc_keys(not S.state.arc_keys)
  elseif row == "ARC KEYS ACCEL" then S.set_arc_keys_accel(not S.state.arc_keys_accel)
  elseif row == "ARC DRAG" then S.set_arc_drag(S.state.arc_drag == "updown" and "circle" or "updown")
  elseif row == "ARC ENC TRAIL LENGTH" then S.set_arc_trail((S.state.arc_trail + 1) % (S.TRAIL_FREE + 1)) -- K3 steps up by one, 64 goes round to OFF
  end
end

local function key_controls(n)
  if n == 2 then
    _menu.set_page("SYSTEM")
    return
  end
  if n ~= 3 then return end
  local row = m.crows()[m.cpos]
  if row == "MIDI MAP" then
    m.mode = "rows"
    clamp_rows()
  else
    key_setting(row)
  end
end

local function key_rows(n)
  if n == 2 then
    m.mode = "controls" -- out of the folder, back to the CONTROLS list
    clamp_controls()
    return
  end
  if n ~= 3 then return end
  local row = m.rows()[m.pos]
  if row == "DEVICE" then wait_apply("global", nil, "dev")
  elseif row == "CHANNEL" then wait_apply("global", nil, "ch")
  elseif row == "PRESET" then
    local name = m.browse or S.state.preset
    if S.preset_by_name(name) and S.select_preset(name) then
      m.msg = "applied: " .. S.state.preset
      after_preset()
    end
    m.browse = nil
  elseif row == "LEARN" then
    mm.start_pick()
  elseif row == "UI BUTTONS" then
    m.mode = "actions"
    m.apos, m.atop = 1, 1
  elseif row == "MIDI MONITOR" then
    mm.watch_start()
    m.mode = "watch"
  elseif row == "SAVE AS PUSH 2" then
    -- P2g: the mapping lines (no devices) over the preset "push 2". One that is there is asked about first, as SAVE AS does
    local existing
    for _, o in ipairs(S.own or {}) do if S.slug(o.name) == "push-2" then existing = o end end
    if existing then
      m.mode = "confirm"
      m.confirm = {kind = "overwrite", name = existing.name, typed = "push 2", text = "OVERWRITE " .. existing.name .. "?"}
    else
      local ok, why = S.save_preset("push 2", false)
      m.msg = ok and ("saved: " .. S.state.preset) or why
    end
  elseif row == "SAVE AS" then
    require('textentry').enter(name_done, "", "NAME FOR THIS PRESET:", name_hint, {accept = name_accept})
  elseif row == "RESET PUSH 2" then
    -- P2j: the owner's saved "push 2" (if there is one) is removed and the shipped PUSH 2 is loaded at once: mappings, the UI buttons, devices and settings
    m.mode = "confirm"
    m.confirm = {kind = "reset_push2", text = "RESET PUSH 2 TO SHIPPED?"}
  elseif row == "DELETE PRESET" then
    local p = S.preset_by_name(S.state.preset)
    if p and not p.builtin then
      m.mode = "confirm"
      m.confirm = {kind = "delete", name = p.name, text = "DELETE " .. p.name .. "? PUSH 2 LOADS"}
    else
      m.msg = "ONLY YOUR OWN PRESETS"
    end
  else
    m.ctl = S.id_of_row(row)
    m.mode = "detail"
    m.dpos, m.dtop = 1, 1
  end
end

local function key_detail(n)
  if n == 2 then
    m.mode, m.ctl = "rows", nil
    clamp_rows()
    return
  end
  if n ~= 3 then return end
  local row = m.drows()[m.dpos]
  if row == "LEARN" then
    mm.start_listen(m.ctl)
  elseif row == "NUMBER" then
    local c = S.state.ctl[m.ctl]
    require('textentry').enter(number_done, c.num and tostring(c.num) or "", "NUMBER 0-127:", number_hint, {accept = number_accept})
  elseif row == "ONE TURN" then
    if mm.calib_start(m.ctl) then m.mode = "turn" end
  elseif row == "CLEAR" then
    mm.clear(m.ctl)
    m.msg = S.name(m.ctl) .. " CLEARED"
  elseif row == "DEVICE" then wait_apply("ctl", m.ctl, "dev")
  elseif row == "CHANNEL" then wait_apply("ctl", m.ctl, "ch")
  elseif row == "MODE" and m.ctl == "ak" then
    S.set("ak", "mode", S.state.ctl.ak.mode == "hold" and "latch" or "hold") -- M62: K3 switches HOLD and LATCH
  end
end

local function key_actions(n)
  if n == 2 then
    m.mode = "rows"
    clamp_rows()
    return
  end
  if n ~= 3 then return end
  local row = m.arows()[m.apos]
  mm.start_listen_action(row:lower()) -- K3 on a UI button learns its MIDI key (E3 right opens its view, E3 left clears it)
end

local function key_aview(n)
  if n == 2 then
    m.mode = "actions"
    clamp_actions()
    return
  end
  if n ~= 3 then return end
  local row = m.adrows()[m.dpos]
  local a = S.state.actions[m.act]
  if row == "LEARN" then
    mm.start_listen(m.act)
  elseif row == "NUMBER" then
    require('textentry').enter(anumber_done, a.num and tostring(a.num) or "", "NUMBER 0-127:", number_hint, {accept = number_accept})
  elseif row == "CLEAR" then
    mm.clear(m.act)
    m.msg = m.act:upper() .. " CLEARED"
  elseif row == "DEVICE" then wait_apply("act", m.act, "dev")
  elseif row == "CHANNEL" then wait_apply("act", m.act, "ch")
  end
end

local function key_raw(n, z)
  if z ~= 1 then return end
  if learning() then
    if mm.learn.state == "ask" then
      if n == 3 then mm.answer(true) elseif n == 2 then mm.answer(false) end
    elseif n == 2 then mm.cancel()
    elseif n == 3 and mm.learn.state == "listen" and mm.walk_index() then mm.walk_skip()
    elseif n == 3 and mm.learn.state == "confirm" then mm.finish_confirm() end
    return
  end
  m.msg = nil
  mm.learn.msg, mm.learn.warn, mm.learn.warn_short = nil, nil, nil
  -- M33: K2 on a DEVICE or CHANNEL row with a choice waiting only drops the choice (the row shows the value in use again); the next K2 goes back
  if n == 2 and (m.mode == "rows" or m.mode == "detail" or m.mode == "aview") and waiting_here() then m.wait = nil return end
  if m.mode == "watch" then
    if n == 2 then mm.watch_stop(); m.mode = "rows"; clamp_rows() end -- (MIDI MONITOR)
    return
  end
  if m.mode == "turn" then
    if n == 2 then
      mm.calib_cancel()
      m.mode = "detail"
    elseif n == 3 then
      local g = mm.calib_finish()
      m.msg = g and ("GAIN " .. g) or "NOTHING COUNTED"
      m.mode = "detail"
    end
    return
  end
  if m.mode == "confirm" then
    if n == 3 then
      local c = m.confirm
      if c.kind == "overwrite" then
        local ok, why = S.save_preset(c.typed, true)
        m.msg = ok and ("saved: " .. S.state.preset) or why
      elseif c.kind == "delete" then
        local ok, why = S.delete_preset(c.name)
        if ok then
          S.select_preset("PUSH 2") -- P2j: the preset is gone and PUSH 2 loads at once (mappings, UI buttons, devices, settings)
          after_preset()
          m.msg = "deleted: " .. c.name
        else m.msg = why end
      elseif c.kind == "reset_push2" then
        for _, o in ipairs(S.own or {}) do
          if S.slug(o.name) == "push-2" then S.delete_preset(o.name) end
        end
        S.select_preset("PUSH 2")
        after_preset()
        m.msg = "PUSH 2 IS THE SHIPPED ONE"
      elseif c.kind == "move" then
        mm.clear(c.other)
        S.set(c.id, "num", c.num)
        m.msg = S.name(c.id) .. " = CC " .. c.num
      elseif c.kind == "amove" then
        mm.clear(c.other)
        S.set_action(c.id, "num", c.num)
        m.msg = S.name(c.id) .. " = " .. c.num
      elseif c.kind == "clear_actions" then
        S.clear_all_actions()
        m.msg = "ACTIONS CLEARED"
      end
    end
    m.mode, m.confirm = (m.confirm and m.confirm.back) or "rows", nil
    clamp_rows()
    return
  end
  if m.mode == "controls" then key_controls(n) clamp_controls() return end
  if m.mode == "detail" then key_detail(n) clamp_detail() return end
  if m.mode == "actions" then key_actions(n) clamp_actions() return end
  if m.mode == "aview" then key_aview(n) clamp_detail() return end
  key_rows(n)
  clamp_rows()
end

local enc_detail_raw
local function enc_detail(n, delta)
  enc_detail_raw(n, delta)
  if n == 3 and delta ~= 0 and m.msg == nil and m.ctl then
    local t = mm.overlap_text(m.ctl)
    if t then m.msg = t end
  end
end

enc_detail_raw = function(n, delta)
  local id = m.ctl
  local c = S.state.ctl[id]
  if n == 2 then
    m.dpos = m.dpos + delta
    clamp_detail()
    return
  end
  if n ~= 3 or delta == 0 then return end
  local row = m.drows()[m.dpos]
  if row == "NUMBER" then
    S.set(id, "num", math.max(0, math.min(127, (c.num or -1) + delta)))
  elseif row == "TYPE" then
    local t = step_in(is_enc(id) and {"none", "cc"} or TYPES, c.type, delta)
    if t ~= c.type then S.set(id, "type", t) end
  elseif row == "DEVICE" then wait_step("ctl", id, "dev", delta)
  elseif row == "CHANNEL" then wait_step("ctl", id, "ch", delta)
  elseif row == "MODE" and id == "ak" then
    local mode = step_in(S.MODES_AK, c.mode, delta)
    if mode ~= c.mode then S.set(id, "mode", mode) end
  elseif row == "MODE" then
    local mode = step_in(S.MODES, c.mode, delta)
    if mode ~= c.mode then S.set(id, "mode", mode); mm.guess[id] = nil end
  elseif row == "SENS" then
    S.set(id, "sens", math.max(1, math.min(9, c.sens + delta)))
  elseif row == "GAIN" then
    S.set(id, "gain", math.max(1, math.min(64, c.gain + delta)))
  elseif row == "ACCEL" then
    local a = step_in(S.ACCELS, c.accel, delta)
    if a ~= c.accel then S.set(id, "accel", a) end
  elseif row == "THRESHOLD" then
    S.set(id, "threshold", math.max(0, math.min(126, c.threshold + delta)))
  end
end

local enc_aview_raw
local function enc_aview(n, delta)
  enc_aview_raw(n, delta)
  -- a change that makes two actions or controls answer to one message says so at once (the E3 steps cannot ask a question)
  if n == 3 and delta ~= 0 and m.msg == nil and m.act then
    local t = mm.overlap_text(m.act)
    if t then m.msg = t end
  end
end

enc_aview_raw = function(n, delta)
  local id = m.act
  local a = S.state.actions[id]
  if n == 2 then
    m.dpos = m.dpos + delta
    clamp_detail()
    return
  end
  if n ~= 3 or delta == 0 then return end
  local row = m.adrows()[m.dpos]
  if row == "KIND" then
    local t = step_in(S.ACTION_KINDS, a.type, delta)
    if t == a.type then return end
    if t == "none" then S.clear_action(id)
    elseif a.num == nil then m.msg = "SET THE NUMBER FIRST"
    else S.set_action(id, "type", t) end
  elseif row == "NUMBER" then
    S.set_action(id, "num", math.max(0, math.min(127, (a.num or -1) + delta)))
  elseif row == "DEVICE" then wait_step("act", id, "dev", delta)
  elseif row == "CHANNEL" then wait_step("act", id, "ch", delta)
  elseif row == "THRESHOLD" then
    S.set_action(id, "threshold", math.max(0, math.min(126, a.threshold + delta)))
  elseif row == "FORMAT" then
    local mode = step_in(S.REL_MODES, a.mode, delta)
    if mode ~= a.mode then S.set_action(id, "mode", mode) end
  elseif row == "DIRECTION" then
    local d = step_in({"up", "down"}, a.dir, delta)
    if d ~= a.dir then S.set_action(id, "dir", d) end
  end
end

local function enc_raw(n, delta)
  if learning() then return end
  if n == 2 then m.wait = nil end -- M33: moving to another row drops a waiting choice
  m.msg = nil
  mm.learn.msg, mm.learn.warn, mm.learn.warn_short = nil, nil, nil
  if m.mode == "confirm" or m.mode == "watch" or m.mode == "turn" then return end
  if m.mode == "detail" then enc_detail(n, delta) return end
  if m.mode == "aview" then enc_aview(n, delta) return end
  if m.mode == "controls" then
    if n == 2 then
      m.cpos = m.cpos + delta
      clamp_controls()
    elseif n == 3 and delta ~= 0 then
      local row = m.crows()[m.cpos]
      if row == "ON CLASH" then S.set_clash(delta > 0 and "both" or "params")
      elseif row == "ARC KEYS" then S.set_arc_keys(delta > 0)
      elseif row == "ARC KEYS ACCEL" then S.set_arc_keys_accel(delta > 0)
      elseif row == "ARC DRAG" then S.set_arc_drag(delta > 0 and "updown" or "circle")
      elseif row == "ARC ENC TRAIL LENGTH" then
        S.set_arc_trail(math.max(0, math.min(S.TRAIL_FREE, S.state.arc_trail + (delta > 0 and 1 or -1)))) -- one number for each click, as the other number rows
      end
    end
    return
  end
  if m.mode == "actions" then
    if n == 2 then
      m.apos = m.apos + delta
      clamp_actions()
    elseif n == 3 and delta ~= 0 then
      local row = m.arows()[m.apos]
      local id = S.id_of_row(row)
      if delta > 0 then
        m.act, m.mode = id, "aview"
        m.dpos, m.dtop = 1, 1
      elseif S.state.actions[id].type ~= "none" then
        mm.clear(id)
        m.msg = row .. " CLEARED"
      end
    end
    return
  end
  if n == 2 then
    m.pos = m.pos + delta
    clamp_rows()
  elseif n == 3 and delta ~= 0 then
    local row = m.rows()[m.pos]
    if row == "DEVICE" then wait_step("global", nil, "dev", delta)
    elseif row == "CHANNEL" then wait_step("global", nil, "ch", delta)
    elseif row == "PRESET" then
      local list = S.preset_list()
      local idx = 0
      for i, p in ipairs(list) do if p.name == (m.browse or S.state.preset) then idx = i end end
      idx = math.max(1, math.min(#list, idx + delta))
      m.browse = list[idx].name
    end
  end
end

-- ---------------------------------------------------------------- drawing
local function scrollbar(first, total)
  if total <= VISIBLE then return end
  local h = math.max(4, math.floor(36 * VISIBLE / total))
  local y = 12 + math.floor((36 - h) * (first - 1) / math.max(1, total - VISIBLE))
  screen.level(6)
  screen.rect(126, y, 2, h)
  screen.fill()
end

local function banner()
  local L = mm.learn
  if L.state == "idle" then return end
  screen.level(15)
  screen.rect(70, 1, 58, 9)
  screen.fill()
  screen.level(0)
  screen.move(99, 8)
  local text
  if L.state == "pick" then text = "CLICK ONE"
  elseif mm.walk_index() then text = "ASSIGN " .. mm.walk_index() .. "/" .. #S.ACTION_IDS
  else text = "LEARN " .. S.name(L.target) end
  screen.text_center(text)
end

-- P2j: the help line. One line at the foot of the screen under a thin line, at most 24 characters, upper case, plain words; it follows the row under the cursor. docs: plugin/docs/design-next.md section J
m.HELP = {
  ["MIDI MAP"] = "ASSIGN MIDI TO CONTROLS",
  ["ARC KEYS"] = "COMPUTER KEYS ACT AS ARC",
  ["ARC KEYS ACCEL"] = "KEYS SPEED UP WHEN HELD",
  ["ARC DRAG"] = "MOUSE DRAG DIRECTION",
  ["ARC ENC TRAIL LENGTH"] = "FLICK KEEPS ARC TURNING",
  ["ON CLASH"] = "IF A CC IS MAPPED TWICE",
  ["PRESET"] = "PICK A SAVED MAPPING",
  ["DEVICE"] = "WHICH MIDI DEVICE TO USE",
  ["CHANNEL"] = "MIDI CHANNEL TO USE",
  ["LEARN"] = "CLICK CONTROL, MOVE MIDI",
  ["E1"] = "MIDI KNOB FOR ENCODER 1",
  ["E2"] = "MIDI KNOB FOR ENCODER 2",
  ["E3"] = "MIDI KNOB FOR ENCODER 3",
  ["K1"] = "MIDI KEY FOR KEY 1",
  ["K2"] = "MIDI KEY FOR KEY 2",
  ["K3"] = "MIDI KEY FOR KEY 3",
  ["A1"] = "MIDI KNOB FOR ARC RING 1",
  ["A2"] = "MIDI KNOB FOR ARC RING 2",
  ["A3"] = "MIDI KNOB FOR ARC RING 3",
  ["A4"] = "MIDI KNOB FOR ARC RING 4",
  ["ARC KEY"] = "MIDI KEY FOR ARC BUTTON",
  ["UI BUTTONS"] = "MIDI KEYS FOR UI BUTTONS",
  ["SAVE AS"] = "SAVE SETUP UNDER A NAME",
  ["SAVE AS PUSH 2"] = "SAVE SETUP AS PUSH 2",
  ["RESET PUSH 2"] = "BACK TO SHIPPED MAPPING",
  ["DELETE PRESET"] = "REMOVE IT, LOAD PUSH 2",
  ["MIDI MONITOR"] = "SHOWS LAST MIDI PRESS",
}
-- the pages of one control (E, K, A, ARC KEY) and of one UI button
m.HELP_DETAIL = {
  ["LEARN"] = "PRESS K3, THEN MOVE MIDI", ["NUMBER"] = "TYPE THE CC NUMBER", ["TYPE"] = "NOTE OR CC BUTTON", ["DEVICE"] = "DEVICE FOR THIS CONTROL",
  ["CHANNEL"] = "CHANNEL FOR THIS CONTROL", ["MODE"] = "HOW THE KNOB COUNTS", ["SENS"] = "HIGHER = FASTER TURNS", ["GAIN"] = "HIGHER = FASTER RING",
  ["ACCEL"] = "FAST TURNS GO FURTHER", ["ONE TURN"] = "TURN KNOB ONCE ROUND", ["THRESHOLD"] = "PRESS ABOVE THIS VALUE", ["CLEAR"] = "REMOVE THIS MAPPING",
}
m.HELP_KEYMODE = "HOLD OR LATCH THE KEY" -- the MODE row of ARC KEY
m.HELP_ADETAIL = {
  ["LEARN"] = "PRESS K3, THEN PRESS PAD", ["KIND"] = "NOTE, CC OR ENCODER STEP", ["NUMBER"] = "TYPE THE NUMBER", ["DEVICE"] = "DEVICE FOR THIS BUTTON",
  ["CHANNEL"] = "CHANNEL FOR THIS BUTTON", ["THRESHOLD"] = "PRESS ABOVE THIS VALUE", ["FORMAT"] = "HOW THE KNOB COUNTS", ["DIRECTION"] = "WHICH TURN PRESSES IT", ["CLEAR"] = "REMOVE THIS MAPPING",
}
--- the help for a UI button row: "MIDI KEY FOR <NAME> BUTTON", without BUTTON where the line would be too long
function m.help_button(name)
  local a = "MIDI KEY FOR " .. name .. " BUTTON"
  if #a <= 24 then return a end
  return "MIDI KEY FOR " .. name
end

m.HELP_PLUGIN_DEVICE = "-CLOSED ?MISSING +ALL" -- (P2m: the marks of the plug-in's DEVICE row, 24 characters at most)

local function hint(default)
  local L = mm.learn
  local text, level = default, 2
  screen.level(3) -- the thin line above the help line
  screen.rect(0, 57, 128, 1)
  screen.fill()
  if L.state ~= "idle" then
    text, level = L.msg or (mm.walk_index() and "K3 SKIP  ESC STOP" or "ESC/CLICK SCREEN: CANCEL"), 15
    local left = mm.seconds_left()
    if left > 0 then
      screen.level(3)
      screen.move(126, 64)
      screen.text_right(tostring(left))
    end
  elseif m.msg then text, level = m.msg, 15
  elseif L.warn_short then text, level = L.warn_short, 15
  elseif L.msg then text, level = L.msg, 15 end
  screen.level(level)
  screen.move(0, 64)
  -- cut to the screen (a message with a long preset name), and clear of the countdown at the right
  screen.text(fit(text, (L.state ~= "idle" and mm.seconds_left() > 0) and 110 or 126))
end

local function draw_row(i, y, label, value, selected, target)
  if target then
    screen.level(15)
    screen.rect(0, y - 7, 128, 9)
    screen.fill()
    screen.level(0)
  else
    screen.level(selected and 15 or 4)
  end
  screen.move(2, y)
  screen.text(label)
  screen.move(124, y)
  screen.text_right(fit(value, 124 - screen.text_extents(label) - 8))
end

-- WATCH (docs/port/arc-plan.md 2): the last message's source, its last six values, and what they look like
local function redraw_watch()
  local w = mm.watch_view()
  screen.level(15)
  screen.move(0, 8)
  screen.text("MIDI MONITOR")
  screen.level(4)
  screen.move(126, 8)
  screen.text_right("MIDI MAP")
  if w.cc ~= nil or w.note ~= nil then
    -- M32: the device name has the line to itself and is shown in full (the same text as the DEVICE rows); a name wider than the screen keeps its end, with the port number
    screen.level(15)
    screen.move(2, 22)
    screen.text(fit_end(w.dev:upper(), 124))
    screen.level(6)
    screen.move(2, 31)
    screen.text("LAST SIX")
    screen.level(15)
    screen.move(126, 31)
    screen.text_right("CH " .. w.ch .. (w.note ~= nil and ("  NOTE " .. w.note) or ("  CC " .. w.cc)))
    for i, v in ipairs(w.values) do
      screen.move(2 + (i - 1) * 21, 42)
      screen.text(tostring(v))
    end
  end
  screen.level(15)
  screen.rect(0, 46, 128, 9)
  screen.fill()
  screen.level(0)
  screen.move(2, 53)
  screen.text(fit(w.verdict, 124))
  screen.level(6)
  screen.move(2, 61)
  screen.text(fit(w.hint, 124))
  screen.level(3)
  screen.move(126, 64)
  screen.text_right("K2 BACK")
end

-- ONE TURN: count the units of one turn of the knob (core/midimap.lua calib_*)
local function redraw_turn()
  screen.level(15)
  screen.move(0, 8)
  screen.text("ONE TURN " .. S.name(mm.calib_target() or ""))
  screen.level(6)
  screen.move(2, 24)
  screen.text("TURN THE KNOB ONCE ROUND")
  screen.move(2, 33)
  screen.text("THEN PRESS K3")
  screen.level(15)
  screen.move(2, 52)
  screen.text("UNITS")
  screen.move(124, 52)
  screen.text_right(tostring(mm.calib_units() or 0))
  screen.level(3)
  screen.move(0, 64)
  screen.text("K3 DONE  K2 CANCEL")
end

-- the question when a learned CC is used by another control
local function redraw_ask()
  local a = mm.learn.ask
  screen.level(15)
  screen.move(0, 8)
  screen.text("MIDI MAP")
  banner()
  screen.level(15)
  screen.move(2, 30)
  screen.text(string.format("%s %d IS %s", a.type == "note" and "NOTE" or "CC", a.num, S.name(a.other)))
  screen.move(2, 40)
  screen.text("MOVE IT TO " .. S.name(a.id) .. "?")
  screen.level(6)
  screen.move(0, 64)
  screen.text("K3 YES")
  screen.move(100, 64)
  screen.text_right("K2 NO")
  local left = mm.seconds_left()
  if left > 0 then
    screen.level(3)
    screen.move(126, 64)
    screen.text_right(tostring(left))
  end
end

local function redraw_raw()
  sync_wait() -- a choice that waits belongs to the row the selection is on, else it is dropped
  screen.clear()
  screen.aa(0)
  screen.font_face(1)
  screen.font_size(8)
  overlap = mm.overlaps()
  if mm.learn.state == "ask" and mm.learn.ask then
    redraw_ask()
    screen.update()
    return
  end
  if m.mode == "watch" then
    redraw_watch()
    screen.update()
    return
  end
  if m.mode == "turn" then
    redraw_turn()
    screen.update()
    return
  end
  if m.mode == "confirm" then
    screen.level(15)
    screen.move(0, 26)
    screen.text(fit(m.confirm.text, 125))
    screen.level(4)
    screen.move(0, 62)
    screen.text("K3 yes  K2 no")
    screen.update()
    return
  end
  local L = mm.learn
  screen.level(15)
  screen.move(0, 8)
  if m.mode == "actions" then
    clamp_actions()
    screen.text("UI BUTTONS")
    banner()
    local rows = m.arows()
    local on_action = rows[m.apos] ~= nil and S.state.actions[rows[m.apos]:lower()] ~= nil
    if L.state == "idle" and on_action then
      -- M33: E3 right opens the action's own page (DEVICE, CHANNEL ...): said at the right of the title, for a set action as well as an empty one
      screen.level(3)
      screen.move(126, 8)
      screen.text_right("E3 > MORE")
      screen.level(15)
    end
    for i = 1, VISIBLE do
      local row = rows[m.atop + i - 1]
      if row then
        local target = L.state ~= "idle" and L.target ~= nil and row == S.name(L.target)
        local value
        if target then value = L.state == "ask" and "" or "PRESS A BUTTON"
        else value = action_text(row:lower()) end
        draw_row(i, 10 + 9 * i, row, value, m.atop + i - 1 == m.apos, target)
      end
    end
    scrollbar(m.atop, #rows)
    local sel = rows[m.apos] and rows[m.apos]:lower()
    local a = sel and S.state.actions[sel]
    if sel and overlap[sel] and L.state == "idle" then hint(string.format("ALSO %s", S.name(overlap[sel])))
    elseif a and a.type ~= "none" and a.num ~= nil and L.state == "idle" then
      -- the line under the list: which action has which message (a pad that opened the wrong thing: the name next to the message)
      hint(string.format("%s = %s%s", S.name(sel), (a.type == "note" and "NOTE " or "CC ") .. a.num, a.ch ~= 0 and (" CH " .. a.ch) or ""))
    else hint(sel and m.help_button(sel:upper()) or "") end
  elseif m.mode == "aview" then
    clamp_detail()
    screen.text(m.act:upper() .. " ACTION")
    banner()
    local rows = m.adrows()
    for i = 1, VISIBLE do
      local row = rows[m.dtop + i - 1]
      if row then
        local target = L.state ~= "idle" and row == "LEARN" and L.target == m.act
        local value = target and "PRESS A BUTTON" or adetail_text(row)
        draw_row(i, 10 + 9 * i, row, value, m.dtop + i - 1 == m.dpos, target)
      end
    end
    scrollbar(m.dtop, #rows)
    hint(m.wait ~= nil and "K3 APPLY  K2 DROP" or (m.HELP_ADETAIL[rows[m.dpos]] or ""))
  elseif m.mode == "detail" then
    clamp_detail()
    screen.text(S.name(m.ctl) .. " MIDI")
    banner()
    local rows = m.drows()
    for i = 1, VISIBLE do
      local row = rows[m.dtop + i - 1]
      if row then
        local target = L.state ~= "idle" and row == "LEARN" and L.target == m.ctl
        local value = target and (L.state == "confirm" and "TURN IT" or (is_knob(m.ctl) and "MOVE A KNOB" or "PRESS A BUTTON")) or detail_text(row)
        draw_row(i, 10 + 9 * i, row, value, m.dtop + i - 1 == m.dpos, target)
      end
    end
    scrollbar(m.dtop, #rows)
    local drow = rows[m.dpos]
    hint(m.wait ~= nil and "K3 APPLY  K2 DROP" or ((drow == "MODE" and m.ctl == "ak") and m.HELP_KEYMODE or m.HELP_DETAIL[drow] or ""))
  elseif m.mode == "controls" then
    clamp_controls()
    screen.text("CONTROLS")
    local rows = m.crows()
    for i = 1, VISIBLE do
      local row = rows[m.ctop + i - 1]
      if row then draw_row(i, 10 + 9 * i, row, row_text(row), m.ctop + i - 1 == m.cpos, false) end
    end
    scrollbar(m.ctop, #rows)
    hint(m.HELP[rows[m.cpos]] or "")
  else
    clamp_rows()
    screen.text("MIDI MAP")
    banner()
    local rows = m.rows()
    local clash = clash_map()
    for i = 1, VISIBLE do
      local row = rows[m.top + i - 1]
      if row then
        local target = L.state ~= "idle" and L.target ~= nil and row == S.name(L.target)
        local value
        if target then value = L.state == "confirm" and ctl_text(L.target, clash) or (is_knob(L.target) and "MOVE A KNOB" or "PRESS A BUTTON")
        else value = row_text(row, clash) end
        draw_row(i, 10 + 9 * i, row, value, m.top + i - 1 == m.pos, target and L.state ~= "confirm")
      end
    end
    scrollbar(m.top, #rows)
    local p = S.preset_by_name(m.browse or S.state.preset)
    local sel = rows[m.pos] and S.id_of_row(rows[m.pos])
    if S.port_note() and rows[m.pos] == "DEVICE" then hint(S.port_note()) -- P2m: a saved port is not there (the plug-in only)
    elseif S.in_plugin() and rows[m.pos] == "DEVICE" then hint(m.HELP_PLUGIN_DEVICE)
    elseif rows[m.pos] == "PRESET" and p and p.unverified then hint("UNVERIFIED: USE LEARN")
    elseif sel and overlap[sel] then hint(string.format("CC%d ALSO %s", S.state.ctl[sel].num, S.name(overlap[sel])))
    else hint(m.wait ~= nil and "K3 APPLY  K2 DROP" or (m.HELP[rows[m.pos]] or "")) end
  end
  screen.update()
end

-- the handlers the menu calls. every key press and every encoder turn ends with a redraw (a state change that is not drawn looks like a page that does not react), and an error in a handler
-- is logged and leaves the page in a whole state (rows mode, its own handlers)
local function recover(what, err)
  dbg(what .. " raised an error: " .. tostring(err))
  m.mode, m.confirm, m.wait = "controls", nil, nil
  m.msg = "ERROR, SEE THE LOG"
  pcall(clamp_rows)
  reclaim()
end

m.key = function(n, z)
  local ok, err = pcall(key_raw, n, z)
  if not ok then recover("key " .. tostring(n) .. " " .. tostring(z), err) end
  if (z == 1 or not ok) and norns.menu.status() then _menu.redraw() end
end

m.enc = function(n, delta)
  local ok, err = pcall(enc_raw, n, delta)
  if not ok then recover("enc " .. tostring(n) .. " " .. tostring(delta), err) end
  if norns.menu.status() then _menu.redraw() end
end

m.redraw = function()
  local ok, err = pcall(redraw_raw)
  if not ok then
    dbg("redraw raised an error: " .. tostring(err))
    m.mode, m.confirm = "rows", nil
  end
end

return m
