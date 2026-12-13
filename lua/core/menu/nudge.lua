-- the colour nudge of LOOK (Linux desktop and Windows, M53 step C5, reworked by M55 step A, docs/port/phase-m55-brightness-nudge.md): on a colour row E3 (the wheel, the keys - and =) makes the colour LIGHTER or
-- DARKER in small, even steps; its hue and saturation stay. going up ends at white (FFFFFF), going down at black (000000; the SCREEN colour never reaches pure black, it stops at the last dim code of its own hue (M70)). the hex code on the row
-- follows as the result. every step is applied and saved at once, like every other menu value (the same call as the picker and the paste: ui.set_custom / box.set_part); there is no keep and no undo on the row.
-- hue and saturation are set with the picker (K3), as before.
--
-- the colour model is OKLab lightness (OKLCH): its lightness L is built to be perceptually even, so one step looks like the same change of brightness on a blue, a yellow or a grey (HSL lightness is not: a step of
-- HSL lightness is a big jump on yellow and a small one on blue). hue h and chroma C (the saturation) of the colour the owner started from are REMEMBERED while he stays on the row: at a lightness where the colour does
-- not fit the screen's colour range the chroma is reduced as little as needed, and it comes back on the way back, so black or white and back gives the same colour. a step is never dead: if a step of lightness
-- gives the same 8-bit code (near black and near white a step of 1 % is smaller than one 8-bit step), the lightness goes on in the same direction until the code changes.
--
-- the step (E3 slow turn, one key press): fine 0.5 %, normal 1 % (the default), wide 2 % of the lightness range; the screen shows them as 0.5x, 1x and 2x. CTRL+E3 or CTRL + - / = cycle fine, normal, wide (the ends stay); saved as nudge_step in ui.conf (the
-- word; an old number 1..32 is read as: 1, 2 fine; 4, 8 normal; 16, 32 wide), no row for it. turning fast (turns less than 0.2 s apart, the same way) makes it 3 times as much after 8 turns and 8 times after 24; slowing
-- down or turning back returns to the step. a release of a key (delta 0) does nothing, an auto-repeat is one turn.
local N = {}

N.STEPS = {"fine", "normal", "wide"}
N.DEFAULT_STEP = "normal"
N.SIZE = {fine = 0.005, normal = 0.01, wide = 0.02} -- of the lightness range (0 black .. 1 white)
N.LABEL = {fine = "0.5x", normal = "1x", wide = "2x"} -- (shown as a multiple of the normal step: M55 follow-up)
N.GAP = 0.2          -- seconds between two turns that still count as "fast"
N.AFTER = {8, 24}    -- fast turns in a row before the step is 3 times, then 8 times as much
N.FACTOR = {1, 3, 8}

N.now = function() if util ~= nil and util.time ~= nil and _norns ~= nil and _norns.get_time ~= nil then return util.time() end return os.clock() end

local last_t, last_dir, streak = nil, 0, 0

--- forget the speed (a new nudge, another row)
function N.reset() last_t, last_dir, streak = nil, 0, 0 end

--- one turn in direction dir (1 or -1): the multiplier of the step (1, 3 or 8)
function N.speed(dir)
  local t = N.now()
  if last_t ~= nil and dir == last_dir and t - last_t <= N.GAP then streak = streak + 1 else streak = 0 end
  last_t, last_dir = t, dir
  if streak >= N.AFTER[2] then return N.FACTOR[3] end
  if streak >= N.AFTER[1] then return N.FACTOR[2] end
  return N.FACTOR[1]
end

-- ---- the colour model: sRGB <-> OKLab (Bjorn Ottosson's matrices), as OKLCH (lightness, chroma, hue)
local function to_linear(c) c = c / 255; if c <= 0.04045 then return c / 12.92 end return ((c + 0.055) / 1.055) ^ 2.4 end
local function from_linear(c)
  if c <= 0.0031308 then return 12.92 * c end
  return 1.055 * (c ^ (1 / 2.4)) - 0.055
end
local function cbrt(x) if x < 0 then return -((-x) ^ (1 / 3)) end return x ^ (1 / 3) end

--- "RRGGBB" -> L, C, h (L 0..1, C >= 0, h in radians), or nil
function N.to_oklch(hex)
  local n = tonumber(hex, 16)
  if n == nil or #hex ~= 6 then return nil end
  local r, g, b = to_linear((n >> 16) & 255), to_linear((n >> 8) & 255), to_linear(n & 255)
  local l = cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b)
  local m = cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b)
  local s = cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b)
  local L = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s
  local a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s
  local bb = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s
  return L, math.sqrt(a * a + bb * bb), math.atan(bb, a)
