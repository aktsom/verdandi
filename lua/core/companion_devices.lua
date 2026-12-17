--- real monome grids and arcs of one plug-in instance (plugin stage P2b, docs: plugin/docs/phase-p2b.md).
-- Only loaded in the plug-in's norns (norns-companion.exe: the C functions _norns.companion_dev_* exist there and nowhere else).
-- The rule: this instance opens exactly the real devices that one of its grid or arc slots names (the last word of a slot's name is the device's serial: "monome 128 m1000123"). This module tells the C side
-- which names the slots hold (every time the slots change: grid.update_devices / arc.update_devices), keeps the project's record of them, applies that record at start, lists the real devices that are
-- plugged in and free next to the open ones on SYSTEM > DEVICES, and gives the reason in short words when a named device does not work (in use by another instance, held by another program, not plugged in).
-- @module companion_devices

local M = {}

local function token(name)
  if type(name) ~= "string" then return nil end
  local t = name:match("(%S+)%s*$")
  if t == nil or t == "none" then return nil end
  return t
end
M.token = token

local function is_virtual(name)
  return type(name) == "string" and (name:find("^virtual grid") ~= nil or name:find("^virtual arc") ~= nil)
end

local function lib(kind)
  if kind == "grid" then return require 'core/grid' end
  return require 'core/arc'
end

-- the names the slots of a kind hold, and (grid) the names they had before the virtual grid took a slot: the real device behind either one stays wanted
local function slot_names(kind)
  local g = lib(kind)
  local t = {}
  for i = 1, 4 do
    t[#t + 1] = tostring(g.vports[i].name)
    if kind == "grid" and g.persistent_name then t[#t + 1] = tostring(g.persistent_name(i)) end
  end
  return table.concat(t, "\n")
end

-- the record of the project: "v1", then grid<slot>=<name> and arc<slot>=<name> for the slots that name a real device
local function record()
  local lines = {"v1"}
  for _, kind in ipairs({"grid", "arc"}) do
    local g = lib(kind)
    for i = 1, 4 do
      local nm = (kind == "grid" and g.persistent_name) and g.persistent_name(i) or g.vports[i].name
      if nm ~= nil and nm ~= "none" and not is_virtual(nm) and token(nm) then
        lines[#lines + 1] = kind .. i .. "=" .. nm
      end
    end
  end
  return table.concat(lines, "\n")
end
M.record = record

local last = {}

--- the slots of a kind (or both) changed: tell the C side, and the plug-in (the project keeps the choice)
function M.changed()
  if not (_norns and _norns.companion_dev_slots) then return end
  for _, kind in ipairs({"grid", "arc"}) do
    local text = slot_names(kind)
    if last[kind] ~= text then
      last[kind] = text
      _norns.companion_dev_slots(kind, text)
    end
  end
  local rec = record()
  if last.record ~= rec then
    last.record = rec
    _norns.companion_dev_choice(rec)
  end
end

--- the start: the project's record decides what the slots hold (a record "v1" alone = no real device). no record (no plug-in state yet): the home's system.state stays as it was read
function M.apply_project()
  if not (_norns and _norns.companion_dev_wanted) then return end
  local rec = _norns.companion_dev_wanted()
  if type(rec) ~= "string" or rec:sub(1, 2) ~= "v1" then return end
  local want = {grid = {}, arc = {}}
  for line in rec:gmatch("[^\n]+") do
    local kind, slot, name = line:match("^(%a+)(%d)=(.+)$")
    if want[kind] and tonumber(slot) and tonumber(slot) >= 1 and tonumber(slot) <= 4 then want[kind][tonumber(slot)] = name end
  end
  for _, kind in ipairs({"grid", "arc"}) do
    local g = lib(kind)
    for i = 1, 4 do g.vports[i].name = want[kind][i] or "none" end
  end
  print("devices: the project's record sets the slots of this instance: " .. rec:gsub("\n", "; "))
end

--- a real device was opened (Grid.new / Arc.new, before the autofill): a slot that holds the placeholder of the same device ("monome m1000123") now holds its real name, and a slot of the other kind
-- that named it (it was chosen in the wrong list: an arc in GRID) is cleared
function M.adopt(kind, devname, serial)
  local g = lib(kind)
  for i = 1, 4 do
    local nm = g.vports[i].name
    if nm ~= devname and token(nm) == serial and not is_virtual(nm) then g.vports[i].name = devname end
  end
  local o = lib(kind == "grid" and "arc" or "grid")
  for i = 1, 4 do
    local nm = o.vports[i].name
    if token(nm) == serial and not is_virtual(nm) then
      print("devices: " .. tostring(nm) .. " is " .. (kind == "grid" and "a grid" or "an arc") .. ": taken out of the " .. (kind == "grid" and "arc" or "grid") .. " slot " .. i)
      o.vports[i].name = "none"
    end
  end
end

--- the names of real devices that are plugged in and free, not yet in `have` (a list of names)
function M.candidates(have)
  local out = {}
  if not (_norns and _norns.companion_dev_candidates) then return out end
  local taken = {}
  for _, n in ipairs(have or {}) do taken[n] = true end
  for line in tostring(_norns.companion_dev_candidates()):gmatch("[^\n]+") do
    local label = line:match("^([^\t]+)")
    if label and not taken[label] then
      -- a device that is open already is in `have` under its real name ("monome 128 m1000123"): the same serial is not offered twice
      local t = token(label)
      local dup = false
      for n in pairs(taken) do if token(n) == t then dup = true end end
      if not dup then out[#out + 1] = label end
    end
  end
  return out
end

--- the short mark for a slot whose device does not work, or nil (the page then says "(not connected)" as before)
function M.mark(name)
  if not (_norns and _norns.companion_dev_note) or is_virtual(name) then return nil end
  local note = _norns.companion_dev_note(name)
  if type(note) ~= "string" or note == "" then return nil end
  -- short enough for the norns screen (P2d): "(in use by 1)", not "(in use by instance 1 (process 4711))" that the screen cuts off at "(in use by instance 1 (pr"
  if note:find("^in use by") then
    local n = note:match("^in use by instance (%d+)")
    return n and ("(in use by " .. n .. ")") or "(in use by another)"
  end
  if note:find("^another program") then return "(held by another program)" end
  if note:find("^not plugged in") then return "(not plugged in)" end
  if note:find("did not answer") then return "(does not answer)" end
  return "(" .. note:sub(1, 24) .. ")"
end

--- the lines for the window and the log
function M.status()
  if not (_norns and _norns.companion_dev_status) then return "" end
  return _norns.companion_dev_status()
end

return M
