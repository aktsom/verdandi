-- the colour nudge of LOOK (Linux desktop and Windows, M53 step C5, docs/port/phase-m53-c5.md): on a colour row E3 (the wheel, the keys - and =) steps the whole hex code as ONE 24-bit number, no digit selection.
--   the step is 8 by default (1, 2, 4, 8, 16, 32; saved as nudge_step in ui.conf, no row for it: CTRL+E3 or CTRL + - / = on a colour row changes it). a slow turn or one key press moves by the step; turning fast
--   (turns less than 0.2 s apart, the same way) makes it 8 times as much after 8 turns and 64 times after 24 ("8, 64, 512" at the default step, as norns encoders speed up), slowing down or turning back returns to the step.
--   it stops at 000000 and FFFFFF. a release of a key (delta 0) does nothing, an auto-repeat is one turn. nothing is scanned or written per step: the colour is shown at once (the page's preview), and written ONCE when
--   it is kept (K3, leaving the row, leaving the page) the same way the colour picker and the paste write it; K2 puts back the colour the row had before the nudging started.
local N = {}

N.STEPS = {1, 2, 4, 8, 16, 32}
N.DEFAULT_STEP = 8
N.MAX = 0xFFFFFF
N.GAP = 0.2          -- seconds between two turns that still count as "fast"
N.AFTER = {8, 24}    -- fast turns in a row before the step is 8 times, then 64 times as much
N.FACTOR = {1, 8, 64}

N.now = function() if util ~= nil and util.time ~= nil and _norns ~= nil and _norns.get_time ~= nil then return util.time() end return os.clock() end

local last_t, last_dir, streak = nil, 0, 0

--- forget the speed (a new nudge, another row)
function N.reset() last_t, last_dir, streak = nil, 0, 0 end

--- one turn in direction dir (1 or -1): the multiplier of the step (1, 8 or 64)
function N.speed(dir)
  local t = N.now()
  if last_t ~= nil and dir == last_dir and t - last_t <= N.GAP then streak = streak + 1 else streak = 0 end
  last_t, last_dir = t, dir
  if streak >= N.AFTER[2] then return N.FACTOR[3] end
  if streak >= N.AFTER[1] then return N.FACTOR[2] end
  return N.FACTOR[1]
end

--- the code (6 hex digits) moved by amount (negative = down) as one number, stopping at min (default 000000) and FFFFFF. the colour of the SCREEN is never black (it would hide the screen, as ever: the code 000000 is refused
--- there), so that row stops at 000001
function N.move(hex, amount, min)
  local n = tonumber(hex, 16) or 0
  n = math.max(min or 0, math.min(N.MAX, n + amount))
  return string.format("%06X", n)
end

--- the step setting: one of N.STEPS (a value that is not one gives the default)
function N.valid_step(s)
  for _, v in ipairs(N.STEPS) do if v == s then return s end end
  return N.DEFAULT_STEP
end

--- the next or previous step of the list (the ends stay)
function N.step_after(s, dir)
  local at = 1
  for i, v in ipairs(N.STEPS) do if v == s then at = i end end
  return N.STEPS[math.max(1, math.min(#N.STEPS, at + (dir > 0 and 1 or -1)))]
end

--- the amount of one turn in dir at the saved step: step * speed
function N.amount(dir, step)
  return dir * N.valid_step(step) * N.speed(dir)
end

-- ---- the session of a page (SCREEN and THEME use the same three calls): page.nudging = {key = <the row's part>, orig = <the colour before>, cur = <the colour now>} while there is a nudge that is not kept yet

--- one turn on the colour of `key` (the page's stored colour is `base`): the page's preview shows it at once, nothing is written. delta 0 (a release) does nothing. true when the colour changed
function N.turn(page, key, base, step, delta, preview, min)
  if delta == nil or delta == 0 then return false end
  local dir = delta > 0 and 1 or -1
  if page.nudging == nil or page.nudging.key ~= key then
    page.nudging = {key = key, orig = base, cur = base}
    N.reset()
  end
  local n = N.move(page.nudging.cur, N.amount(dir, step), min)
  if n == page.nudging.cur then return false end -- (at 000000 or FFFFFF: it stops)
  page.nudging.cur = n
  preview(n)
  return true
end

--- keep what is nudged: write it once (keep(hex) writes it the way the picker does and returns the message); a nudge that came back to where it started writes nothing. true when something was kept
function N.keep(page, keep)
  local s = page.nudging
  if s == nil then return false end
  page.nudging = nil
  if s.cur == s.orig then page.msg = nil return false end
  page.msg = keep(s.cur, s.key)
  return true
end

--- K2: the colour the row had before the nudging started is shown again (restore() does it, as the picker's K2 does)
function N.cancel(page, restore)
  if page.nudging == nil then return false end
  page.nudging = nil
  restore()
  page.msg = "restored"
  return true
end

return N
