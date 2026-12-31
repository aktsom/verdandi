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
M.pset_used = nil    -- {script, n}: the pset the owner LAST USED in this script, loaded or saved (P2f). Only what happens after the script's start-up counts: the script's own default read at start is not a use. Carried by the project
M.inited = nil       -- the script whose start-up (init) is done; reset when a script is loaded (norns.companion_script_loading, called from core/script.lua)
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
  -- P2f: where the owner left the norns window (size and place), the grid and the arc window: the standalone's own files, kept by the project so that a reopened project looks as it was left (the working folder is a borrowed one)
  for _, n in ipairs({"main-window.conf", "grid-window.conf", "arc-window.conf"}) do out[#out + 1] = {n, h .. "/" .. n} end
  -- P2l: the look of the box (box.conf: style and colours) and the MIDI MAP settings (midimap.conf: the DEVICE rows too) belong to the instance: the project keeps them (P2k kept them for a restart only)
  -- MIDI PORTS step 1: the output ports this instance switched on (midi_outputs.conf) are part of the project too
  for _, n in ipairs({"box.conf", "midimap.conf", "midi_outputs.conf"}) do out[#out + 1] = {n, h .. "/" .. n} end
  -- P2k: for a restart of the companion only (the plug-in never writes "restart/" entries into the project): the detached screen's place (a window position belongs to the computer)
  out[#out + 1] = {"restart/screen-window.conf", h .. "/screen-window.conf"}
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
    "@pset_used " .. ((M.pset_used and M.pset_used.script == script) and tostring(M.pset_used.n) or ""),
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

--- MIDI PORTS step 1: what the project snapshot holds of the output ports (midi_outputs.conf), said in companion-test.log when it changes: the plug-in saves the newest snapshot with the Live project
local outputs_said = false
function M.note_outputs(text)
  local list = {}
  for line in tostring(text or ""):gmatch("[^\r\n]+") do
    local v = line:match("^on=(.+)$")
    if v then list[#list + 1] = "'" .. v .. "'" end
  end
  local now = text and ("midi_outputs.conf is in the project snapshot with " .. #list .. " port(s) on: " .. (#list > 0 and table.concat(list, ", ") or "none")) or "midi_outputs.conf is not in the project snapshot (no file: no port was ever switched on in this instance)"
  if now == outputs_said then return end
  outputs_said = now
  if _norns and _norns.companion_midi_log then _norns.companion_midi_log("project snapshot: " .. now .. " (the plug-in saves this with the Live project)") end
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
  M.note_outputs(read_all(home() .. "/midi_outputs.conf"))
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
    elseif k == "pset_used" then P.pset_used = tonumber(v)
    else
      local id, value = line:match('^"(.-)"%s*:%s*(.*)$')
      if id and value then P.values[#P.values + 1] = {(id:gsub('\\"', '"')), value} end
    end
  end
  if not P.script then return nil end
  return P
end

local draw_banner -- (P2f, defined below)

--- norns' ParamSet.read, wrapped once: it notes which pset number this run of the script has read (the menu's LOAD and params:default() both come through it). Nothing else changes.
function M.install()
  if M.installed then return end
  M.installed = true
  norns.companion_script_ready = M.script_ready
  local ok, PS = pcall(require, "core/paramset")
  if not ok or type(PS) ~= "table" or type(PS.read) ~= "function" then return end
  norns.companion_script_loading = function() M.inited = nil; M.warning = nil; M.banner = nil end
  norns.companion_warn = M.warn
  norns.companion_hint = M.hint
  if type(_norns.screen_update) == "function" and not M.screen_wrapped then
    M.screen_wrapped = true
    local orig_su = _norns.screen_update
    _norns.screen_update = function(...)
      if M.banner then pcall(draw_banner) end
      return orig_su(...)
    end
  end
  local function number_of(self, n)
    if type(n) == "string" then
      -- P2e: a path (a script that reads "<data>/<name>-NN.pset" itself) counts when it is a numbered pset of this script's own data folder
      local dir, num = n:match("^(.*)/[^/]*%-(%d+)%.pset$")
      local mine = norns.state.data and tostring(norns.state.data):gsub("/+$", "")
      if dir and mine and slash(dir) == slash(mine) then n = tonumber(num) end
    end
    return n
  end
  local function used(n)
    -- P2f: the pset last used = the last one read or written after the script's start-up (the menu's LOAD and SAVE, a script's own buttons). The default the script reads in its init is not a use
    if type(n) == "number" and M.inited == norns.state.script then M.pset_used = {script = norns.state.script, n = n} end
  end
  local orig = PS.read
  PS.read = function(self, filename, silent)
    local n = filename
    if n == nil then n = norns.state.pset_last end
    n = number_of(self, n)
    if type(n) == "number" then M.pset_read = {script = norns.state.script, n = n}; M.pset_carried = nil; used(n) end
    return orig(self, filename, silent)
  end
  local orig_w = PS.write
  if type(orig_w) == "function" then
    PS.write = function(self, filename, name)
      used(number_of(self, filename))
      return orig_w(self, filename, name)
    end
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
  if P.pset_used then M.pset_used = {script = P.script, n = P.pset_used} end
  M.pending = P
  M.log("saved params of " .. P.script .. ": " .. #P.values .. " value(s), pset read: " .. tostring(P.pset_read or "none") .. ", pset last used: " .. tostring(P.pset_used or P.pset_last or "none") .. "; they are applied when the script's start-up is done")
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
  local function pset_file(n) return norns.state.data .. norns.state.shortname .. "-" .. string.format("%02d", n) .. ".pset" end
  -- P2f: the pset to bring back is the one LAST USED (loaded or saved), not the last one read. The project of an earlier build has no such record: then norns' own "last used" (pset-last.txt) wins when its file is there, else the pset the project had read
  local want, why, recorded
  if P.pset_used then want, why, recorded = P.pset_used, "the last one used", true
  elseif P.pset_last and P.pset_read and P.pset_last ~= P.pset_read and util.file_exists(pset_file(P.pset_last)) then want, why = P.pset_last, "the last one used (the project of an earlier build had read " .. P.pset_read .. ")"
  elseif P.pset_read then want, recorded = P.pset_read, true
  elseif P.pset_last then want, why = P.pset_last, "the last one used: the project had no record of a load" end
  if want then
    local pr = M.pset_read
    local f = pset_file(want)
    if not util.file_exists(f) then
      if recorded then
        did_pset = want .. " is NOT FOUND (" .. f .. "): not loaded, the saved values below are still applied"
        if _norns.companion_note then _norns.companion_note("project params: the pset " .. want .. " of " .. norns.state.shortname .. " is not on this computer (" .. f .. "); only the saved parameter values are applied") end
      end
    elseif pr and pr.script == P.script and pr.n == want then
      did_pset = "read " .. want .. " by the script itself"
    else
      local ok, err = pcall(function() params:read(want) end)
      did_pset = "read " .. want .. (why and (" (" .. why .. ")") or "") .. (ok and "" or (" (its callback failed: " .. tostring(err) .. ")"))
    end
    if util.file_exists(f) then
      norns.state.pset_last = want
      M.pset_used = {script = P.script, n = want}
    end
  end
  local last = (want and util.file_exists(pset_file(want))) and want or P.pset_last
  if last and last ~= tonumber(norns.state.pset_last) then
    norns.state.pset_last = last
  end
  if last then
    local fd = io.open(norns.state.data .. "pset-last.txt", "w")
    if fd then fd:write(tostring(last)); fd:close() end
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
  M.inited = norns.state.script -- (P2f) from now on a pset read or written is a "use"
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

--- P2f: "this script already runs in another instance" on the norns screen. Set by core/script.lua (norns.companion_warn) when the main script is loaded and another instance runs the same one; shown over the screen for BANNER_S seconds once the script's start-up is done (or 6 s after the load when it never finishes), then the script's own screen is drawn again. The script still loads and runs: nothing here stops it
local BANNER_S = 12
function M.warn(name, others)
  local plural = others == 1 and "INSTANCE:" or ("INSTANCES (" .. others .. "):")
  M.warning = {script = norns.state.script, t0 = util.time(), lines = {"THIS SCRIPT ALREADY RUNS", "IN ANOTHER " .. plural, "SAVES MAY OVERWRITE"}}
  M.banner = nil
  M.log("WARNING: " .. tostring(name) .. " is already running in " .. others .. " other instance(s); it runs here too, what is saved last stays")
end

draw_banner = function()
  local b = M.banner
  if not (b and screen and screen.rect) then return end
  screen.save()
  screen.font_face(1)
  screen.font_size(8)
  screen.level(15)
  screen.rect(0, 38, 128, 26)
  screen.fill()
  screen.level(0)
  for i, t in ipairs(b.lines) do
    screen.move(3, 38 + i * 8)
    screen.text(t)
  end
  screen.restore()
end

local function redraw_script()
  if _menu and _menu.mode then if _menu.redraw then _menu.redraw() end
  elseif type(redraw) == "function" then redraw() end
end

--- P2h: a short box on the norns screen (the same box as the warning above), for `seconds` seconds, drawn at once. Used for Ctrl+S in the norns window (core/keyboard.lua): Live never sees that key
function M.hint(lines, seconds)
  M.warning = nil
  M.banner = {lines = lines, t_end = util.time() + (seconds or 5)}
  pcall(redraw_script)
end

function M.banner_step()
  local W, t = M.warning, util.time()
  if W and not M.banner then
    if norns.state.script ~= W.script then M.warning = nil
    elseif M.inited == W.script or t - W.t0 >= 6 then
      M.banner = {lines = W.lines, t_end = t + BANNER_S}
      M.warning = nil
      pcall(redraw_script)
    end
  elseif M.banner and t >= M.banner.t_end then
    M.banner = nil
    pcall(redraw_script) -- the script's own picture is back
  end
end

M.ticks = 0
--- the tick (1 s): the saved params wait for the script; the snapshot is made every third tick
-- S3: the levels of the MIX page (and PARAMS > LEVELS) live in norns.state.mix and reach system.state only when norns saves its state (a script load, a restart). The project keeps system.state, so a
-- level the owner sets is written there as soon as it changes (checked on every tick, three in a second or so), and the next snapshot carries it.
local function mix_key()
  local m = norns and norns.state and norns.state.mix
  if not m then return nil end
  return table.concat({tostring(m.output), tostring(m.input), tostring(m.monitor), tostring(m.engine), tostring(m.cut), tostring(m.tape), tostring(m.voice_out)}, ",") -- (version 11: the SINGLE plug-in's "voice outputs" lives here too; in every other plug-in it stays nil: the key never changes for them)
end
function M.mix_check()
  local k = mix_key()
  if k and M.mix_seen and k ~= M.mix_seen and not M.pending and norns.state.save_state then pcall(norns.state.save_state) end
  if k then M.mix_seen = k end
end

function M.tick()
  M.ticks = M.ticks + 1
  pcall(M.mix_check)
  if M.warning or M.banner then pcall(M.banner_step) end
  if M.pending then pcall(M.step) end
  if M.ticks == 5 then pcall(M.after_start) end
  if M.ticks > 2 then pcall(function() local S = require("core/midimap_settings"); if S.port_poll then S.port_poll() end end) end -- P2m: the "port missing" note comes and goes
  if M.ticks % 3 == 0 then M.publish() end
end

--- P2l: a few seconds after the start (the MIDI ports of the system have been listed, the window is up): the box's look is told to the window once more (an event at the very start can be lost: the style and the
--- colours of the box were not kept by a restart), and a MIDI port that was saved with this instance and is not here goes back to "Verdandi host" (core/midimap_settings.lua host_ports_check)
function M.after_start()
  local ok, B = pcall(require, "core/box_settings")
  if ok and type(B) == "table" and B.apply then
    B.apply()
    print("box look told to the window again: style " .. tostring(B.state and B.state.style) .. ", preset " .. tostring(B.state and B.state.preset))
  end
  local ok2, S = pcall(require, "core/midimap_settings")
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
