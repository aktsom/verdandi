-- P2y (S1): the plug-in's menus. HOME has no SLEEP in the plug-in and keeps it in the standalone; the plug-in's AUDIO page is read only (writes no file, changes nothing, says that audio into norns is
-- not wired); the window button 6 (MIC/SYS/OFF) does nothing in the plug-in and still works elsewhere. run from the repo root: lua5.3 linux/tests/plugin_menu_test.lua
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path
local fails = 0
local function check(c, what) if not c then fails = fails + 1; print("FAIL " .. what) end end
local drawn = {}
screen = setmetatable({}, {__index = function() return function() end end})
local cx = 0
screen.move = function(x) cx = x end
local tooWide = {}
screen.text = function(s) drawn[#drawn + 1] = tostring(s); if cx + #tostring(s) * 6 > 128 then tooWide[#tooWide + 1] = tostring(s) .. " @" .. cx end end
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
local live = false
-- S3: the one C function the page and the window share (cipc_handover_range_text; its words are tested in plugin/tests/handover_test.c): chunk, range, Sidechain in use
_norns.companion_handover = function() return 256, "5-11 ms", live end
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
check(shown("480 (host)") and shown("256 frames") and shown("CHUNK"), "AUDIO page shows the host's block and the hand-over chunk (256 frames)")
check(shown("5-11 ms") and not shown("ENGINE") and not shown("128 frames"), "AUDIO page shows the delay range from the shared function and no longer the engine's inner block")
check(shown("sidechain: silent"), "AUDIO page says the sidechain is silent while no track feeds it")
live = true
audio.redraw()
check(shown("sidechain: in use"), "AUDIO page says the sidechain is in use while a track feeds it")
live = false
check(#tooWide == 0, "every line of the AUDIO page fits the 128 px screen (6 px a character): " .. table.concat(tooWide, "; "))
-- the real engine: 256 frames at 48 kHz = 5.3 ms one block, 10.7 ms two blocks, the window's "engine delay 512 frames"
_norns.audio_info = function() return {rate = 48000, frames = 128, engine_ms = 2.667} end
audio.redraw()
check(shown("5-11 ms") and shown("256 frames"), "the page does not follow the engine's inner block (128): chunk 256 and 5-11 ms, like the window's 512 frames at most")
check(#tooWide == 0, "every line fits with the real numbers: " .. table.concat(tooWide, "; "))
_norns.audio_info = function() return {rate = 44100, frames = 1024, engine_ms = 23.2, } end
_norns.companion_handover = function() return 1024, "23-46 ms", true end
audio.redraw()
check(#tooWide == 0, "every line fits at the widest numbers: " .. table.concat(tooWide, "; "))
-- voice outputs (the SINGLE plug-in, protocol 11): without the C function the page is drawn as before; with it the footer tells which voices are out of the main mix
check(audio.voice_lines() == nil and shown("host owns sound card") and shown("sidechain: in use"), "other plug-ins: no voice lines, the footer as before")
local vs = {true, 63, 0, 0}
_norns.companion_voice_status = function() return table.unpack(vs) end
local function page() audio.redraw(); return table.concat(drawn, "|") end
local p = page()
check(p:find("voices: in main mix", 1, true) and p:find("host owns sound card", 1, true), "main mix: says the voices are in the main mix")
vs = {true, 3, 0, 1}
p = page()
check(p:find("voices: none out", 1, true) and not p:find("Monitor Off", 1, true), "separate, no output in use: none out, no Monitor Off warning")
vs = {true, 3, 3, 1}
p = page()
check(p:find("out of main: 1 2", 1, true) and p:find("Monitor Off = silent", 1, true), "separate, voices 1 and 2 in use: 'out of main: 1 2' and the Monitor Off limit")
vs = {true, 63, 63, 1}
check(page():find("out of main: all", 1, true) ~= nil, "separate, all six: 'out of main: all'")
vs = {true, 4, 0, 2}
p = page()
check(p:find("voices: main + out", 1, true) and not p:find("Monitor Off", 1, true), "main + out: says so")
vs = {true, 4, 36, 1}
check(page():find("out of main: 3 6", 1, true) ~= nil, "separate, voices 3 and 6: 'out of main: 3 6'")
check(#tooWide == 0, "the voice lines fit the screen: " .. table.concat(tooWide, "; "))
_norns.companion_voice_status = nil
check(audio.forget_exclusive() == false, "forget_exclusive does nothing here")
audio.key(2, 1)
check(pages[#pages] == "SYSTEM", "K2 goes back to SYSTEM")
check(#wrote == 0, "the page wrote no file and ran no command (" .. table.concat(wrote, ", ") .. ")")
io.open, os.execute = real_open, real_exec
check(not require("core/menu/audio_plugin").text, "(no setter on the page)")

if fails > 0 then print(fails .. " failed"); os.exit(1) end
print("plug-in menus: all passed")