end

local function linear_rgb(L, C, h)
  local a, b = C * math.cos(h), C * math.sin(h)
  local l = (L + 0.3963377774 * a + 0.2158037573 * b) ^ 3
  local m = (L - 0.1055613458 * a - 0.0638541728 * b) ^ 3
  local s = (L - 0.0894841775 * a - 1.2914855480 * b) ^ 3
  return 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
         -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
         -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
end

local function in_gamut(L, C, h)
  local r, g, b = linear_rgb(L, C, h)
  local e = 0.0005
  return r >= -e and r <= 1 + e and g >= -e and g <= 1 + e and b >= -e and b <= 1 + e
end

-- the dark end: an 8-bit code with values below about 40 has too few levels to keep a hue (R 1, B 8 is not the violet that was R 3, B 9, and a red-only 080000 is not the yellow that was 0E0700), so
-- the plain rounding of each channel shows as a colour that turns blue or red on the last steps. there the code that is closest to the wanted colour in OKLab (among the codes around it) is taken, and a
-- code whose hue is still more than HUE_TOLERANCE away is NOT shown: that lightness is skipped, so the colour gets duller and then goes to black, and it never turns another colour.
N.DARK = 40            -- an 8-bit value below this is "dark": the codes around the wanted one are searched
N.HUE_TOLERANCE = 0.2  -- radians (about 11 degrees): the most a code shown near black may be away from the hue of the start
N.MIN_CHROMA = 0.012   -- below this a colour is grey: it has no hue to keep

local function srgb_byte(c) c = from_linear(math.max(0, math.min(1, c))); return math.max(0, math.min(255, math.floor(c * 255 + 0.5))), c * 255 end

--- the OKLab values of an 8-bit triple
local function lab_of(r, g, b)
  local lr, lg, lb = to_linear(r), to_linear(g), to_linear(b)
  local l = cbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb)
  local m = cbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb)
  local s = cbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb)
  return 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
         1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
         0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s
end

local function hue_gap(a, b) local d = math.abs(a - b) % (2 * math.pi); if d > math.pi then d = 2 * math.pi - d end return d end

--- L, C, h -> "RRGGBB", or "RRGGBB" nil-hue-checked: the second result is false when the code is dark and its hue is not the wanted one (the caller skips this lightness). a colour outside the screen's colour
--- range keeps its lightness and hue and loses as little chroma as needed (found by bisection)
function N.from_oklch(L, C, h)
  if L <= 0 then return "000000", true end
  if L >= 1 then return "FFFFFF", true end
  if C > 0 and not in_gamut(L, C, h) then
    local lo, hi = 0, C
    for _ = 1, 24 do
      local mid = (lo + hi) / 2
      if in_gamut(L, mid, h) then lo = mid else hi = mid end
    end
    C = lo
  end
  local fr, fg, fb = linear_rgb(L, C, h)
  local r, rf = srgb_byte(fr)
  local g, gf = srgb_byte(fg)
  local b, bf = srgb_byte(fb)
  if C < N.MIN_CHROMA or math.max(rf, gf, bf) >= N.DARK then return string.format("%02X%02X%02X", r, g, b), true end
  -- dark: the nearest code in OKLab (lightness counts half: the hue and the saturation matter more than a hair of lightness)
  local wa, wb = C * math.cos(h), C * math.sin(h)
  local best, bd, br, bg, bb2
  for dr = -1, 1 do for dg = -1, 1 do for db = -1, 1 do
    local cr, cg, cb = math.max(0, math.min(255, math.floor(rf) + dr + (rf % 1 >= 0.5 and 1 or 0))), math.max(0, math.min(255, math.floor(gf) + dg + (gf % 1 >= 0.5 and 1 or 0))), math.max(0, math.min(255, math.floor(bf) + db + (bf % 1 >= 0.5 and 1 or 0)))
    local l2, a2, b2 = lab_of(cr, cg, cb)
    local d = (0.5 * (l2 - L)) ^ 2 + (a2 - wa) ^ 2 + (b2 - wb) ^ 2
    if bd == nil or d < bd then bd, br, bg, bb2 = d, cr, cg, cb end
  end end end
  local _, a3, b3 = lab_of(br, bg, bb2)
  local ok = (br + bg + bb2 > 0) and math.sqrt(a3 * a3 + b3 * b3) >= N.MIN_CHROMA * 0.5 and hue_gap(math.atan(b3, a3), h) <= N.HUE_TOLERANCE
  return string.format("%02X%02X%02X", br, bg, bb2), ok
