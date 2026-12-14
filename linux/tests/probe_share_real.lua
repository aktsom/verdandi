-- M71 (docs/port/phase-m71.md): SHARE of real grids, in the real program with two fake grids (a 128 and a 256: serials m1000001 and m1000002, the hooks of VERDANDI_TEST_HOOKS=1). every PROBE line is checked by run_all.sh
dofile(os.getenv("NORNS_HOME") .. "/norns/linux/tests/share_lib.lua")
S.say("fake", tostring(_norns.fake_grid(16, 8, "fake128")), tostring(_norns.fake_grid(16, 16, "fake256")))
#sleep 2
S.say("devices", tostring(S.devices()), tostring(S.has("fake128")), tostring(S.has("fake256")))
S.say("real", #S.real(), S.real()[1].serial, S.real()[2].serial, S.real()[1].state, S.real()[2].state, S.real()[1].cols .. "x" .. S.real()[1].rows, S.real()[2].cols .. "x" .. S.real()[2].rows)
S.connect("fake128")
#sleep 1
S.say("script connected", tostring(S.g.device ~= nil))
_norns.fake_grid_key(1, 2, 3, true)
_norns.fake_grid_key(1, 2, 3, false)
#sleep 1
S.say("script keys before", S.counter)
S.say("holder start")
#sh python3 -c 'import socket,time;s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.bind(("127.0.0.1",12002));time.sleep(9)' & echo started
#sleep 1
S.say("blocked set", tostring(_norns.share_real_set(S.by_name("fake128").serial, 1)), S.by_name("fake128").state, S.by_name("fake256").state)
S.say("blocked still in list", tostring(S.has("fake128")), tostring(S.g.device ~= nil))
#sleep 9
S.say("holder gone")
S.say("share 1", tostring(_norns.share_real_set(S.by_name("fake128").serial, 1)), S.by_name("fake128").state)
S.say("share 2", tostring(_norns.share_real_set(S.by_name("fake256").serial, 1)), S.by_name("fake256").state)
#sleep 1
S.say("removed from scripts", S.devices(), tostring(S.has("fake128")), tostring(S.has("fake256")), tostring(S.g.device ~= nil))
S.say("slot name kept", grid.vports[1].name)
S.clear()
S.send(12002, "/serialosc/list", "127.0.0.1", 10111)
S.send(12002, "/serialosc/notify", "127.0.0.1", 10111)
#sleep 1
S.say("listed", S.count("/serialosc/device"), tostring(next(S.listed()) ~= nil))
S.ids = {} for id, port in pairs(S.listed()) do S.ids[#S.ids + 1] = id .. ":" .. tostring(port) end table.sort(S.ids)
S.say("ids", table.concat(S.ids, ","))
S.ports = S.listed()
-- the other program asks each device to send to norns' port and sets LEDs of its own
for id, port in pairs(S.ports) do S.send(port, "/sys/port", 10111); S.send(port, "/sys/host", "127.0.0.1") end
#sleep 1
S.send(S.ports["m1000001"], "/monome/grid/led/set", 3, 2, 1)
S.send(S.ports["m1000001"], "/monome/grid/led/set", 5, 4, 1)
S.send(S.ports["m1000002"], "/monome/grid/led/all", 1)
#sleep 1
S.say("leds 128", (S.leds(1)))
S.say("leds 256", (S.leds(2)))
S.clear()
_norns.fake_grid_key(1, 4, 5, true)
_norns.fake_grid_key(2, 15, 14, true)
_norns.fake_grid_key(1, 4, 5, false)
#sleep 1
S.say("keys to other", S.count("/monome/grid/key"), S.count("/monome/grid/key", function(e) return e.args[1] == 4 and e.args[2] == 5 and e.args[3] == 1 end), S.count("/monome/grid/key", function(e) return e.args[1] == 15 and e.args[2] == 14 and e.args[3] == 1 end))
S.say("script keys while shared", S.counter)
-- give the 128 back: the picture of the other program is gone, the script has it and gets keys, the other program gets none
S.say("share 1 off", tostring(_norns.share_real_set(S.by_name("fake128").serial, 0)), S.by_name("fake128").state)
#sleep 1.5
S.say("given back", S.devices(), tostring(S.has("fake128")), tostring(S.has("fake256")), tostring(S.g.device ~= nil))
S.say("leds 128 after", (S.leds(1)))
S.say("leds 256 still", (S.leds(2)))
S.clear()
_norns.fake_grid_key(1, 6, 6, true)
_norns.fake_grid_key(1, 6, 6, false)
#sleep 1
S.say("keys after give back", S.count("/monome/grid/key"), S.counter)
-- share it again, then unplug it while it is shared
S.say("share 1 on", tostring(_norns.share_real_set(S.by_name("fake128").serial, 1)), S.by_name("fake128").state)
#sleep 1
S.clear()
S.send(12002, "/serialosc/notify", "127.0.0.1", 10111)
#sleep 0.5
S.say("unplug", tostring(_norns.fake_grid_plug(1, false)))
#sleep 1.5
S.say("unplugged", S.by_name("fake128").state, S.by_name("fake128").plugged, S.count("/serialosc/remove"), tostring(S.has("fake128")), S.devices())
S.clear()
S.send(12002, "/serialosc/notify", "127.0.0.1", 10111)
#sleep 0.5
S.say("replug", tostring(_norns.fake_grid_plug(1, true)))
#sleep 2
S.say("replugged", S.by_name("fake128").state, S.by_name("fake128").plugged, S.count("/serialosc/add"), tostring(S.has("fake128")), S.devices())
-- the other program is told the new port of the device (serialosc sends /serialosc/add), sets its port again and draws
for _, e in ipairs(S.inbox) do if e.path == "/serialosc/add" and e.args[1] == "m1000001" then S.ports["m1000001"] = e.args[3] end end
S.send(S.ports["m1000001"], "/sys/port", 10111)
S.send(S.ports["m1000001"], "/monome/grid/led/set", 9, 5, 1)
#sleep 1
S.say("led after replug", (S.leds(1)))
S.clear()
_norns.fake_grid_key(1, 7, 7, true)
_norns.fake_grid_key(1, 7, 7, false)
#sleep 1
S.say("keys after replug", S.count("/monome/grid/key"))
-- on and off ten times
S.clear()
for i = 1, 10 do _norns.share_real_set(S.by_name("fake128").serial, 0); _norns.share_real_set(S.by_name("fake128").serial, 1) end
_norns.share_real_set(S.by_name("fake128").serial, 0)
#sleep 2
S.say("ten times", S.by_name("fake128").state, S.devices(), tostring(S.has("fake128")), tostring(S.g.device ~= nil), (S.leds(1)))
S.clear()
_norns.fake_grid_key(1, 1, 1, true)
_norns.fake_grid_key(1, 1, 1, false)
#sleep 1
S.say("after ten times keys", S.count("/monome/grid/key"), S.counter)
-- both off
S.say("off 2", tostring(_norns.share_real_set(S.by_name("fake256").serial, 0)))
#sleep 1.5
S.say("all off", S.devices(), S.by_name("fake128").state, S.by_name("fake256").state, (S.leds(2)))
-- M72: the script's picture goes dark the moment SHARE is on (no key press), the other program's lights show as it sends them, and the script's picture is back the moment SHARE is off (the script does not redraw)
S.g:all(0) S.g:led(2, 2, 15) S.g:led(3, 3, 8) S.g:led(4, 4, 4) S.g:refresh()
#sleep 1
S.say("m72 script leds", (S.leds(1)))
S.say("m72 share on", tostring(_norns.share_real_set(S.by_name("fake128").serial, 1)))
#sleep 0.5
S.say("m72 dark at once", (S.leds(1)))
S.clear()
S.send(12002, "/serialosc/list", "127.0.0.1", 10111)
#sleep 0.5
S.ports = S.listed()
S.send(S.ports["m1000001"], "/sys/port", 10111)
S.send(S.ports["m1000001"], "/monome/grid/led/set", 9, 5, 1)
#sleep 0.5
S.say("m72 other program lights", (S.leds(1)))
S.say("m72 share off", tostring(_norns.share_real_set(S.by_name("fake128").serial, 0)))
#sleep 0.5
S.say("m72 script layout back", (S.leds(1)))
S.say("done")
