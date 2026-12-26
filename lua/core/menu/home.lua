local m = {
  pos = 1,
  list = {"SELECT", "SYSTEM", "SLEEP"}
}

-- the plug-in (P2y, S1): no SLEEP. A plug-in lives and ends with the host's project; SLEEP would set the output level to 0 and ask for a shutdown. RESTART stays under SYSTEM
if _norns.companion_dev_slots ~= nil then m.list = {"SELECT", "SYSTEM"} end

m.init = function()
  _menu.timer.time = 1
  _menu.timer.count = -1
  _menu.timer.event = function() _menu.redraw() end
  _menu.timer:start()
end

m.deinit = function()
  _menu.timer:stop()
end

m.key = function(n,z)
  if _menu.errordetail then -- the plain message about a failed engine: any key puts it away (the short "error:" line stays on the home page)
    if z == 1 then _menu.errordetail = nil; _menu.redraw() end
    return
  end
  if n == 2 and z == 1 then
    _menu.showstats = not _menu.showstats
    _menu.redraw()
  elseif n == 3 and z == 1 then
    if _menu.alt == false then
      _menu.set_page(m.list[m.pos])
    else
      norns.script.clear()
      _menu.m["PARAMS"].reset()
      _menu.locked = true
    end
  end
end

m.enc = function(n,delta)
  if n == 2 then
    m.pos = util.clamp(m.pos + delta, 1, #m.list)
    _menu.redraw()
  end
end

local xrun_warn_count = 0
local draw_stats = function()
  screen.level(1)
  if norns.is_norns then
    screen.move(127,55)
    screen.text_right(norns.battery_current.."mA @ ".. norns.battery_percent.."%")
    --screen.move(36,10)
  end

  -- (the numbers come from the stat thread, every two seconds: until the first one has come, and on a system with no stat thread, they are 0 rather than an error. docs/port/phase-m11.md)
  local cpus = norns.cpu or {}
  screen.move(0,10) screen.text("cpu")
  for i=1,4 do
    screen.move(6+(i*14),10) 
    screen.text((cpus[i] or 0)..".")
  end

  screen.move(80,10)
  local cpu = _norns.audio_get_cpu_load and math.floor(_norns.audio_get_cpu_load()) or 0
  screen.text(tostring(cpu)..'%')
  local xruns = _norns.audio_get_xrun_count and _norns.audio_get_xrun_count() or 0
  if xruns > 0 then
    xrun_warn_count = 4
  end
  if xrun_warn_count > 0 then 
    screen.move(98,10)
    screen.level(xrun_warn_count * 3)
    screen.text("!!!")
    screen.level(1)
    xrun_warn_count = xrun_warn_count - 1 
  end

  -- a temperature of 0 is "not known" (Windows has no way to read it): nothing is drawn then
  if (norns.temp or 0) > 0 then
    screen.move(127,10)
    screen.text_right(norns.temp .. "c")
  end

  screen.move(0,20)
  screen.text("disk " .. (norns.disk or 0) .. "M")
  screen.move(127,20)
  if wifi and wifi.state and wifi.state > 0 and wifi.ip then
    screen.text_right(wifi.ip)
  end
  screen.move(127,45)
  screen.text_right(norns.version and norns.version.update or "")
  -- Windows build: which build is running ("0.2.0 4c82066", the first line of BUILD.txt; the same as in the first lines of norns.log and launcher.log)
  local build = os.getenv("VERDANDI_BUILD")
  if build and build ~= "" then
    screen.level(2)
    screen.move(127,55)
    screen.text_right(build)
    screen.level(15)
  end

  screen.level(15)
  screen.move(127,35)
  screen.text_right(string.upper(norns.state.name))
end

m.redraw = function()
  screen.clear()
  if _menu.errordetail then
    for i, l in ipairs(_menu.errordetail) do
      screen.level(i == 1 and 15 or 10)
      screen.move(0, 6 + 10 * i)
      screen.text(l)
    end
    screen.level(4)
    screen.move(0, 62)
    screen.text("any key: ok")
    screen.update()
    return
  end
  _menu.draw_panel()
  for i=1,#m.list do
    screen.move(0,25+10*i)
    if(i==m.pos) then
      screen.level(15)
    else
      screen.level(4)
    end
    screen.text(m.list[i].." >")
  end

  if not _menu.showstats then
    local line = string.upper(norns.state.name)
    if(_menu.scripterror and _menu.errormsg ~= 'NO SCRIPT') then
      line = "error: " .. _menu.errormsg
      if util.string_starts(_menu.errormsg,"missing") then
        screen.level(8)
        screen.move(0,25)
        screen.text("try 'SYSTEM > RESTART'")
      elseif util.string_starts(_menu.errormsg,"version") then
        screen.level(8)
        screen.move(0,25)
        screen.text("try 'SYSTEM > UPDATE'")
      end
    end
    screen.level(15)
    screen.move(0,15)
    screen.text(line)
  else
    draw_stats()
  end
  
  if _menu.alt==true and m.pos==1 then
    screen.clear()
    screen.move(64,40)
    screen.level(15)
    screen.text_center("CLEAR")
  end

  screen.update()
end

return m