end

--- the step setting: "fine", "normal" or "wide". an old number (hex amounts 1..32 of the first nudge) is converted: 1 and 2 fine, 4 and 8 normal, 16 and 32 wide; anything else gives the default
function N.valid_step(s)
  for _, v in ipairs(N.STEPS) do if v == s then return s end end
  local n = tonumber(s)
  if n == 1 or n == 2 then return "fine" end
  if n == 4 or n == 8 then return "normal" end
  if n == 16 or n == 32 then return "wide" end
  return N.DEFAULT_STEP
end

--- the next or previous setting (the ends stay)
function N.step_after(s, dir)
  s = N.valid_step(s)
  local at = 2
  for i, v in ipairs(N.STEPS) do if v == s then at = i end end
  return N.STEPS[math.max(1, math.min(#N.STEPS, at + (dir > 0 and 1 or -1)))]
end

-- ---- the session of a page (SCREEN and THEME use the same call): page.nudging = {key = <the row's part>, hex = <the colour as the page has it>, L, C, h = <the model's values, hue and chroma of the start>}
--- while the owner stays on the row the session keeps hue and chroma; it is dropped when he leaves the row or the page, and a colour that is not the one the session made (a paste, the picker, a preset) starts it again

--- forget the session (the row or the page is left)
function N.leave(page) page.nudging = nil; N.reset() end

--- the colour after one step from `s` (L, C, h) in dir: the new code, the new lightness; nil at the end (white or black, or `min`)
local function next_code(s, dir, size, min)
  local L = s.L
  local count = 0
  while count < 400 do
    count = count + 1
    L = L + dir * size
    if L <= 0 then L = 0 elseif L >= 1 then L = 1 end
    local hex, fits = N.from_oklch(L, s.C, s.h)
    if fits == false then hex = nil end -- (a dark code with another hue: this lightness is skipped)
    -- M70: a code below `min` (000000 when the row must never go pure black) is skipped, NOT replaced by the code `min` itself: 000001 is pure blue, so a pink that was stepped down turned blue on the last step.
    -- the colour now stops at the last dim code that still has its hue
    if hex ~= nil and min ~= nil and tonumber(hex, 16) < min then hex = nil end
    if hex ~= nil and hex ~= s.hex then return hex, L end
    if L <= 0 or L >= 1 then return nil end -- (the end: the code cannot change any more)
  end
  return nil
end

--- one turn on the colour of `key` (the stored colour is `base`): lighter (delta > 0) or darker; apply(hex) applies and saves it at once and returns true (or false: refused). delta 0 (a release) does nothing.
--- true when the colour changed
function N.turn(page, key, base, step, delta, apply, min)
  if delta == nil or delta == 0 then return false end
  local dir = delta > 0 and 1 or -1
  local s = page.nudging
  if s == nil or s.key ~= key or s.hex ~= base then
    local L, C, h = N.to_oklch(base)
    if L == nil then return false end
    s = {key = key, hex = base, L = L, C = C, h = h}
    page.nudging = s
    N.reset()
  end
  local size = N.SIZE[N.valid_step(step)] * N.speed(dir)
  local hex, L = next_code(s, dir, size, min)
  if hex == nil then return false end -- (white or black: it stops)
  if apply(hex) == false then return false end
  s.hex, s.L = hex, L
  return true
end

return N
