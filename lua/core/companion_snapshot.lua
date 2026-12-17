--- the snapshot of one plug-in instance's settings (plugin stage P2c, docs: plugin/docs/phase-p2c.md).
-- Only loaded in the plug-in's norns (norns-companion.exe: the C function _norns.companion_snapshot_put exists there and nowhere else).
-- Every 3 s (a metro event with the id 98 that the companion's own thread posts: the metros and clocks of a script end with the script) the files that make up the instance's settings are read; when the text
-- differs from the last one it goes to the plug-in, which keeps it in the project. Settings only, no audio, tape or sample files:
--   dust/data/system.state  (script, mixer, clock, device names)      dust/data/system.mods  (the enabled mods)
--   dust/data/system.display, system.favorites, system.kbd_layout, system.pset
--   dust/data/<script>/*.pset and pset-last.txt  (the loaded script's saved parameters)
--   audio.conf and ui.conf of the instance home
-- Format (the same as plugin comp_snap.h): "VSNAP1\n" then "@@ <length> <relative path>\n<bytes>\n" for every file. The home folder's path inside the text is written @HOME@.
-- @module companion_snapshot

local M = {}

local LIMIT = 180000 -- bytes (the plug-in's shared memory holds 196608)
local last = nil
M.skipped = {}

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
  d = d
  local fixed = {"system.state", "system.mods", "system.display", "system.favorites", "system.kbd_layout", "system.pset"}
  local out = {}
  for _, n in ipairs(fixed) do out[#out + 1] = {"dust/data/" .. n, d .. "/" .. n} end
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

--- the text of the snapshot now (nil when there is nothing to keep)
function M.collect()
  local h = home()
  local parts, size, n = {"VSNAP1\n"}, 7, 0
  M.skipped = {}
  for _, f in ipairs(M.files()) do
    local data = read_all(f[2])
    if data and not data:find("\0", 1, true) then
      if h ~= "" then local pat = h:gsub("%p", "%%%0")
      data = data:gsub(pat, "@HOME@") end
      local piece = "@@ " .. #data .. " " .. f[1] .. "\n" .. data .. "\n"
      if size + #piece <= LIMIT then
        parts[#parts + 1] = piece
        size = size + #piece
        n = n + 1
      else
        M.skipped[#M.skipped + 1] = f[1]
      end
    end
  end
  if n == 0 then return nil end
  return table.concat(parts)
end

--- send the snapshot to the plug-in when it changed
function M.publish()
  if not (_norns and _norns.companion_snapshot_put) then return false end
  local ok, t = pcall(M.collect)
  if not ok or t == nil or t == last then return false end
  last = t
  _norns.companion_snapshot_put(t)
  if #M.skipped > 0 then print("snapshot: too large, left out: " .. table.concat(M.skipped, ", ")) end
  return true
end

--- the tick: wrap the metro callback once (the id 98 in Lua is the companion's own tick)
function M.start()
  if M.started or not (_norns and _norns.companion_snapshot_put) then return end
  M.started = true
  local orig = _norns.metro
  _norns.metro = function(idx, stage)
    if idx == 98 then M.publish() else return orig(idx, stage) end
  end
  M.publish()
end

return M
