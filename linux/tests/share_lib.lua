-- M71 (docs/port/phase-m71.md): the helpers of probe_share_real.lua, which runs in norns itself (linux/tests/norns_probe.sh, VERDANDI_TEST_HOOKS=1). the "other program" is norns' own OSC input (port 10111):
-- it talks to the OSC front on 127.0.0.1:12002 (serialosc's place) and to the port of each device, the way a Max for Live device or a serialosc client does. what the probe sees is written as "PROBE ..." lines;
-- linux/tests/run_all.sh (and windows/ci/maiden_probe.py, the same steps on Windows) checks them.
S = S or {}
S.inbox = {}
S.counter = 0
osc.event = function(path, args, from) S.inbox[#S.inbox + 1] = {path = path, args = args or {}, from = from} end
function S.send(port, path, ...) osc.send({"127.0.0.1", port}, path, {...}) end
function S.clear() S.inbox = {} end
function S.count(path, pred)
  local n = 0
  for _, e in ipairs(S.inbox) do if e.path == path and (not pred or pred(e)) then n = n + 1 end end
  return n
end
-- the real grids as the PORTS page sees them: serial -> {name, cols, rows, state, plugged, path}
function S.real()
  local t = {}
  for line in tostring(_norns.share_real_list()):gmatch("[^\n]+") do
    local f = {}
    for part in (line .. "\t"):gmatch("([^\t]*)\t") do f[#f + 1] = part end
    t[#t + 1] = {serial = f[1], name = f[2], cols = tonumber(f[3]), rows = tonumber(f[4]), state = f[5], plugged = f[6], path = f[7]}
  end
  return t
end
function S.by_name(name) for _, g in ipairs(S.real()) do if g.name == name then return g end end end
function S.devices() local n = 0 for _ in pairs(grid.devices) do n = n + 1 end return n end
function S.has(name) for _, d in pairs(grid.devices) do if d.name:sub(1, #name + 1) == name .. " " then return true end end return false end
function S.leds(i) local s, n = _norns.fake_grid_leds(i) return n, s end
-- the ports the front listed: id -> port
function S.listed()
  local t = {}
  for _, e in ipairs(S.inbox) do if e.path == "/serialosc/device" then t[tostring(e.args[1])] = e.args[3] end end
  return t
end
function S.say(...) print("PROBE " .. table.concat({...}, " ")) end
-- a script's connection to slot 1: counts the keys it gets
function S.connect(name)
  grid.vports[1].name = name .. " " .. S.by_name(name).serial
  grid.update_devices()
  S.g = grid.connect(1)
  S.g.key = function(x, y, z) S.counter = S.counter + 1 end
end
