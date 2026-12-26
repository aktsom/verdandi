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

-- P2z grid fix: the real devices this instance has OPEN, by name (and the id each was opened with). A device stays open (stays "wanted") while it is in this table, whatever the slots say: a mod that
-- splits a real grid takes it out of grid.devices and gives the slots other names (parts of its own), and without this the plug-in closed the grid 20 ms later and opened it again 0.5 s later, in a loop.
-- A device leaves the table only when it is really gone (C removed it: _norns.grid.remove / _norns.arc.remove, which is called for an unplug) or when the owner takes it out of a slot on SYSTEM > DEVICES.
local held = {grid = {}, arc = {}}      -- held[kind][name] = id it was opened with
local held_id = {grid = {}, arc = {}}   -- held_id[kind][id] = name

-- the names the slots of a kind hold, and (grid) the names they had before the virtual grid took a slot: the real device behind either one stays wanted, and so does every device that is held open (above)
local function slot_names(kind)
  local g = lib(kind)
  local t = {}
  for i = 1, 4 do
    t[#t + 1] = tostring(g.vports[i].name)
    if kind == "grid" and g.persistent_name then t[#t + 1] = tostring(g.persistent_name(i)) end
  end
  local names = {}
  for name in pairs(held[kind]) do names[#names + 1] = name end
  table.sort(names)
  for _, name in ipairs(names) do t[#t + 1] = name end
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
function M.adopt(kind, devname, serial, id)
  local g = lib(kind)
  if id ~= nil and held[kind] then -- (P2z grid fix) this device is open now: it stays open until it is really gone or released on SYSTEM > DEVICES
    local old = held[kind][devname]
    if old ~= nil then held_id[kind][old] = nil end
    held[kind][devname] = id
    held_id[kind][id] = devname
  end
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

--- the device with this id is gone (C removed it: unplugged, or let go): it is not held any more. Called from _norns.grid.remove / _norns.arc.remove for every id, also one a mod has taken out of grid.devices
function M.gone(kind, id)
  local name = held_id[kind] and held_id[kind][id]
  if name == nil then return end
  held_id[kind][id] = nil
  if held[kind][name] == id then held[kind][name] = nil end
end

--- the owner takes the device out of a slot on SYSTEM > DEVICES (called before the slot changes): it is not held any more; a slot that still names it keeps it wanted
function M.release(kind, name)
  if not (held[kind] and name ~= nil) then return end
  local id = held[kind][name]
  held[kind][name] = nil
  if id ~= nil then held_id[kind][id] = nil end
end

--- for the tests: what is held
function M.held_names(kind)
  local out = {}
  for name in pairs(held[kind] or {}) do out[#out + 1] = name end
  table.sort(out)
  return out
end

return M
