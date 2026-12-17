-- plugin stage P2d, CI only: what an instance sees of the sample library and where its tape goes. VERDANDI_P2D_ID is the instance's id (set by the CI step; the script cannot see the real folder names).
local id = os.getenv("VERDANDI_P2D_ID") or "unknown"
local function say(s) print("P2D FOLDERS " .. s) end
local function exists(p) local f = io.open(p, "rb"); if f then f:close(); return true end return false end
local function put(p, t) local f = io.open(p, "wb"); if f then f:write(t); f:close(); return true end return false end

function init()
  say("tape=" .. tostring(_path.tape))
  say("audio=" .. tostring(_path.audio))
  say("library-sample=" .. (exists(_path.audio .. "library-sample.txt") and "yes" or "no"))
  say("tape written=" .. tostring(put(_path.tape .. "tape-of-" .. id .. ".txt", "a recording of " .. id)))      -- what a tape recording does: a file in _path.tape
  say("sample written=" .. tostring(put(_path.audio .. "sample-from-" .. id .. ".txt", "a sample from " .. id))) -- a file the owner (or a script) puts into the library
  say("DONE " .. id)
end
