--- the snapshot of one plug-in instance's settings (plugin stage P2c, docs: plugin/docs/phase-p2c.md).
-- Only loaded in the plug-in's norns (norns-companion.exe: the C function _norns.companion_snapshot_put exists there and nowhere else).
-- Every 3 s (a metro event with the id 98 that the companion's own thread posts: the metros and clocks of a script end with the script) the files that make up the instance's settings are read; when the text
-- differs from the last one it goes to the plug-in, which keeps it in the project. Settings only, no audio, tape or sample files:
--   dust/data/system.state  (script, mixer, clock, device names)      dust/data/system.mods  (the enabled mods)
--   dust/data/system.display, system.favorites, system.kbd_layout, system.pset
--   dust/data/<script>/*.pset and pset-last.txt  (the loaded script's saved parameters)
--   audio.conf and ui.conf of the instance home
-- P2d adds two entries that are made live (not read from a file): project-params.txt (the values of the running script's params, which pset was read, and the script they belong to) and project-window.txt (the
-- window's PIN). The companion writes both back into the instance home at its start (always: they are the project's own state); state.resume reads project-params.txt, and when the script is up (its init done and
-- the values quiet) the values are applied the way a pset load applies them. docs: plugin/docs/phase-p2d.md.
-- Format (the same as comp_snap.h): "VSNAP1\n" then "@@ <length> <relative path>\n<bytes>\n" for every file. The text of the files is kept as it is: norns writes the virtual path /home/we in them (virtual_home.lua), which
-- is the same on every computer.
-- @module companion_snapshot

local M = {}

local LIMIT = 180000 -- bytes (the plug-in's shared memory holds 196608)
local PARAMS_REL = "project-params.txt"
local WINDOW_REL = "project-window.txt"
local SETTLE_MIN, SETTLE_MAX = 2, 10 -- seconds after the script's init: the values must be quiet for a check (1 s apart) and this long; the latest it waits
local last = nil
M.skipped = {}
M.pending = nil     -- the project's saved params while they wait for the script's start-up: {text, script, pset_read, pset_last, values = {{id, value}}, t0, ready_t, last}
M.pset_read = nil   -- {script, n}: the pset number this run of the script has read (ParamSet.read, wrapped)
M.pset_carried = nil -- {script, n}: the pset the PROJECT says was loaded (from an earlier run of the script): kept until this run reads one itself, so a project that is reopened and saved again does not lose it (P2e)
M.log = function(s) print("project params: " .. s) end

local function slash(p) return (tostring(p):gsub("\\", "/")) end

local function read_all(path)
  local f = io.open(path, "rb")
  if not f then return nil end
  local d = f:read("*a")
  f:close()
  return d
end

local function home()
  local h = slash(os.getenv("HOME") or _path.home or ""):gsub("/+$", "")
  return h
end

local function list(dir)
  local out = {}
  if _norns.listdir then
    for _, n in ipairs(_norns.listdir(dir) or {}) do out[#out + 1] = n end
  end
  return out
end

--- the files of the settings: a list of {relative path, absolute path}
function M.files()
  local h = home()
  local d = slash(_path.data):gsub("/+$", "")
  local sysd = slash(_path.system or _path.data):gsub("/+$", "") -- the system's files: this instance's own folder in the plug-in (P2e), dust/data elsewhere
  local fixed = {"system.state", "system.mods", "system.display", "system.favorites", "system.kbd_layout", "system.pset"}
  local out = {}
  for _, n in ipairs(fixed) do out[#out + 1] = {"dust/data/" .. n, sysd .. "/" .. n} end -- (the name in the snapshot stays dust/data/system.*: projects of earlier builds are read the same way)
  out[#out + 1] = {"audio.conf", h .. "/audio.conf"}
  out[#out + 1] = {"ui.conf", h .. "/ui.conf"}
  local name = norns and norns.state and norns.state.name or ""
  if type(name) == "string" and name ~= "" and not name:find("%.%.") and not name:find("[:\\]") then
    local sd = d .. "/" .. name
    for _, n in ipairs(list(sd .. "/")) do
      n = n:gsub("/$", "")
      if n:match("%.pset$") or n == "pset-last.txt" then out[#out + 1] = {"dust/data/" .. name .. "/" .. n, sd .. "/" .. n} end
    end
  end
  return out
end

local function is_saved_param(p)
  return p and p.id and p.save and p.t ~= params.tTRIGGER and p.t ~= params.tSEPARATOR
end

--- the values of the running script's params, as a pset would write them (ParamSet:write's rule), with the script, the pset read and the pset last used. nil when no script runs
function M.params_text()
  if not (params and params.params and norns and norns.state) then return nil end
  local script = norns.state.script
  if type(script) ~= "string" or script == "" then return nil end
  local pr = M.pset_read
  if not (pr and pr.script == script) and M.pset_carried and M.pset_carried.script == script then pr = M.pset_carried end
  local lines = {
    "@script " .. script,
    "@pset_read " .. ((pr and pr.script == script and pr.n) and tostring(pr.n) or ""),
    "@pset_last " .. tostring(norns.state.pset_last or ""),
  }
  for _, p in ipairs(params.params) do
    if is_saved_param(p) then
      local ok, v = pcall(p.get, p)
      v = ok and tostring(v) or nil
      if v and not v:find("[\r\n]") then lines[#lines + 1] = '"' .. tostring(p.id):gsub('"', '\\"') .. '": ' .. v end
    end
  end
  return table.concat(lines, "\n") .. "\n"
end

--- the window's PIN (always on top) as a line, or nil when this norns has no window to ask
function M.window_text()
  if not (_norns and _norns.window_pin_get) then return nil end
  local ok, on = pcall(_norns.window_pin_get)
  if not ok then return nil end
  return "pin=" .. ((on == true or on == 1) and "1" or "0") .. "\n"
end

--- the text of the snapshot now (nil when there is nothing to keep)
function M.collect()
  local parts, size, n = {"VSNAP1\n"}, 7, 0
  M.skipped = {}
  local function add(rel, data)
    if data and not data:find("\0", 1, true) then
      local piece = "@@ " .. #data .. " " .. rel .. "\n" .. data .. "\n"
      if size + #piece <= LIMIT then
        parts[#parts + 1] = piece
        size = size + #piece
        n = n + 1
      else
        M.skipped[#M.skipped + 1] = rel
      end
    end
  end
  -- the project's own live state first (it is the part that must not be left out when the folder is large); while the saved params wait for the script, the saved text is kept as it is
  add(PARAMS_REL, M.pending and M.pending.text or M.params_text())
  add(WINDOW_REL, M.window_text())
  for _, f in ipairs(M.files()) do add(f[1], read_all(f[2])) end
  if n == 0 then return nil end
  return table.concat(parts)
end

--- parse the saved params text. nil when it is not one
local function parse_params(text)
  local P = {text = text, values = {}}
  for line in text:gmatch("[^\n]+") do
    local k, v = line:match("^@([%w_]+) ?(.*)$")
    if k == "script" then P.script = v
    elseif k == "pset_read" then P.pset_read = tonumber(v)
    elseif k == "pset_last" then P.pset_last = tonumber(v)
    else
      local id, value = line:match('^"(.-)"%s*:%s*(.*)$')
      if id and value then P.values[#P.values + 1] = {(id:gsub('\\"', '"')), value} end
    end
  end
  if not P.script then return nil end
  return P
end

--- norns' ParamSet.read, wrapped once: it notes which pset number this run of the script has read (the menu's LOAD and params:default() both come through it). Nothing else changes.
function M.install()
  if M.installed then return end
  M.installed = true
  norns.companion_script_ready = M.script_ready
  local ok, PS = pcall(require, "core/paramset")
  if not ok or type(PS) ~= "table" or type(PS.read) ~= "function" then return end
  local orig = PS.read
  PS.read = function(self, filename, silent)
    local n = filename
    if n == nil then n = norns.state.pset_last end
    if type(n) == "string" then
      -- P2e: a path (a script that reads "<data>/<name>-NN.pset" itself) counts when it is a numbered pset of this script's own data folder
      local dir, num = n:match("^(.*)/[^/]*%-(%d+)%.pset$")
      local mine = norns.state.data and tostring(norns.state.data):gsub("/+$", "")
      if dir and mine and slash(dir) == slash(mine) then n = tonumber(num) end
    end
    if type(n) == "number" then M.pset_read = {script = norns.state.script, n = n}; M.pset_carried = nil end
    return orig(self, filename, silent)
  end
end

--- state.resume: the project's saved params (written back by the companion at its start) wait for the script. The file is taken away at once: a later restart or script load never applies it
function M.begin_restore()
  M.pending = nil
  local path = home() .. "/" .. PARAMS_REL
  local d = read_all(path)
  if not d then return false end
  os.remove(path)
  if os.getenv("VERDANDI_P2D_NO_APPLY") then M.log("the saved params are not applied (VERDANDI_P2D_NO_APPLY is set: the control of a CI test, it shows what a reopen was without this)"); return false end
  local P = parse_params(d)
  if not P then M.log("the saved params file was not understood: ignored"); return false end
  P.t0 = util.time()
  if P.pset_read then M.pset_carried = {script = P.script, n = P.pset_read} end
  M.pending = P
  M.log("saved params of " .. P.script .. ": " .. #P.values .. " value(s), pset read: " .. tostring(P.pset_read or "none") .. "; they are applied when the script's start-up is done")
  return true
end

--- nothing to apply (no script is resumed, another script, ...)
function M.abandon(why)
  if not M.pending then return end
  M.log("saved params are not applied: " .. why)
  M.pending = nil
  M.publish(true)
end

local function set_param(p, value)
  if p.t ~= params.tTEXT and tonumber(value) ~= nil then
    if p.t == params.tBINARY then
      if p.behavior ~= "trigger" then p:set(tonumber(value)) end
    else
      p:set(tonumber(value))
    end
  elseif value == "-inf" then p:set(-math.huge)
  elseif value == "inf" then p:set(math.huge)
  else p:set(value) end
end

local function same(a, b)
  if a == b then return true end
  local x, y = tonumber(a), tonumber(b)
  return x ~= nil and y ~= nil and x == y
end

--- apply the saved params the way norns applies a pset load: the pset the project had read (the script's own pset callback runs), then every saved value that is not as saved (the actions run)
function M.apply()
  local P = M.pending
  if not P then return end
  M.pending = nil
  if norns.state.script ~= P.script then M.log("not applied: another script is loaded now"); M.publish(true); return end
  local did_pset, set, same_n, failed = "none", 0, 0, 0
  if P.pset_read then
    local pr = M.pset_read
    if pr and pr.script == P.script and pr.n == P.pset_read then
      did_pset = "read " .. P.pset_read .. " by the script itself"
    else
      local f = norns.state.data .. norns.state.shortname .. "-" .. string.format("%02d", P.pset_read) .. ".pset"
      if util.file_exists(f) then
        local ok, err = pcall(function() params:read(P.pset_read) end)
        did_pset = "read " .. P.pset_read .. (ok and "" or (" (its callback failed: " .. tostring(err) .. ")"))
        norns.state.pset_last = P.pset_read
      else
        did_pset = "pset " .. P.pset_read .. " is NOT FOUND (" .. f .. "): not loaded, the saved values below are still applied"
        if _norns.companion_note then _norns.companion_note("project params: the pset " .. P.pset_read .. " of " .. norns.state.shortname .. " is not on this computer (" .. f .. "); only the saved parameter values are applied") end
      end
    end
  elseif P.pset_last and not (M.pset_read and M.pset_read.script == P.script) then
    -- the project has no record of a load (it was saved by a build that did not record it, or the pset was loaded in an earlier run): the pset last loaded or written (pset-last.txt) is read, as the script's own default would. Only the values saved in the project win over it
    local f = norns.state.data .. norns.state.shortname .. "-" .. string.format("%02d", P.pset_last) .. ".pset"
    if util.file_exists(f) then
      local ok, err = pcall(function() params:read(P.pset_last) end)
      did_pset = "read " .. P.pset_last .. " (the last one used: the project had no record of a load)" .. (ok and "" or (" (its callback failed: " .. tostring(err) .. ")"))
    end
  end
  if P.pset_last and P.pset_last ~= norns.state.pset_last then
    norns.state.pset_last = P.pset_last
    local fd = io.open(norns.state.data .. "pset-last.txt", "w")
    if fd then fd:write(tostring(P.pset_last)); fd:close() end
  end
  local saved = {}
  for _, kv in ipairs(P.values) do saved[kv[1]] = kv[2] end
  for _, p in ipairs(params.params) do
    local v = is_saved_param(p) and saved[p.id]
    if v then
      local ok, cur = pcall(p.get, p)
      if ok and same(tostring(cur), v) then same_n = same_n + 1
      else
        local ok2, err = pcall(set_param, p, v)
        if ok2 then set = set + 1 else failed = failed + 1; M.log("could not set " .. tostring(p.id) .. ": " .. tostring(err)) end
      end
    end
  end
  M.log("applied to " .. P.script .. ": pset " .. did_pset .. "; " .. set .. " value(s) set, " .. same_n .. " already as saved" .. (failed > 0 and (", " .. failed .. " failed") or ""))
  M.publish(true)
end

--- Script.init of norns calls this when the script's own init has returned (the hook is set by install())
function M.script_ready()
  local P = M.pending
  if not P then return end
  if norns.state.script ~= P.script then return M.abandon("another script is loaded") end
  P.ready_t = util.time()
  P.last = nil
end

--- one check of the waiting params (every tick): apply when init is done, SETTLE_MIN s have passed and the values did not change since the check before; at the latest SETTLE_MAX s after init
function M.step()
  local P = M.pending
  if not P then return end
  if norns.state.script ~= P.script then return M.abandon("another script is loaded") end
  local t = util.time()
  if not P.ready_t then return end -- no end to the wait: while the script has not finished its start-up (an engine that does not load) the saved values stay in the snapshot
  local cur = M.params_text()
  if t - P.ready_t >= SETTLE_MAX or (t - P.ready_t >= SETTLE_MIN and cur == P.last) then
    M.apply()
  else
    P.last = cur
  end
end

--- send the snapshot to the plug-in when it changed (force: also when the text is the same as the last one sent)
function M.publish(force)
  if not (_norns and _norns.companion_snapshot_put) then return false end
  local ok, t = pcall(M.collect)
  if not ok or t == nil or (t == last and not force) then return false end
  last = t
  _norns.companion_snapshot_put(t)
  if #M.skipped > 0 then print("snapshot: too large, left out: " .. table.concat(M.skipped, ", ")) end
  return true
end

M.ticks = 0
--- the tick (1 s): the saved params wait for the script; the snapshot is made every third tick
function M.tick()
  M.ticks = M.ticks + 1
  if M.pending then pcall(M.step) end
  if M.ticks % 3 == 0 then M.publish() end
end

--- wrap the metro callback once (the id 98 in Lua is the companion's own tick)
function M.start()
  M.install()
  if M.started or not (_norns and _norns.companion_snapshot_put) then return end
  M.started = true
  local orig = _norns.metro
  _norns.metro = function(idx, stage)
    if idx == 98 then M.tick() else return orig(idx, stage) end
  end
  M.publish()
end

return M
