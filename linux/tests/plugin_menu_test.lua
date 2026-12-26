-- P2y (S1): the plug-in's menus. HOME has no SLEEP in the plug-in and keeps it in the standalone; the plug-in's AUDIO page is read only (writes no file, changes nothing, says that audio into norns is
-- not wired); the window button 6 (MIC/SYS/OFF) does nothing in the plug-in and still works elsewhere. run from the repo root: lua5.3 linux/tests/plugin_menu_test.lua
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path
local fails = 0
local function check(c, what) if not c then fails = fails + 1; print("FAIL " .. what) end end
local drawn = {}
screen = setmetatable({}, {__index = function() return function() end end})
screen.text = function(s) drawn[#drawn + 1] = tostring(s) end
screen.text_right = screen.text
screen.clear = function() drawn = {} end
screen.text_extents = function(s) return #tostring(s) * 6 end
local function shown(s) for _, t in ipairs(drawn) do if t:find(s, 1, true) then return true end end return false end
util = {clamp = function(x, a, b) return math.max(a, math.min(b, x)) end, string_starts = function(s, p) return s:sub(1, #p) == p end}
local pages = {}
_menu = {timer = {}, redraw = function() end, draw_panel = function() end, alt = false, showstats = false, set_page = function(p) pages[#pages + 1] = p end}
norns = {state = {name = "none"}, version = {update = "0"}, is_norns = false}

-- the standalone: three rows
_norns = {audio_get_cpu_load = function() return 1 end, audio_get_xrun_count = function() return 0 end}
local home = dofile("lua/core/menu/home.lua")
check(#home.list == 3 and home.list[3] == "SLEEP", "standalone: HOME has SELECT, SYSTEM, SLEEP")

-- the plug-in
_norns.companion_dev_slots = function() end
_norns.audio_info = function() return {rate = 48000, frames = 512, engine_ms = 21.3} end
_norns.companion_audio_host = function() return 480 end
home = dofile("lua/core/menu/home.lua")
check(#home.list == 2 and home.list[1] == "SELECT" and home.list[2] == "SYSTEM", "plug-in: HOME has SELECT and SYSTEM only")
home.pos = 1
home.enc(2, 5)
check(home.pos == 2, "plug-in: E2 cannot go below SYSTEM (pos " .. home.pos .. ")")
home.redraw()
check(shown("SYSTEM >") and not shown("SLEEP"), "plug-in: SLEEP is not drawn")

-- the AUDIO page: read only. a file written would be a failure
local wrote = {}
local real_open = io.open
io.open = function(path, mode) if mode and mode:find("[wa]") then wrote[#wrote + 1] = path end return real_open(path, mode) end
local real_exec = os.execute
os.execute = function(c) wrote[#wrote + 1] = "exec " .. tostring(c) return real_exec("true") end
local audio = dofile("lua/core/menu/audio_plugin.lua")
audio.init()
for _, n in ipairs({1, 2, 3}) do audio.enc(n, 1); audio.enc(n, -1) end
audio.key(3, 1); audio.key(3, 0); audio.key(1, 1)
audio.redraw()
check(shown("AUDIO (read only)"), "AUDIO page says it is read only")
check(shown("48000 Hz"), "AUDIO page shows the rate")
check(shown("480 (host)") and shown("512 (engine)"), "AUDIO page shows the host's block and the engine's")
check(shown("not connected"), "AUDIO page says the sidechain is not connected")
check(shown("not wired yet"), "AUDIO page says plainly that audio into norns is not wired yet")
check(audio.forget_exclusive() == false, "forget_exclusive does nothing here")
audio.key(2, 1)
check(pages[#pages] == "SYSTEM", "K2 goes back to SYSTEM")
check(#wrote == 0, "the page wrote no file and ran no command (" .. table.concat(wrote, ", ") .. ")")
io.open, os.execute = real_open, real_exec
check(not require("core/menu/audio_plugin").text, "(no setter on the page)")

if fails > 0 then print(fails .. " failed"); os.exit(1) end
print("plug-in menus: all passed")
