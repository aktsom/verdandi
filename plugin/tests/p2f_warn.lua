-- plugin stage P2f, CI only: a script that only says it runs and whether the norns screen shows the "already runs in another instance" banner. The same text is copied as p2f_warn_a and p2f_warn_b (two scripts).
local name = norns.state.shortname
local t0, seen, n = util.time(), false, 0
local snap = require 'core/companion_snapshot'
function init()
  print("P2F WARN init " .. name)
  local m = metro.init()
  m.time = 0.5
  m.event = function()
    n = n + 1
    if snap.banner ~= nil then seen = true end
    if n == 40 then print("P2F WARN DONE " .. name .. " banner-seen=" .. tostring(seen)); metro.free(m.id) end
  end
  m:start()
end
function redraw() screen.clear(); screen.level(15); screen.move(10, 20); screen.text(name); screen.update() end
