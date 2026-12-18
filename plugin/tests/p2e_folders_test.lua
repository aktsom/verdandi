-- plugin stage P2e, CI only: what a real norns of the plug-in sees of the shared folders. VERDANDI_P2D_ID is the instance's id (set by the CI step).
-- It writes into the shared script data (a pset through the real ParamSet:write, a file of its own), claims recording names in the shared tape folder, and says where the system's own files are.
local id = os.getenv("VERDANDI_P2D_ID") or "unknown"
local function say(s) print("P2E FOLDERS " .. s) end
local function exists(p) local f = io.open(p, "rb"); if f then f:close(); return true end return false end
local function put(p, t) local f = io.open(p, "wb"); if f then f:write(t); f:close(); return true end return false end

function init()
  say("data=" .. tostring(_path.data))
  say("system=" .. tostring(_path.system))
  say("tape=" .. tostring(_path.tape))
  say("script-data=" .. tostring(norns.state.data))
  say("system.state-in-data=" .. (exists(_path.data .. "system.state") and "yes" or "no"))
  say("system.mods-path=" .. tostring(_path.enabled_mods))
  say("claim-replace-functions=" .. tostring(_norns.companion_claim ~= nil and _norns.companion_claim_tape ~= nil and _norns.companion_replace ~= nil))
  -- two recordings that ask for the same name: the first gets it, the second gets date, time and a counter
  local a = _norns.companion_claim_tape(_path.tape .. "0001.wav")
  local b = _norns.companion_claim_tape(_path.tape .. "0001.wav")
  say("tape claim 1=" .. a)
  say("tape claim 2=" .. b)
  say("tape names differ=" .. tostring(a ~= b))
  say("tape plain=" .. tostring(a == _path.tape .. "0001.wav") .. "," .. tostring(b == _path.tape .. "0001.wav"))
  put(_path.tape .. "tape-of-" .. id .. ".txt", "a recording of " .. id)
  -- script data: a file of this instance and a pset written through the real ParamSet:write (temporary name, then replaced)
  put(_path.data .. "p2e-shared-" .. id .. ".txt", "data of " .. id)
  params:add_number("p2e_value", "p2e value", 0, 100, tonumber(string.sub(id, -2), 16) % 100)
  params:write(7, "p2e " .. id)
  local pset = norns.state.data .. norns.state.shortname .. "-07.pset"
  say("pset written=" .. tostring(exists(pset)))
  say("pset tmp left=" .. tostring(exists(pset .. ".tmp")))
  local f = io.open(pset, "rb")
  if f then local t = f:read("*a"); f:close(); say("pset text=" .. t:gsub("\n", "|")) end
  say("DONE " .. id)
end
