-- plug-in fix round P2a-fix: lua/core/companion_log.lua wraps the note_on of every nb voice that joins note_players (and of those already there) and logs it, and changes nothing else.
-- run: lua5.3 plugin/tests/companion_log_test.lua   (from the repository root)
package.path = "lua/?.lua;" .. package.path
local lines = {}
_norns = {companion_note = function(t) lines[#lines + 1] = t end}
local registered = {}
package.loaded["core/hook"] = {script_pre_init = {register = function(_, name, fn) registered[name] = fn end}}

local fails = 0
local function check(ok, what) if not ok then fails = fails + 1; print("FAIL: " .. what) end end

-- a voice that was there before the file ran
note_players = {early = {note_on = function(self, n, v) return n * 2 end}}
dofile("lua/core/companion_log.lua")
check(registered["0 companion nb log"] ~= nil, "the install function is registered under a name that sorts before the mods' hooks")
check(getmetatable(note_players) ~= nil, "note_players got its metatable")

-- a voice that joins later (what a mod does in script_pre_init)
local seen = {}
note_players["late"] = {note_on = function(self, n, v, extra) seen[#seen + 1] = {n, v, extra}; return "ok", n end}
check(rawget(note_players, "late") ~= nil, "the voice is stored")
local a, b = note_players.late:note_on(60, 0.5, "x")
check(a == "ok" and b == 60, "the voice's own return values are kept (" .. tostring(a) .. "," .. tostring(b) .. ")")
check(seen[1] and seen[1][1] == 60 and seen[1][2] == 0.5 and seen[1][3] == "x", "the voice got its arguments unchanged")
check(note_players.early:note_on(21, 1) == 42, "a voice that was there before works")
check(#lines == 2 and lines[1]:find("nb: voice 'late' note on 60 vel 0.5") and lines[2]:find("voice 'early' note on 21"), "two lines were logged: " .. table.concat(lines, " | "))

-- a voice object that gets its note_on from a prototype (nb's player:new(...) objects): the proto's function is not replaced by a log wrapper that fails
local proto = {note_on = function(self, n) return n end}
note_players["viaproto"] = setmetatable({}, {__index = proto})
check(note_players.viaproto:note_on(5) == 5, "a voice that takes note_on from a prototype still plays")

-- only the first eight notes of a voice and then every two hundredth are logged
lines = {}
for i = 1, 450 do note_players.late:note_on(60, 1) end
local n = 0
for _, l in ipairs(lines) do if l:find("voice 'late'") then n = n + 1 end end
check(n == 7 + 2, "the log is thinned out (" .. n .. " lines for 450 notes; 8 minus the 1 counted before + the multiples of 200 = 9)")
-- the install function again (the next script's pre_init): nothing is wrapped twice
local before = #lines
registered["0 companion nb log"]()
lines = {}
note_players.late:note_on(60, 1)
check(#lines <= 1, "a second install does not log twice (" .. #lines .. ")")

print(fails == 0 and "companion_log_test: all checks passed" or ("companion_log_test: " .. fails .. " failed"))
os.exit(fails == 0 and 0 or 1)
