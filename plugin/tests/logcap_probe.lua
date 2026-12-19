-- P2g log cap probe (CI): writes to stdout (norns-out.log) and stderr (norns.log) slowly, about 4 KB a second each, so a small cap is reached several times.
local line = string.rep("x", 190)
print("LOGCAP START")
local function flood()
  for i = 1, 300 do
    print(string.format("LOGCAP %04d %s", i, line))
    io.stderr:write(string.format("LOGCAP-ERR %04d %s\n", i, line))
    clock.sleep(0.05)
  end
  print("LOGCAP DONE")
end
clock.run(flood)
