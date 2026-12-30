--- LIVE MAP (the plug-in's norns, SINGLE plug-in only; docs: plugin/docs/phase-livemap.md).
-- Norns parameters shown to the DAW as host parameters ("slots", 1..128), so that they can be automated, put on a macro or on Push 2.
-- Only loaded where the C function _norns.companion_lmap_cap exists and says true (the SINGLE plug-in's norns): macOS, Linux, the standalone and the two older plug-ins never load it.
--
-- The MAP is kept by the plug-in in the Live PROJECT (not in a pset): this module makes the text, hands it over (_norns.companion_lmap_put) and reads the project's text at start (_norns.companion_lmap_wanted).
-- Text format (the same as plugin/src/lmap.h; the golden text is in plugin/tests/lmap_golden.txt):
--   LM1                                                       first line
--   h <TAB> on=0|1 <TAB> hint=0|1                             mapping on, the first-time hint has been shown
--   s <TAB> slot <TAB> M|R <TAB> scope <TAB> id <TAB> name <TAB> t|-     M mapped, R retired (empty and kept: never given to another parameter until the owner frees it), t = touched
--   (fields: \t \n \\ are escaped; a slot without a line is free; scope is "sys" for norns' own parameters and the script's short name (norns.state.shortname) for a script's parameters; unknown lines are skipped)
-- A slot whose script is not loaded (or whose param id is gone) is "missing": kept with its name and number, never sent anywhere, never deleted; it wakes up when the script is loaded again.
-- Values: norns wins. At start (and again after 1.5 s and 5 s, when the project's saved params have been applied) norns gives the values of all mapped params to the plug-in, which gives them to Live.
-- @module livemap

local M = {}

M.SLOTS = 128
M.NAME_MAX = 12
M.on = false
M.hint = false
M.slots = {}       -- [n] = {state = "M"|"R", scope, id, name, touched}
M.loaded = false
M.status = ""      -- the last result line (touches, load)
M.last = {}        -- [slot] = the last normalised value given to / taken from the plug-in
M.out_q = {}       -- [slot] = true: norns' value changed (or must be given again)
M.applying = false -- true while a value from Live is set in norns (no echo back)
M.hooks = {}       -- [slot] = {name = "set_raw"|"set"}
M.touch_wait = nil -- {seq, slots = {...}}: the request the plug-in is working on
M.ticks = 0
M.again = {}       -- tick numbers at which all mapped values are given again
M.log = function(s) print("LIVE MAP: " .. s) end

-- the system params that can be mapped (number / control / taper / binary toggle only; options, triggers, text, files are not offered), and the short name (12 characters at most) Live and Push 2 show
M.SYS = {
  {"output_level", "out level"}, {"input_level", "in level"}, {"monitor_level", "mon level"}, {"engine_level", "eng level"},
  {"softcut_level", "cut level"}, {"tape_level", "tape level"}, {"headphone_gain", "phones"},
  {"rev_eng_input", "rev eng in"}, {"rev_cut_input", "rev cut in"}, {"rev_monitor_input", "rev mon in"}, {"rev_tape_input", "rev tape in"},
  {"rev_return_level", "rev return"}, {"rev_pre_delay", "rev predelay"}, {"rev_lf_fc", "rev lf fc"}, {"rev_low_time", "rev low time"},
  {"rev_mid_time", "rev mid time"}, {"rev_hf_damping", "rev hf damp"}, {"rev_eq1_freq", "rev eq1 freq"}, {"rev_eq1_level", "rev eq1 lvl"},
  {"rev_eq2_freq", "rev eq2 freq"}, {"rev_eq2_level", "rev eq2 lvl"}, {"rev_level", "rev level"},
  {"comp_mix", "comp mix"}, {"comp_ratio", "comp ratio"}, {"comp_threshold", "comp thresh"}, {"comp_attack", "comp attack"},
  {"comp_release", "comp release"}, {"comp_pre_gain", "comp pre"}, {"comp_post_gain", "comp post"},
  {"cut_input_adc", "cut in adc"}, {"cut_input_eng", "cut in eng"}, {"cut_input_tape", "cut in tape"},
  {"clock_tempo", "tempo"}, {"link_quantum", "link quant"}, {"clock_crow_out_div", "crow out div"}, {"clock_crow_in_div", "crow in div"},
}

local tSEPARATOR, tNUMBER, tOPTION, tCONTROL, tFILE, tTAPER, tTRIGGER, tGROUP, tTEXT, tBINARY = 0, 1, 2, 3, 4, 5, 6, 7, 8, 9

local SYS_SHORT = {}
for _, e in ipairs(M.SYS) do SYS_SHORT[e[1]] = e[2] end

--- the scope of a param id: "sys" for norns' own params (the list above), otherwise the short name of the script that is loaded
local function cur_scope()
  local sn = norns and norns.state and norns.state.shortname
  return (type(sn) == "string") and sn or ""
end
M.cur_scope = cur_scope
function M.scope_of(id) return SYS_SHORT[id] and "sys" or cur_scope() end

---------------------------------------------------------------------------------------------------
-- text <-> map
---------------------------------------------------------------------------------------------------

local function esc(s)
  return (tostring(s):gsub("[\\\t\n\r]", function(c) return c == "\\" and "\\\\" or c == "\t" and "\\t" or c == "\n" and "\\n" or "\\r" end))
end
local function unesc(s)
  return (s:gsub("\\(.)", function(c) return c == "t" and "\t" or c == "n" and "\n" or c == "r" and "\r" or c end))
end

function M.clear_state()
  M.on, M.hint, M.slots = false, false, {}
end

--- text -> state. false when the text is not a map (the state is then empty). An empty text is an empty map.
function M.parse(text)
  M.clear_state()
  if text == nil or text == "" then return true end
  local first = true
  for line in (text .. "\n"):gmatch("(.-)\r?\n") do
    if first then
      first = false
      if line ~= "LM1" then M.clear_state(); return false end
    elseif line ~= "" then
      local f = {}
      for fld in (line .. "\t"):gmatch("(.-)\t") do f[#f + 1] = fld end
      if f[1] == "h" then
        for i = 2, #f do
          if f[i] == "hint=1" then M.hint = true end -- ("on=" is not read: MAPPING starts OFF every time, so nothing is added or followed by accident)
        end
      elseif f[1] == "s" and #f >= 6 then
        local n = math.tointeger(tonumber(f[2]) or -1)
        if n and n >= 1 and n <= M.SLOTS then
          local id = unesc(f[5])
          if f[3] == "M" and id ~= "" then
            M.slots[n] = {state = "M", scope = unesc(f[4]), id = id, name = unesc(f[6]), touched = f[7] == "t"}
          elseif f[3] == "M" or f[3] == "R" then -- (a mapped line without a parameter points at nothing: it is a retired slot)
            M.slots[n] = {state = "R", scope = "", id = "", name = "", touched = false}
          end
        end
      end
    end
  end
  return true
end

function M.serialize()
  local o = {"LM1", "h\ton=0\thint=" .. (M.hint and 1 or 0)} -- (on is never saved)
  for n = 1, M.SLOTS do
    local s = M.slots[n]
    if s then
      o[#o + 1] = table.concat({"s", n, s.state, esc(s.scope or ""), esc(s.id or ""), esc(s.name or ""), s.touched and "t" or "-"}, "\t")
    end
  end
  return table.concat(o, "\n") .. "\n"
end

-- "nothing mapped, switches at the defaults" and "" are the same map
local function canon(text)
  local saved = {M.on, M.hint, M.slots}
  M.on, M.hint, M.slots = false, false, {}
  local ok = M.parse(text)
  local r = text
  if ok then
    if next(M.slots) == nil and not M.on and not M.hint then r = "" else r = M.serialize() end
  end
  M.on, M.hint, M.slots = saved[1], saved[2], saved[3]
  return r
end
M.canon = canon

M.sent_text = nil
--- gives the map to the plug-in (it keeps it in the project) when it changed
function M.save()
  if not (_norns and _norns.companion_lmap_put) then return end
  local t = M.serialize()
  if canon(t) ~= canon(M.sent_text or "") then
    _norns.companion_lmap_put(t)
    M.sent_text = t
  end
end

---------------------------------------------------------------------------------------------------
-- params
---------------------------------------------------------------------------------------------------

local function lookup(id)
  if not (params and params.lookup and params.lookup[id]) then return nil end
  return params:lookup_param(id)
end

local function kind(p)
  if p == nil then return nil end
  if p.t == tCONTROL or p.t == tTAPER or p.t == tNUMBER then return "n" end
  if p.t == tBINARY and p.behavior == "toggle" then return "b" end
  return nil
end

--- why a param is not offered (a short word for the guide line), nil when it is offered
function M.why_not(p)
  if p == nil then return "gone" end
  if kind(p) then return nil end
  local t = p.t
  if t == tOPTION then return "option" elseif t == tFILE then return "file" elseif t == tTRIGGER then return "trigger"
  elseif t == tTEXT then return "text" elseif t == tBINARY then return "button" elseif t == tGROUP then return "group" end
  return "type"
end
M.kind = kind

local function to_norm(p)
  local k = kind(p)
  if p.t == tCONTROL or p.t == tTAPER then return p:get_raw() end
  if p.t == tNUMBER then
    local lo, hi = p.min, p.max
    if hi == lo then return 0 end
    return (p:get() - lo) / (hi - lo)
  end
  if k == "b" then return p:get() > 0 and 1 or 0 end
  return 0
end

local function from_norm(p, v)
  if v < 0 then v = 0 elseif v > 1 then v = 1 end
  if p.t == tCONTROL or p.t == tTAPER then p:set_raw(v)
  elseif p.t == tNUMBER then p:set(math.floor(p.min + v * (p.max - p.min) + 0.5))
  elseif p.t == tBINARY then p:set(v >= 0.5 and 1 or 0) end
end
M.to_norm, M.from_norm = to_norm, from_norm

--- the system params that can be offered now: {id, short, p}
function M.eligible()
  local r = {}
  for _, e in ipairs(M.SYS) do
    local p = lookup(e[1])
    if p and kind(p) then r[#r + 1] = {id = e[1], short = e[2], p = p} end
  end
  return r
end

function M.slot_of(id, scope)
  for n = 1, M.SLOTS do
    local s = M.slots[n]
    if s and s.state == "M" and s.id == id and s.scope == (scope or M.scope_of(id)) then return n end
  end
  return nil
end

function M.counts()
  local m, r, u = 0, 0, 0
  for n = 1, M.SLOTS do
    local s = M.slots[n]
    if s then
      if s.state == "M" then m = m + 1; if not s.touched then u = u + 1 end else r = r + 1 end
    end
  end
  return m, r, u -- mapped, retired, mapped but not yet touched
end

function M.first_free()
  for n = 1, M.SLOTS do if not M.slots[n] then return n end end
  return nil
end

--- unique name: "level", then "level 2", "level 3" (never longer than NAME_MAX)
function M.unique_name(base, except)
  local function taken(nm)
    for n = 1, M.SLOTS do
      local s = M.slots[n]
      if s and s.state == "M" and n ~= except and s.name:lower() == nm:lower() then return true end
    end
    return false
  end
  base = (base:gsub("[%c]", "")):sub(1, M.NAME_MAX)
  if base == "" then base = "param" end
  if not taken(base) then return base end
  for i = 2, 999 do
    local suf = " " .. i
    local nm = base:sub(1, M.NAME_MAX - #suf) .. suf
    if not taken(nm) then return nm end
  end
  return base
end

---------------------------------------------------------------------------------------------------
-- short names (12 characters at most: what Live and Push 2 show)
---------------------------------------------------------------------------------------------------

local COMMON = {"level", "feedback", "frequency", "resonance", "output", "input"}

local function trim(x) return (x:gsub("^%s+", ""):gsub("%s+$", "")) end
local function split_words(x) local w = {}; for a in x:gmatch("%S+") do w[#w + 1] = a end; return w end

--- a long param name -> at most NAME_MAX characters. Steps (each ends the work as soon as the name fits): the script's name at the start is dropped, the common words (level, feedback, frequency,
--- resonance, output, input; never the only word) are dropped, a vowel at the end of a word is dropped (the last word first), then the rest is cut. A name that fits is kept as it is.
function M.shorten(name, prefix)
  local x = trim((tostring(name or ""):gsub("%c", " ")))
  local max = M.NAME_MAX
  if #x <= max then return x end
  if type(prefix) == "string" and prefix ~= "" and #x > #prefix and x:sub(1, #prefix):lower() == prefix:lower() then
    local rest = x:sub(#prefix + 1)
    if rest:match("^[%s_%-:%.>/]") then
      local r2 = trim((rest:gsub("^[%s_%-:%.>/]+", "")))
      if r2 ~= "" then x = r2 end
    end
  end
  if #x <= max then return x end
  local w = split_words(x)
  for _, c in ipairs(COMMON) do
    for i = #w, 1, -1 do
      if #w > 1 and w[i]:lower() == c then
        table.remove(w, i)
        if #table.concat(w, " ") <= max then return table.concat(w, " ") end
      end
    end
  end
  for i = #w, 1, -1 do
    local cut = w[i]
    while #cut > 2 and cut:sub(-1):match("[aeiouAEIOU]") do cut = cut:sub(1, -2) end
    w[i] = cut
    if #table.concat(w, " ") <= max then return table.concat(w, " ") end
  end
  return trim(table.concat(w, " "):sub(1, max))
end

--- the name a param gets in its slot: its own short text when it has one (a field "short"), otherwise the shortened name
function M.default_name(p, scope)
  if type(p.short) == "string" and p.short ~= "" then return (p.short:gsub("%c", ""):sub(1, M.NAME_MAX)) end
  return M.shorten(p.name or p.id or "param", scope ~= "sys" and scope or nil)
end

local wrapped = setmetatable({}, {__mode = "k"}) -- the param objects that carry our wrapper
--- the param a mapped slot points at, when it exists NOW (the slot's script is the loaded one, or it is a system param, and the id is there with a type that is offered)
local function target(s)
  if not (s and s.state == "M") then return nil end
  if s.scope ~= "sys" and s.scope ~= cur_scope() then return nil end
  local p = lookup(s.id)
  if p and kind(p) then return p end
  return nil
end

local function hook(n)
  local s = M.slots[n]
  if not s or s.state ~= "M" or M.hooks[n] then return end
  local p = target(s)
  if not p then return end -- (missing: kept, not hooked)
  local fname = (p.t == tCONTROL or p.t == tTAPER) and "set_raw" or "set"
  if wrapped[p] then M.hooks[n] = {name = fname, p = p}; return end -- (this very object is hooked already)
  local orig = p[fname]
  if type(orig) ~= "function" then return end
  rawset(p, fname, function(self, ...)
    local r = orig(self, ...)
    if not M.applying and M.on then M.out_q[n] = true end
    return r
  end)
  wrapped[p] = n
  M.hooks[n] = {name = fname, p = p}
end

local function unhook(n)
  local h = M.hooks[n]
  if h then rawset(h.p, h.name, nil); wrapped[h.p] = nil; M.hooks[n] = nil end
  M.out_q[n] = nil
  M.last[n] = nil
end

function M.missing(n)
  local s = M.slots[n]
  return (s and s.state == "M" and target(s) == nil) and true or false
end

--- how many mapped slots have no param now, and why: {n = all, script = (their script is not the loaded one), param = (the script is loaded but the id is gone)}
function M.missing_counts()
  local c = {n = 0, script = 0, param = 0}
  for n = 1, M.SLOTS do
    if M.missing(n) then
      c.n = c.n + 1
      if M.slots[n].scope ~= cur_scope() then c.script = c.script + 1 else c.param = c.param + 1 end
    end
  end
  return c
end

---------------------------------------------------------------------------------------------------
-- changes (each saves the map)
---------------------------------------------------------------------------------------------------

function M.set_on(b)
  M.on = b and true or false
  if M.on then
    for n = 1, M.SLOTS do hook(n); if M.slots[n] and M.slots[n].state == "M" then M.out_q[n] = true; M.last[n] = nil end end
  end
  M.save()
end

function M.mark_hint() M.hint = true; M.save() end

M.TEXT_LIMIT = 15000 -- the plug-in keeps the map text only below 16384 bytes: a slot that would pass this is not added

--- adds a param (a system param, or a param of the loaded script) to the lowest free slot. returns slot or nil, reason
function M.add(id)
  if not M.on then return nil, "off" end
  local scope = M.scope_of(id)
  if M.slot_of(id, scope) then return nil, "already" end
  local p = lookup(id)
  if not (p and kind(p)) then return nil, "unknown" end
  local n = M.first_free()
  if not n then return nil, "full" end
  local base = SYS_SHORT[id] or M.default_name(p, scope)
  M.slots[n] = {state = "M", scope = scope, id = id, name = M.unique_name(base, n), touched = false}
  if #M.serialize() > M.TEXT_LIMIT then M.slots[n] = nil; return nil, "text" end
  hook(n)
  M.out_q[n] = true
  M.save()
  return n
end

--- K3 on a mapped row: the slot is emptied and kept (retired); no other param gets it
function M.remove(n)
  local s = M.slots[n]
  if not (s and s.state == "M") then return false end
  unhook(n)
  M.slots[n] = {state = "R", scope = "", id = "", name = "", touched = false}
  M.save()
  return true
end

--- the owner frees a retired slot: it can be used again
function M.free(n)
  local s = M.slots[n]
  if not (s and s.state == "R") then return false end
  M.slots[n] = nil
  M.save()
  return true
end

function M.free_retired()
  local c = 0
  for n = 1, M.SLOTS do
    if M.slots[n] and M.slots[n].state == "R" then M.slots[n] = nil; c = c + 1 end
  end
  if c > 0 then M.save() end
  return c
end

--- every mapped slot is retired (the confirmation is asked by the page)
function M.clear_all()
  local c = 0
  for n = 1, M.SLOTS do
    local s = M.slots[n]
    if s and s.state == "M" then
      unhook(n)
      M.slots[n] = {state = "R", scope = "", id = "", name = "", touched = false}
      c = c + 1
    end
  end
  M.touch_wait = nil
  M.save()
  return c
end

function M.rename(n, name)
  local s = M.slots[n]
  if not (s and s.state == "M") then return false end
  name = M.unique_name(tostring(name or ""), n)
  s.name = name
  s.touched = false -- (Live needs a touch to list the slider under the new name; the names themselves change at once)
  M.save()
  return true
end

---------------------------------------------------------------------------------------------------
-- values and touches (the poll runs every 40 ms from the companion's tick)
---------------------------------------------------------------------------------------------------

local function push_values()
  for n in pairs(M.out_q) do
    local s = M.slots[n]
    local p = s and target(s)
    if p and M.hooks[n] then
      local v = to_norm(p)
      local l = M.last[n]
      if l == nil or math.abs(l - v) > 1e-6 then
        if _norns.companion_lmap_value(n, v) then M.last[n] = v; M.out_q[n] = nil end
      else
        M.out_q[n] = nil
      end
    else
      M.out_q[n] = nil
    end
  end
end

--- the values Live changed: set in norns without an echo back. They are taken out of the plug-in's ring every tick; with mapping off they are thrown away
local function apply_from_live()
  local t = _norns.companion_lmap_poll()
  if not M.on then return end
  for n, v in pairs(t) do
    local s = M.slots[n]
    local p = s and M.hooks[n] and target(s)
    if p then
      M.applying = true
      local ok = pcall(from_norm, p, v)
      M.applying = false
      if ok then
        local nv = to_norm(p)
        M.last[n] = v -- (what Live holds)
        M.from_live = (M.from_live or 0) + 1
        if math.abs(nv - v) > 1e-3 then M.out_q[n] = true end -- (a number that was rounded: Live is told the real value)
      end
    end
  end
end

local READY_TICK = 125 -- about 5 s (40 ms ticks)
local FALLBACK_TICK = 250 -- about 10 s after the start: reported even if no script ever finishes its start-up

--- how many mapped slots have a param now
function M.present_count()
  local c = 0
  for n = 1, M.SLOTS do local s = M.slots[n]; if s and s.state == "M" and target(s) then c = c + 1 end end
  return c
end

--- one line about the map once a script has loaded (the first time: the plug-in is told that norns is ready, from then on a value Live sends is taken as the owner's)
local function report()
  if not M.ready_sent then
    M.ready_sent = true
    _norns.companion_lmap_value(129, 1) -- (slot 129 = the "norns is ready" mark; the plug-in ignores values from Live before it)
  end
  local total = M.counts()
  local here = M.present_count()
  local miss = total - here
  M.loaded_line = "LIVE MAP: " .. here .. " mapped params loaded" .. (miss > 0 and (", " .. miss .. " missing") or "")
  M.log(M.loaded_line .. " (mapping is OFF until it is switched on on the LIVE MAP page)")
  if total > 0 and norns and norns.companion_hint then
    local lines = {"LIVE MAP: " .. here .. " mapped", "params loaded.", "MAPPING IS OFF."}
    if miss > 0 then lines[2] = "loaded, " .. miss .. " missing" end
    pcall(norns.companion_hint, lines, 6)
  end
end

--- a script has finished its start-up (core/script.lua): its params exist now. The slots of this script wake up (when mapping is on norns' values go to Live, again after 1.5 s and 5 s, when the saved params have been applied); the line is said 5 s later
function M.script_ready()
  if not M.loaded then return end
  M.rehook()
  M.again = {M.ticks + 38, M.ticks + READY_TICK}
  M.report_at = M.ticks + READY_TICK
end

function M.tick()
  if not M.loaded then return end
  M.ticks = M.ticks + 1
  apply_from_live()
  if M.on then
    for i, at in ipairs(M.again) do
      if M.ticks >= at then
        table.remove(M.again, i)
        M.rehook() -- (also hooks params that did not exist yet at start)
        for n in pairs(M.hooks) do M.out_q[n] = true; M.last[n] = nil end -- norns' values go to Live again
        break
      end
    end
    push_values()
  end
  if M.report_at and M.ticks >= M.report_at then M.report_at = nil; report() end
  if M.touch_wait then
    local ack, asked, ok, echo, blocked = _norns.companion_lmap_touch_state()
    if ack == M.touch_wait.seq then
      local w = M.touch_wait
      M.touch_wait = nil
      if blocked ~= 0 then
        M.status = blocked == 1 and "touches refused: Live is recording" or "touches refused: no host handler"
      else
        for _, n in ipairs(w.slots) do if M.slots[n] and M.slots[n].state == "M" then M.slots[n].touched = true end end
        M.status = "host OK " .. ok .. " of " .. asked .. ", echo " .. echo
        M.save()
      end
      M.log(M.status)
    end
  end
end

--- touch requests: the plug-in moves each slot's slider a little (Live lists a slider for it) while Configure is on in Live. all = also the ones already touched
function M.send_touches(all)
  local lo, hi, list = 0, 0, {}
  for n = 1, M.SLOTS do
    local s = M.slots[n]
    if s and s.state == "M" and (all or not s.touched) then
      list[#list + 1] = n
      if n <= 64 then lo = lo | (1 << (n - 1)) else hi = hi | (1 << (n - 65)) end
    end
  end
  if #list == 0 then M.status = "nothing to touch"; return nil end
  local seq = _norns.companion_lmap_touch(lo, hi)
  if all then for _, n in ipairs(list) do M.slots[n].touched = false end end
  M.touch_wait = {seq = seq, slots = list}
  M.status = "touching " .. #list .. " slots ..."
  return seq
end

---------------------------------------------------------------------------------------------------
-- start
---------------------------------------------------------------------------------------------------

--- the params were made again (a script was loaded: audio.add_params builds new param objects): hook the new ones; norns' values go to Live again (an unchanged value is not sent)
function M.rehook(sys_end)
  if sys_end then M.sys_count = sys_end end -- (kept even before the map is read: the script's params begin after it)
  if not M.loaded then return end
  for n = 1, M.SLOTS do
    M.hooks[n] = nil
    local s = M.slots[n]
    if s and s.state == "M" and M.on then hook(n); if M.hooks[n] then M.out_q[n] = true end end
  end
end

--- reads the project's map, hooks the mapped params, gives their values to Live (norns wins)
function M.start()
  if not (_norns and _norns.companion_lmap_cap and _norns.companion_lmap_cap()) then return false end
  local text = _norns.companion_lmap_wanted and _norns.companion_lmap_wanted() or ""
  if not M.parse(text or "") then M.log("the project's map text was not a map: starting empty") end
  M.on = false -- MAPPING starts OFF every time
  M.sent_text = text or ""
  M.loaded = true
  M.ticks = 0
  M.again = {38, 125} -- about 1.5 s and 5 s later (40 ms ticks), only when mapping is on: norns' values go to Live again (said again when a script has loaded: script_ready)
  M.report_at = FALLBACK_TICK
  M.ready_sent = false
  return true
end

--- wrap the metro callback once (the id 96 in Lua is the companion's own 40 ms tick)
function M.install()
  if M.installed then return end
  M.installed = true
  local orig = _norns.metro
  _norns.metro = function(idx, stage)
    if idx == 96 then M.tick() else return orig(idx, stage) end
  end
end

---------------------------------------------------------------------------------------------------
-- the script's param tree (the same walk as PARAMS > EDIT: groups, and groups inside groups)
---------------------------------------------------------------------------------------------------

--- the entries under a group (parent = its index in the paramset; nil = the script's own params, after norns' own ones): {idx, id, name, t, p, kind = "grp"|"sp"|"np", why}
-- "sp" can be mapped; "np" cannot (why = a short word); separators and hidden params are left out; a group is listed only when something is in it
function M.children(parent)
  local r = {}
  if not (params and params.count) then return r end
  local first, last
  if parent == nil then first, last = (M.sys_count or 0) + 1, params.count
  else first, last = parent + 1, math.min(params.count, parent + (params:get(parent) or 0)) end
  local i = first
  while i <= last do
    local t = params:t(i)
    local nsub = (t == tGROUP) and (params:get(i) or 0) or 0
    if t ~= tSEPARATOR and params:visible(i) then
      local p = params.params[i]
      local e = {idx = i, id = params:get_id(i), name = params:get_name(i), t = t, p = p}
      if t == tGROUP then
        if nsub > 0 then e.kind = "grp"; r[#r + 1] = e end
      else
        local why = M.why_not(p)
        e.kind = why and "np" or "sp"
        e.why = why
        r[#r + 1] = e
      end
    end
    i = i + nsub + 1
  end
  return r
end

--- is LIVE MAP available here (the SINGLE plug-in's norns)? Always false elsewhere.
function M.available()
  return (_norns and _norns.companion_lmap_cap and _norns.companion_lmap_cap()) and true or false
end

return M
