-- M53 step C3 (docs/port/phase-m53-c3.md): SYSTEM > FILES, EXT FOLDERS and CLEAN UP as one page with two sections (lua/core/menu/files.lua, system.lua). the real pages EXTRA (extra.lua) and CLEANUP (cleanup.lua), the real
-- linux/tidy.sh on a fixture home and a fake _norns.ext_* run; the screen is recorded. run from the repo root:
--   NORNS_PLATFORM=linux NORNS_HOME=<fixture> NORNS_TIDY=linux/tidy.sh lua5.3 linux/tests/files_page_test.lua     (also windows)
--   NORNS_PLATFORM=macos ... (the Mac: CLEAN UP and EXT FOLDERS stay two entries, no FILES)
-- every way the two old pages can be opened is tried: by their own ids (CLEANUP, EXTRA), from FILES, and the window's menu item "Ext folders" (_norns.open_extra_folders).
local home = assert(os.getenv("NORNS_HOME"), "NORNS_HOME")
local tidy = assert(os.getenv("NORNS_TIDY"), "NORNS_TIDY")
local platform = os.getenv("NORNS_PLATFORM")
local on = platform == "linux" or platform == "windows"
package.path = "lua/?.lua;lua/lib/?.lua;lua/core/?.lua;" .. package.path

local function sh(cmd) local h = io.popen(cmd .. " 2>&1"); local out = h:read("a"); h:close(); return out end
local function put(path, text) local f = assert(io.open(path, "w")); f:write(text); f:close() end
local function exists(path) local f = io.open(path); if f then f:close() return true end return false end

-- the fixture (the same as cleanup_page_test.lua)
os.execute(string.format("rm -rf '%s/disabled' '%s/logs' '%s/cache' '%s/.plugin-fix'; mkdir -p '%s/dust/code/a' '%s/logs/crash' '%s/cache/x' '%s/x/folder'", home, home, home, home, home, home, home, home))
put(home .. "/dust/code/a/a.lua", "print(1)\n")
put(home .. "/audio.conf", "rate=48000\n")
put(home .. "/x/folder/plug.so", "so")
for _, f in ipairs({"norns.1.log", "norns.2.log", "sclang.1.log"}) do put(home .. "/logs/" .. f, string.rep("l", 2000)) end
put(home .. "/logs/norns.log", "current")
put(home .. "/logs/crash/crash-1000-1.txt", "c")
sh("touch -d '200 days ago' '" .. home .. "/logs/norns.2.log' '" .. home .. "/logs/crash/crash-1000-1.txt'")
put(home .. "/.plugin-fix", home .. "/x/folder\twrong-architecture plug-in (32-bit ARM) on x86_64\n")
local function user_state() return sh("cd '" .. home .. "' && find dust audio.conf -type f -exec md5sum {} + | sort") end
local before = user_state()

local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL " .. what) end end

