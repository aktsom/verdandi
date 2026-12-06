-- SYSTEM > CLEAN UP (lua/core/menu/cleanup.lua, docs/port/clean-layout.md section 3), against the real linux/tidy.sh on a fixture norns home. run from the repo root:
--   NORNS_HOME=<fixture> NORNS_TIDY=linux/tidy.sh lua5.3 linux/tests/cleanup_page_test.lua
-- the rules: every group is one line with a size; nothing is changed without a confirmation (K3 = yes, K2 = no); the age row is the only thing that deletes;
-- restore puts an item back; your scripts, samples, data and settings are never touched; the page is in SYSTEM's list on a computer only
local home = assert(os.getenv("NORNS_HOME"), "NORNS_HOME")
local tidy = assert(os.getenv("NORNS_TIDY"), "NORNS_TIDY")
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path

local function sh(cmd) local h = io.popen(cmd .. " 2>&1"); local out = h:read("a"); h:close(); return out end
local function put(path, text) local f = assert(io.open(path, "w")); f:write(text); f:close() end
local function exists(path) local f = io.open(path); if f then f:close() return true end return false end
local function slurp(path) local f = io.open(path); if not f then return nil end local c = f:read("a"); f:close(); return c end

-- the fixture
os.execute(string.format("rm -rf '%s/disabled' '%s/logs' '%s/cache' '%s/.plugin-fix'; mkdir -p '%s/dust/code/a' '%s/logs/crash' '%s/cache/x' '%s/x/folder'", home, home, home, home, home, home, home, home))
put(home .. "/dust/code/a/a.lua", "print(1)\n")
put(home .. "/audio.conf", "rate=48000\n")
put(home .. "/ui.conf", "brightness=1.0\n")
put(home .. "/x/folder/plug.so", "so")
for _, f in ipairs({"norns.1.log", "norns.2.log", "sclang.1.log"}) do put(home .. "/logs/" .. f, string.rep("l", 2000)) end
put(home .. "/logs/norns.log", "current")
put(home .. "/logs/crash/crash-1000-1.txt", "c")
put(home .. "/logs/crash/crash-2000-1.txt", "c")
sh("touch -d '200 days ago' '" .. home .. "/logs/norns.2.log' '" .. home .. "/logs/crash/crash-1000-1.txt' '" .. home .. "/audio.conf'")
put(home .. "/.plugin-fix", home .. "/x/folder\twrong-architecture plug-in (32-bit ARM) on x86_64\n")
local function user_state() return sh("cd '" .. home .. "' && find dust audio.conf ui.conf -type f -exec md5sum {} + | sort") end
local before = user_state()

local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end

