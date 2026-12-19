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
local function tap(name, down_only, twice)
  local c = code_of(name)
  if not c then return false end
  ev = {}
  -- (norns' own encoder sensitivity in a script is 2: the first step of a knob only counts, the second one is delivered; so a knob key is pressed twice)
  for _ = 1, (twice and 2 or 1) do
    keyboard.process(1, c, 1)
    if not down_only then keyboard.process(1, c, 0) end
  end
  return true
end

local function make_author(home)
  -- norns' _norns.key / _norns.enc post an event that the main loop delivers a moment later: every key is sent, then its events are read on the next tick
  local steps, bad, ok = {}, {}, 0
  local function expect(name, want, down_only) steps[#steps + 1] = {name = name, want = want, down_only = down_only} end
  local function shift(v) steps[#steps + 1] = {shift = v} end
  expect("2", "k2:1,k2:0"); expect("3", "k3:1,k3:0")
  expect("ENTER", "k3:1,k3:0"); expect("KPENTER", "k3:1,k3:0"); expect("SPACE", "k3:1,k3:0")
  expect("ESC", "k2:1,k2:0"); expect("BACKSPACE", "k2:1,k2:0")
  expect("Q", "e1:-1"); expect("W", "e1:1"); expect("A", "e2:-1"); expect("S", "e2:1"); expect("Z", "e3:-1"); expect("X", "e3:1")
  expect("UP", "e2:-1"); expect("DOWN", "e2:1"); expect("LEFT", "e3:-1"); expect("RIGHT", "e3:1")
  shift(1); expect("W", "e1:5"); expect("A", "e2:-5"); shift(0)
  -- K1 is norns' menu key: a short press opens the menu (the script gets no k1), the next one closes it. Last, so that the other keys reach the script.
  expect("1", "menu:true"); expect("1", "menu:false")
  local function judge(st, got)
    if st.name == "1" then got = "menu:" .. tostring(_menu and _menu.mode) end
    local wn, wd = st.want:match("^e(%d):(-?%d+)$")
    if wn then
      -- the sum of what the script got for that knob: its direction counts; with Shift at least 5 steps
      local sum, other = 0, false
      for en, ed in got:gmatch("e(%d):(-?%d+)") do
        if en == wn then sum = sum + tonumber(ed) else other = true end
      end
      local sign_ok = sum ~= 0 and ((sum < 0) == (tonumber(wd) < 0)) and not other
      local mag_ok = math.abs(tonumber(wd)) < 5 or math.abs(sum) >= 5
      if sign_ok and mag_ok then got = st.want end
    end
    if got == st.want then ok = ok + 1 else bad[#bad + 1] = st.name .. " gave [" .. got .. "] wanted [" .. st.want .. "]" end
  end
  local function finish()
    say("KEYS hardware_keys=" .. tostring(keyboard.hardware_keys))
    say("KEYS ok=" .. ok .. " bad=" .. #bad)
    for _, b in ipairs(bad) do say("KEYS BAD " .. b) end
    local f = io.open(home .. "/main-window.conf", "wb"); if f then f:write("x=40\ny=50\nw=700\nh=420\n"); f:close() end
    f = io.open(home .. "/grid-window.conf", "wb"); if f then f:write("x=7\ny=9\n"); f:close() end
    say("WINDOW written main=" .. tostring(slurp(home .. "/main-window.conf") ~= nil))
    say("AUTHOR DONE")
  end
  local i, last = 0, nil
  -- returns the step function (called once per tick); true when all steps are done
  return function()
    if last then judge(last, table.concat(ev, ",")); last = nil end
    i = i + 1
    local st = steps[i]
    if not st then finish(); return true end
    if st.shift then
      keyboard.process(1, code_of("LEFTSHIFT"), st.shift)
    else
      if tap(st.name, st.down_only, st.want:sub(1, 1) == "e") then last = st else bad[#bad + 1] = st.name .. "(no code)" end
    end
    return false
  end
end

function init()
  local home = os.getenv("HOME") or ""
  if phase == "author" then
    -- the keys act on a script that is up: three seconds after the init (during the init the menu and the script's handlers are not yet in place)
    local n, m, step = 0, metro.init(), nil
    m.time = 0.25
    m.event = function()
      n = n + 1
      if n == 12 then say("KEYS start"); step = make_author(home) end
      if step then
        local okc, done = pcall(step)
        if not okc then say("KEYS ERROR " .. tostring(done)); done = true end
        if done then metro.free(m.id) end
      end
    end
    m:start()
  else
    local m, g = slurp(home .. "/main-window.conf"), slurp(home .. "/grid-window.conf")
    for l in (m or ""):gmatch("[^\r\n]+") do say("WINDOW main line " .. l) end
    for l in (g or ""):gmatch("[^\r\n]+") do say("WINDOW grid line " .. l) end
    say("WINDOW main bytes=" .. tostring(m and #m) .. " grid bytes=" .. tostring(g and #g))
    say("CHECK DONE")
  end
end
