-- MIDI MAP on a computer (Linux desktop): which MIDI control turns E1-E3 and presses K1-K3, and the presets of those six mappings. SYSTEM > MIDI MAP (core/menu/midimap.lua),
-- the layer that acts on messages is core/midimap.lua. docs/port/midi-map-plan.md 2.1, 2.7. the settings live in <norns home>/midimap.conf, key=value lines like ui.conf and box.conf:
--   verdandi-midimap=1   the header (a file without it is still read, with a log line; another number is read as far as understood and warned about)
--   sens_scale=2         which scale the numbers of e1.sens to e3.sens are on (core/midimap_value.lua; Windows 0.10.2 made a new one). a file without this line is on the OLD scale: its numbers are converted once, to the new number of the
--                        nearest speed (old 2 is new 5), and the file is written again with the line, so that it never converts twice. the same in a preset file
--   preset=PUSH 2        the name of the preset in use (a label: the mappings below are what counts), CUSTOM when none
--   on_clash=params      params (default): the params MAP gets a CC that both want; both: both react
--   e1.type=cc e1.num=71 e1.dev=ANY e1.ch=0 e1.mode=abs e1.sens=5     one control: e1 e2 e3 (encoders) and k1 k2 k3 (keys; type cc or note, k1.threshold=63 instead of mode and sens)
--   a1.type=cc a1.num=76 a1.dev=ANY a1.ch=0 a1.mode=relob a1.gain=8 a1.accel=off     the four encoders of the virtual arc (a1 to a4: a CC only; gain 1 to 64 ticks per unit; accel off, low, high; docs/port/arc-plan.md)
--   arc_keys=1 arc_keys_accel=0     the keys 5/6 T/Y G/H B/N in the norns window, and the ramp of a held arc key
--   gain_scale=2         which scale the numbers of a1.gain to a4.gain are on (M58, core/midimap_value.lua: 16 is the old 1, 64 the old 64). a file without this line is on the OLD scale: its numbers are converted once
--                        (n becomes 16 + 48 ln(n) / ln(64), nearest step; a row with no gain line had the old default 8, now 40) and the file is written again with the line. the same in a preset file
--   arc_trail=off        the trailing wheel of the virtual arc window: off or a number 1 to 64 (M62; 64 = no friction). an old file's short, medium, long and longest are read as 1, 13, 23 and 31 (the same time constants). missing: off
--   ak.type=cc ak.num=40 ak.dev=ANY ak.ch=0 ak.threshold=63 ak.mode=hold     (M62) ARC KEY: the button of a MIDI device that is the arc's round key (key 1); a CC or a note; mode hold or latch. no default in any built-in preset
--   arc_drag=updown                 how a left-button drag turns a ring of the arc window: updown (up is clockwise) or circle (round the ring). missing: updown on Windows, circle elsewhere
--      dev: ANY or a device name (core/midimap_value.lua name_matches: `mio` is every port of the mio, `mio 2` that port); ch: 0 = any, 1 to 16
--   global.dev=ANY global.ch=0       (M32) the top DEVICE and CHANNEL rows of the page: for every mapping with no device (dev ANY) or channel (ch 0) of its own. a mapping can say dev=* / ch=* to mean any device /
--                                    any channel even when the top rows name one. not in preset files; selecting a preset does not change them
-- unknown keys are ignored with a log line (and kept when the file is written again), missing keys take their defaults, a damaged value falls back to its own default with a log line.
-- presets: built in (NONE, PUSH 2 (unverified), GENERIC REL 2S) and the owner's own, one small file each in <norns home>/midimap-presets/<slug>.midimap
--   verdandi-midimap-preset=1
--   name=My Push
--   e1.type=cc ... (the same keys, without dev and ch, so that a preset moves between computers and does not name a device)

local M = {}
local V = require 'core/midimap_value'

M.PATH = "/home/we/midimap.conf"
M.DIR = "/home/we/midimap-presets/"
M.log = function(s) print("midimap.conf: " .. s) end

M.IDS = {"e1", "e2", "e3", "k1", "k2", "k3"}
M.ARC_IDS = {"a1", "a2", "a3", "a4"} -- the four encoders of the virtual arc (docs/port/arc-plan.md)
M.ALL_IDS = {"e1", "e2", "e3", "k1", "k2", "k3", "a1", "a2", "a3", "a4", "ak"} -- "ak" (M62) is ARC KEY: the arc's round button, mapped like a key (a CC or a note) with a mode hold or latch
M.ACCELS = {"off", "low", "high"}
-- the actions (docs/port/midi-actions-plan.md): the buttons of the box and a few utility actions, in the order of the list on the page. there is no quit, no menu navigation, no typing
-- on Windows the virtual keyboard is not built and its button, key and action are PIN (always on top, docs/port/phase-m16.md): the action is called "pin" there and a file that has the old "keys" lines is read as "pin".
-- on Linux the same since M25 (the virtual keyboard is gone from the window): the action is "pin", but a file that has the old "keys" lines does NOT turn them into PIN (a pad that played the keyboard window must not
-- suddenly switch always-on-top): they are dropped, with one line in the log. the Mac keeps "keys"
local WINDOWS = os.getenv("NORNS_PLATFORM") == "windows"
local LINUX = os.getenv("NORNS_PLATFORM") == "linux"
M.ACTION_IDS = {"mix", "tape", "home", "params", "input", "grid", "arc", (WINDOWS or LINUX) and "pin" or "keys", "maiden", "manual", "mute", "detach", "fullscreen", "screenshot"}
M.ACTION_KINDS = {"none", "note", "ccbutton", "step"}
M.REL_MODES = {"rel2c", "relsm", "relob"}
M.MODES = {"abs", "rel2c", "relsm", "relob"}
M.CLASH = {"params", "both"}
-- the gain a row of a file on the OLD gain scale had: its number if it is a whole number from 1 to 64, else the old default (8: a row with no gain line, or a damaged one)
local function old_gain(f)
  local n = f ~= nil and tonumber(f.gain) or nil
  if n ~= nil and n == math.floor(n) and n >= 1 and n <= 64 then return n end
  return V.GAIN_OLD_DEFAULT
end
-- ARC TRAIL (M62): 0 is OFF, 1 to 63 a trail, 64 no friction. THE SCALE IS HERE and nowhere else (the window gets the time constant of the chosen number from here): the time constant tau (seconds, the speed
-- falls to 1/e in tau) of number 1 is TRAIL_TAU_MIN, of number 63 TRAIL_TAU_MAX, the numbers between are spread geometrically (the same ratio from one number to the next: even steps of feel). a hard flick
-- (about 6000 ticks a second, a very quick turn) stops after about tau * ln(6000 / 6): with the 5 s below the trail of 63 lasts about 35 s
M.TRAIL_TAU_MIN = 0.035
M.TRAIL_TAU_MAX = 5.0
M.TRAIL_FREE = 64
-- the saved names of M58 and the numbers that give nearly the same tau (0.035, 0.09, 0.20, 0.40 s: the numbers 1, 13, 23, 31 give 0.035, 0.091, 0.204 and 0.386 s)
M.TRAIL_OLD = {off = 0, short = 1, medium = 13, long = 23, longest = 31}
M.MODES_AK = {"hold", "latch"} -- ARC KEY: the key is down while the device button is held, or each press toggles it

--- the time constant (seconds) of ARC TRAIL number n; 0 for OFF and for 64 (no friction has none)
function M.trail_tau(n)
  if n == nil or n < 1 or n >= M.TRAIL_FREE then return 0 end
  return M.TRAIL_TAU_MIN * (M.TRAIL_TAU_MAX / M.TRAIL_TAU_MIN) ^ ((n - 1) / (M.TRAIL_FREE - 2))
end

local function trail_secs(t)
  if t < 10 then return string.format("%.1f", t) end
  return string.format("%d", math.floor(t + 0.5))
end

--- what number n means, in plain words for the fixed line at the foot of the page. the time is the one a quick flick (3000 ticks a second, about 3 turns) needs to stop
function M.trail_info(n)
  if n == nil or n <= 0 then return "OFF: NO TRAIL" end
  if n >= M.TRAIL_FREE then return "64: NO FRICTION, UNTIL TOUCHED" end
  return n .. ": A FLICK STOPS IN " .. trail_secs(M.trail_tau(n) * math.log(3000 / 6)) .. " S"
end

M.MAX_PRESETS = 64 -- of his own
M.MAX_NAME = 18
M.MAX_DEV = 80
M.MAX_FILE = 8192  -- the conf
M.MAX_PRESET_FILE = 2048

