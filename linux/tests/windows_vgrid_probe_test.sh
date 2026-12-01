#!/bin/bash
# M50 stage 1 (docs/port/phase-m50-1.md): the pieces of the Windows CI check of the virtual grid that can be checked without Windows. the device and the window run only in the Windows build; here the probe itself is tested: the check lists
# and the probe agree (a check that the probe never writes would fail for ever, one that the check never reads would never fail), the check is registered in the smoke script, the small script of the probe does what the probe expects
# (against a stub of the grid API), and the Windows device is the real pipe device (not the switched-off stub).
cd "$(dirname "$0")/../.." || exit 1
bad=0
fail() { echo "FAIL: $*"; bad=1; }
ok() { echo "ok   $*"; }
P=windows/ci/maiden_probe.py S=windows/ci/smoke-m1.sh L=windows/ci/vgridprobe.lua D=matron/src/platform/windows/vgrid_device_win.c
# 1. every 'vgrid-...' result of the probe is read by chk_vgrid, and every one chk_vgrid reads is written by the probe (size checks are written as "vgrid-size-" + name)
probe=$(sed -n '/VERDANDI_PROBE") == "vgrid"/,/^    sys.exit(0)/p' $P | grep -o 'result("vgrid-[a-z0-9-]*"' | sed 's/result("//; s/"//' | sort -u)
probe="$probe
vgrid-size-256
vgrid-size-64
vgrid-size-128"
probe=$(echo "$probe" | grep -v '^vgrid-size-$' | sort -u)
chk=$(sed -n '/^chk_vgrid()/,/^}/p' $S | grep -o 'for p in [^;]*' | sed 's/for p in //' | tr ' ' '\n' | grep '^vgrid' | sort -u)
[ -n "$probe" ] && [ -n "$chk" ] || fail "could not read the check names of the probe or of chk_vgrid"
for n in $chk; do echo "$probe" | grep -qx "$n" || fail "chk_vgrid reads '$n' but the probe never writes it"; done
for n in $probe; do case $n in vgrid-error) continue;; esac; echo "$chk" | grep -qx "$n" || fail "the probe writes '$n' but chk_vgrid never reads it"; done
[ "$bad" = 0 ] && ok "the probe and chk_vgrid agree on $(echo "$chk" | wc -l) checks"
# 2. registered in the smoke script, with the probe script copied into the home
grep -q 'm0_run m50-run-vgrid-probe run_vgrid_probe' $S && grep -q 'm0_run m50-check-vgrid chk_vgrid' $S && ok "the virtual grid probe and its check are steps of the smoke script" || fail "the virtual grid steps are not registered in the smoke script"
grep -q 'cp "$HERE/vgridprobe.lua"' $S && ok "the smoke script puts vgridprobe.lua into the probe's home" || fail "vgridprobe.lua is not copied into the probe's home"
bash -n $S && ok "the smoke script parses" || fail "the smoke script has a syntax error"
python3 -I -c "import ast,sys; ast.parse(open('$P').read())" && ok "the probe parses" || fail "the probe has a syntax error"
# 2b. the clean-run check looks for crash reports (a file), not for words in the logs: "default" contains "fault" and failed the first run of this check (windows-m1 9282c76)
if sed -n '/^chk_vgrid()/,/^}/p' $S | grep -q 'grep.*-E "grid\.\*(crash|fault)'; then fail "chk_vgrid searches the logs for the words crash or fault (the word 'default' contains 'fault')"; else ok "chk_vgrid does not search the logs for the words crash or fault"; fi
sed -n '/^chk_vgrid()/,/^}/p' $S | grep -q 'logs/crash' && ok "chk_vgrid looks for crash reports in logs/crash" || fail "chk_vgrid does not look for crash reports"
# 2c. M50 stage 2 first CI run (windows-m1 4396b49): the probe's keys() helper cleared the list BEFORE it read it (rotkeys saw nothing), and the long job was cut at its 100 minute step limit during the restart cycles (the run had grown to 97 minutes)
sed -n '/def keys(clear=False)/,/return got/p' $P | grep -q 'VT_KS \[' && sed -n '/def keys(clear=False)/,/return got/p' $P | awk '/VT_KS/ && !r {r=NR} /VT_KC/ && !c {c=NR} END {exit !(r && c && r < c)}' && ok "the probe reads the keys before it clears them" || fail "the probe's keys() helper does not read before it clears"
step=$(awk '/name: Start it headless and check$/ {f=1} f && /timeout-minutes:/ {print $2; exit}' .github/workflows/windows-m1.yml)
[ "${step:-0}" -ge 140 ] && ok "the long headless step has room for the virtual grid probe ($step minutes)" || fail "the long headless step limit is $step minutes: the run needs about 105 with the stage 3 probe"
# 2d. M50 stage 3 first CI run (windows-m1 bbabdb6): the console function SLOTS was defined before the script was loaded and a script load clears the globals: every later call said "?"; the probe also ran out of its program time (exit-after) before the last two checks
grep -q 'function SLOTS' $P && fail "the probe defines SLOTS as a console global (a script load clears it)" || ok "the probe sends the slot function with every call"
ea=$(sed -n '/^run_vgrid_probe()/,/^}/p' $S | grep -o 'exit-after=[0-9]*' | head -1 | cut -d= -f2)
[ "${ea:-0}" -ge 700 ] && ok "the virtual grid probe's program lives long enough for all its steps (exit-after=$ea)" || fail "exit-after=$ea is too short for the virtual grid probe"
# 3. the Windows device is the real pipe device
if grep -q 'not on Windows (switched off)' $D; then fail "the Windows device still has the switch-off"; else ok "the Windows device has no switch-off"; fi
grep -q 'return open_device(id, cols, rows, 0, 1, on_change, ctx);' $D && grep -q 'verdandi-grid-%lu-%d-m0000001' $D && ok "vgrid_open is the pipe device with the serial the Linux virtual grid has (m0000001)" || fail "vgrid_open is not the pipe device with serial m0000001"
grep -q 'sdl_bridge_grid_test' matron/src/weaver.cc matron/src/platform/macos/sdl_bridge.h && ok "the window test hook (grid_test) is declared and registered" || fail "the grid_test hook is missing"
# 3b. M50 stage 2: the Windows build has the window features (VGRID_WINDOW) and its device has the one-write key batch; the test hook does the modifiers, Esc and focus loss
grep -q 'void vgrid_key_batch' $D && ok "the Windows device has vgrid_key_batch (a chord is one write)" || fail "the Windows device has no vgrid_key_batch"
grep -q 'what == 5 || what == 6 || what == 7' matron/src/platform/macos/sdl_bridge.cc && ok "the grid_test hook drives modifiers, Esc and focus loss" || fail "the grid_test hook cannot drive modifiers, Esc and focus loss"
# 3c. M50 stage 3: the switch is in the Windows build and the probe has a script for it
grep -q 'vgridswitch.lua' $S && ok "the smoke script puts vgridswitch.lua into the probe's home" || fail "vgridswitch.lua is not copied into the probe's home"
grep -q 'fake_grid_key' matron/src/weaver.cc && ok "the CI hook for a key of a fake grid is registered" || fail "no CI hook for a key of a fake grid"
out3=$(lua5.3 - << 'LUA' 2>&1
local lit, refreshes = {}, 0
local function vport(name, cols, rows)
  local v = {name = name, cols = cols, rows = rows}
  function v:all(z) lit = {} end
  function v:led(x, y, z) lit[#lit + 1] = x .. "," .. y end
  function v:refresh() refreshes = refreshes + 1 end
  return v
end
local p1 = vport("fake 128 m1000001", 16, 8)
grid = {vports = {p1}}
function grid.connect(i) return grid.vports[i] end
screen = setmetatable({}, {__index = function() return function() end end})
dofile("windows/ci/vgridswitch.lua")
init()
local fails = 0
local function check(c, w) if not c then fails = fails + 1; print("FAIL " .. w) end end
check(SW.ready and #lit == 8 and refreshes == 1, "it drew the diagonal of the grid on port 1 once (" .. #lit .. ")")
p1.key(3, 3, 1); p1.key(3, 3, 0)
check(table.concat(SW.keys, " ") == "3,3:1 3,3:0", "it recorded the keys")
grid.add({}); grid.add({}); grid.remove({})
check(SW.adds == 2 and SW.removes == 1 and #lit == 8 and refreshes == 1, "it counts the adds and removes and does not draw again (a switch shows what the program copied)")
print(fails == 0 and "lua ok" or "lua failed")
LUA
)
echo "$out3" | grep -q "^lua ok$" && ok "vgridswitch.lua uses port 1, draws once, records keys, counts adds and removes" || { echo "$out3"; fail "vgridswitch.lua does not do what the probe expects"; }
# 4. the probe's script against a stub of the grid API: finds the virtual grid on port 3 beside two real grids, draws the diagonal, records keys, is told of an add and a remove
out=$(lua5.3 - << 'LUA' 2>&1
local lit, all_calls, refreshes = {}, 0, 0
local function vport(name, cols, rows)
  local v = {name = name, cols = cols, rows = rows, device = name ~= "none" and {} or nil}
  function v:all(z) all_calls = all_calls + 1; lit = {} end
  function v:led(x, y, z) lit[#lit + 1] = x .. "," .. y .. "=" .. z end
  function v:refresh() refreshes = refreshes + 1 end
  return v
end
grid = {vports = {vport("fake 128 m1000001", 16, 8), vport("fake 256 m1000002", 16, 16), vport("virtual grid m0000001", 16, 8), vport("none", 0, 0)}}
function grid.connect(i) return grid.vports[i] end
screen = setmetatable({}, {__index = function() return function() end end})
local clock = 0
util = {time = function() clock = clock + 0.001; return clock end}
dofile("windows/ci/vgridprobe.lua")
init()
local fails = 0
local function check(c, w) if not c then fails = fails + 1; print("FAIL " .. w) end end
check(GP.ready and GP.port == 3 and GP.name == "virtual grid m0000001", "the script found the virtual grid on port 3 (" .. tostring(GP.port) .. " " .. tostring(GP.name) .. ")")
check(#lit == 8 and lit[1] == "1,1=15" and lit[8] == "8,8=15", "it drew the diagonal of the 16 x 8 grid (" .. #lit .. " leds)")
check(refreshes == 1, "it refreshed once")
grid.vports[3].key(4, 3, 1); grid.vports[3].key(4, 3, 0)
check(table.concat(GP.keys, " ") == "4,3:1 4,3:0" and #GP.times == 2 and GP.times[2] > GP.times[1], "it recorded the keys and their times: " .. table.concat(GP.keys, " "))
grid.vports[3].cols, grid.vports[3].rows = 16, 16
grid.remove({}); grid.add({})
check(GP.adds == 1 and GP.removes == 1 and #lit == 16, "it counted an add and a remove and drew the 16 x 16 diagonal again (" .. GP.adds .. " " .. GP.removes .. " " .. #lit .. ")")
-- no virtual grid: the script says so and does not fail
grid.vports[3] = vport("none", 0, 0)
dofile("windows/ci/vgridprobe.lua")
init()
check(GP.ready == false and GP.port == 0, "without a virtual grid the script is not ready")
print(fails == 0 and "lua ok" or "lua failed")
LUA
)
echo "$out" | grep -q "^lua ok$" && ok "vgridprobe.lua finds the virtual grid among real ones, draws, records keys and counts adds and removes" || { echo "$out"; fail "vgridprobe.lua does not do what the probe expects"; }
[ "$bad" = 0 ] && { echo "windows_vgrid_probe_test: all passed"; exit 0; }
echo "windows_vgrid_probe_test: failed"; exit 1
