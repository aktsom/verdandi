-- P2h, CI only: the X of the norns window must not end the companion. window_test(6) is the X (the same code as the window manager's close button), 7 reports the window's state in norns.log ("window report: hidden=N"),
-- 8 is the plug-in's button (show / hide). Lines "P2H ..." go to norns-out.log: if the program had ended, the later lines would not be there.
local function say(s) print("P2H " .. s) end
local function go()
  clock.sleep(8) -- the script's start-up and the window are done
  say("HOOKS " .. tostring(_norns.window_test(7)))
  clock.sleep(1)
  _norns.window_test(6); clock.sleep(4); say("ALIVE AFTER X 1")
  _norns.window_test(6); clock.sleep(4); say("ALIVE AFTER X 2")
  _norns.window_test(8); clock.sleep(2); say("BUTTON 1 DONE")   -- the window comes back
  _norns.window_test(8); clock.sleep(2); say("BUTTON 2 DONE")   -- and is hidden again
  _norns.window_test(8); clock.sleep(2)                          -- and comes back
  say("DONE")
end
clock.run(go)