local function is_enc(id) return id:sub(1, 1) == "e" end
local function is_key(id) return id:sub(1, 1) == "k" or id == "ak" end
M.ARC_DRAGS = {"updown", "circle"}
--- the way a drag turns a ring in NEW settings (no midimap.conf yet): up and down, as on Windows (the owner's choice, Windows 0.10.5; Linux since M25)
function M.arc_drag_default() return "updown" end
--- the way a drag turned a ring in a file that has no arc_drag line (written before the option existed): what it always meant on that platform, so that an existing install keeps its behaviour:
--- up and down on Windows, round the ring on Linux
function M.arc_drag_legacy() return os.getenv("NORNS_PLATFORM") == "windows" and "updown" or "circle" end

local function is_arc(id) return id:match("^a%d$") ~= nil end

local function new_action() return {type = "none", dev = "ANY", ch = 0, mode = "relob", dir = "up", threshold = 63} end

local function new_ctl(id)
  if is_enc(id) then return {type = "none", dev = "ANY", ch = 0, mode = "abs", sens = V.SENS_DEFAULT} end
  if is_arc(id) then return {type = "none", dev = "ANY", ch = 0, mode = "abs", gain = V.GAIN_DEFAULT, accel = "off"} end
  if id == "ak" then return {type = "none", dev = "ANY", ch = 0, threshold = 0, mode = "hold"} end -- ARC KEY: a CC above 0 is down (M62), HOLD
  return {type = "none", dev = "ANY", ch = 0, threshold = 63}
end

local function defaults()
  local st = {preset = "NONE", on_clash = "params", arc_keys = true, arc_keys_accel = false, arc_drag = M.arc_drag_default(), arc_trail = 0, actions_on = true, global = {dev = "ANY", ch = 0}, ctl = {}, actions = {}, extra = {}}
  for _, id in ipairs(M.ALL_IDS) do st.ctl[id] = new_ctl(id) end
  for _, id in ipairs(M.ACTION_IDS) do st.actions[id] = new_action() end
  return st
end

local function in_list(list, v) for _, x in ipairs(list) do if x == v then return true end end return false end

--- the whole number a value stands for (a number or a numeric text), nil otherwise
local function whole(v)
  if type(v) == "string" then
    if not v:match("^%s*%-?%d+%s*$") then return nil end
    v = tonumber(v)
  end
  if type(v) ~= "number" or v ~= math.floor(v) then return nil end
  return v
end

--- an arc trail as it is read: off, a number 1 to 64 (as a number or a text) or an old name; nil for anything else
local function clean_trail(v)
  if type(v) == "string" then
    local t = v:match("^%s*(.-)%s*$"):lower()
    if M.TRAIL_OLD[t] ~= nil then return M.TRAIL_OLD[t] end
    v = whole(t)
  end
  if type(v) == "number" and v == math.floor(v) and v >= 0 and v <= M.TRAIL_FREE then return v end
  return nil
end

-- M32 (docs/port/phase-m32.md): the top DEVICE and CHANNEL rows (`M.state.global`) apply to every mapping that has no device (or channel) of its own.
-- a mapping's dev "ANY" (the value every old file and preset has) and ch 0 mean "follow the top row"; dev "*" and ch 17 (written "*") mean "any, even if the top row names one"
M.CH_ANY = 17

--- a channel as it is read or typed: 0 (follow the top row), 1 to 16, "*" or 17 (any channel); nil when it is none of these
function M.clean_ch(v)
  if v == "*" then return M.CH_ANY end
  local n = whole(v)
  if n == nil or n < 0 or n > M.CH_ANY then return nil end
  return n
end

--- the device a mapping really listens to: its own, or the top row's for ANY; "*" is any device. "ANY" in the answer means any controller (core/midimap_value.lua name_matches is used for the rest)
function M.eff_dev(dev)
  local d
  if dev == nil or dev == "ANY" then d = M.state and M.state.global and M.state.global.dev or "ANY"
  elseif dev == "*" then return "ANY"
  else d = dev end
  if d ~= "ANY" and M.port_missing_hook and M.port_missing_hook(d) then return "Verdandi host" end -- P2m: a saved port that is not there: the host feed meanwhile
  return d
end

--- the channel a mapping really listens to: its own, or the top row's for 0; 0 in the answer is any channel
function M.eff_ch(ch)
  if ch == nil or ch == 0 then return M.state and M.state.global and M.state.global.ch or 0 end
  if ch == M.CH_ANY then return 0 end
  return ch
end

--- the name of a control as the page and the messages say it: ARC KEY for "ak", else the id in capitals (E1, K3, A2, MIX)
function M.name(id) return id == "ak" and "ARC KEY" or id:upper() end
--- the id of the control a row of the page stands for ("ARC KEY" is "ak")
function M.id_of_row(row) return row == "ARC KEY" and "ak" or row:lower() end

local function ch_text(n) return n == M.CH_ANY and "*" or tostring(n) end

local function clean_dev(v)
  if type(v) ~= "string" then return nil, "a name" end
  local n = v:match("^%s*(.-)%s*$")
  if n == "" then return nil, "a device name or ANY" end
  if n:find("[%z\1-\31\127]") then return nil, "no control characters" end
  if #n > M.MAX_DEV then return nil, M.MAX_DEV .. " characters at most" end
  if n:lower() == "any" then return "ANY" end
  if n == "*" then return "*" end -- M32: any device even when the top DEVICE row names one
  return require('core/midimap_value').canonical_name(n) -- the old name of the virtual device is read, shown and written as "virtual"
end

--- check one field of one control: the value in its normal form, or nil and what was wrong
local function check_field(id, field, v)
  if field == "type" then
    if v == "none" or v == "cc" then return v end
    if v == "note" then
      if is_enc(id) then return nil, "a note cannot turn a knob" end
      if is_arc(id) then return nil, "a note cannot turn an arc encoder" end
      return v
    end
    return nil, "none, cc or note"
  elseif field == "num" then
    local n = whole(v)
    if n == nil or n < 0 or n > 127 then return nil, "0 to 127" end
    return n
  elseif field == "dev" then
    return clean_dev(v)
  elseif field == "ch" then
    local n = M.clean_ch(v)
    if n == nil then return nil, "0 (the top CHANNEL row), 1 to 16, or * (any channel)" end
    return n
  elseif field == "mode" then
    if id == "ak" then
      if in_list(M.MODES_AK, v) then return v end
      return nil, "hold or latch"
    end
    if not (is_enc(id) or is_arc(id)) then return nil, "only encoders have a mode" end
    if in_list(M.MODES, v) then return v end
    return nil, "abs, rel2c, relsm or relob"
  elseif field == "sens" then
    if not is_enc(id) then return nil, "only encoders have a sensitivity" end
    local n = whole(v)
    if n == nil or n < 1 or n > 9 then return nil, "1 to 9" end
    return n
  elseif field == "gain" then
    if not is_arc(id) then return nil, "only arc encoders have a gain" end
    local n = whole(v)
    if n == nil or n < 1 or n > 64 then return nil, "1 to 64" end
    return n
  elseif field == "accel" then
    if not is_arc(id) then return nil, "only arc encoders have an acceleration" end
    if in_list(M.ACCELS, v) then return v end
    return nil, "off, low or high"
  elseif field == "threshold" then
    if not is_key(id) then return nil, "only keys have a threshold" end
    local n = whole(v)
    if n == nil or n < 0 or n > 126 then return nil, "0 to 126" end
    return n
  end
  return nil, "unknown field"
end

--- check one field of one action
local function check_action_field(field, v)
  if field == "type" then
    if in_list(M.ACTION_KINDS, v) then return v end
    return nil, "none, note, ccbutton or step"
  elseif field == "num" then
    local n = whole(v)
    if n == nil or n < 0 or n > 127 then return nil, "0 to 127" end
    return n
  elseif field == "dev" then
    return clean_dev(v)
  elseif field == "ch" then
    local n = M.clean_ch(v)
    if n == nil then return nil, "0 (the top CHANNEL row), 1 to 16, or * (any channel)" end
    return n
  elseif field == "mode" then
    if in_list(M.REL_MODES, v) then return v end
    return nil, "rel2c, relsm or relob"
  elseif field == "dir" then
    if v == "up" or v == "down" then return v end
    return nil, "up or down"
  elseif field == "threshold" then
    local n = whole(v)
    if n == nil or n < 0 or n > 126 then return nil, "0 to 126" end
    return n
  end
  return nil, "unknown field"
end

local ACTION_FIELDS = {"type", "num", "dev", "ch", "mode", "dir", "threshold"}

local function finish_action(id, fields, a, prefix)
  for _, field in ipairs(ACTION_FIELDS) do
    local f = fields[field]
    if f ~= nil then
      local v, why = check_action_field(field, f)
      if v ~= nil then a[field] = v
      else M.log(string.format("%sact.%s.%s=%s: %s, using %s", prefix, id, field, tostring(f):sub(1, 40), why, tostring(a[field]))) end
    end
  end
  if a.type ~= "none" and a.num == nil then
    M.log(string.format("%sact.%s: type %s without a number, using none", prefix, id, a.type))
    a.type = "none"
  end
  if a.type == "none" then a.num = nil end
end

-- ---------------------------------------------------------------- the built-in presets
local function preset(name, label, enc_cc, key_cc, unverified)
  local p = {name = name, label = label, builtin = true, unverified = unverified, ctl = {}}
  for i, id in ipairs(M.IDS) do
    local c = new_ctl(id)
    local n = (i <= 3) and enc_cc and enc_cc[i] or (i > 3 and key_cc and key_cc[i - 3])
    if n then
      c.type, c.num = "cc", n
      if is_enc(id) then c.mode = "rel2c" end
    end
    p.ctl[id] = c
  end
  return p
end


local RESERVED = {} -- the names of the built-in presets and CUSTOM: filled below, when they exist
function M.validate_name(name)
  if type(name) ~= "string" then return nil, "give a name" end
  local n = name:match("^%s*(.-)%s*$")
  if n == "" then return nil, "give a name" end
  if #n > M.MAX_NAME then return nil, M.MAX_NAME .. " characters at most" end
  if n:find("[%z\1-\31\127]") then return nil, "no control characters" end
  if n:find("[\128-\255]") or n:find("[^%w _%.%-]") then return nil, "letters, digits, space, - _ . only" end
  if n:sub(1, 1) == "." then return nil, "cannot start with a dot" end
  if n:find("..", 1, true) then return nil, "no .. in a name" end
  if not n:find("%w") then return nil, "needs a letter or a digit" end
  if RESERVED[n:upper()] and not (M.push2_own_allowed and M.slug(n) == "push-2") then return nil, n:upper() .. " is a built-in name" end
  return n
end

function M.slug(name) return (name:lower():gsub(" ", "-")) end

-- ---------------------------------------------------------------- reading
--- put the fields found in a file into a state. `raw[id][field] = {value, line}`; every bad value is logged and the field keeps its default
local function finish_ctl(id, fields, c, log_prefix)
  for _, field in ipairs({"type", "num", "dev", "ch", "mode", "sens", "threshold", "gain", "accel"}) do
    local f = fields[field]
    if f ~= nil then
      local v, why = check_field(id, field, f)
      if v ~= nil then c[field] = v
      else
        M.log(string.format("%s%s.%s=%s: %s, using %s", log_prefix, id, field, tostring(f):sub(1, 40), why, tostring(c[field])))
      end
    end
  end
  if c.type ~= "none" and c.num == nil then
    M.log(string.format("%s%s: type %s without a number, using none", log_prefix, id, c.type))
    c.type = "none"
  end
  if c.type == "none" then c.num = nil end
end

-- ---------------------------------------------------------------- the built-in presets (continued: the ones that carry text)
-- a built-in preset from text in the format of a preset file (without the header and the name): the same fields, read through the same checks as a preset file (finish_ctl, finish_action), no device and no channel.
-- the numbers are on the CURRENT sensitivity scale (sens_scale=2): nothing is converted here, so a built-in is never converted a second time. an action that does not exist on this platform (pin is "keys" on the Mac)
-- is skipped without a word. a preset made like this carries the arc encoders and the actions as well
--- P2j: the settings a preset carries besides its mappings (ARC KEYS, ARC KEYS ACCEL, ARC DRAG, ARC ENC TRAIL LENGTH, ON CLASH): one preset is one complete setup. A line with a value that is not valid is ignored; a preset that has
--- none of them (every older one) leaves the current settings alone. Returns true if the key is one of these (whatever the value).
local PRESET_SETTING_KEYS = {on_clash = true, arc_keys = true, arc_keys_accel = true, arc_drag = true, arc_trail = true}
local function read_setting(t, k, v)
  if not PRESET_SETTING_KEYS[k] then return false end
  v = v:match("^%s*(.-)%s*$")
  if k == "on_clash" then if in_list(M.CLASH, v) then t[k] = v end
  elseif k == "arc_keys" or k == "arc_keys_accel" then if v == "1" or v == "0" then t[k] = (v == "1") end
  elseif k == "arc_drag" then if v == "updown" or v == "circle" then t[k] = v end
  elseif k == "arc_trail" then
    local n = clean_trail(v)
    if n ~= nil then t[k] = n end
  end
  return true
end

local function builtin_from_text(name, label, text)
  local p = {name = name, label = label, builtin = true, unverified = false, ctl = {}, arcs = {}, actions = {}}
  local fields, afields = {}, {}
  for k, v in text:gmatch("([%w_%.]+)=(%S+)") do
    local id, field = k:match("^([eka]%d)%.(%w+)$")
    if id == nil then id, field = k:match("^(ak)%.(%w+)$") end
    local aid, afield = k:match("^act%.(%l+)%.(%l+)$")
    p.settings = p.settings or {}
    if read_setting(p.settings, k, v) then -- (P2j) a setting of the preset
    elseif id then
      fields[id] = fields[id] or {}
      fields[id][field] = v
    elseif aid and in_list(M.ACTION_IDS, aid) then
      afields[aid] = afields[aid] or {}
      afields[aid][afield] = v
    end
  end
  for _, id in ipairs(M.IDS) do
    p.ctl[id] = new_ctl(id)
    finish_ctl(id, fields[id] or {}, p.ctl[id], "built-in " .. name .. ": ")
  end
  for _, id in ipairs(M.ARC_IDS) do
    p.arcs[id] = new_ctl(id)
    finish_ctl(id, fields[id] or {}, p.arcs[id], "built-in " .. name .. ": ")
  end
  for _, id in ipairs(M.ACTION_IDS) do
    p.actions[id] = new_action()
    finish_action(id, afields[id] or {}, p.actions[id], "built-in " .. name .. ": ")
  end
  -- ARC KEY (P2g): only a built-in that has its lines carries it (the old PUSH 2 of the Mac does not)
  if fields.ak ~= nil then
    p.akey = new_ctl("ak")
    finish_ctl("ak", fields.ak, p.akey, "built-in " .. name .. ": ")
  end
  return p
end

-- PUSH 2: the owner's mapping of an Ableton Push 2 (User mode), set up and saved on the real controller (M26). the three track encoders and the three buttons above the display, the four arc encoders and the actions;
-- the encoders are relative (two's complement); the actions are steps (an encoder turned one way is one press) because the owner turns them on the Push 2's other encoders
local PUSH2_OLD = [[
e1.type=cc e1.num=15 e1.mode=rel2c e1.sens=5
e2.type=cc e2.num=71 e2.mode=rel2c e2.sens=5
e3.type=cc e3.num=72 e3.mode=rel2c e3.sens=5
k1.type=cc k1.num=9 k1.threshold=63
k2.type=cc k2.num=102 k2.threshold=63
k3.type=cc k3.num=103 k3.threshold=63
a1.type=cc a1.num=75 a1.mode=rel2c a1.gain=29 a1.accel=off
a2.type=cc a2.num=76 a2.mode=rel2c a2.gain=29 a2.accel=off
a3.type=cc a3.num=77 a3.mode=rel2c a3.gain=29 a3.accel=off
a4.type=cc a4.num=78 a4.mode=rel2c a4.gain=29 a4.accel=off
act.mix.type=step act.mix.num=20 act.mix.mode=rel2c act.mix.dir=down
act.tape.type=step act.tape.num=21 act.tape.mode=rel2c act.tape.dir=down
act.home.type=step act.home.num=22 act.home.mode=rel2c act.home.dir=down
act.params.type=step act.params.num=23 act.params.mode=rel2c act.params.dir=down
act.input.type=none
act.grid.type=none
act.arc.type=step act.arc.num=24 act.arc.mode=rel2c act.arc.dir=down
act.pin.type=step act.pin.num=25 act.pin.mode=rel2c act.pin.dir=down
act.maiden.type=none
act.manual.type=none
act.mute.type=step act.mute.num=27 act.mute.mode=rel2c act.mute.dir=down
act.detach.type=step act.detach.num=26 act.detach.mode=rel2c act.detach.dir=down
act.fullscreen.type=none
act.screenshot.type=none
]]

-- P2g: PUSH 2 on Windows and Linux (the plug-in is Windows) is the owner's own mapping "akt01", made with the MIDI MAP menu (the Mac keeps the mapping above, unchanged). Encoders and arc gain are on the current scales.
-- It names no device: the devices are set when the preset is selected (M.push2_device). A "push 2" the owner saves from the menu (SAVE AS PUSH 2) is a preset file in midimap-presets/ and wins over this one.
local PUSH2_NEW = [[
e1.type=cc e1.num=15 e1.mode=rel2c e1.sens=2
e2.type=cc e2.num=71 e2.mode=rel2c e2.sens=2
e3.type=cc e3.num=72 e3.mode=rel2c e3.sens=2
k1.type=cc k1.num=9 k1.threshold=63
k2.type=cc k2.num=102 k2.threshold=63
k3.type=cc k3.num=103 k3.threshold=63
a1.type=cc a1.num=75 a1.mode=rel2c a1.gain=14 a1.accel=low
a2.type=cc a2.num=76 a2.mode=rel2c a2.gain=14 a2.accel=low
a3.type=cc a3.num=77 a3.mode=rel2c a3.gain=14 a3.accel=low
a4.type=cc a4.num=78 a4.mode=rel2c a4.gain=14 a4.accel=low
ak.type=cc ak.num=105 ak.threshold=0 ak.mode=hold
act.mix.type=step act.mix.num=20 act.mix.mode=rel2c act.mix.dir=down
act.tape.type=step act.tape.num=21 act.tape.mode=rel2c act.tape.dir=down
act.home.type=step act.home.num=22 act.home.mode=rel2c act.home.dir=down
act.params.type=step act.params.num=23 act.params.mode=rel2c act.params.dir=down
act.input.type=none
act.grid.type=step act.grid.num=106 act.grid.mode=rel2c act.grid.dir=down
act.arc.type=step act.arc.num=24 act.arc.mode=rel2c act.arc.dir=down
act.pin.type=step act.pin.num=25 act.pin.mode=rel2c act.pin.dir=down
act.maiden.type=none
act.manual.type=none
act.mute.type=step act.mute.num=27 act.mute.mode=rel2c act.mute.dir=down
act.detach.type=step act.detach.num=26 act.detach.mode=rel2c act.detach.dir=down
act.fullscreen.type=none
act.screenshot.type=none
on_clash=params arc_keys=1 arc_keys_accel=0 arc_drag=updown arc_trail=42
]]
local PUSH2 = (WINDOWS or LINUX) and PUSH2_NEW or PUSH2_OLD
M.push2_own_allowed = (WINDOWS or LINUX) -- P2g: a preset file named "push 2" is allowed (and wins over the built-in one) everywhere but on the Mac

M.BUILTIN = {
  preset("NONE", "NONE", nil, nil, false),
  builtin_from_text("PUSH 2", "PUSH 2", PUSH2),
  preset("GENERIC REL 2S", "GENERIC REL 2S", {16, 17, 18}, {64, 65, 66}, false),
}
for _, p in ipairs(M.BUILTIN) do RESERVED[p.name:upper()] = true end
RESERVED["CUSTOM"] = true

local function readable(text)
  if text:find("[%z\1-\8\11\12\14-\31\127]") then return false end
  return true
end

--- the key=value lines of a text: calls f(key, value, line) for each, and reports the lines it cannot use
local function each_line(text, f)
  for line in (text .. "\n"):gmatch("(.-)\r?\n") do
    if line:match("%S") then
      local k, v = line:match("^([%w_%.%-]+)=(.*)$")
      if k then f(k, v, line) else M.log("ignored a line without '='") end
    end
  end
end

function M.load()
  local st = defaults()
  M.state = st
  M.version = M.version + 1
  M.reload_presets()
  local f = io.open(M.PATH, "rb")
  if f == nil then
    M.log("not found, using defaults")
    if M.in_plugin() then M.plugin_fresh() end -- P2g
    return M.state
  end
  local text = f:read(M.MAX_FILE + 1) or ""
  f:close()
  if #text > M.MAX_FILE then M.log("too big (over " .. M.MAX_FILE .. " bytes), using defaults") return st end
  if text == "" then M.log("empty, using defaults") return st end
  if not readable(text) then M.log("not a text file, using defaults") return st end
  local first = text:match("^([^\r\n]*)")
  local ver = first:match("^verdandi%-midimap=(.*)$")
  if ver == nil then M.log("does not start with the header verdandi-midimap=1 (read anyway)")
  elseif ver ~= "1" then M.log("version " .. ver .. " is newer than this one knows (read as far as understood)") end
  local fields, afields = {}, {}
  local file_scale = 1 -- the scale of the sens numbers in the file: 1 (old) until a sens_scale line says another
  local gain_scale = 1 -- the scale of the gain numbers of the arc encoders (M58): the same
  local dropped_keys = false
  st.arc_drag = M.arc_drag_legacy() -- a file with no arc_drag line keeps the old meaning (M25); only new settings get the new default
  each_line(text, function(k, v, line)
    if k == "verdandi-midimap" then return end
    if k == "sens_scale" then
      local n = tonumber(v)
      if n == nil or n < 1 then M.log("sens_scale=" .. v:sub(1, 20) .. " is not a number, read as 1 (the old scale)")
      else file_scale = math.min(n, V.SENS_SCALE) end
      return
    end
    if k == "gain_scale" then
      local n = tonumber(v)
      if n == nil or n < 1 then M.log("gain_scale=" .. v:sub(1, 20) .. " is not a number, read as 1 (the old scale)")
      else gain_scale = math.min(n, V.GAIN_SCALE) end
      return
    end
    local id, field = k:match("^([eka]%d)%.(%w+)$")
    if id == nil then id, field = k:match("^(ak)%.(%w+)$") end
    if id and M.state.ctl[id] == nil then id = nil end -- a5 and the like are unknown keys
    local aid, afield = k:match("^act%.(%l+)%.(%l+)$")
    if WINDOWS and aid == "keys" then aid = "pin" end
    if LINUX and aid == "keys" then
      if not dropped_keys then M.log("act.keys.*: the virtual keyboard action is gone (the KEYS button is PIN now): dropped; map PIN again if wanted"); dropped_keys = true end
      return
    end
    if aid and M.state.actions[aid] == nil then aid = nil end -- an action that does not exist (there is no quit): an unknown key
    if k == "preset" then
      if v ~= "" then st.preset = v else M.log("preset= is empty, using NONE") end
    elseif k == "on_clash" then
      if in_list(M.CLASH, v) then st.on_clash = v
      else M.log(string.format("on_clash=%s is not params or both, using params", v:sub(1, 40))) end
    elseif k == "actions" then
      if v == "1" or v == "0" then
        if M.push2_own_allowed then
          st.actions_on = true -- P2j (Windows and Linux): the UI buttons are always on; the row MIDI ACTIONS is gone from the menu, an old actions=0 is read and not followed (Ctrl+Shift+M still switches them for this session)
          if v == "0" then M.log("actions=0: the UI buttons are always on now (the switch is gone from the menu), read as 1") end
        else
          st.actions_on = v == "1"
        end
      else M.log(string.format("actions=%s is not 0 or 1, using 1", v:sub(1, 40))) end
    elseif aid and in_list(ACTION_FIELDS, afield) then
      afields[aid] = afields[aid] or {}
      afields[aid][afield] = v:match("^%s*(.-)%s*$")
    elseif k == "arc_drag" then
      if v == "updown" or v == "circle" then st.arc_drag = v
      else M.log(string.format("arc_drag=%s is not updown or circle, using %s", v:sub(1, 40), M.arc_drag_legacy())) end
    elseif k == "arc_trail" then
      local n = clean_trail(v)
      if n ~= nil then st.arc_trail = n
      else M.log(string.format("arc_trail=%s is not off or a number from 1 to 64, using off", v:sub(1, 40))) end
    elseif k == "global.dev" then
      local d = clean_dev(v)
      if d ~= nil and d ~= "*" then st.global.dev = d
      else M.log(string.format("global.dev=%s is not a device name or ANY, using ANY", v:sub(1, 40))) end
    elseif k == "global.ch" then
      local n = M.clean_ch(v)
      if n ~= nil and n <= 16 then st.global.ch = n
      else M.log(string.format("global.ch=%s is not 0 (any) to 16, using any", v:sub(1, 40))) end
    elseif k == "arc_keys" or k == "arc_keys_accel" then
      if v == "1" or v == "0" then st[k] = v == "1"
      else M.log(string.format("%s=%s is not 0 or 1, using %s", k, v:sub(1, 40), k == "arc_keys" and "1" or "0")) end
    elseif id and in_list({"type", "num", "dev", "ch", "mode", "sens", "threshold", "gain", "accel"}, field) then
      fields[id] = fields[id] or {}
      fields[id][field] = v:match("^%s*(.-)%s*$")
    else
      M.log("unknown key '" .. k .. "' ignored")
      table.insert(st.extra, line)
    end
  end)
  for _, id in ipairs(M.ALL_IDS) do finish_ctl(id, fields[id] or {}, st.ctl[id], "") end
  -- a file on the old scale: the numbers (and the old default, 5, of an encoder with no sens line) become the new numbers of the same speed. once: the file is written with sens_scale=2 below
  local converted = false
  if file_scale < V.SENS_SCALE then
    for _, id in ipairs(M.IDS) do
      if is_enc(id) then
        local old = st.ctl[id].sens
        if fields[id] == nil or fields[id].sens == nil then old = 5 end -- the default of the old scale
        st.ctl[id].sens = V.sens_from_old(old)
        converted = true
      end
    end
  end
  -- the same for the gain of A1 to A4 (M58): a file on the old scale keeps its feel; a row with no gain line had the old default
  if gain_scale < V.GAIN_SCALE then
    for _, id in ipairs(M.ARC_IDS) do
      if fields[id] ~= nil then -- only a row the file has (a row that is not in it is new: the new default, 16)
        st.ctl[id].gain = V.gain_from_old(old_gain(fields[id]))
        converted = true
      end
    end
  end
  for _, id in ipairs(M.ACTION_IDS) do finish_action(id, afields[id] or {}, st.actions[id], "") end
  M.last_rel = nil
  for i = #M.ALL_IDS, 1, -1 do
    local c = st.ctl[M.ALL_IDS[i]]
    if M.last_rel == nil and c.mode and c.mode ~= "abs" and c.type ~= "none" and M.ALL_IDS[i] ~= "ak" then M.last_rel = c.mode end
  end
  if st.preset ~= "CUSTOM" and M.preset_by_name(st.preset) == nil then
    M.log("preset=" .. st.preset .. ": there is no such preset, using CUSTOM (the mappings stay)")
    st.preset = "CUSTOM"
  end
  if converted then
    local line = {}
    for _, id in ipairs(M.IDS) do if is_enc(id) then line[#line + 1] = id .. "=" .. st.ctl[id].sens end end
    for _, id in ipairs(M.ARC_IDS) do line[#line + 1] = id .. ".gain=" .. st.ctl[id].gain end
    M.log("the sensitivity and gain numbers were on the old scale: converted once to the new scale (" .. table.concat(line, " ") .. "), the file is written again")
    M.save()
  end
  if M.in_plugin() then M.plugin_refresh() end -- P2g
  return st
end

-- ---------------------------------------------------------------- writing
local function write_ctl(f, id, c, with_device)
  local complete = c.type ~= "none" and c.num ~= nil
  f:write(id .. ".type=" .. (complete and c.type or "none") .. "\n")
  if complete then f:write(id .. ".num=" .. c.num .. "\n") end
  if with_device then
    f:write(id .. ".dev=" .. c.dev .. "\n")
    f:write(id .. ".ch=" .. ch_text(c.ch) .. "\n")
  end
  if is_enc(id) then
    f:write(id .. ".mode=" .. c.mode .. "\n")
    f:write(id .. ".sens=" .. c.sens .. "\n")
  elseif is_arc(id) then
    f:write(id .. ".mode=" .. c.mode .. "\n")
    f:write(id .. ".gain=" .. c.gain .. "\n")
    f:write(id .. ".accel=" .. c.accel .. "\n")
  else
    f:write(id .. ".threshold=" .. c.threshold .. "\n")
    if id == "ak" then f:write(id .. ".mode=" .. c.mode .. "\n") end
  end
end

local function write_action(f, id, a, with_device)
  local complete = a.type ~= "none" and a.num ~= nil
  f:write("act." .. id .. ".type=" .. (complete and a.type or "none") .. "\n")
  if not complete then return end
  f:write("act." .. id .. ".num=" .. a.num .. "\n")
  if with_device then
    f:write("act." .. id .. ".dev=" .. a.dev .. "\n")
    f:write("act." .. id .. ".ch=" .. ch_text(a.ch) .. "\n")
  end
  if a.type == "step" then
    f:write("act." .. id .. ".mode=" .. a.mode .. "\n")
    f:write("act." .. id .. ".dir=" .. a.dir .. "\n")
  elseif a.type == "ccbutton" then
    f:write("act." .. id .. ".threshold=" .. a.threshold .. "\n")
  end
end

--- P2k (the plug-in only): the companion lists the system's MIDI ports but opens only the ones a mapping names. The names are the DEVICE of the top row, of every control and of every action (a name with "="
-- in front is one port only). The device "Verdandi host" names no port. P2l: ANY (the top row) and any device (*) open every port, as in the standalone: the list then holds "*". The list is handed to the
-- companion whenever it changes (saved at once, loaded at start)
M.host_allowed = nil
function M.host_ports_sync()
  if not (M.in_plugin() and _norns ~= nil and _norns.host_midi_allow ~= nil) then return end
  local names, seen = {}, {}
  local function add(d)
    if type(d) ~= "string" then return end
    d = d:gsub("^=", "")
    local low = d:lower()
    if d == "*" then seen["*"] = true; names[#names + 1] = "*"; return end
    if d == "" or d == "ANY" or low == "verdandi host" or seen[low] then return end
    seen[low] = true
    names[#names + 1] = d
  end
  local st = M.state
  add(st.global and st.global.dev == "ANY" and "*" or st.global and st.global.dev)
  for _, id in ipairs(M.ALL_IDS) do add(st.ctl[id] and st.ctl[id].dev) end
  for _, id in ipairs(M.ACTION_IDS) do add(st.actions[id] and st.actions[id].dev) end
  table.sort(names)
  local text = table.concat(names, "\n")
  if text == M.host_allowed then return end
  M.host_allowed = text
  pcall(_norns.host_midi_allow, text)
  M.log("MIDI ports the plug-in opens: " .. (seen["*"] and "every port (ANY)" or #names > 0 and table.concat(names, ", ") or "none (only the device 'Verdandi host')"))
end

--- P2m (the plug-in only): the system's MIDI ports as the companion lists them (all of them, open or not), asked at most once a second
local ports_at, ports_list = -1, nil
local function system_ports()
  if not (M.in_plugin() and _norns ~= nil and _norns.host_midi_ports ~= nil) then return nil end
  local now = os.time()
  if ports_list == nil or now ~= ports_at then
    local ok, text = pcall(_norns.host_midi_ports)
    ports_list = {}
    if ok and type(text) == "string" then for line in text:gmatch("[^\n]+") do ports_list[#ports_list + 1] = line end end
    ports_at = now
  end
  return ports_list
end
M.system_ports = system_ports
function M.ports_refresh() ports_at = -1 end -- (the list is asked again at the next use: a test, or a port that was just plugged in)

--- is this saved device name a port that is not among the system's ports? (ANY, *, "Verdandi host" and every device in the standalone: no)
local function port_missing(d)
  if type(d) ~= "string" then return false end
  local ports = system_ports()
  if ports == nil then return false end
  local plain = d:gsub("^=", "")
  local low = plain:lower()
  if plain == "" or plain == "ANY" or plain == "*" or low == "verdandi host" then return false end
  for _, n in ipairs(ports) do
    if V.norm_name(n) == V.norm_name(plain) or V.name_matches(plain, n) then return false end
  end
  return true
end

M.port_missing_hook = nil -- (set below, once port_missing exists)
--- P2m (the plug-in only): a port that was saved with this instance and is not there (the Push switched off when the project was opened): the mapping listens to "Verdandi host" meanwhile (eff_dev), the saved name
--- is KEPT (the file and the DEVICE row), and the port is used again as soon as it is there. The short note for the page; nil when no saved port is missing
M.port_missing_hook = port_missing
M.NOTE_MISSING = "PORT MISSING: USING HOST" -- (24 characters: the line of the page)
function M.port_note()
  if not M.in_plugin() or M.state == nil then return nil end
  if M.push_pending and (M.push_polls or 0) >= 3 then return M.NOTE_MISSING end -- a new instance that has not found the Push yet
  local st = M.state
  if port_missing(st.global and st.global.dev) then return M.NOTE_MISSING end
  for _, id in ipairs(M.ALL_IDS) do if st.ctl[id] and port_missing(st.ctl[id].dev) then return M.NOTE_MISSING end end
  for _, id in ipairs(M.ACTION_IDS) do if st.actions[id] and port_missing(st.actions[id].dev) then return M.NOTE_MISSING end end
  return nil
end

--- once a second in the plug-in (the companion's tick): the note is logged when it comes and goes, and the page is drawn again so that it goes away at once when the port is back
local last_note
function M.port_poll()
  if M.push_pending then M.push_polls = (M.push_polls or 0) + 1; M.push_adopt() end
  M.push_verify()
  local n = M.port_note()
  if n == last_note then return end
  last_note = n
  if n then M.log("a MIDI port saved with this instance is not here: the mapping listens to Verdandi host until it is (the name is kept)")
  else M.log("the saved MIDI ports are all there") end
  if _menu ~= nil and _menu.page == "MIDIMAP" and norns ~= nil and norns.menu ~= nil and norns.menu.status() and _menu.redraw then pcall(_menu.redraw) end
end

--- write midimap.conf (through a temporary file, so that a crash never leaves half of it)
function M.save()
  M.host_ports_sync()
  M.version = M.version + 1
  -- M60: the settings the arc window keeps (ARC TRAIL, ARC DRAG, the arc keys' acceleration) reach it at once: before, they were handed over when the next MIDI message came in or at the next start,
  -- so a change in the menu was saved and did nothing until then. the layer (midimap.lua) sets this to the function that hands them over
  if M.on_save then pcall(M.on_save) end
  local tmp = M.PATH .. ".tmp"
  local f = io.open(tmp, "w")
  if f == nil then
    M.log("cannot write " .. M.PATH)
    return false
  end
  local st = M.state
  f:write("verdandi-midimap=1\n")
  f:write("sens_scale=" .. V.SENS_SCALE .. "\n")
  f:write("gain_scale=" .. V.GAIN_SCALE .. "\n")
  f:write("preset=" .. st.preset .. "\n")
  f:write("on_clash=" .. st.on_clash .. "\n")
  f:write("arc_keys=" .. (st.arc_keys and "1" or "0") .. "\n")
  f:write("arc_keys_accel=" .. (st.arc_keys_accel and "1" or "0") .. "\n")
  f:write("arc_drag=" .. st.arc_drag .. "\n")
  f:write("arc_trail=" .. (st.arc_trail == 0 and "off" or tostring(st.arc_trail)) .. "\n")
  f:write("actions=" .. (st.actions_on and "1" or "0") .. "\n")
  f:write("global.dev=" .. st.global.dev .. "\n")
  f:write("global.ch=" .. st.global.ch .. "\n")
  for _, id in ipairs(M.ALL_IDS) do write_ctl(f, id, st.ctl[id], true) end
  for _, id in ipairs(M.ACTION_IDS) do write_action(f, id, st.actions[id], true) end
  for _, line in ipairs(st.extra or {}) do f:write(line .. "\n") end
  f:close()
  if not os.rename(tmp, M.PATH) then
    os.remove(tmp)
    return false
  end
  return true
end

-- ---------------------------------------------------------------- changing
local function modified() M.state.preset = "CUSTOM" end

--- set one field of one control (validated; saved at once): true, or false and why. a change of what the control does makes the label CUSTOM; a device or a channel does not (presets have none)
function M.set(id, field, value)
  local c = M.state.ctl[id]
  if c == nil then return false, "no such control" end
  local v, why = check_field(id, field, value)
  if v == nil then return false, why end
  c[field] = v
  if field == "mode" and v ~= "abs" and (is_enc(id) or is_arc(id)) then M.last_rel = v end -- the format new actions are read with
  if field == "num" and c.type == "none" then c.type = "cc" end
  if field == "type" and v == "none" then c.num = nil end
  if field ~= "dev" and field ~= "ch" then modified() end
  M.save()
  return true
end

--- learn: the CC or note a control was taught (type cc or note, its number); the device goes back to ANY and the channel to any (the message may come from anywhere), the rest stays. one write
--- dev (optional): the port the message came from (a learned control remembers it; nothing or an unusable name: ANY, as before)
function M.assign(id, type_, num, dev)
  local c = M.state.ctl[id]
  if c == nil then return false, "no such control" end
  local t, why = check_field(id, "type", type_)
  if t == nil or t == "none" then return false, why or "cc or note" end
  local n, why2 = check_field(id, "num", num)
  if n == nil then return false, why2 end
  local d = "ANY"
  if dev ~= nil and dev ~= "ANY" then d = check_field(id, "dev", dev) or "ANY" end
  c.type, c.num, c.dev, c.ch = t, n, d, 0
  modified()
  M.save()
  return true
end

--- clear one control (type none, ANY, any channel; the defaults of the rest)
function M.clear(id)
  if M.state.ctl[id] == nil then return false, "no such control" end
  M.state.ctl[id] = new_ctl(id)
  modified()
  M.save()
  return true
end

-- ---------------------------------------------------------------- the actions
function M.count_actions()
  local n = 0
  for _, id in ipairs(M.ACTION_IDS) do if M.state.actions[id].type ~= "none" then n = n + 1 end end
  return n
end

--- the format a new encoder-step action is read with: the format of the last encoder or arc mapping made, else REL OFS (WATCH shows the real one)
function M.last_rel_mode() return M.last_rel or "relob" end

--- learn: a note, a CC button or an encoder step for an action; the device and the channel go back to ANY and any. `extra` for a step: {mode, dir}. one write
function M.assign_action(id, kind, num, extra)
  local a = M.state.actions[id]
  if a == nil then return false, "no such action" end
  if kind ~= "note" and kind ~= "ccbutton" and kind ~= "step" then return false, "note, ccbutton or step" end
  local n, why = check_action_field("num", num)
  if n == nil then return false, why end
  local mode, dir = a.mode, a.dir
  if kind == "step" then
    mode = extra and extra.mode or M.last_rel_mode()
    dir = extra and extra.dir or "up"
    local m2, w2 = check_action_field("mode", mode)
    if m2 == nil then return false, w2 end
    local d2, w3 = check_action_field("dir", dir)
    if d2 == nil then return false, w3 end
  end
  local d = "ANY"
  if extra and extra.dev ~= nil and extra.dev ~= "ANY" then d = check_action_field("dev", extra.dev) or "ANY" end
  a.type, a.num, a.dev, a.ch, a.mode, a.dir = kind, n, d, 0, mode, dir
  M.save()
  return true
end

--- set one field of an action (validated, saved at once)
function M.set_action(id, field, value)
  local a = M.state.actions[id]
  if a == nil then return false, "no such action" end
  local v, why = check_action_field(field, value)
  if v == nil then return false, why end
  a[field] = v
  if field == "num" and a.type == "none" then a.type = "note" end
  M.save()
  return true
end

function M.clear_action(id)
  if M.state.actions[id] == nil then return false, "no such action" end
  M.state.actions[id] = new_action()
  M.save()
  return true
end

function M.clear_all_actions()
  for _, id in ipairs(M.ACTION_IDS) do M.state.actions[id] = new_action() end
  M.save()
  return true
end

--- the master switch (the page row, the window menu's tick and Ctrl+Shift+M all come here): saved at once
function M.set_actions_on(v)
  if type(v) ~= "boolean" then return false, "on or off" end
  M.state.actions_on = v
  M.save()
  return true
end

function M.set_arc_keys(v)
  if type(v) ~= "boolean" then return false, "on or off" end
  M.state.arc_keys = v
  M.save()
  return true
end

function M.set_arc_keys_accel(v)
  if type(v) ~= "boolean" then return false, "on or off" end
  M.state.arc_keys_accel = v
  M.save()
  return true
end

function M.set_arc_trail(v)
  local n = clean_trail(v)
  if n == nil then return false, "off or 1 to 64" end
  M.state.arc_trail = n
  M.save()
  return true
end

function M.set_arc_drag(v)
  if v ~= "updown" and v ~= "circle" then return false, "updown or circle" end
  M.state.arc_drag = v
  M.save()
  return true
end

function M.set_clash(v)
  if not in_list(M.CLASH, v) then return false, "params or both" end
  M.state.on_clash = v
  M.save()
  return true
end

--- M32: the top DEVICE and CHANNEL rows (all mappings that have no device or channel of their own): field "dev" (ANY or a device name) or "ch" (0 = any, 1 to 16). saved at once; a preset is not changed and the label stays
function M.set_global(field, value)
  local g = M.state.global
  if field == "dev" then
    local d, why = clean_dev(value)
    if d == nil or d == "*" then return false, why or "a device name or ANY" end
    g.dev = d
  elseif field == "ch" then
    local n = M.clean_ch(value)
    if n == nil or n > 16 then return false, "0 (any) to 16" end
    g.ch = n
  else
    return false, "dev or ch"
  end
  M.save()
  return true
end

-- ---------------------------------------------------------------- presets
local function read_preset_file(path, file)
  local f = io.open(path, "rb")
  if f == nil then return nil, "cannot be read" end
  local text = f:read(M.MAX_PRESET_FILE + 1) or ""
  f:close()
  if #text > M.MAX_PRESET_FILE then return nil, "too big (over " .. M.MAX_PRESET_FILE .. " bytes)" end
  if text == "" then return nil, "empty" end
  if not readable(text) then return nil, "not a text file" end
  local first = text:match("^([^\r\n]*)")
  if first ~= "verdandi-midimap-preset=1" then
    local v = first:match("^verdandi%-midimap%-preset=(.*)$")
    if v then return nil, "version " .. v .. " is not known (newer?)" end
    return nil, "does not start with verdandi-midimap-preset=1"
  end
  local p = {builtin = false, ctl = {}}
  local settings = {}
  local fields, afields = {}, {}
  local file_scale = 1
  local gain_scale = 1
  each_line(text, function(k, v)
    if k == "sens_scale" then file_scale = math.min(tonumber(v) or 1, V.SENS_SCALE) return end
    if k == "gain_scale" then gain_scale = math.min(tonumber(v) or 1, V.GAIN_SCALE) return end
    local id, field = k:match("^([eka]%d)%.(%w+)$")
    if id == nil then id, field = k:match("^(ak)%.(%w+)$") end
    if id and not in_list(M.ALL_IDS, id) then id = nil end
    local aid, afield = k:match("^act%.(%l+)%.(%l+)$")
    if WINDOWS and aid == "keys" then aid = "pin" end
    if LINUX and aid == "keys" then aid = nil end -- a preset from before M25: the virtual keyboard action is dropped
    if aid and not in_list(M.ACTION_IDS, aid) then aid = nil end
    if aid and in_list({"type", "num", "mode", "dir", "threshold"}, afield) then
      afields[aid] = afields[aid] or {}
      afields[aid][afield] = v:match("^%s*(.-)%s*$")
    elseif k == "name" then p.name = v
    elseif read_setting(settings, k, v) then -- (P2j) the settings of the preset
    elseif id and in_list({"type", "num", "mode", "sens", "threshold", "gain", "accel"}, field) then
      fields[id] = fields[id] or {}
      fields[id][field] = v:match("^%s*(.-)%s*$")
    end -- a dev or ch line, and anything else, is ignored: a preset names no device
  end)
  local why
  p.name, why = M.validate_name(p.name)
  if p.name == nil then return nil, "name: " .. tostring(why) end
  if M.slug(p.name) .. ".midimap" ~= file then return nil, "the name '" .. p.name .. "' does not match the file name" end
  for _, id in ipairs(M.IDS) do
    p.ctl[id] = new_ctl(id)
    finish_ctl(id, fields[id] or {}, p.ctl[id], "preset " .. file .. ": ")
    if file_scale < V.SENS_SCALE and is_enc(id) then -- a preset saved on the old scale: the same speed on the new one (an encoder with no sens line had the old default, 5)
      local old = (fields[id] and fields[id].sens ~= nil) and p.ctl[id].sens or 5
      p.ctl[id].sens = V.sens_from_old(old)
    end
  end
  -- the arc encoders only if the file has any of their keys (a preset from before them leaves them alone)
  for _, id in ipairs(M.ARC_IDS) do
    if fields[id] ~= nil then
      p.arcs = p.arcs or {}
      p.arcs[id] = new_ctl(id)
      finish_ctl(id, fields[id], p.arcs[id], "preset " .. file .. ": ")
      if gain_scale < V.GAIN_SCALE then -- a preset saved on the old scale (M58): the same feel on the new one (no gain line: the old default)
        p.arcs[id].gain = V.gain_from_old(old_gain(fields[id]))
      end
    end
  end
  -- ARC KEY (M62) only if the file has any of its keys (a preset from before it, and the built-in ones, leave the mapping alone)
  if fields.ak ~= nil then
    p.akey = new_ctl("ak")
    finish_ctl("ak", fields.ak, p.akey, "preset " .. file .. ": ")
  end
  -- the actions only if the file has any of their keys (a preset from before them leaves them alone)
  for _, id in ipairs(M.ACTION_IDS) do
    if afields[id] ~= nil then
      p.actions = p.actions or {}
      p.actions[id] = new_action()
      finish_action(id, afields[id], p.actions[id], "preset " .. file .. ": ")
    end
  end
  if next(settings) ~= nil then p.settings = settings end
  p.label = p.name
  p.file = M.DIR .. file
  return p
end

--- read midimap-presets/ again: his own presets, sorted by name. every file that is not valid is ignored with a log line
function M.reload_presets()
  M.own = {}
  local files = {}
  for _, name in ipairs(util.scandir(M.DIR) or {}) do
    if name:match("%.midimap$") and name:sub(-1) ~= "/" then files[#files + 1] = name end
  end
  table.sort(files)
  for _, file in ipairs(files) do
    if #M.own >= M.MAX_PRESETS then
      M.log("midimap-presets: more than " .. M.MAX_PRESETS .. " presets: " .. file .. " ignored")
    else
      local p, why = read_preset_file(M.DIR .. file, file)
      if p then
        local seen = false
        for _, o in ipairs(M.own) do if M.slug(o.name) == M.slug(p.name) then seen = true end end
        if seen then M.log("midimap-presets: " .. file .. ": the same preset as another file, ignored")
        else M.own[#M.own + 1] = p end
      else
        M.log("midimap-presets: " .. file .. ": " .. why .. ", ignored")
      end
    end
  end
  table.sort(M.own, function(a, b) return a.name:lower() < b.name:lower() end)
end

function M.preset_list()
  local out = {}
  for _, p in ipairs(M.BUILTIN) do
    -- P2g: the owner's own "push 2" (saved from the menu) takes the place of the shipped one
    local hidden = false
    if M.push2_own_allowed and M.slug(p.name) == "push-2" then
      for _, o in ipairs(M.own or {}) do if M.slug(o.name) == "push-2" then hidden = true end end
    end
    if not hidden then out[#out + 1] = p end
  end
  for _, p in ipairs(M.own or {}) do out[#out + 1] = p end
  return out
end

function M.preset_by_name(name)
  if type(name) ~= "string" then return nil end
  for _, p in ipairs(M.preset_list()) do if p.name == name then return p end end
  for _, p in ipairs(M.preset_list()) do if M.slug(p.name) == M.slug(name) then return p end end
  return nil
end

function M.label() return M.state.preset end

-- the mappings of a preset into the state (no devices: every device becomes ANY and every channel any); the label and the file are not touched
local function copy_preset(p)
  for _, id in ipairs(M.IDS) do
    local c = new_ctl(id)
    for k, v in pairs(p.ctl[id]) do c[k] = v end
    c.dev, c.ch = "ANY", 0
    M.state.ctl[id] = c
  end
  if p.arcs ~= nil then
    for _, id in ipairs(M.ARC_IDS) do
      local c = new_ctl(id)
      for k, v in pairs(p.arcs[id] or {}) do c[k] = v end
      c.dev, c.ch = "ANY", 0
      M.state.ctl[id] = c
    end
  end
  if p.akey ~= nil then
    local c = new_ctl("ak")
    for k, v in pairs(p.akey) do c[k] = v end
    c.dev, c.ch = "ANY", 0
    M.state.ctl.ak = c
  end
  if p.actions ~= nil then
    for _, id in ipairs(M.ACTION_IDS) do
      local a = new_action()
      for k, v in pairs(p.actions[id] or {}) do a[k] = v end
      a.dev, a.ch = "ANY", 0
      M.state.actions[id] = a
    end
  end
end

--- P2g: true in the plug-in's norns (the companion sets VERDANDI_COMPANION_ACTIVE), false in the standalone
function M.in_plugin() return os.getenv("VERDANDI_COMPANION_ACTIVE") ~= nil end

--- P2g/P2i: the device the PUSH 2 preset points the DEVICE row, the ARC KEY and the grid action at. In the plug-in the Push arrives through the host feed (the device "Verdandi host"). In the Windows standalone it is the
--- Push's "(ALL PORTS)" entry (the name without the port number: "Ableton Push 2", which name_matches reads as every port of it), and ANY if no Push 2 is among the devices when the preset is chosen: Windows numbers the ports
--- differently depending on what is running ("Ableton Push 2 1" and "... 2" swap), so a numbered port name is never stored by the preset (P2i, the owner's test: "Ableton Push 2 2" did not work). Anywhere else (Linux, the Mac) nil: the devices stay as they are (ANY)
function M.push2_port_choice()
  local base, found = "Ableton Push 2", false
  local ok, midi = pcall(require, 'core/midi')
  if ok and type(midi) == "table" and type(midi.devices) == "table" then
    for _, d in pairs(midi.devices) do
      local n = type(d) == "table" and d.name or nil
      if type(n) == "string" then
        if V.norm_name(n) == V.norm_name(base) then found = true
        else
          local b = n:match("^(.-) %d+$")
          if b and V.norm_name(b) == V.norm_name(base) then found = true end
        end
      end
    end
  end
  return found and base or "ANY"
end
function M.push2_device()
  -- fix round 5 (decided by the owner): in the plug-in the preset goes to the Push's direct user port when the system has one, else to "Verdandi host" (no Push found)
  if M.in_plugin() then return M.plugin_push_port() or "Verdandi host" end
  if WINDOWS then return M.push2_port_choice() end
  return nil
end

--- the six mappings of a preset (not the clash rule); every device becomes ANY and every channel any (P2g: but the preset "push 2" points the top DEVICE row, ARC KEY and the grid action at the Push, see push2_device). saved at once
function M.select_preset(name)
  local p = M.preset_by_name(name)
  if p == nil then return false, "no such preset" end
  copy_preset(p)
  M.state.preset = p.name
  if p.settings ~= nil then for k, v in pairs(p.settings) do M.state[k] = v end end -- P2j: a preset that carries settings sets them; one that does not (every older one) leaves them
  if M.slug(p.name) == "push-2" then
    local d = M.push2_device()
    if d ~= nil then
      M.state.global.dev = d
      M.state.ctl.ak.dev = d
      M.state.actions.grid.dev = d
      if M.in_plugin() and d ~= "Verdandi host" then M.push_check = {name = d, t = os.time()}; M.push_pending = false end   -- (the direct port was chosen: push_verify watches that it opens)
    end
  end
  M.save()
  return true
end

--- P2g: a plug-in instance with no midimap.conf of its own (every new one: the working folder is borrowed) starts with the preset PUSH 2 and the settings of the owner's own file, so nothing has to be mapped again
function M.plugin_fresh()
  local st = M.state
  st.on_clash, st.arc_keys, st.arc_keys_accel, st.arc_drag, st.arc_trail, st.actions_on = "params", true, false, "updown", 42, true
  st.global.ch = 1
  local p = M.preset_by_name("PUSH 2")
  if p ~= nil then
    M.select_preset(p.name)
    M.log("plug-in: no midimap.conf here yet: preset " .. p.name .. " on the device '" .. tostring(M.push2_device()) .. "', channel 1")
    -- P2m: a new instance starts on the Push's user port when there is one (the plug-in runs inside the host, where the user port is the Push's second port); until it is found the device is "Verdandi host"
    M.push_pending, M.push_polls, M.push_check = true, 0, nil
    M.push_adopt()
  end
end

--- P2m (the plug-in only): the Push's user port among the system's ports. Windows names the Push's two ports "Ableton Push 2 1" and "Ableton Push 2 2" (a device with two ports). How it is decided: a port that is OPEN is
--- the one that works, so an open Push port wins; else the highest numbered one (the second port, the user port while the host is open: the owner's log reads in0='Ableton Push 2' in1='MIDIIN2 (Ableton Push 2)',
--- "Ableton Push 2 1: did not open", "Ableton Push 2 2 opened"). A one-port "Ableton Push 2" is taken as it is. nil when no Push is there
-- fix round 4: a port of the MIDI page that is open for its OUTPUT only (no mapping names it: the page's output rows) is a device of norns' list too, named like a Push port ("Ableton Push 2 1"). It is not a Push port that works
-- for the Push's controls (no input), so the two choices below never take it. Only where the companion can tell (the plug-in's norns)
local function out_only(n)
  return _norns ~= nil and _norns.midi_port_out_only ~= nil and _norns.midi_port_out_only(n) == true
end
function M.plugin_push_port()
  local ports = system_ports()
  if ports == nil then return nil end
  local base = V.norm_name("Ableton Push 2")
  local best, bestn, single
  for _, n in ipairs(ports) do
    local b, num = n:match("^(.-) (%d+)$")
    if b and V.norm_name(b) == base then
      if best == nil or tonumber(num) > bestn then best, bestn = n, tonumber(num) end
    elseif V.norm_name(n) == base then single = n end
  end
  local okm, midi = pcall(require, 'core/midi')
  if okm and type(midi) == "table" and type(midi.devices) == "table" then
    for _, d in pairs(midi.devices) do
      local n = type(d) == "table" and d.name or nil
      if type(n) == "string" then
        local b = n:match("^(.-) %d+$")
        if b and V.norm_name(b) == base and not out_only(n) then return n end
      end
    end
  end
  return best or single
end

--- P2m: a new instance that is still on "Verdandi host" takes the Push's user port as soon as it is among the system's ports (the top DEVICE row, the ARC KEY and the grid action, as the PUSH 2 preset points them).
--- A change of the DEVICE row by hand ends the wait. true when it took the port
function M.push_adopt()
  if not M.push_pending then return false end
  if M.state.global.dev ~= "Verdandi host" then M.push_pending = false return false end
  local name = M.plugin_push_port()
  if name == nil then return false end
  M.state.global.dev, M.state.ctl.ak.dev, M.state.actions.grid.dev = name, name, name
  M.push_pending = false
  M.push_check = {name = name, t = os.time()}
  M.save()
  M.log("plug-in: a new instance starts on the Push's port '" .. name .. "'")
  return true
end

--- P2m: some seconds after the choice: when the port that was chosen is not open but another Push port is (the numbering was the other way round), the open one is taken
function M.push_verify()
  local c = M.push_check
  if c == nil or os.time() - c.t < 8 then return end
  M.push_check = nil
  local okm, midi = pcall(require, 'core/midi')
  if not (okm and type(midi) == "table" and type(midi.devices) == "table") then return end
  local base, open, other = V.norm_name("Ableton Push 2"), false, nil
  for _, d in pairs(midi.devices) do
    local n = type(d) == "table" and d.name or nil
    if type(n) == "string" then
      if V.norm_name(n) == V.norm_name(c.name) then open = not out_only(n)
      else
        local b = n:match("^(.-) %d+$")
        if b and V.norm_name(b) == base and not out_only(n) then other = n end
      end
    end
  end
  if not open and other and M.state.global.dev == c.name then
    M.state.global.dev, M.state.ctl.ak.dev, M.state.actions.grid.dev = other, other, other
    M.save()
    M.log("plug-in: the Push port '" .. c.name .. "' did not open, '" .. other .. "' did: that one is used")
  end
end

--- P2g: a plug-in instance whose label is still PUSH 2 takes the mapping lines of the preset as they are now (the owner may have saved a new "push 2" since); devices, settings and a CUSTOM mapping are not touched
function M.plugin_refresh()
  local st = M.state
  if M.slug(st.preset or "") ~= "push-2" then return end
  local p = M.preset_by_name(st.preset)
  if p ~= nil then copy_preset(p) end
end

--- save the six mappings as a preset (no devices): true, or false and why. a name that exists asks first: false, "exists", the name; overwrite = true writes it
function M.save_preset(name, overwrite)
  local n, why = M.validate_name(name)
  if n == nil then return false, why end
  local existing
  for _, o in ipairs(M.own) do if M.slug(o.name) == M.slug(n) then existing = o end end
  if existing and not overwrite then return false, "exists", existing.name end
  if existing == nil and #M.own >= M.MAX_PRESETS then return false, "there are " .. M.MAX_PRESETS .. " presets already (delete one first)" end
  os.execute('mkdir -p "' .. M.DIR:gsub("/$", "") .. '"')
  local file = M.DIR .. M.slug(n) .. ".midimap"
  local tmp = file .. ".tmp"
  local f = io.open(tmp, "w")
  if f == nil then return false, "cannot write " .. file end
  f:write("verdandi-midimap-preset=1\n", "sens_scale=" .. V.SENS_SCALE .. "\n", "gain_scale=" .. V.GAIN_SCALE .. "\n", "name=" .. n .. "\n")
  -- P2j: the settings too, so that one preset is one complete setup (never a device or a channel)
  local st = M.state
  if M.push2_own_allowed then -- (Windows and Linux; a preset saved on the Mac is as it was)
  f:write("on_clash=" .. st.on_clash .. "\n", "arc_keys=" .. (st.arc_keys and "1" or "0") .. "\n", "arc_keys_accel=" .. (st.arc_keys_accel and "1" or "0") .. "\n",
    "arc_drag=" .. st.arc_drag .. "\n", "arc_trail=" .. (st.arc_trail == 0 and "off" or tostring(st.arc_trail)) .. "\n")
  end
  for _, id in ipairs(M.ALL_IDS) do write_ctl(f, id, M.state.ctl[id], false) end
  for _, id in ipairs(M.ACTION_IDS) do write_action(f, id, M.state.actions[id], false) end
  f:close()
  if not os.rename(tmp, file) then return false, "cannot write " .. file end
  M.reload_presets()
  M.state.preset = n
  M.save()
  return true
end

--- delete one of his presets (a built-in one never): true, or false and why. the mappings stay and the label reads CUSTOM
function M.delete_preset(name)
  local p = M.preset_by_name(name)
  if p == nil then return false, "no such preset" end
  if p.builtin then return false, p.name .. " is built in" end
  if not os.remove(p.file) then return false, "cannot delete " .. p.file end
  M.reload_presets()
  if M.state.preset == p.name then M.state.preset = "CUSTOM" end
  M.save()
  return true
end

M.version = 0 -- counts every load and save: the layer looks at it to notice a change
M.state = defaults()
M.own = {}

return M
