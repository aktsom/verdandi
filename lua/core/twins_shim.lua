-- lua/core/twins_shim.lua: the wrapper around the REAL installer of the script twins (lib/installer.lua), Windows only (D-TWINS-2, plugin/docs/phase-twins-engine.md).
-- twins' installer is written for a norns with Linux: it reads the processor of scsynth with `od`, compares installed files with `cmp`, installs with a shell block (python3, find, cp) and restarts the services.
-- On Windows the engine of twins is built on this PC from the script's own source (windows/twins/twins-engine.exe and twins-build.ps1, started before sclang by the launcher/companion). This wrapper runs twins'
-- installer UNCHANGED (its source is loaded as it is, twins' files are never edited) and answers only the three command patterns:
--   1. the architecture probe (od ... scsynth)           -> the header of a 64-bit x86 ELF file, so that the installer finds its x86_64 file (lib/plugin/x86_64/Twins.so.in must exist: it is what the installer needs to see)
--   2. the installed check (cmp -s ... Twins.sc ... Twins.so)   -> "ok" when the engine built on this PC matches the script's source (status.txt state=ok)
--   3. the install block (python3 ctypes ... cp ... echo installed) -> the build on this PC (twins-engine sync/start), with a progress message; when the engine is built: "installed" -> twins' own "restart" screen and K3
-- twins' own screens and update flow stay real. While the build runs, or when it failed, this wrapper draws the Verdandi message instead. If the installer is not recognised (twins changed those commands) a clear
-- message is shown and the details go to the log; nothing vague.
-- active only when VERDANDI_TWINS_STATE is set (the Windows launcher and companion set it) and the script folder has lib/plugin/Twins.cpp.
local M = {}

local ELF_X86_64 = "  127  69  76  70   2   1   1   0   0   0   0   0   0   0   0   0   3   0  62   0\n"

local function getenv(n) local v = os.getenv(n); if v and v ~= "" then return (v:gsub("\\", "/")) end end

function M.config()
  local state = getenv("VERDANDI_TWINS_STATE")
  if not state then return nil end
  return { state = state:gsub("/$", ""), tool = getenv("VERDANDI_TWINS_TOOL"), app = getenv("VERDANDI_TWINS_APP"), home = getenv("VERDANDI_TWINS_HOME") }
end

--- is this include the installer of twins, and should it be wrapped? (cheap, called for every include)
function M.wants(file, path)
  if file ~= "lib/installer" then return false end
  if not M.config() then return false end
  local root = (norns and norns.state and norns.state.path or ""):gsub("\\", "/")
  local f = io.open(root .. "/lib/plugin/Twins.cpp", "rb")
  if not f then return false end
  f:close()
  return true
end

local function read_all(p)
  local f = io.open(p, "rb")
  if not f then return nil end
  local s = f:read("a")
  f:close()
  return s
end

function M.read_status(cfg)
  local t = read_all(cfg.state .. "/status.txt") or ""
  local st = {}
  for k, v in t:gmatch("([%w_]+)=([^\r\n]*)") do st[k] = v end
  st.state = st.state or ""
  return st
end

-- the short texts of the screen (128 px: about 24 characters per line)
function M.step_text(step)
  step = tostring(step or "")
  local a, b = step:match("(%d+) of (%d+)")
  if step:find("downloading", 1, true) then return "downloading " .. (a or "?") .. "/" .. (b or "?") end
  if step:find("unpacking", 1, true) then return "unpacking " .. (a or "?") .. "/" .. (b or "?") end
  if step:find("compiling", 1, true) then return "compiling (a few minutes)" end
  if step:find("installing", 1, true) then return "saving the engine" end
  if step:find("preparing", 1, true) then return "preparing" end
  return "starting"
end

function M.failed_text(st)
  local k, d = st.fail_kind or "", st.detail or ""
  if k == "nonet" then return { "No Internet", "can't fetch the compiler", "K3: Try again" } end
  if k == "download" then return { "Download Failed", "try again later", "K3: Try again" } end
  if k == "compile" then return { "Twins Engine Changed", "can't build it here yet", "see the Verdandi log" } end
  if k == "tools" and d:find("could not be started", 1, true) then return { "Twins Engine Changed", "can't rebuild here", "see the Verdandi log" } end
  if k == "source" then return { "Twins Engine Changed", "source not readable", "see the Verdandi log" } end
  return { "Engine Build Failed", "see the Verdandi log", "K3: Try again" }
end

--- load the real installer with the answers of this PC. returns what the real installer returns (its table I), with draw/key wrapped
function M.load(path, real_util, real_norns)
  local cfg = M.config()
  real_util = real_util or util
  real_norns = real_norns or norns
  local seen = { od = false, cmp = false, install = false }
  local msg -- lines to draw instead of twins' own screen (nil: twins' own)
  local poll_on = false
  local unrecognised = nil
  local I

  local function log(s) print("twins (Verdandi): " .. s) end
  local function ok_now() return M.read_status(cfg).state == "ok" end

  local u = setmetatable({}, { __index = real_util })
  u.os_capture = function(cmd, raw)
    cmd = tostring(cmd)
    if cmd:find("od -An -tu1", 1, true) and cmd:find("scsynth", 1, true) then
      seen.od = true
      return ELF_X86_64
    end
    if cmd:find("cmp -s", 1, true) and cmd:find("Twins.sc.in", 1, true) and cmd:find("Twins.so", 1, true) then
      seen.cmp = true
      return ok_now() and "ok\n" or ""
    end
    return real_util.os_capture(cmd, raw)
  end

  local function run_tool(verb, cb)
    if not (cfg.tool and cfg.app and cfg.home) then log("the engine tool is not configured (VERDANDI_TWINS_TOOL/APP/HOME)") cb("") return end
    local root = (real_norns.state.path or ""):gsub("\\", "/"):gsub("/$", "")
    local cmd
    if verb == "sync" then cmd = string.format('"%s" sync "%s" "%s" "%s"', cfg.tool, cfg.home, cfg.app, cfg.state)
    else cmd = string.format('"%s" start "%s" "%s" "%s"', cfg.tool, root, cfg.app, cfg.state) end
    real_norns.system_cmd(cmd .. "; echo _done_", function(out) cb(tostring(out)) end)
  end

  -- the progress: reads status.txt until the build is done or has failed
  local function start_poll(done)
    if poll_on then return end
    poll_on = true
    local began, idle = os.time(), 0
    local function finish(kind, st)
      poll_on = false
      done(kind, st)
    end
    local function step()
      local st = M.read_status(cfg)
      if st.state == "ok" or st.state == "built-restart" then msg = nil return finish("built", st) end
      if st.state == "failed" then
        msg = M.failed_text(st)
        log("the engine build failed (" .. tostring(st.fail_kind) .. "): " .. tostring(st.detail))
        return finish("failed", st)
      end
      if st.state == "needs-build" and os.time() - tonumber(st.time or began) > 20 then
        -- the build worker was asked for but never reported (no "build started" line): say so after 20 s, not after 15 minutes
        msg = { "Engine Build Did Not Start", "see the Verdandi log", "K3: Try again" }
        log("the engine build was asked for but did not start within 20 s: taken as not started (twins-engine.log and build.log in the state folder)")
        return finish("failed", st)
      end
      if st.state == "building" or st.state == "needs-build" then
        msg = { "Building Twins Engine", M.step_text(st.step), "please wait" }
        idle = (os.time() - tonumber(st.time or began) > 900) and idle + 1 or 0
        if idle > 0 then
          msg = { "Engine Build Stopped", "see the Verdandi log", "K3: Try again" }
          log("the engine build has not reported for 15 minutes: taken as stopped")
          return finish("failed", st)
        end
      end
      clock.run(function() clock.sleep(2) step() end)
    end
    step()
  end

  local n = setmetatable({}, { __index = real_norns })
  n.system_cmd = function(cmd, callback)
    cmd = tostring(cmd)
    if cmd:find("ctypes", 1, true) and cmd:find("Twins.sc.in", 1, true) and cmd:find("Twins.so", 1, true) then
      seen.install = true
      log("the engine of twins is built on this PC (the install block of twins' installer is answered here)")
      local failed_before = M.read_status(cfg).state == "failed"
      local function after(kind)
        if kind == "built" then callback("installed\n_done_") else callback("failed\n_done_") end
      end
      -- "try again" after a failed COPY retries the copy (sync); after any other failure it starts a new build (start)
      local verb = (failed_before and M.read_status(cfg).fail_kind ~= "copy") and "start" or "sync"
      run_tool(verb, function()
        start_poll(after)
      end)
      return
    end
    return real_norns.system_cmd(cmd, callback)
  end

  -- the real installer, loaded unchanged from its file
  local src = read_all(path)
  if not src then error("twins installer not readable: " .. tostring(path)) end
  local env = setmetatable({ util = u, norns = n }, { __index = _G })
  local chunk, err = load(src, "@" .. path, "t", env)
  if not chunk then error(err) end
  I = chunk()

  -- was it recognised? the architecture probe must have been asked, and (when twins' x86_64 file is there) the installed check
  local root = (real_norns.state.path or ""):gsub("\\", "/"):gsub("/$", "")
  local has_so = io.open(root .. "/lib/plugin/x86_64/Twins.so.in", "rb")
  if has_so then has_so:close() end
  if not seen.od then
    unrecognised = "the installer no longer asks for the processor the way Verdandi expects (od ... scsynth)"
  elseif not has_so then
    unrecognised = "lib/plugin/x86_64/Twins.so.in is missing from twins (its installer needs it)"
  elseif not seen.cmp then
    unrecognised = "the installer no longer checks the installed engine the way Verdandi expects (cmp -s ... Twins.sc ... Twins.so)"
  end
  if unrecognised then
    log("INSTALLER NOT RECOGNISED: " .. unrecognised .. ". twins changed its installer; Verdandi needs an update. The engine cannot be set up from here.")
    I.ok = false
  end

  -- the state when twins starts (the launcher/companion ran the check before sclang): a build may be running or may have failed
  local st0 = M.read_status(cfg)
  if not unrecognised and not I.ok then
    if st0.state == "building" or st0.state == "needs-build" then
      log("a build of the engine is running (started before this start)")
      start_poll(function(kind)
        if kind == "built" then I.key(3, 1) end -- twins' own install() -> answered above -> "installed" -> twins' own restart screen
      end)
    elseif st0.state == "failed" then
      msg = M.failed_text(st0)
      log("the engine is not there: " .. tostring(st0.detail))
    elseif st0.state == "built-restart" then
      I.key(3, 1)
    end
  end

  local real_draw, real_key = I.draw, I.key
  I.draw = function()
    local lines = unrecognised and { "Twins Installer Changed", "Verdandi can't run it", "see the Verdandi log" } or msg
    if not lines then return real_draw() end
    screen.clear()
    for i, s in ipairs(lines) do
      screen.level(i == 2 and 1 or 15)
      screen.move(64, ({ 20, 32, 48 })[i])
      screen.text_center(s)
    end
    screen.update()
  end
  I.key = function(nn, z)
    if unrecognised then return end
    if poll_on then return end -- the build runs: keys do nothing
    if msg and nn == 3 and z == 1 then msg = nil end -- K3 after a failure: twins' own install() asks again (answered above)
    return real_key(nn, z)
  end
  I.verdandi_unrecognised = unrecognised
  return I
end

return M
