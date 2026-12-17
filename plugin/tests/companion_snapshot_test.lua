-- companion_snapshot_test.lua (plugin stage P2c): lua/core/companion_snapshot.lua against a real folder (lua5.3 plugin/tests/companion_snapshot_test.lua <scratch dir> [write snapshot file])
package.path = "lua/?.lua;" .. package.path
local fails, checks = 0, 0
local function check(c, what) checks = checks + 1; if not c then fails = fails + 1; print("FAIL: " .. what) end end
local dir = arg[1] or "/tmp/p2c-snap"
os.execute("rm -rf '" .. dir .. "' && mkdir -p '" .. dir .. "/dust/data/awake' '" .. dir .. "/dust/data/other'")
local function put(path, text) local f = assert(io.open(path, "wb")); f:write(text); f:close() end
local home = dir
put(home .. "/dust/data/system.state", "norns.state.script = '" .. home .. "/dust/code/awake/awake.lua'\nnorns.state.name = 'awake'\nnorns.state.mix.output = -12\n")
put(home .. "/dust/data/system.mods", "mod one\nmod two\n")
put(home .. "/dust/data/system.display", "gamma 4\n")
put(home .. "/audio.conf", "monome_serial=m1000123\n")
put(home .. "/ui.conf", "theme=amber\n")
put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n\"tempo\": 123\n")
put(home .. "/dust/data/awake/pset-last.txt", "1\n")
put(home .. "/dust/data/awake/big.wav.dat", string.rep("x", 10)) -- not a setting: left out
put(home .. "/dust/data/other/other-01.pset", "not the loaded script\n")
-- not a text file (a NUL byte): left out
put(home .. "/dust/data/system.kbd_layout", "a\0b")

local puts = {}
_path = {data = home .. "/dust/data/", home = home}
norns = {state = {name = "awake"}}
_norns = {
  companion_snapshot_put = function(t) puts[#puts + 1] = t end,
  listdir = function(d) -- like `ls -p`: the names, folders end with /
    local out, p = {}, io.popen("ls -p '" .. d .. "'")
    for l in p:lines() do out[#out + 1] = l end
    p:close()
    return out
  end,
  metro = function(i, s) puts.orig = (puts.orig or 0) + 1 end,
}
local old_getenv = os.getenv
os.getenv = function(k) if k == "HOME" then return home end return old_getenv(k) end
local snap = require "core/companion_snapshot"

local t = snap.collect()
check(t and t:sub(1, 7) == "VSNAP1\n", "the text starts with its header")
check(t:find("@@ %d+ dust/data/system.state\n", 1) ~= nil, "system.state is in")
check(t:find("@@ %d+ dust/data/system.mods\n") ~= nil, "the enabled mods are in")
check(t:find("@@ %d+ dust/data/system.display\n") ~= nil, "the screen colour settings are in")
check(t:find("@@ %d+ audio.conf\n") ~= nil and t:find("@@ %d+ ui.conf\n") ~= nil, "audio.conf and ui.conf are in")
check(t:find("dust/data/awake/awake%-01.pset", 1) ~= nil and t:find("dust/data/awake/pset-last.txt", 1, true) ~= nil, "the loaded script's psets are in")
check(t:find("other-01.pset", 1, true) == nil, "another script's data is not in")
check(t:find("big.wav.dat", 1, true) == nil, "no other file of the script's folder")
check(t:find("system.kbd_layout", 1, true) == nil, "a file with a NUL byte is left out")
check(t:find(home, 1, true) == nil and t:find("@HOME@/dust/code/awake/awake.lua", 1, true) ~= nil, "the home folder is written as @HOME@")
check(#t < 2000, "small: " .. #t .. " bytes")

-- publish: once per change
check(snap.publish() == true and #puts == 1, "the first publish sends it")
check(snap.publish() == false and #puts == 1, "the same text is not sent again")
put(home .. "/dust/data/system.mods", "mod one\n")
check(snap.publish() == true and #puts == 2 and puts[2]:find("mod one\n\n", 1, true) ~= nil, "a change is sent")

-- the tick: id 98 publishes, other ids go on to norns' own handler
snap.start()
put(home .. "/ui.conf", "theme=blue\n")
_norns.metro(98, 1)
check(#puts >= 3 and puts[#puts]:find("theme=blue", 1, true) ~= nil, "the tick (metro id 98) sends the change")
_norns.metro(5, 1)
check(puts.orig == 1, "other metros reach norns' own handler")

-- the size limit
for i = 1, 40 do put(home .. "/dust/data/awake/awake-" .. string.format("%02d", i + 1) .. ".pset", string.rep("p", 8000)) end
local big = snap.collect()
check(#big <= 180000, "never more than the limit: " .. #big)
check(#snap.skipped > 0, "what did not fit is named")

-- no script: no script data, and nothing fails
norns.state.name = ""
check(snap.collect() ~= nil, "no script loaded: the system files alone")
if arg[2] then norns.state.name = "awake"; os.execute("rm -f '" .. dir .. "'/dust/data/awake/awake-[0-9][0-9].pset; true"); put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n\"tempo\": 123\n"); put(arg[2], snap.collect()) end
print(string.format("companion_snapshot_test: %d checks, %d failed", checks, fails))
os.exit(fails == 0 and 0 or 1)
