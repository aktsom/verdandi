-- plugin stage P2f, CI only: what a real norns of the plug-in does with the computer keyboard and with the window files. VERDANDI_P2F_PHASE=author | check.
--   keys    every key of the standalone's mapping (lua/core/keyboard.lua, NORNS_HARDWARE_KEYS) is sent through keyboard.process, the function norns' window code calls for a key. Lines "P2F KEYS ..."
--   window  author: the files of the window's size and place are written into the norns home (the standalone's own files); check: they are read back (after the project was reopened in a fresh working folder). Lines "P2F WINDOW ..."
local phase = os.getenv("VERDANDI_P2F_PHASE") or "author"
local function say(s) print("P2F " .. s) end
local ev = {}
function key(n, z) ev[#ev + 1] = "k" .. n .. ":" .. z end
function enc(n, d) ev[#ev + 1] = "e" .. n .. ":" .. d end
local function slurp(p) local f = io.open(p, "rb"); if not f then return nil end local d = f:read("*a"); f:close(); return d end
local function code_of(name) for c, n in pairs(keyboard.codes) do if n == name then return c end end end
local function tap(name, down_only)
  local c = code_of(name)
  if not c then return false end
  ev = {}
  keyboard.process(1, c, 1)
  if not down_only then keyboard.process(1, c, 0) end
  return true
end

function init()
  local home = os.getenv("HOME") or ""
  if phase == "author" then
    say("KEYS hardware_keys=" .. tostring(keyboard.hardware_keys))
    local bad, ok = {}, 0
    local function expect(name, want, down_only)
      if not tap(name, down_only) then bad[#bad + 1] = name .. "(no code)"; return end
      -- (the encoders have norns' own acceleration: the direction counts, and with Shift at least 5 steps)
      local got = table.concat(ev, ",")
      local en, ed = got:match("^e(%d):(-?%d+)$")
      if en then
        local d = tonumber(ed)
        local wn, wd = want:match("^e(%d):(-?%d+)$")
        local sign_ok = wn == en and ((d < 0) == (tonumber(wd) < 0)) and d ~= 0
        local mag_ok = math.abs(tonumber(wd)) < 5 or math.abs(d) >= 5
        got = (sign_ok and mag_ok) and want or got
      end
      if got == want then ok = ok + 1 else bad[#bad + 1] = name .. " gave [" .. got .. "] wanted [" .. want .. "]" end
    end
    -- keys: 1 2 3 = K1 K2 K3, enter / space = K3, esc / backspace = K2
    expect("1", "k1:1,k1:0"); expect("2", "k2:1,k2:0"); expect("3", "k3:1,k3:0")
    expect("ENTER", "k3:1,k3:0"); expect("KPENTER", "k3:1,k3:0"); expect("SPACE", "k3:1,k3:0")
    expect("ESC", "k2:1,k2:0"); expect("BACKSPACE", "k2:1,k2:0")
    -- encoders: Q/W A/S Z/X (one step, a release does nothing)
    expect("Q", "e1:-1"); expect("W", "e1:1"); expect("A", "e2:-1"); expect("S", "e2:1"); expect("Z", "e3:-1"); expect("X", "e3:1")
    -- the arrows turn E2 (up/down) and E3 (left/right) in a script
    expect("UP", "e2:-1"); expect("DOWN", "e2:1"); expect("LEFT", "e3:-1"); expect("RIGHT", "e3:1")
    -- shift = 5 steps
    keyboard.process(1, code_of("LEFTSHIFT"), 1)
    expect("W", "e1:5"); expect("A", "e2:-5")
    keyboard.process(1, code_of("LEFTSHIFT"), 0)
    say("KEYS ok=" .. ok .. " bad=" .. #bad)
    for _, b in ipairs(bad) do say("KEYS BAD " .. b) end
    -- the window files of the standalone (size and place): the plug-in must keep them in the project
    local f = io.open(home .. "/main-window.conf", "wb"); if f then f:write("x=40\ny=50\nw=700\nh=420\n"); f:close() end
    f = io.open(home .. "/grid-window.conf", "wb"); if f then f:write("x=7\ny=9\n"); f:close() end
    say("WINDOW written main=" .. tostring(slurp(home .. "/main-window.conf") ~= nil))
    say("AUTHOR DONE")
  else
    local m, g = slurp(home .. "/main-window.conf"), slurp(home .. "/grid-window.conf")
    say("WINDOW main=" .. tostring(m and m:gsub("\n", "|")))
    say("WINDOW grid=" .. tostring(g and g:gsub("\n", "|")))
    say("CHECK DONE")
  end
end