-- the screen
local texts = {}
screen = setmetatable({}, {__index = function() return function() end end})
screen.clear = function() texts = {} end
screen.text = function(s) texts[#texts + 1] = tostring(s) end
screen.text_right = function(s) texts[#texts + 1] = tostring(s) end
screen.text_extents = function(s) return #tostring(s) * 4 end
local function shown(s) for _, t in ipairs(texts) do if t:find(s, 1, true) then return true end end return false end
local function all_text() return table.concat(texts, "|") end

-- the menu
local files
local pushed, redraws = {}, 0
local page_id = "FILES"
_menu = {mode = true, redraw = function() redraws = redraws + 1; local m = _menu.m and _menu.m[page_id]; if m then m.redraw() end end, set_mode = function() end,
  timer = {start = function() end, stop = function() end},
  set_page = function(p) pushed[#pushed + 1] = p; page_id = p end}
_menu.page = "FILES"
norns = {none = function() end, menu = {status = function() return true end}}
util = {
  clamp = function(x, lo, hi) return math.max(lo, math.min(hi, x)) end,
  os_capture = function(cmd, raw) local h = io.popen(cmd); local s = h:read("a"); h:close(); if raw then return s end s = s:gsub("^%s+", ""):gsub("%s+$", ""):gsub("[\n\r]+", " "); return s end,
}
package.loaded.util = util

-- a fake _norns.ext_*
local ext = {
  {name = "[ext] Drums", path = "D:\\Samples\\Drums", state = "ok"},
  {name = "[ext] Loops", path = "E:\\Loops", state = "missing"},
}
local legacy = {{name = "k.wav", path = "/m/k.wav", state = "ok"}}
local removed, legacy_removed, picked, toasts = {}, {}, 0, {}
_norns = {
  toast = function(t) toasts[#toasts + 1] = t end,
  mi_foreign_fix_text = function() return nil end,
  ext_list = function() local c = {} for i, v in ipairs(ext) do c[i] = {name = v.name, path = v.path, state = v.state} end return c end,
  ext_legacy_list = function() local c = {} for i, v in ipairs(legacy) do c[i] = {name = v.name, path = v.path, state = v.state} end return c end,
  ext_add = function(p) ext[#ext + 1] = {name = "[ext] Delta", path = p, state = "ok"}; return true, "Added [ext] Delta.", "[ext] Delta" end,
  ext_remove = function(n) removed[#removed + 1] = n; for i, v in ipairs(ext) do if v.name == n then table.remove(ext, i) break end end; return true, "Removed " .. n .. ". Your files were not touched." end,
  ext_legacy_remove = function(n) legacy_removed[#legacy_removed + 1] = n; for i, v in ipairs(legacy) do if v.name == n then table.remove(legacy, i) break end end; return true, "Removed the link " .. n .. ". Your files were not touched." end,
  ext_pick = function() picked = picked + 1 end,
}

-- ---- SYSTEM's list ----
local function system_for(plat)
  local real = os.getenv
  os.getenv = function(k) if k == "NORNS_PLATFORM" then return plat end return real(k) end
  local ok, m = pcall(dofile, "lua/core/menu/system.lua")
  os.getenv = real
  assert(ok, m)
  return m
end
local function has(list, s) for _, v in ipairs(list) do if v:find(s, 1, true) then return true end end return false end
local function index(list, s) for i, v in ipairs(list) do if v == s then return i end end end
for _, plat in ipairs({"linux", "windows"}) do
  local sys = system_for(plat)
  local what = plat .. ": " .. table.concat(sys.list, ",") .. " / " .. table.concat(sys.pages, ",")
  check(has(sys.list, "FILES") and not has(sys.list, "CLEAN UP") and not has(sys.list, "EXT FOLDERS"), "SYSTEM lists FILES and neither CLEAN UP nor EXT FOLDERS (" .. what .. ")")
  local at = index(sys.pages, "FILES")
  check(at ~= nil and sys.list[at]:find("FILES", 1, true) == 1 and index(sys.pages, "CLEANUP") == nil and index(sys.pages, "EXTRA") == nil, plat .. ": the entry FILES opens the page FILES, there is no entry for CLEANUP or EXTRA")
  check(#sys.list == #sys.pages and index(sys.pages, "LOOK") ~= nil and index(sys.pages, "MIDIMAP") ~= nil and at ~= nil and index(sys.pages, "RESET") == at + 1 and index(sys.pages, "RESTART") == at + 2, plat .. ": the other entries are in their places")
end
do
  local sys = system_for("macos")
  check(has(sys.list, "CLEAN UP") and has(sys.list, "EXT FOLDERS") and not has(sys.list, "FILES"), "the Mac keeps CLEAN UP and EXT FOLDERS as two entries: " .. table.concat(sys.list, ","))
  check(index(sys.pages, "EXTRA") ~= nil and index(sys.pages, "CLEANUP") == index(sys.pages, "EXTRA") + 1, "the Mac: EXT FOLDERS is still just before CLEAN UP")
  local dev = system_for(nil)
  check(not has(dev.list, "FILES") and not has(dev.list, "CLEAN UP"), "a device is as before")
end

if not on then
  if fails > 0 then print("files_page_test (" .. tostring(platform) .. "): " .. fails .. " failed") os.exit(1) end
  print("files_page_test (" .. tostring(platform) .. "): all passed")
  os.exit(0)
end

-- ---- the page ----
local cleanup = require 'core/menu/cleanup'
local extra = require 'core/menu/extra'
local loaded, found = pcall(dofile, "lua/core/menu/files.lua")
check(loaded, "lua/core/menu/files.lua exists and loads: " .. tostring(found))
if not loaded then
  print("files_page_test (" .. platform .. "): " .. fails .. " failed")
  os.exit(1)
end
files = found
_menu.m = {FILES = files, EXTRA = extra, CLEANUP = cleanup}
files.init()
files.redraw()
check(files.id == "FILES" and files.sec == "ext", "the page opens on its first section, EXT FOLDERS")
check(shown("- EXT FOLDERS -") and shown("ADD FOLDER") and shown("[ext] Drums"), "it opens with the heading, ADD FOLDER and the first folder: " .. all_text())
check(shown("K3 ADD A FOLDER  K2 BACK"), "the key hint for ADD FOLDER is the old page's")

-- the rows: every row of both old pages once, in order, with E2 down and up
local lines = files.lines()
local heads, ext_rows, clean_rows = 0, 0, 0
for _, l in ipairs(lines) do if l.head then heads = heads + 1 elseif l.sec == "ext" then ext_rows = ext_rows + 1 else clean_rows = clean_rows + 1 end end
check(heads == 2 and ext_rows == #extra.rows() and clean_rows == #cleanup.rows, "the page has the two headings and every row of both old pages (" .. ext_rows .. "+" .. clean_rows .. ")")
check(ext_rows == 4, "EXT FOLDERS: ADD FOLDER, two folders and one old import link (" .. ext_rows .. ")")
local function at_row() local s, r = files.selected(); return s, (s == "ext" and extra.pos or cleanup.pos) end
local seq = {}
local s0, p0 = at_row(); seq[#seq + 1] = s0 .. p0
for _ = 1, ext_rows + clean_rows + 3 do files.enc(2, 1); local s, p = at_row(); if seq[#seq] ~= s .. p then seq[#seq + 1] = s .. p end end
local want = {}
for i = 1, ext_rows do want[#want + 1] = "ext" .. i end
for i = 1, clean_rows do want[#want + 1] = "clean" .. i end
check(table.concat(seq, ",") == table.concat(want, ","), "E2 down visits every row once, ext then clean, and stops at the end: " .. table.concat(seq, ","))
seq = {}
local s1, p1 = at_row(); seq[#seq + 1] = s1 .. p1
for _ = 1, ext_rows + clean_rows + 3 do files.enc(2, -1); local s, p = at_row(); if seq[#seq] ~= s .. p then seq[#seq + 1] = s .. p end end
local rev = {}
for i = #want, 1, -1 do rev[#rev + 1] = want[i] end
check(table.concat(seq, ",") == table.concat(rev, ","), "E2 up visits every row the other way and stops at the first: " .. table.concat(seq, ","))
-- each row can be seen on the screen when it is selected
files.init()
for k = 1, ext_rows + clean_rows do
  local sec, row = files.selected()
  files.redraw()
  local label = sec == "ext" and (row.add and "ADD FOLDER" or row.name) or row.label
  check(shown(label), "row " .. k .. " (" .. label .. ") is on the screen when selected")
  files.enc(2, 1)
end
files.init()

-- ---- EXT FOLDERS section: the old page's behaviour through FILES ----
files.enc(2, 1) -- [ext] Drums
files.redraw()
check(shown("K3 REMOVE  K2 BACK") and shown("D:\\Samples\\Drums"), "a folder row: the hint is the old page's and the folder is shown under the list")
files.enc(2, 1) -- [ext] Loops (missing)
files.redraw()
check(shown("MISSING"), "an unreachable folder is marked MISSING")
files.enc(2, 1) -- the old import link
files.redraw()
check(shown("IMPORT"), "an old import link is marked IMPORT")
-- ADD FOLDER opens the folder window, the answer is added and selected, the page redraws as the owner
files.init()
local r0 = redraws
files.key(3, 1)
check(picked == 1, "K3 on ADD FOLDER opens the folder window")
_menu.page = "FILES"
_norns.ext_folder_chosen("D:/Delta")
files.redraw()
check(redraws > r0, "the answer of the folder window redraws FILES (the page that started EXTRA is its owner)")
check(shown("Added [ext] Delta") and extra.rows()[extra.pos].name == "[ext] Delta", "the new folder is added, selected and answered")
-- a dropped folder: the same
_norns.ext_add = function(p) ext[#ext + 1] = {name = "[ext] Gamma", path = p, state = "ok"}; return true, "Added [ext] Gamma.", "[ext] Gamma" end
r0 = redraws
_norns.ext_dropped("D:/Gamma")
check(redraws > r0 and extra.rows()[extra.pos].name == "[ext] Gamma" and toasts[#toasts] == "Added [ext] Gamma.", "a dropped folder is added the same way and redraws FILES")
-- a folder asks before it is removed: the question takes the whole screen, K2 cancels, K3 again removes only the shortcut
files.init()
files.enc(2, 1)
files.key(3, 1)
files.redraw()
check(#removed == 0 and shown("NOT deleted") and shown("K3 again: remove"), "K3 on a folder asks first (the old warning, the whole screen)")
check(not shown("EXT FOLDERS"), "while the question is open it takes the whole screen")
pushed = {}
files.key(2, 1)
files.redraw()
check(#removed == 0 and #pushed == 0 and shown("cancelled"), "K2 cancels: nothing removed, still on the page: " .. all_text())
files.key(3, 1)
files.key(3, 1)
check(removed[#removed] == "[ext] Delta", "K3 again removes the shortcut of the selected folder (Delta, the first of the sorted folders): " .. tostring(removed[#removed]))
check(#removed == 1, "exactly one removal")
-- an old import link goes the same way
files.init()
for _ = 1, 4 do files.enc(2, 1) end
local sec, row = files.selected()
check(sec == "ext" and row.legacy, "the old import link is selectable")
files.key(3, 1)
files.redraw()
check(all_text():find("import link", 1, true) ~= nil or (shown("import") and shown("NOT deleted")), "the question for an old import link is the old one: " .. all_text())
files.key(3, 1)
check(legacy_removed[1] == "k.wav", "K3 again removes the old import link")
-- K2 leaves for SYSTEM, from the rows
files.init()
pushed = {}
files.key(2, 1)
check(pushed[#pushed] == "SYSTEM", "K2 on the rows goes back to SYSTEM")

-- ---- CLEAN UP section: the old page's behaviour through FILES (the real tidy.sh) ----
local function goto_clean(name)
  files.init()
  for _ = 1, 40 do
    files.enc(2, 1)
    local s = files.selected()
    if s == "clean" and cleanup.rows[cleanup.pos].name == name then return true end
  end
  return false
end
files.init()
for _ = 1, #extra.rows() do files.enc(2, 1) end
local cs = files.selected()
check(cs == "clean" and cleanup.pos == 1, "E2 past the last EXT FOLDERS row goes to the first CLEAN UP row")
files.redraw()
check(shown("- CLEAN UP -") and shown("ARM PLUG-INS"), "the CLEAN UP heading and its problem line are shown: " .. all_text())
files.enc(2, -1)
check(files.selected() == "ext" and extra.pos == #extra.rows(), "E2 up from the first CLEAN UP row goes to the last EXT FOLDERS row")
check(goto_clean("DISABLED"), "DISABLED can be reached")
files.redraw()
check(shown("K3 OPEN  K2 BACK"), "a CLEAN UP line shows what K3 does")
-- the problem: K3 asks, K2 says no, K3 K3 moves it into disabled/
check(goto_clean("PROBLEM"), "the PROBLEM row exists")
pushed = {}
files.key(3, 1)
files.redraw()
check(shown("MOVE") and shown("K3") and exists(home .. "/x/folder/plug.so"), "K3 on a problem asks first, nothing moved: " .. all_text())
files.key(2, 1)
check(exists(home .. "/x/folder/plug.so") and #pushed == 0, "K2 says no: nothing moved")
files.key(3, 1)
files.key(3, 1)
check(not exists(home .. "/x/folder/plug.so"), "the second K3 moves the folder into disabled/")
-- DISABLED: the list takes the whole screen, K3 on an item asks to restore, K2 goes back to the rows
check(goto_clean("DISABLED"), "DISABLED can be reached again")
files.key(3, 1)
files.redraw()
check(cleanup.mode == "list" and shown("K3 = RESTORE") and not shown("- CLEAN UP -"), "K3 on DISABLED opens the list on the whole screen")
files.key(3, 1)
files.redraw()
check(shown("RESTORE"), "K3 on an item asks to restore")
files.key(2, 1)
files.key(2, 1)
files.redraw()
check(cleanup.mode == "groups" and shown("- CLEAN UP -"), "K2 twice: out of the question, out of the list, back on the rows")
pushed = {}
files.key(2, 1)
check(pushed[#pushed] == "SYSTEM", "K2 on the rows goes back to SYSTEM")
-- REMOVE >N DAYS: E3 sets N (only on that row), K3 asks, K3 removes what is older
check(goto_clean("REMOVE"), "the REMOVE row exists")
local age0 = cleanup.age
files.enc(3, 1)
check(cleanup.age == age0 + 1 and cleanup.rows[cleanup.pos].remove, "E3 on REMOVE changes the number of days and the selection stays on it")
files.redraw()
check(shown("REMOVE >180 DAYS"), "the row shows the new number of days")
files.enc(3, -1)
check(cleanup.age == age0, "E3 back")
check(goto_clean("LOGS"), "LOGS reachable")
local a = cleanup.age
files.enc(3, 1)
check(cleanup.age == a, "E3 on another row changes nothing")
check(goto_clean("REMOVE"), "REMOVE again")
files.redraw()
local old2 = exists(home .. "/logs/norns.2.log")
files.key(3, 1)
files.redraw()
check(old2 and cleanup.mode == "confirm" and shown("REMOVE") and shown("K3 yes"), "K3 on REMOVE asks first: " .. all_text())
check(exists(home .. "/logs/norns.2.log"), "nothing removed before the confirmation")
files.key(3, 1)
check(not exists(home .. "/logs/norns.2.log"), "the second K3 removes what is older than the days")
check(user_state() == before, "your scripts, samples and settings are never touched")

-- ---- the old pages opened by their own ids: nothing changes for them, and FILES does not leak into them ----
-- CLEANUP by its id
page_id = "CLEANUP"
_menu.page = "CLEANUP"
cleanup.init()
cleanup.redraw()
check(shown("DISABLED") and shown("REMOVE >90 DAYS"), "CLEANUP by its own id: the rows are drawn by the old page (the age row pinned at the bottom)")
pushed = {}
cleanup.key(2, 1)
check(pushed[#pushed] == "SYSTEM", "CLEANUP by its own id: K2 goes to SYSTEM")
-- EXTRA by its id: the owner is gone, the answers redraw EXTRA and not FILES
page_id = "EXTRA"
_menu.page = "EXTRA"
extra.init()
local rr = redraws
_norns.ext_add = function(p) ext[#ext + 1] = {name = "[ext] Echo", path = p, state = "ok"}; return true, "Added [ext] Echo.", "[ext] Echo" end
_norns.ext_folder_chosen("D:/Echo")
check(redraws > rr, "EXTRA by its own id: an answer redraws EXTRA")
check(shown("Added [ext] Echo"), "EXTRA by its own id: the old page draws the answer")
_menu.page = "FILES"
page_id = "FILES"
rr = redraws
_norns.ext_folder_chosen("D:/Echo2")
check(redraws == rr, "EXTRA started by its own id is not owned by FILES: an answer while FILES is the page does not redraw it (C2: the owner is set only by the page that starts it)")
-- and the other way: started from FILES, the owner is FILES; an answer while EXTRA is the page does not redraw
files.init()
_menu.page = "EXTRA"
rr = redraws
_norns.ext_folder_chosen("D:/Echo3")
check(redraws == rr, "EXTRA started from FILES: an answer while EXTRA is the page does not redraw (its owner is FILES)")
_menu.page = "FILES"
rr = redraws
_norns.ext_folder_chosen("D:/Echo4")
check(redraws > rr, "EXTRA started from FILES: an answer while FILES is the page redraws it")
-- the old page, again by its own id after FILES
extra.init()
_menu.page = "EXTRA"
page_id = "EXTRA"
rr = redraws
_norns.ext_folder_chosen("D:/Echo5")
check(redraws > rr, "EXTRA by its own id after FILES: owned by nobody again")
extra.deinit()
-- the window's menu item "Ext folders": FILES when it exists, else the old page
pushed = {}
_norns.open_extra_folders()
check(pushed[#pushed] == "FILES", "the menu item 'Ext folders' opens FILES (SYSTEM has no entry for the old page)")
local saved_m = _menu.m
_menu.m = {EXTRA = extra}
pushed = {}
_norns.open_extra_folders()
check(pushed[#pushed] == "EXTRA", "without FILES the menu item opens the old page as before")
_menu.m = saved_m
-- from the menu item the page opens on EXT FOLDERS
page_id = "FILES"
_menu.page = "FILES"
files.init()
check(files.sec == "ext", "FILES opened by the menu item is on EXT FOLDERS")

-- ---- the page is left as it was found: deinit stops the timer of EXT FOLDERS ----
local stopped = 0
_menu.timer.stop = function() stopped = stopped + 1 end
files.deinit()
check(stopped >= 1, "leaving FILES stops the timer of the folder marquee")

-- ---- nothing about the ext folder list is stored here ----
check(not exists(home .. "/files.conf"), "FILES writes no file of its own")

if fails > 0 then print("files_page_test (" .. platform .. "): " .. fails .. " failed") os.exit(1) end
print("files_page_test (" .. platform .. "): all passed")