-- the menu environment
local texts = {}
screen = {clear = function() texts = {} end, level = function() end, move = function() end, update = function() end, text = function(s) texts[#texts + 1] = s end,
  text_right = function(s) texts[#texts + 1] = s end, text_extents = function(s) return #s * 5 end}
local pushed, redraws = {}, 0
_menu = {redraw = function() redraws = redraws + 1 end, set_page = function(p) pushed[#pushed + 1] = p end}
norns = {none = function() end}
util = {
  clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end,
  -- the real util.os_capture (lua/lib/util.lua): without raw the output is scrubbed to ONE line
  os_capture = function(cmd, raw) local h = io.popen(cmd); local s = h:read("a"); h:close(); if raw then return s end s = s:gsub("^%s+", ""):gsub("%s+$", ""):gsub("[\n\r]+", " "); return s end,
}
package.loaded.util = util
local function shown(s) for _, t in ipairs(texts) do if t:find(s, 1, true) then return true end end return false end


-- the platform: the fix is for Linux and Windows; on the Mac the page is as before
local platform = os.getenv("NORNS_PLATFORM")
if platform ~= "linux" and platform ~= "windows" then
  print("cleanup_age_keys_test: skipped (" .. tostring(platform) .. ": the Mac page is unchanged)")
  os.exit(0)
end

-- the debounce timer (metro 34): a fake one that is fired by hand
local timers = {}
package.loaded['core/metro'] = setmetatable({}, {__index = function(t, k)
  timers[k] = timers[k] or {running = false, start = function(self) self.running = true end, stop = function(self) self.running = false end}
  return timers[k]
end})
norns.menu = {status = function() return false end}
local function fire()
  local t = timers[34]
  if t and t.running then t.running = false; t.event() end
end

-- count the scans: every util.os_capture is one run of linux/tidy.sh (it walks disabled/, logs/, the seeded packs and cache/)
local scans = 0
local real = util.os_capture
util.os_capture = function(cmd, raw) scans = scans + 1 return real(cmd, raw) end
package.loaded.util = util
local page = dofile("lua/core/menu/cleanup.lua")
page.init()
page.pos = #page.rows
local function age() return page.rows[#page.rows].label end
local function right() return page.rows[#page.rows].right end

-- the keyboard keys + and - (EQUAL, MINUS) reach the page through _menu.keycode: penc(3, value) and penc(3, -value); a press is value 1, a release 0, an auto-repeat 2
-- (lua/core/menu.lua "parameter change with +/-"; ui.lua says it plainly: "a release of the - and = keys arrives as 0 and changes nothing")
local function key(c, value) local d = (c == "EQUAL") and value or -value page.enc(3, d) end

local a0 = age()
scans, redraws = 0, 0
key("EQUAL", 1); local a1 = age()   -- press: one step up
check(a1 ~= a0, "a press of = steps the age up (" .. a0 .. " -> " .. a1 .. ")")
check(scans == 0, "a step does not scan (" .. scans .. " runs of tidy.sh)")
check(right() == "...", "the count is on its way: the row shows ... until it is there (" .. tostring(right()) .. ")")
local rd = redraws
key("EQUAL", 0); local a2 = age()   -- release: must change nothing
check(a2 == a1, "the release of = changes nothing (is '" .. a2 .. "', was '" .. a1 .. "')")
check(scans == 0 and redraws == rd, "a release scans nothing and redraws nothing")
fire()
check(scans == 1, "the count comes once, after the pause (" .. scans .. " runs)")
check(right() ~= "..." and right():find("item", 1, true) ~= nil, "the row has its count: " .. tostring(right()))

local b0 = age()
key("MINUS", 1); local b1 = age()
key("MINUS", 0); local b2 = age()
check(b1 ~= b0 and b2 == b1, "- goes one step down and its release changes nothing ('" .. b0 .. "' '" .. b1 .. "' '" .. b2 .. "')")
fire()

-- a held key: a press, 20 auto-repeats (value 2), a release: one scan in the end, and the age ends at 365
page.age = 2; page.init(); page.pos = #page.rows
scans = 0
key("EQUAL", 1) for _ = 1, 20 do key("EQUAL", 2) end key("EQUAL", 0)
check(scans == 0, "a held key scans nothing while it is held (" .. scans .. " runs for 22 events)")
fire()
check(scans == 1, "one scan after the last step (" .. scans .. ")")
check(age():find("365", 1, true) ~= nil, "a held = ends at the last age, 365 (is '" .. age() .. "')")
check(page.older_n ~= nil, "the count is kept for the question")

-- the encoder (E3): one step per detent; a delta of 0 does nothing and scans nothing
page.age = 2; page.init(); page.pos = #page.rows
scans = 0
page.enc(3, 0)
check(scans == 0 and age():find("90", 1, true), "an E3 of 0 does nothing and scans nothing (" .. scans .. " runs, '" .. age() .. "')")
page.enc(3, 1) page.enc(3, 1)
check(age():find("365", 1, true) and scans == 0, "two detents: 365 and no scan yet")
fire()
check(scans == 1, "one scan for two detents")

-- K3 on REMOVE with a count still on its way: the question has the fresh count, and the removal runs the real tidy as before
page.age = 2; page.init(); page.pos = #page.rows
put(home .. "/logs/norns.4.log", string.rep("l", 100))
sh("touch -d '400 days ago' '" .. home .. "/logs/norns.4.log'")
page.enc(3, 1) page.enc(3, 1) -- 365 days, count pending
scans = 0
page.key(3, 1)
check(scans >= 1, "K3 gets the count first (" .. scans .. " runs)")
check(page.mode == "confirm" and page.confirm.text:find("REMOVE %d+ items") ~= nil, "the question has the count: " .. tostring(page.confirm and page.confirm.text))
local want = page.older_n
page.key(3, 1)
check(page.msg == "removed" or (page.msg or ""):find("removed", 1, true) ~= nil, "K3 removes: " .. tostring(page.msg))
check(slurp(home .. "/logs/norns.4.log") == nil, "the old log is gone")
check(user_state() == before, "nothing of yours is touched")

-- leaving the page stops the timer
page.age = 2; page.init(); page.pos = #page.rows
page.enc(3, 1)
check((timers[34] or {}).running == true, "a step starts the timer")
page.deinit()
check((timers[34] or {}).running == false, "leaving the page stops it")

if fails > 0 then print("cleanup_age_keys_test: " .. fails .. " failed") os.exit(1) end
print("cleanup_age_keys_test: all passed (" .. platform .. ")")
