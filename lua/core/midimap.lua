-- MIDI MAP on a computer (Linux desktop): turns MIDI messages into the keys K1-K3 and encoders E1-E3 of the norns screen, and learns the mappings. docs/port/midi-map-plan.md 2.
-- a TAP: lua/core/midi.lua calls `norns.midimap.event(device, data)` after the script's handlers and the params MAP have had the message; this layer removes nothing, so scripts always
-- receive every message, mapped or not. the params MAP wins a CC that both want (settings: on_clash). the keys and encoders go out the way the computer keyboard's do
-- (lua/core/keyboard.lua): _norns.show_control, then _norns.key / _norns.enc, so the window shows the key and the knob move. the numbers are core/midimap_value.lua, the settings
-- core/midimap_settings.lua, the page core/menu/midimap.lua.
--
-- learn: start_pick (the page's LEARN: the window is armed, a click on E1-E3 / K1-K3 is a pick, not a key), pick(id), then LISTEN for the first CC (or, for a key, a note on) of a device that is
-- a controller; an encoder then listens for a few more messages of that CC to suggest its format (confirm). a time-out, cancel, leaving the page or a device change end it.

local V = require 'core/midimap_value'
local S = require 'core/midimap_settings'

local M = {enabled = os.getenv("NORNS_PLATFORM") ~= nil}

M.IDS = S.IDS
M.ALL_IDS = S.ALL_IDS
M.TIMEOUT = 15   -- seconds of nothing in PICK or LISTEN
M.CONFIRM_MSGS = 6 -- messages of the learned CC that the suggestion looks at (the first included)
M.CONFIRM_SILENCE = 3 -- seconds
M.clock = function() return util.time() end
M.learn = {state = "idle"}
M.guess = {}      -- id -> true while the mode of an encoder is a suggestion from learn (the page shows a ?)
M.on_change = nil -- the page's redraw: called when something the page shows changed without a key (a time-out, a result)
M.log = function(s) print("midimap: " .. s) end

local rt = {}     -- per control: {abs, rel, key, src, dev}
local art = {}    -- per action: {key, trig} (docs/port/midi-actions-plan.md)
local guard = V.guard_new()
local walk = nil  -- {i = n} while ASSIGN ALL goes through the actions
local seen_version

local ACTION_SET = {}
for _, id in ipairs(S.ACTION_IDS) do ACTION_SET[id] = true end
local function is_action(id) return ACTION_SET[id] == true end
M.is_action = is_action

local function is_enc(id) return id:sub(1, 1) == "e" end
local function is_arc(id) return id:match("^a%d$") ~= nil end -- A1 to A4 (the id "ak" is ARC KEY, M62)
local function is_knob(id) return id:match("^[ea]%d$") ~= nil end -- a norns encoder or an arc encoder: takes a CC, not a note
local function number_of(id) return tonumber(id:sub(2)) end
--- the id the window uses for a control (device_skin.h: K1-K3 are 1-3, E1-E3 are 4-6; the arc's encoders 1-4 are 7-10)
local function skin_id(id) if ACTION_SET[id] or id == "ak" then return 0 end return (is_enc(id) and 3 or is_arc(id) and 6 or 0) + number_of(id) end

local release_arc_key -- (below: ARC KEY)

local function state_of(id)
  local r = rt[id]
  if r == nil then
    r = {abs = V.abs_new(), rel = V.rel_new(), key = V.key_new(), arc = V.arc_new(), src = nil, dev = nil}
    rt[id] = r
  end
  return r
end

local function send_key(n, z)
  if _norns.show_control then _norns.show_control(1, n, z) end
  _norns.key(n, z)
end

local function send_enc(n, d)
  if _norns.show_control then _norns.show_control(2, n, d) end
  _norns.enc(n, d)
end

local function toast(text)
  if _norns.toast then _norns.toast(text) end
end

local function notify() if M.on_change then M.on_change() end end

--- release every key this layer holds down (the mapping changed, the device went, learn began, the page closed)
function M.release_all(keep_latch)
  release_arc_key(keep_latch)
  for _, id in ipairs(M.IDS) do
    local r = rt[id]
    if r and V.key_held(r.key) then
      V.key_reset(r.key)
      send_key(number_of(id), 0)
    end
  end
end

--- the ids of the keys held down by this layer (for tests and for the page)
function M.held()
  local out = {}
  for _, id in ipairs(M.IDS) do
    local r = rt[id]
    if r and V.key_held(r.key) then out[#out + 1] = id end
  end
  return out
end

local function reset_states()
  for _, a in pairs(art) do V.key_reset(a.key); V.trig_reset(a.trig) end
  for _, id in ipairs(M.ALL_IDS) do
    local r = rt[id]
    if r then
      V.abs_reset(r.abs); V.rel_reset(r.rel); V.key_reset(r.key); V.arc_reset(r.arc); r.src, r.dev = nil, nil
    end
  end
end

--- a change in the settings (any set, clear, preset, load) releases what is held and starts the values again
local function push_arc_config()
  if _norns.arc_keys_config then _norns.arc_keys_config(S.state.arc_keys_accel and 1 or 0) end
  if _norns.arc_drag_config then _norns.arc_drag_config(S.state.arc_drag == "updown" and 1 or 0) end
  if _norns.arc_trail_config then -- M62: the number of the trailing wheel (0 off, 1 to 63, 64 no friction) and its time constant in microseconds (the scale is S.trail_tau)
    _norns.arc_trail_config(S.state.arc_trail, math.floor(S.trail_tau(S.state.arc_trail) * 1e6 + 0.5))
  end
end

S.on_save = push_arc_config -- M60: any saved change goes to the arc window at once (see midimap_settings.lua, M.save)

local function push_menu()
  if _norns.midi_actions_menu then _norns.midi_actions_menu(S.state.actions_on == true) end
end

local function sync()
  if seen_version ~= S.version then
    push_arc_config()
    push_menu()
    M.release_all()
    reset_states()
    seen_version = S.version
  end
end
M.changed = sync

function M.load()
  M.cancel_quiet()
  release_arc_key(false) -- a mapped press that is held or latched is let go before the states are made new
  S.load()
  S.host_ports_sync() -- (P2k, the plug-in) the ports the mapping names are opened
  rt = {}
  M.guess = {}
  seen_version = S.version
  push_arc_config()
  push_menu()
  -- two controls or actions on one message in the file: said once in the log and on the screen (a change of the text says it again)
  M.load_notice = M.overlap_notice()
  if M.load_notice and M.load_notice ~= M.last_notice then
    M.log("two things answer to one message: " .. M.load_notice)
    toast("MIDI MAP: " .. M.load_notice)
  end
  M.last_notice = M.load_notice
end

--- the master switch of the actions (the page row): saved at once, the window menu's tick follows
function M.set_actions(on)
  if type(on) ~= "boolean" then return false end
  S.set_actions_on(on)
  sync()
  notify()
  return true
end
function M.actions_on() return S.state.actions_on == true end

-- ---------------------------------------------------------------- the params MAP
local function pmap_learning()
  return norns ~= nil and norns.pmap ~= nil and norns.pmap.learning ~= nil and norns.pmap.learning() == true
end

local function param_name(pid)
  local ok, p = pcall(function() return params:lookup_param(pid) end)
  if ok and type(p) == "table" and p.name then return tostring(p.name) end
  return tostring(pid)
end

--- the controls whose CC is also in the params MAP of the loaded script: a list of {id, cc, param, name}. with on_clash=both there is nothing to warn about
function M.clashes()
  local out = {}
  if S.state.on_clash ~= "params" or norns == nil or norns.pmap == nil then return out end
  for _, id in ipairs(M.ALL_IDS) do
    local c = S.state.ctl[id]
    if c.type == "cc" and c.num ~= nil then
      for pid, p in pairs(norns.pmap.data or {}) do
        local ech, edev = S.eff_ch(c.ch), S.eff_dev(c.dev)
        if p.cc == c.num and (ech == 0 or p.ch == ech) then
          local vp = midi and midi.vports and midi.vports[p.dev]
          local name = vp and vp.name or ""
          local dev_ok
          if edev == "ANY" then dev_ok = not V.is_non_controller(name) else dev_ok = V.name_matches(edev, name) end
          if dev_ok then
            out[#out + 1] = {id = id, cc = c.num, param = pid, name = param_name(pid)}
            break
          end
        end
      end
    end
  end
  return out
end

function M.clash_short(item)
  return string.format("%s CC%d: PARAMS MAP WINS", S.name(item.id), item.cc)
end

function M.clash_text(item)
  return string.format("%s: CC %d IS IN THE PARAMS MAP (%s). THE PARAMS MAP GETS IT.", S.name(item.id), item.cc, tostring(item.name):upper())
end

--- after a script loaded (hook script_post_init): its params MAP may use a CC of a control. one log line each, one toast
function M.after_script_load()
  local list = M.clashes()
  if #list == 0 then return end
  local script = norns and norns.state and norns.state.shortname or "the script"
  for _, item in ipairs(list) do
    M.log(string.format("%s: CC %d is in the params map of %s (%s), left to the script", S.name(item.id), item.cc, script, item.param))
  end
  local text = M.clash_text(list[1])
  if #list > 1 then text = text .. " +" .. (#list - 1) .. " MORE" end
  toast(text)
end

--- the settings the keyboard module asks for (lua/core/keyboard.lua, the arc keys)
function M.arc_keys_on() return S.state.arc_keys ~= false end
function M.arc_drag_updown() return S.state.arc_drag == "updown" end
function M.arc_keys_ramp() return S.state.arc_keys_accel == true end

--- put it in the script hook list (once, at start), and answer the window's click on a control while a pick is armed (sdl_bridge.cc: _norns.midimap_pick("e" or "k", n))
function M.install()
  _norns.midimap_pick = function(kind, n)
    local ok, err = pcall(function()
      if kind == "c" then
        M.cancel() -- P2j: a click on the norns screen cancels a pick and a listen (the screen is nothing a MIDI control can be mapped to; K2 is a control, so a click on it picks it)
      elseif kind == "x" then
        if M.learn.state == "pick" then M.cancel() end -- a click on nothing ends a pick (not a listen: a stray click must not lose a nearly done learn)
      else
        M.pick(tostring(kind) .. tostring(n))
      end
    end)
    if not ok then M.log("pick: " .. tostring(err)) end
  end
  -- the window menu's tick and Ctrl+Shift+M (sdl_bridge.cc) tell the new state: one saved state for the page, the menu and the shortcut
  _norns.midi_actions_changed = function(v)
    local on
    if v == true or v == "1" or v == 1 then on = true elseif v == false or v == "0" or v == 0 then on = false else return end -- (the window passes "1" or "0")
    local ok, err = pcall(function() M.set_actions(on) end)
    if not ok then M.log("actions switch: " .. tostring(err)) end
  end
  if hook and hook.script_post_init and hook.script_post_init.register then
    hook.script_post_init:register("midimap-clash", function() local ok, err = pcall(M.after_script_load) if not ok then M.log("load check: " .. tostring(err)) end end)
  end
end

-- ---------------------------------------------------------------- the virtual arc (docs/port/arc-plan.md)
local arc_told = false -- the closed window was said once (reset when a turn gets through)

--- turn a ring of the virtual arc window by ticks (the same path as the mouse); the window being closed is said once and nothing else happens. a build without the call does nothing
local function send_arc(n, ticks)
  if not _norns.arc_turn then return end
  if _norns.arc_turn(n, ticks) then
    arc_told = false
  elseif not arc_told then
    arc_told = true
    toast("ARC WINDOW IS CLOSED: F8")
  end
end

-- ---------------------------------------------------------------- ARC KEY (M62): a MIDI button is the arc's round button (key 1)
-- the window keeps the three sources of that key apart (the mouse's left click, its right click's latch, and this mapped button) and the key is down while any of them is: this layer only says what the
-- mapped button does (arc_button.h: 0 up, 1 down, 2 toggle). MODE HOLD: down while the device button is held. LATCH: each press toggles, the release is ignored
local function send_arc_key(op)
  if not _norns.arc_key then return end
  if _norns.arc_key(op) then
    arc_told = false
  elseif op ~= 0 and not arc_told then
    arc_told = true
    toast("ARC WINDOW IS CLOSED: F8")
  end
end

--- the mapped button lets the key go (the mapping changed, the device went, a learn began): a held button's key, and a latch. `keep_latch`: leaving the page lets a held button go but leaves a latch alone
release_arc_key = function(keep_latch)
  local r = rt.ak
  if r == nil then return end
  V.key_reset(r.key)
  if r.holding then
    r.holding = false
    send_arc_key(0)
  end
  if r.latched and not keep_latch then
    r.latched = false
    send_arc_key(0)
  end
end

-- ---------------------------------------------------------------- two controls on one message
--- the message a control answers to as a comparable kind: "cc" or "note", and its number, or nil for an empty control
local function kind_of(c)
  if c.type == "none" or c.num == nil then return nil end
  return c.type
end

--- the control (other than `id`) that would also answer to a CC or note with this device and channel filter, or nil
function M.find_overlap(id, type_, num, dev, ch)
  -- M32: compared as they act: a mapping with ANY / 0 follows the top DEVICE and CHANNEL rows
  local edev, ech = S.eff_dev(dev), S.eff_ch(ch)
  for _, other in ipairs(M.ALL_IDS) do
    local c = S.state.ctl[other]
    if other ~= id and kind_of(c) == type_ and c.num == num and V.dev_overlap(S.eff_dev(c.dev), edev) and V.ch_overlap(S.eff_ch(c.ch), ech) then return other end
  end
  for _, other in ipairs(S.ACTION_IDS) do
    local a = S.state.actions[other]
    if other ~= id and a.type ~= "none" and a.num == num and (a.type == "note" and "note" or "cc") == type_ and V.dev_overlap(S.eff_dev(a.dev), edev) and V.ch_overlap(S.eff_ch(a.ch), ech) then return other end
  end
  return nil
end

--- id -> the other control it shares a message with (both directions), for the ! marks
function M.overlaps()
  local out = {}
  for _, id in ipairs(M.ALL_IDS) do
    local c = S.state.ctl[id]
    local k = kind_of(c)
    if k then
      local other = M.find_overlap(id, k, c.num, c.dev, c.ch)
      if other then out[id] = other end
    end
  end
  for _, id in ipairs(S.ACTION_IDS) do
    local a = S.state.actions[id]
    if a.type ~= "none" and a.num ~= nil then
      local other = M.find_overlap(id, a.type == "note" and "note" or "cc", a.num, a.dev, a.ch)
      if other then out[id] = other end
    end
  end
  return out
end

--- what one control or action answers to: "NOTE 36" or "CC 30", or nil
local function message_text(id)
  local c = S.state.ctl[id] or S.state.actions[id]
  if c == nil or c.type == "none" or c.num == nil then return nil end
  return (c.type == "note" and "NOTE " or "CC ") .. c.num
end

--- the sentence for one control or action that shares its message with another ("NOTE 36 IS ON MUTE AND MANUAL"), or nil
function M.overlap_text(id)
  local other = M.overlaps()[id]
  if other == nil then return nil end
  local a, b = id, other
  if a > b then a, b = b, a end
  return string.format("%s IS ON %s AND %s", message_text(id) or "?", S.name(a), S.name(b))
end

--- a plain sentence when two controls or actions answer to one message ("NOTE 36 IS ON MUTE AND MANUAL"), else nil. every pair is looked at: a file, a preset or a changed
--- device or channel can make them share a message without the question that learn asks (the owner's pad that opened the manual: MANUAL was on the MUTE pad)
function M.overlap_notice()
  local seen, list = {}, {}
  for id, other in pairs(M.overlaps()) do
    local a, b = id, other
    if a > b then a, b = b, a end
    if not seen[a .. "|" .. b] then
      seen[a .. "|" .. b] = true
      list[#list + 1] = {a = a, b = b}
    end
  end
  if #list == 0 then return nil end
  table.sort(list, function(x, y) return x.a .. x.b < y.a .. y.b end)
  local first = list[1]
  local text = string.format("%s IS ON %s AND %s", message_text(first.a) or "?", S.name(first.a), S.name(first.b))
  if #list > 1 then text = text .. " +" .. (#list - 1) .. " MORE" end
  return text
end

-- ---------------------------------------------------------------- WATCH: which relative format does a unit send?
M.watching = false
local watch = V.watch_new()

function M.watch_start() watch = V.watch_new(); M.watching = true end
function M.watch_stop() M.watching = false end

-- ---------------------------------------------------------------- ONE TURN: the gain of an arc encoder from one turn of its knob
local calib = nil

function M.calib_start(id)
  if S.state.ctl[id] == nil or not is_arc(id) then return false end
  M.release_all()
  calib = {id = id, units = 0, abs = V.abs_new(), src = nil}
  return true
end

function M.calib_units() return calib and calib.units or nil end
function M.calib_target() return calib and calib.id or nil end

function M.calib_cancel() calib = nil end

--- the end of ONE TURN: the gain from the size of the turn (its direction does not matter), stored; nil if nothing was counted
function M.calib_finish()
  if calib == nil then return nil end
  local id, units = calib.id, math.abs(calib.units)
  calib = nil
  local g = V.gain_from_turn(units)
  if g then S.set(id, "gain", g) end
  return g
end

-- ---------------------------------------------------------------- learn
local function window(arm, state, id)
  if _norns.midimap_arm then _norns.midimap_arm(arm) end
  if _norns.midimap_show then _norns.midimap_show(state, id and skin_id(id) or 0) end
end

-- the learn's tick (every 0.25 s: the time-outs, the end of a confirm, the countdown on the page). M26: it is driven by a clock coroutine, NOT by a metro. a norns has a fixed number of metros and a script
-- (cheat codes 2) can use them all: metro.init then returns nil, and the old code called timer:start() on nil ("MIDI MAP page: key 3 1 raised an error ... 'timer'"), which also stopped the page from being drawn
-- again and left the learn without its tick. clock coroutines are never used up, and a metro taken here was one the running script could not get. a coroutine that was cancelled (a script change clears every
-- clock) is noticed by its heartbeat and started again by the next learn
local tick_gen = 0 -- the coroutine that runs is the one that was started with this number; a new number ends it
local tick_beat = -1e9 -- the time of its last tick (M.clock), -1e9 when none runs
local function timer_stop()
  tick_gen = tick_gen + 1
  tick_beat = -1e9
end
local function timer_start()
  if clock == nil or clock.run == nil or clock.sleep == nil then return end -- (no clock: a test drives M.tick itself)
  local now = M.clock()
  if now - tick_beat < 1.0 then return end -- one is running
  tick_gen = tick_gen + 1
  local mine = tick_gen
  tick_beat = now
  local ok = pcall(clock.run, function()
    while tick_gen == mine do
      clock.sleep(0.25)
      if tick_gen ~= mine then break end
      tick_beat = M.clock()
      local okt, err = pcall(M.tick)
      if not okt then print("MIDI MAP: the learn tick raised an error: " .. tostring(err)) end
    end
  end)
  if not ok then tick_beat = -1e9 end
end

local function end_learn()
  walk = nil
  local L = M.learn
  L.state, L.target, L.msgs, L.src, L.ask = "idle", nil, nil, nil, nil
  timer_stop()
  window(0, 0, nil)
  notify()
end

function M.cancel_quiet()
  if M.learn.state ~= "idle" then end_learn() end
end

--- cancel (a time-out, the K2 key, leaving): nothing changes, the window is released
function M.cancel(msg)
  if M.learn.state == "idle" then return end
  if walk and msg == nil then msg = "STOPPED AT " .. walk.i .. " OF " .. #S.ACTION_IDS end -- (ASSIGN ALL stopped by K2)
  end_learn()
  M.learn.msg = msg or "LEARN STOPPED"
  notify()
end

--- leaving the page: no learn, no held key
function M.leave()
  M.cancel_quiet()
  calib = nil
  M.watching = false
  M.learn.msg, M.learn.warn = nil, nil
  M.release_all(true)
end

local function listen_text(id)
  return is_knob(id) and "MOVE A KNOB" or "PRESS A BUTTON"
end

--- the text of the question when the CC a control was given is used by another control
function M.ask_text()
  local a = M.learn.ask
  if a == nil then return nil end
  return string.format("%s %d IS %s. MOVE IT TO %s?", a.type == "note" and "NOTE" or "CC", a.num, S.name(a.other), S.name(a.id))
end

function M.start_pick()
  M.release_all()
  local L = M.learn
  L.state, L.target, L.deadline, L.msg, L.warn = "pick", nil, M.clock() + M.TIMEOUT, nil, nil
  window(1, 1, nil)
  toast("LEARN: CLICK A CONTROL")
  timer_start()
  notify()
end

--- the click on a control in the window (or the page's own choice): the target of the learn
function M.pick(id)
  local L = M.learn
  if L.state ~= "pick" and L.state ~= "listen" then return end
  if S.state.ctl[id] == nil then return end
  L.state, L.target, L.deadline, L.msg, L.warn = "listen", id, M.clock() + M.TIMEOUT, nil, nil
  window(1, 2, id)
  toast("LEARN " .. S.name(id) .. ": " .. listen_text(id))
  notify()
end

--- LEARN inside a control's detail view: straight to LISTEN
function M.start_listen(id)
  if is_action(id) then return M.start_listen_action(id) end
  M.release_all()
  M.learn.state = "pick"
  M.pick(id)
  timer_start()
end

--- LEARN for an action: listen for a note on or a CC (the window is not armed: an action has no control to click)
function M.start_listen_action(id)
  if not is_action(id) then return end
  M.release_all()
  local L = M.learn
  L.state, L.target, L.deadline, L.msg, L.warn = "listen", id, M.clock() + M.TIMEOUT, nil, nil
  window(0, 0, nil)
  toast("LEARN " .. S.name(id) .. ": PRESS A BUTTON")
  timer_start()
  notify()
end

--- ASSIGN ALL: the actions one after the other in list order. a message sets the one asked for and goes on, SKIP goes on and keeps what the action has
function M.walk_start()
  walk = {i = 1, done = 0, skipped = 0}
  M.start_listen_action(S.ACTION_IDS[1])
  if M.learn.state ~= "listen" then walk = nil end
end
function M.walk_index() return walk and walk.i or nil end
--- on to the next action of the walk (msg: what to say about the one before), or the end
local function walk_advance(msg, assigned)
  local L = M.learn
  if assigned then walk.done = walk.done + 1 else walk.skipped = walk.skipped + 1 end
  walk.i = walk.i + 1
  if walk.i > #S.ACTION_IDS then
    local done, skipped = walk.done, walk.skipped
    end_learn()
    L.msg = string.format("DONE: %d ASSIGNED, %d SKIPPED", done, skipped)
    notify()
    return
  end
  L.state, L.ask, L.target, L.deadline, L.msg = "listen", nil, S.ACTION_IDS[walk.i], M.clock() + M.TIMEOUT, msg
  window(0, 0, nil)
  toast("LEARN " .. S.name(L.target) .. ": PRESS A BUTTON")
  notify()
end
function M.walk_skip()
  if walk == nil or M.learn.state ~= "listen" then return end
  walk_advance(nil)
end

local function warn_for(id)
  for _, item in ipairs(M.clashes()) do
    if item.id == id then
      M.learn.warn = M.clash_text(item)
      M.learn.warn_short = M.clash_short(item)
      toast(M.learn.warn)
      return
    end
  end
  M.learn.warn, M.learn.warn_short = nil, nil
end

local MODE_NAMES = {abs = "ABS", rel2c = "REL 2S", relsm = "REL SIGN", relob = "REL OFS"}
M.MODE_NAMES = MODE_NAMES

--- the end of the confirmation of an encoder: the suggestion, if there is one
function M.finish_confirm()
  local L = M.learn
  if L.state ~= "confirm" then return end
  local id = L.target
  local sug, why = V.suggest(L.msgs or {})
  local text
  if sug then
    S.set(id, "mode", sug)
    M.guess[id] = true
    text = "MODE " .. MODE_NAMES[sug] .. "? CHECK IT"
  else
    text = why
  end
  end_learn()
  M.learn.msg = text
  notify()
end

local function assigned(id, what)
  M.guess[id] = nil
  warn_for(id)
  M.learn.msg = S.name(id) .. " = " .. what
end

--- a learned note or CC goes to an action (a CC always makes an encoder step in the format of the last encoder or arc mapping; the direction of the first click is the direction), then the walk goes on
local function finish_action(id, type_, num, first, ch, dev)
  local L = M.learn
  local ok
  if type_ == "note" then
    ok = S.assign_action(id, "note", num, {dev = dev})
  else
    local mode = S.last_rel_mode()
    ok = S.assign_action(id, "step", num, {mode = mode, dir = V.rel_decode(mode, first) < 0 and "down" or "up", dev = dev})
  end
  M.guess[id] = nil
  local text = S.name(id) .. " = " .. (type_ == "note" and "NOTE " or "CC ") .. num .. (ch and (" CH " .. ch) or "")
  if not ok then text = S.name(id) .. ": NOT SET" end
  if walk then
    walk_advance(text, ok)
  else
    end_learn()
    L.msg = text
    notify()
  end
end

--- the port a learned message came from, as it is stored (core/midimap_value.lua stored_port): the name norns gives that port. "ANY" for a device with no name
local function port_of(d)
  local names = {}
  for _, e in pairs(midi and midi.devices or {}) do if e.name then names[#names + 1] = e.name end end
  return V.stored_port(d and d.name, names)
end

--- the learned message goes to the control; if another control already answers to it the question is asked first (K3 yes / K2 no on the page, M.answer)
local function take(id, type_, num, first, ch, dev)
  local other = M.find_overlap(id, type_, num, dev or "ANY", 0)
  if other then
    local L = M.learn
    L.state, L.ask, L.deadline = "ask", {id = id, other = other, type = type_, num = num, first = first, ch = ch, dev = dev}, M.clock() + M.TIMEOUT
    window(0, 2, id)
    L.msg = nil
    notify()
    return false
  end
  return true
end

--- the answer to the question: yes clears the other control and goes on, no (or cancel) leaves everything as it was
function M.answer(yes)
  local L = M.learn
  if L.state ~= "ask" or L.ask == nil then return end
  local a = L.ask
  if not yes then
    if walk and is_action(a.id) then
      walk_advance(S.name(a.id) .. " SKIPPED", false) -- no to the question in ASSIGN ALL: this action is skipped, the walk goes on
      return
    end
    M.cancel("LEARN STOPPED")
    return
  end
  M.clear(a.other)
  L.ask = nil
  local id = a.id
  if is_action(id) then
    finish_action(id, a.type, a.num, a.first, a.ch, a.dev)
    return
  end
  S.assign(id, a.type, a.num, a.dev)
  if is_knob(id) then
    L.state, L.msgs, L.src, L.last = "confirm", {a.first}, L.src, M.clock()
    window(0, 2, id)
    assigned(id, "CC " .. a.num)
    L.msg = "TURN IT BOTH WAYS"
  else
    end_learn()
    assigned(id, (a.type == "note" and "NOTE " or "CC ") .. a.num)
  end
  notify()
end

local function learn_event(d, kind, ch, d1, d2)
  local L = M.learn
  if L.state == "pick" or L.state == "ask" then return end
  if V.is_non_controller(d.name) then return end
  if L.state == "listen" then
    local id = L.target
    if is_action(id) then
      local port = port_of(d)
      if kind == 0x90 and d2 > 0 then
        if take(id, "note", d1, nil, ch, port) then finish_action(id, "note", d1, nil, ch, port) end
      elseif kind == 0xB0 and d2 > 0 then
        if take(id, "cc", d1, d2, ch, port) then finish_action(id, "cc", d1, d2, ch, port) end
      end
      return
    end
    if is_knob(id) then
      if kind ~= 0xB0 then
        if kind == 0x90 and d2 > 0 then
          L.msg = "A NOTE? USE A CC"
          notify()
        end
        return
      end
      L.src = {dev = d.name, ch = ch, cc = d1}
      local port = port_of(d)
      if not take(id, "cc", d1, d2, nil, port) then return end
      S.assign(id, "cc", d1, port)
      L.state, L.msgs, L.last = "confirm", {d2}, M.clock()
      window(0, 2, id)
      assigned(id, "CC " .. d1)
      L.msg = "TURN IT BOTH WAYS"
      notify()
    else
      local port = port_of(d)
      if kind == 0xB0 and d2 > 0 then
        if not take(id, "cc", d1, nil, nil, port) then return end
        S.assign(id, "cc", d1, port)
        end_learn()
        assigned(id, "CC " .. d1)
      elseif kind == 0x90 and d2 > 0 then
        if not take(id, "note", d1, nil, nil, port) then return end
        S.assign(id, "note", d1, port)
        end_learn()
        assigned(id, "NOTE " .. d1)
      else
        return
      end
      notify()
    end
  elseif L.state == "confirm" then
    local s = L.src
    if kind == 0xB0 and d1 == s.cc and d.name == s.dev and ch == s.ch then
      L.msgs[#L.msgs + 1] = d2
      L.last = M.clock()
      if #L.msgs >= M.CONFIRM_MSGS then M.finish_confirm() end
    end
  end
end

--- once in a while (the learn's metro, or a test): the time-outs
function M.tick()
  local L = M.learn
  local now = M.clock()
  if (L.state == "pick" or L.state == "listen" or L.state == "ask") and now > L.deadline then
    M.cancel()
  elseif L.state == "confirm" and now - L.last > M.CONFIRM_SILENCE then
    M.finish_confirm()
  elseif L.state ~= "idle" then
    notify() -- the countdown on the page
  end
end

--- the seconds left of a PICK or LISTEN (0 when there is no time-out)
function M.seconds_left()
  local L = M.learn
  if L.state ~= "pick" and L.state ~= "listen" and L.state ~= "ask" then return 0 end
  return math.max(0, math.ceil(L.deadline - M.clock()))
end

--- a device went away: what it held is released, and a learn is over
function M.device_removed(d)
  if d == nil then return end
  calib = nil
  for _, id in ipairs(M.IDS) do
    local r = rt[id]
    if r and r.dev == d.id and V.key_held(r.key) then
      V.key_reset(r.key)
      send_key(number_of(id), 0)
    end
  end
  local ak = rt.ak
  if ak and ak.dev == d.id then release_arc_key(false) end
  if M.learn.state ~= "idle" then M.cancel() end
end

function M.clear(id)
  if is_action(id) then
    local ok2, why2 = S.clear_action(id)
    if ok2 then sync() end
    return ok2, why2
  end
  local ok, why = S.clear(id)
  if ok then M.guess[id] = nil; sync() end
  return ok, why
end

-- ---------------------------------------------------------------- the messages
local function matches(c, d, ch)
  -- M32: a mapping's own device or channel, else the top DEVICE and CHANNEL rows (S.eff_dev, S.eff_ch)
  local ech, edev = S.eff_ch(c.ch), S.eff_dev(c.dev)
  if ech ~= 0 and ech ~= ch then return false end
  if edev == "ANY" then return not V.is_non_controller(d.name) end
  return V.name_matches(edev, d.name)
end

local function astate(id)
  local r = art[id]
  if r == nil then r = {key = V.key_new(), trig = V.trig_new()}; art[id] = r end
  return r
end

--- fire one window action (the same path as the mouse: _norns.window_action runs button_action in the main thread). the guard time, a missing call and an error are all said, never silent
local function fire_action(id)
  if not V.guard_ok(guard, id, M.clock()) then return end
  if not _norns.window_action then
    toast("ACTIONS NEED THE WINDOW")
    notify()
    return
  end
  local ok, err = pcall(_norns.window_action, id)
  if not ok then
    M.log("action " .. id .. ": " .. tostring(err))
    toast("ACTION " .. id:upper() .. " FAILED")
  end
  notify()
end

local function act_actions(d, kind, ch, d1, d2)
  if S.state.actions_on ~= true then return end
  local pm = norns ~= nil and norns.pmap ~= nil and norns.pmap.rev or nil
  local params_wins = S.state.on_clash == "params"
  for _, id in ipairs(S.ACTION_IDS) do
    local a = S.state.actions[id]
    if a.type ~= "none" and a.num == d1 and matches(a, d, ch) then
      if a.type == "note" then
        if (kind == 0x90 or kind == 0x80) and V.action_note_press(kind == 0x90 and "on" or "off", d2) then fire_action(id) end
      elseif kind == 0xB0 then
        local taken = params_wins and pm ~= nil and d.port ~= nil and pm[d.port] ~= nil and pm[d.port][ch] ~= nil and pm[d.port][ch][d1] ~= nil
        if not taken then
          local r = astate(id)
          if a.type == "ccbutton" then
            if V.action_cc_press(r.key, d2, a.threshold) then fire_action(id) end
          elseif a.type == "step" then
            if V.trig_step(r.trig, a.mode, d2, a.dir, M.clock()) then fire_action(id) end
          end
        end
      end
    end
  end
end

-- while a text entry is open (a recording's name, a preset name, a number, a colour code) the controls that drive it are the ones the hardware has for it: E2 and E3 (the character, the row), K3 (add, DEL, OK) and
-- K2 (cancel). K1 (it would toggle the menu under the entry), E1, A1-A4 and the MIDI actions are ignored. a key acts on its press only: the press goes to the entry as a press and its release (OK and cancel act on the
-- release, upstream), and the real release is not passed on. a key that was already held when the entry opened still gets its release (no stuck key)
local ENTRY_IDS = {e2 = true, e3 = true, k2 = true, k3 = true}

--- true when a mapped control can drive a text entry (the entry screen says MIDI then)
function M.entry_controls_mapped()
  if not M.enabled then return false end
  for id in pairs(ENTRY_IDS) do
    local c = S.state.ctl[id]
    if c ~= nil and c.type ~= "none" and c.num ~= nil then return true end
  end
  return false
end

-- M60: the TOUCH of an encoder is the hand on the wheel, and what ends it is the "let go" of the trail (ARC TRAIL): an Ableton Push 2 sends a note on (velocity 127) when an encoder is touched and a note off (or a note on
-- with velocity 0) when it is let go, one note for each of its eight track encoders: note 0 to 7 for the encoders that turn as CC 71 to 78 (Ableton's Push 2 MIDI documentation; not tried on the owner's Push 2 yet, see
-- HARDWARE-CHECKLIST.md). there is nothing to set: an A1 to A4 row that is a CC from 71 to 78 has its touch note at once, on the device and channel of the row. the tempo, swing and master encoders (CC 14, 15, 79) have
-- touch notes of their own (10, 9, 8) but the arc rows are the track encoders in the PUSH 2 preset, so those are not looked at
local PUSH_TOUCH_CC_FIRST, PUSH_TOUCH_CC_LAST = 71, 78

--- the touch note of the encoder that a mapping turns (nil: the mapping is not a Push 2 track encoder)
function M.touch_note(c)
  if c ~= nil and c.type == "cc" and type(c.num) == "number" and c.num >= PUSH_TOUCH_CC_FIRST and c.num <= PUSH_TOUCH_CC_LAST then
    return c.num - PUSH_TOUCH_CC_FIRST
  end
  return nil
end

function M.watch_view()
  local view = V.watch_view(watch)
  -- M61: a note that is the touch note of an A1 to A4 row (a Push 2 track encoder's touch, see M.touch_note) says so, on the device and channel of that row
  if view.note ~= nil then
    for _, id in ipairs(M.ALL_IDS) do
      local c = S.state.ctl[id]
      if is_arc(id) and M.touch_note(c) == view.note and matches(c, {name = view.dev}, view.ch) then
        view.verdict, view.hint = "TOUCH NOTE OF " .. S.name(id), "ITS TRAIL USES IT"
        break
      end
    end
  end
  return view
end

local function arc_touch(d, kind, ch, d1, d2)
  if (kind ~= 0x90 and kind ~= 0x80) or _norns.arc_touch == nil then return end
  for _, id in ipairs(M.ALL_IDS) do
    if is_arc(id) then
      local c = S.state.ctl[id]
      if M.touch_note(c) == d1 and matches(c, d, ch) then
        _norns.arc_touch(number_of(id), (kind == 0x90 and d2 > 0) and 1 or 0)
      end
    end
  end
end

--- what the device button did ("press", "release", nil) to the arc's round key, by the mode of the row
function M.arc_key_what(r, c, what)
  if what == "press" then
    if c.mode == "latch" then
      r.latched = not r.latched
      send_arc_key(2)
    else
      r.holding = true
      send_arc_key(1)
    end
  elseif what == "release" and c.mode ~= "latch" then
    r.holding = false
    send_arc_key(0)
  end
end

local function act(d, kind, ch, d1, d2, in_entry)
  if not in_entry then act_actions(d, kind, ch, d1, d2) end
  if not in_entry then arc_touch(d, kind, ch, d1, d2) end
  local pm = norns ~= nil and norns.pmap ~= nil and norns.pmap.rev or nil
  local params_wins = S.state.on_clash == "params"
  for _, id in ipairs(M.ALL_IDS) do
    local c = S.state.ctl[id]
    local mine = not in_entry or ENTRY_IDS[id] or (id:sub(1, 1) == "k" and V.key_held(state_of(id).key))
    if mine and c.type ~= "none" and c.num == d1 and matches(c, d, ch) then
      if kind == 0xB0 and c.type == "cc" then
        local taken = params_wins and pm ~= nil and d.port ~= nil and pm[d.port] ~= nil and pm[d.port][ch] ~= nil and pm[d.port][ch][d1] ~= nil
        if not taken then
          local r = state_of(id)
          if is_arc(id) then
            local src = d.name .. "/" .. ch
            if r.src ~= src then V.abs_reset(r.abs); V.arc_reset(r.arc); r.src = src end
            local units
            if c.mode == "abs" then units = V.abs_delta(r.abs, d2, M.clock()) else units = V.rel_decode(c.mode, d2) end
            local n = V.arc_step(r.arc, units, c.gain, c.accel, M.clock())
            if n ~= 0 then send_arc(number_of(id), n) end
          elseif is_enc(id) then
            local src = d.name .. "/" .. ch
            if r.src ~= src then V.abs_reset(r.abs); V.rel_reset(r.rel); r.src = src end
            local n
            if c.mode == "abs" then n = V.abs_step(r.abs, d2, c.sens, M.clock())
            else n = V.rel_step(r.rel, c.mode, d2, c.sens) end
            if n ~= 0 then send_enc(number_of(id), n) end
          elseif id == "ak" then
            r.dev = d.id
            M.arc_key_what(r, c, V.key_cc(r.key, d2, c.threshold))
          else
            local what = V.key_cc(r.key, d2, c.threshold)
            r.dev = d.id
            if what == "press" then
              send_key(number_of(id), 1)
              if in_entry then send_key(number_of(id), 0); V.key_reset(r.key) end
            elseif what == "release" then send_key(number_of(id), 0) end
          end
        end
      elseif (kind == 0x90 or kind == 0x80) and c.type == "note" and id == "ak" then
        local r = state_of(id)
        M.arc_key_what(r, c, V.key_note(r.key, kind == 0x90 and "on" or "off", d2))
        r.dev = d.id
      elseif (kind == 0x90 or kind == 0x80) and c.type == "note" and id:sub(1, 1) == "k" then
        local r = state_of(id)
        local what = V.key_note(r.key, kind == 0x90 and "on" or "off", d2)
        r.dev = d.id
        if what == "press" then
          send_key(number_of(id), 1)
          if in_entry then send_key(number_of(id), 0); V.key_reset(r.key) end
        elseif what == "release" then send_key(number_of(id), 0) end
      end
    end
  end
end

--- one MIDI message from a device (lua/core/midi.lua calls this after everything else; the caller catches errors). data = the bytes
function M.event(d, data)
  if not M.enabled or d == nil or data == nil then return end
  local status = data[1]
  if status == nil or status >= 0xF0 or status < 0x80 then return end -- realtime and system messages are never looked at
  local kind = status - status % 16
  if kind ~= 0xB0 and kind ~= 0x90 and kind ~= 0x80 then return end
  local d1 = data[2]
  if d1 == nil then return end
  local d2 = data[3] or 0
  local ch = status % 16 + 1
  sync()
  if M.watching then
    if kind == 0xB0 and d.name ~= nil then V.watch_add(watch, d.name, ch, d1, d2); notify()
    elseif (kind == 0x90 or kind == 0x80) and d.name ~= nil then V.watch_add_note(watch, d.name, ch, d1, kind == 0x90 and d2 > 0); notify() end
    return
  end
  if calib ~= nil then
    local c = S.state.ctl[calib.id]
    if kind == 0xB0 and c.type == "cc" and c.num == d1 and matches(c, d, ch) then
      local src = d.name .. "/" .. ch
      if calib.src ~= src then V.abs_reset(calib.abs); calib.src = src end
      calib.units = calib.units + (c.mode == "abs" and V.abs_delta(calib.abs, d2, M.clock()) or V.rel_decode(c.mode, d2))
      notify()
    end
    return
  end
  if M.learn.state ~= "idle" then
    learn_event(d, kind, ch, d1, d2)
    return
  end
  if pmap_learning() then return end
  -- a text entry is open (a name, a number): only E2, E3, K2 and K3 act, as the hardware's controls do (see ENTRY_IDS)
  local te = package.loaded['textentry']
  act(d, kind, ch, d1, d2, te ~= nil and te.active == true)
end

return M
