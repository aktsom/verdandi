-- companion_snapshot_test.lua (plugin stage P2c): lua/core/companion_snapshot.lua against a real folder (lua5.3 plugin/tests/companion_snapshot_test.lua <scratch dir> [write snapshot file])
package.path = "lua/?.lua;" .. package.path
local fails, checks = 0, 0
local function check(c, what) checks = checks + 1; if not c then fails = fails + 1; print("FAIL: " .. what) end end
local dir = arg[1] or "/tmp/p2c-snap"
os.execute("rm -rf '" .. dir .. "' && mkdir -p '" .. dir .. "/dust/data/awake' '" .. dir .. "/dust/data/other'")
local function put(path, text) local f = assert(io.open(path, "wb")); f:write(text); f:close() end
local home = dir
put(home .. "/dust/data/system.state", "norns.state.script = '/home/we/dust/code/awake/awake.lua'\nnorns.state.name = 'awake'\nnorns.state.mix.output = -12\n")
put(home .. "/dust/data/system.mods", "mod one\nmod two\n")
put(home .. "/dust/data/system.display", "gamma 4\n")
put(home .. "/audio.conf", "monome_serial=m1000123\n")
put(home .. "/ui.conf", "theme=amber\n")
put(home .. "/box.conf", "style=pixel\npixel_look=retro\nbox=000000\n") -- P2l: the look (style and colours): the project keeps it
put(home .. "/screen-window.conf", "x=10\ny=20\n") -- P2k: the detached screen's place: for a restart only
put(home .. "/midi_outputs.conf", "on=Verdandi\n") -- MIDI PORTS step 1: the output ports this instance switched on belong to the project
put(home .. "/midimap.conf", "on_clash=both\nglobal.dev=Ableton Push 2 2\nctl.e1.dev=UC MIDI PORT 1\n")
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
check(t:find("@@ %d+ box.conf\n") ~= nil and t:find("@@ %d+ midimap.conf\n") ~= nil, "P2l: the look and the MIDI MAP settings are in, as the project's own entries")
check(t:find("@@ %d+ midi_outputs.conf\n") ~= nil, "MIDI PORTS step 1: the switched-on output ports are in the project's snapshot")
check(t:find("@@ %d+ restart/box.conf\n") == nil and t:find("@@ %d+ restart/midimap.conf\n") == nil, "P2l: they are no longer restart-only")
check(t:find("@@ %d+ restart/screen%-window.conf\n") ~= nil, "P2k: the detached screen's place is in, for a restart only")
check(t:find("@@ %d+ audio.conf\n") ~= nil and t:find("@@ %d+ ui.conf\n") ~= nil, "audio.conf and ui.conf are in")
check(t:find("dust/data/awake/awake%-01.pset", 1) ~= nil and t:find("dust/data/awake/pset-last.txt", 1, true) ~= nil, "the loaded script's psets are in")
check(t:find("other-01.pset", 1, true) == nil, "another script's data is not in")
check(t:find("big.wav.dat", 1, true) == nil, "no other file of the script's folder")
check(t:find("system.kbd_layout", 1, true) == nil, "a file with a NUL byte is left out")
check(t:find("/dust/code/awake/awake.lua", 1, true) ~= nil, "the text of system.state is kept as it is")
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
check(#puts == 2 or puts[#puts]:find("theme=blue", 1, true) == nil, "one tick (1 s) does not make a snapshot yet: it is every third tick")
_norns.metro(98, 1); _norns.metro(98, 1)
check(#puts >= 3 and puts[#puts]:find("theme=blue", 1, true) ~= nil, "the third tick (metro id 98) sends the change")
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

---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
-- P2d: the saved params of the running script, and how they are applied after a reopen
---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
os.execute("rm -f '" .. dir .. "'/dust/data/awake/awake-[0-9][0-9].pset; true"); put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n\"tempo\": 123\n")
local now = 1000
util = {time = function() return now end, file_exists = function(p) local f = io.open(p, "rb"); if f then f:close(); return true end return false end}
local function slurp(p) local f = io.open(p, "rb"); if not f then return nil end local d = f:read("*a"); f:close(); return d end
local PS = {tTRIGGER = 6, tSEPARATOR = 7, tTEXT = 8, tBINARY = 5}
PS.__index = PS
local reads = {}
function PS.read(self, filename, silent) -- (the real one parses the file and runs params' actions; this one records the call and sets what a pset 1 holds)
  local n = filename
  if n == nil then n = norns.state.pset_last end
  reads[#reads + 1] = n
  if self.on_read then self.on_read(n) end
end
local writes = {}
function PS.write(self, filename, name) writes[#writes + 1] = filename end
package.loaded["core/paramset"] = PS
local function mkparams(sets)
  local ps = setmetatable({params = {}, lookup = {}, tTRIGGER = 6, tSEPARATOR = 7, tTEXT = 8, tBINARY = 5}, PS)
  local function add(id, t, v, save, extra)
    local pr = {id = id, t = t, value = v, save = save ~= false, behavior = extra}
    pr.get = function(self) return self.value end
    pr.set = function(self, x) self.value = x; sets[#sets + 1] = id .. "=" .. tostring(x) end
    ps.params[#ps.params + 1] = pr
    if id then ps.lookup[id] = #ps.params end
  end
  add("tempo", 1, 120)
  add("level", 1, -7.0)
  add("mode", 2, 1)
  add("name", 8, "hello")
  add("go", 6, 0)                 -- a trigger: never saved
  add(nil, 7, 0)                  -- a separator: no id
  add("hidden", 1, 5, false)      -- save = false
  add("bin", 5, 0, true, "toggle")
  add("inf", 1, -math.huge)
  return ps
end

-- 1. the text
local sets = {}
params = mkparams(sets)
norns.state = {name = "awake", script = "/home/we/dust/code/awake/awake.lua", shortname = "awake", data = home .. "/dust/data/awake/", pset_last = 1}
snap.pset_read = {script = norns.state.script, n = 1}
params.params[1].value, params.params[2].value = 140, -3.5
local pt = snap.params_text()
check(pt:find("@script /home/we/dust/code/awake/awake.lua\n", 1, true) == 1, "params text: starts with the script")
check(pt:find("@pset_read 1\n", 1, true) ~= nil and pt:find("@pset_last 1\n", 1, true) ~= nil, "params text: the pset read and the last one")
check(pt:find('"tempo": 140\n', 1, true) ~= nil and pt:find('"level": -3.5\n', 1, true) ~= nil and pt:find('"name": hello\n', 1, true) ~= nil, "params text: the values")
check(pt:find('"go"', 1, true) == nil and pt:find("hidden", 1, true) == nil, "params text: no trigger, no param with save = false")
check(pt:find('"inf": -inf\n', 1, true) ~= nil, "params text: -inf is written like a pset writes it")
snap.pset_read = {script = "/other.lua", n = 3}
check(snap.params_text():find("@pset_read \n", 1, true) ~= nil, "params text: a pset read by another script does not count")
snap.pset_read = {script = norns.state.script, n = 1}
local saved_text = snap.params_text()
norns.state.script = ""
check(snap.params_text() == nil, "no script: no params text")
norns.state.script = "/home/we/dust/code/awake/awake.lua"

-- 2. the window's PIN
check(snap.window_text() == nil, "no window question in this norns: no entry")
_norns.window_pin_get = function() return false end
check(snap.window_text() == "pin=0\n", "pin off")
_norns.window_pin_get = function() return true end
check(snap.window_text() == "pin=1\n", "pin on")

-- 3. both are in the snapshot, first (they are not the ones that get left out)
local c = snap.collect()
local first = c:match("^VSNAP1\n@@ %d+ ([^\n]+)\n")
check(first == "project-params.txt", "the params entry comes first: " .. tostring(first))
check(c:find("@@ %d+ project%-window.txt\n") ~= nil, "the window entry is in")

-- 4. a new run: the companion wrote the saved text; resume reads it and takes the file away
put(home .. "/project-params.txt", saved_text)
sets = {}
params = mkparams(sets) -- the script starts with its defaults
reads = {}
snap.pset_read = nil
norns.state.pset_last = 1
check(snap.begin_restore() == true and snap.pending ~= nil, "begin_restore: the saved params wait")
check(slurp(home .. "/project-params.txt") == nil, "the file is taken away at once (a later restart never applies it)")
check(#snap.pending.values == 6, "6 values (" .. #snap.pending.values .. ")")
local hold = snap.collect()
check(hold:find('"tempo": 140', 1, true) ~= nil, "while they wait, the snapshot keeps the SAVED values, not the defaults")
snap.step(); now = now + 5; snap.step()
check(#sets == 0, "before the script's init is done nothing is applied")

-- 5. the script's init is done: apply when quiet for a check and 2 s
snap.script_ready()
now = now + 1; snap.step()
check(#sets == 0 and snap.pending ~= nil, "1 s after init: too early")
now = now + 1.5; snap.step() -- 2.5 s after init, the values are the same as at the check one second before: apply
check(snap.pending == nil, "applied: 2.5 s after init, the values quiet")
check(#reads == 1 and reads[1] == 1, "the pset the project had read is read the way the menu does (params:read(1))")
local sj = table.concat(sets, ",")
check(sj:find("tempo=140", 1, true) and sj:find("level=-3.5", 1, true), "the changed values were set: " .. sj)
check(not sj:find("name=", 1, true) and not sj:find("mode=", 1, true), "values that were as saved are not set again")
check(params.params[1].value == 140 and params.params[2].value == -3.5, "the values are what they were")
check(norns.state.pset_last == 1, "the last pset is 1")
check(slurp(home .. "/dust/data/awake/pset-last.txt") ~= nil, "pset-last.txt is there")

-- 6. a script that sets its defaults late: the apply waits until the values are quiet
params = mkparams(sets); sets = {}; reads = {}
put(home .. "/project-params.txt", saved_text)
snap.pset_read = nil
snap.begin_restore(); snap.script_ready()
now = now + 2.5; snap.step()                  -- remembers
params.params[1].value = 99                    -- the script's late default
now = now + 1; snap.step()                     -- changed since the check before: waits
check(snap.pending ~= nil, "a value that moved since the last check: wait")
now = now + 1; snap.step()
check(snap.pending == nil and params.params[1].value == 140, "quiet again: applied, over the late default")
-- never longer than 10 s
params = mkparams(sets); sets = {}
put(home .. "/project-params.txt", saved_text)
snap.begin_restore(); snap.script_ready()
local k = 0
for i = 1, 9 do now = now + 1; params.params[1].value = 200 + i; snap.step(); if snap.pending == nil then k = i end end
check(k == 0, "values that never rest: still waiting at 9 s")
now = now + 1.5; snap.step()
check(snap.pending == nil and params.params[1].value == 140, "10 s after init: applied whatever")

-- 7. the script read the same pset itself during its start-up: not read a second time
params = mkparams(sets); sets = {}; reads = {}
put(home .. "/project-params.txt", saved_text)
snap.pset_read = nil
snap.installed = false -- (the test's own ParamSet stands in for norns')
snap.install()
snap.begin_restore()
params:read() -- the script's own params:default() (through the wrapper that notes it)
check(snap.pset_read and snap.pset_read.n == 1 and snap.pset_read.script == norns.state.script, "ParamSet.read is noted: the number and the script")
check(#reads == 1, "the original read ran")
snap.script_ready(); now = now + 2.5; snap.step(); now = now + 1; snap.step()
check(snap.pending == nil and #reads == 1, "applied; the pset was not read a second time (" .. #reads .. " reads)")
params:read(2)
check(snap.pset_read.n == 2, "a read of another number is noted (the menu's LOAD)")

-- 8. another script: nothing is applied, and the snapshot is live again
params = mkparams(sets); sets = {}; reads = {}
put(home .. "/project-params.txt", saved_text)
snap.begin_restore()
norns.state.script = "/home/we/dust/code/other/other.lua"
snap.step()
check(snap.pending == nil and #sets == 0, "another script is loaded: the saved params are dropped, nothing set")
norns.state.script = "/home/we/dust/code/awake/awake.lua"

-- 9. the pset is not in this folder (a fresh computer): the values are still applied, nothing fails
os.execute("rm -f '" .. home .. "/dust/data/awake/awake-01.pset'")
params = mkparams(sets); sets = {}; reads = {}
put(home .. "/project-params.txt", saved_text)
snap.pset_read = nil
snap.begin_restore(); snap.script_ready(); now = now + 2.5; snap.step(); now = now + 1; snap.step()
check(snap.pending == nil and #reads == 0 and params.params[1].value == 140, "no pset file: no read, the values are applied")

-- 10. a failing pset callback does not stop the values
put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n")
params = mkparams(sets); sets = {}; reads = {}
params.on_read = function() error("callback broke") end
put(home .. "/project-params.txt", saved_text)
snap.pset_read = nil
snap.begin_restore(); snap.script_ready(); now = now + 2.5; snap.step(); now = now + 1; snap.step()
check(snap.pending == nil and params.params[1].value == 140, "a pset callback that fails: the values are applied all the same")

-- 11. nothing saved / garbage: nothing waits
check(snap.begin_restore() == false and snap.pending == nil, "no file: nothing waits")
put(home .. "/project-params.txt", "garbage\n")
check(snap.begin_restore() == false and snap.pending == nil and slurp(home .. "/project-params.txt") == nil, "an unknown file is ignored and removed")

-- 12. (P2e) the pset of the project is carried: a reopened project that is saved again does not lose "pset read"
put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n")
params = mkparams(sets); sets = {}; reads = {}
put(home .. "/project-params.txt", saved_text)
snap.pset_read = nil; snap.pset_carried = nil
snap.begin_restore()
check(snap.params_text():find("@pset_read 1\n", 1, true) ~= nil, "carried: the saved text still says pset 1 was read before the script has read anything")
snap.pset_read = {script = norns.state.script, n = 2}
check(snap.params_text():find("@pset_read 2\n", 1, true) ~= nil, "carried: a pset the script reads itself wins")
snap.script_ready(); now = now + 2.5; snap.step(); now = now + 1; snap.step()

-- 13. (P2e) a pset read by a path of the script's own data folder counts (<data>/<name>-NN.pset)
snap.pset_read = nil; snap.pset_carried = nil
params:read(norns.state.data .. norns.state.shortname .. "-03.pset")
check(snap.pset_read and snap.pset_read.n == 3, "a numbered pset read by its path is noted")
snap.pset_read = nil
params:read("/somewhere/else/awake-04.pset")
check(snap.pset_read == nil, "a path outside the script's data folder is not noted")

-- 14. (P2e) the project has no record of a load (an earlier build, or a load in an earlier run): the pset last used is read, the saved values win over it
put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n")
params = mkparams(sets); sets = {}; reads = {}
put(home .. "/project-params.txt", (saved_text:gsub("@pset_read 1", "@pset_read ")))
snap.pset_read = nil; snap.pset_carried = nil
snap.begin_restore(); snap.script_ready(); now = now + 2.5; snap.step(); now = now + 1; snap.step()
check(#reads == 1 and params.params[1].value == 140, "no record of a load: the last pset is read and the saved values are applied (reads " .. #reads .. ")")

-- 15. (P2e) the pset that the project read is not on this computer: said so, the values are applied
os.execute("rm -f '" .. home .. "/dust/data/awake/awake-01.pset'")
params = mkparams(sets); sets = {}; reads = {}
local notes = {}
_norns.companion_note = function(t) notes[#notes + 1] = t end
put(home .. "/project-params.txt", saved_text)
snap.pset_read = nil; snap.pset_carried = nil
snap.begin_restore(); snap.script_ready(); now = now + 2.5; snap.step(); now = now + 1; snap.step()
check(#notes == 1 and notes[1]:find("is not on this computer", 1, true), "a missing pset is reported in norns.log")
check(#reads == 0 and params.params[1].value == 140, "a missing pset: nothing read, the values applied")
_norns.companion_note = nil


-- 16. (P2f) the pset LAST USED comes back, loaded or saved; the script's own default read at start does not win over it
local function reopen(project_text)
  params = mkparams(sets); sets = {}; reads = {}
  put(home .. "/project-params.txt", project_text)
  snap.pset_read = nil; snap.pset_carried = nil; snap.pset_used = nil; snap.inited = nil
  norns.state.pset_last = 1
  snap.begin_restore()
  params:read(1)                       -- the script's own start-up read of its default pset (mlre does this)
  snap.script_ready()                  -- the script's init is done
  now = now + 2.5; snap.step(); now = now + 1; snap.step()
end
local function last_read() return reads[#reads] end
for _, n in ipairs({1, 2, 3}) do put(home .. "/dust/data/awake/awake-0" .. n .. ".pset", "-- pset\n") end
-- (a) pset 2 is loaded by the owner (the menu's LOAD: params:read(2) and pset-last 2), the project is saved, reopened
snap.pset_read = nil; snap.pset_carried = nil; snap.pset_used = nil; snap.inited = nil
params = mkparams(sets); sets = {}; reads = {}
snap.begin_restore(); params:read(1); snap.script_ready()   -- (a fresh run: start-up read of 1, then init is done)
params:read(2); norns.state.pset_last = 2
local text_a = snap.params_text()
check(text_a:find("@pset_used 2\n", 1, true) ~= nil, "(a) the project records pset 2 as the last used (loaded)")
reopen(text_a)
check(last_read() == 2 and norns.state.pset_last == 2, "(a) after the reopen pset 2 is read (the script's own read of 1 does not win), pset_last 2 (last read " .. tostring(last_read()) .. ")")
-- (b) only SAVED: pset 2 written, nothing loaded after the script's own read of 1
snap.pset_read = nil; snap.pset_carried = nil; snap.pset_used = nil; snap.inited = nil
params = mkparams(sets); sets = {}; reads = {}
snap.begin_restore(); params:read(1); snap.script_ready()
params:write(2, "saved only"); norns.state.pset_last = 2
local text_b = snap.params_text()
check(text_b:find("@pset_read 1\n", 1, true) ~= nil and text_b:find("@pset_used 2\n", 1, true) ~= nil, "(b) read 1, saved 2: the project records both and pset 2 as the last used")
reopen(text_b)
check(last_read() == 2 and norns.state.pset_last == 2, "(b) after the reopen pset 2 (the one that was only saved) is read (last read " .. tostring(last_read()) .. ")")
-- (c) pset 1 loaded, then pset 2 saved
snap.pset_read = nil; snap.pset_carried = nil; snap.pset_used = nil; snap.inited = nil
params = mkparams(sets); sets = {}; reads = {}
snap.begin_restore(); params:read(1); snap.script_ready()
params:read(1); norns.state.pset_last = 1
params:write(2, "after the load"); norns.state.pset_last = 2
local text_c = snap.params_text()
check(text_c:find("@pset_used 2\n", 1, true) ~= nil, "(c) load 1 then save 2: the last used is 2")
reopen(text_c)
check(last_read() == 2, "(c) after the reopen pset 2 is read (last read " .. tostring(last_read()) .. ")")
-- a reopened project that is saved again keeps the last used pset without any new use
check(snap.params_text():find("@pset_used 2\n", 1, true) ~= nil, "the last used pset is carried when the project is saved again")
-- the script's own read at start-up alone is not a use: the project of a script that only reads its default records none
snap.pset_read = nil; snap.pset_carried = nil; snap.pset_used = nil; snap.inited = nil
params = mkparams(sets); sets = {}; reads = {}
norns.companion_script_loading()
params:read(1)
check(snap.params_text():find("@pset_used \n", 1, true) ~= nil, "a start-up read of the default is not 'last used'")
-- a project of build ff466af: read 1, norns' last used 2: the later one (2) comes back as the owner expects
reopen((text_a:gsub("@pset_used 2", "@pset_used "):gsub("@pset_last %d", "@pset_last 2"):gsub("@pset_read %d", "@pset_read 1")))
check(last_read() == 2, "a project of an earlier build (read 1, last used 2): pset 2 is read (last read " .. tostring(last_read()) .. ")")
-- the used pset is gone from this computer: said so, nothing is read, the values are applied
os.execute("rm -f '" .. home .. "/dust/data/awake/awake-02.pset'")
local notes2 = {}
_norns.companion_note = function(t) notes2[#notes2 + 1] = t end
reopen(text_b)
check(#notes2 == 1 and notes2[1]:find("pset 2", 1, true) ~= nil, "a used pset that is missing: said so in norns.log")
_norns.companion_note = nil


-- (P2f) the size and place of the windows are part of the project
put(home .. "/main-window.conf", "x=40\ny=50\nw=700\nh=400\n"); put(home .. "/grid-window.conf", "x=5\ny=6\n")
local tw = snap.collect()
check(tw:find("@@ %d+ main%-window.conf\n") ~= nil and tw:find("@@ %d+ grid%-window.conf\n") ~= nil and tw:find("arc%-window.conf", 1) == nil, "main-window.conf and grid-window.conf are in the snapshot, an arc window file that is not there is not")

-- 17. (P2f) the warning for a script that another instance runs: on the norns screen once the script's start-up is done, for 12 s, then the script's own picture comes back
local calls, redraws, updates = {}, 0, 0
screen = setmetatable({}, {__index = function(_, k) return function(...) calls[#calls + 1] = k end end})
redraw = function() redraws = redraws + 1 end
_norns.screen_update = function() updates = updates + 1 end
snap.installed = false; snap.screen_wrapped = false; snap.install()  -- (wraps the screen update; the test's ParamSet stands in again)
snap.inited = nil; snap.banner = nil
norns.companion_script_loading()
norns.companion_warn("awake", 2)
check(snap.warning ~= nil and snap.banner == nil, "the warning waits for the script's start-up (the script draws its own screen first)")
snap.banner_step()
check(snap.banner == nil, "start-up not done: no banner yet")
snap.script_ready()
snap.banner_step()
check(snap.banner ~= nil and redraws == 1, "start-up done: the banner is set and the screen is redrawn")
_norns.screen_update()
local rects = 0; for _, c in ipairs(calls) do if c == "rect" then rects = rects + 1 end end
check(updates == 1 and rects == 1, "every screen update draws the banner over the script's picture (" .. rects .. " box)")
now = now + 5; snap.banner_step()
check(snap.banner ~= nil, "still there after 5 s")
now = now + 8; snap.banner_step()
check(snap.banner == nil and redraws == 2, "after 12 s the banner is gone and the script redraws")
calls = {}; _norns.screen_update()
check(#calls == 0 and updates == 2, "no banner: the screen update is norns' own, nothing drawn")
-- a script that never finishes its start-up: the banner comes 6 s after the load
norns.companion_script_loading(); norns.companion_warn("awake", 1)
now = now + 5; snap.banner_step(); check(snap.banner == nil, "5 s after the load, no start-up yet: still waiting")
now = now + 2; snap.banner_step(); check(snap.banner ~= nil, "6 s after the load the banner comes anyway")
-- a new script is loaded: the banner of the old one goes
norns.companion_script_loading()
check(snap.banner == nil and snap.warning == nil, "loading a script takes the old warning away")

-- 18. (P2h) the Ctrl+S box: set at once, drawn over the script's picture, gone after 5 s, the script redraws
redraws = 0
snap.banner = nil
norns.companion_hint({"NOT SAVED.", "CLICK IN LIVE, THEN", "PRESS CTRL+S"}, 5)
check(snap.banner ~= nil and redraws == 1, "Ctrl+S box: set and the screen is redrawn at once")
calls = {}
_norns.screen_update()
check(table.concat(calls, ","):find("rect", 1, true) and table.concat(calls, ","):find("text", 1, true), "Ctrl+S box: drawn over the script's picture")
now = now + 4; snap.banner_step()
check(snap.banner ~= nil, "Ctrl+S box: still there after 4 s")
now = now + 2; snap.banner_step()
check(snap.banner == nil and redraws == 2, "Ctrl+S box: gone after 5 s, the script redraws")

-- P2l: a few seconds after the start the look of the box is told to the window again (an event at the very start can be lost): after a restart the style and the colour are the saved ones
do
  local told = {}
  _norns.box_look = function(style, box, keys, enc, btn, font, show, plook) told[#told + 1] = {style = style, box = box} end
  util = util or {}; util.scandir = util.scandir or function() return {} end
  local B = require "core/box_settings"
  B.PATH = home .. "/box.conf"
  B.DIR = home .. "/box-presets/"
  B.load()
  check(B.state.style == "pixel" and B.state.colours.box == "000000", "the saved look is read: pixel, black box")
  snap.ticks = 0
  for _ = 1, 5 do snap.tick() end
  check(#told >= 1 and told[#told].style == 1 and told[#told].box == "000000", "after 5 ticks the window was told the style (pixel) and the box colour once more")
end

if arg[2] then norns.state.name = "awake"; os.execute("rm -f '" .. dir .. "'/dust/data/awake/awake-[0-9][0-9].pset; true"); put(home .. "/dust/data/awake/awake-01.pset", "-- pset\n\"tempo\": 123\n"); put(arg[2], snap.collect()) end
print(string.format("companion_snapshot_test: %d checks, %d failed", checks, fails))
os.exit(fails == 0 and 0 or 1)
