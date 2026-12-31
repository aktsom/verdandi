local keyboard = require 'core/keyboard'
local tabutil = require 'tabutil'

local m = {
  pos = 1,
  last_pos = 1,
  list = {"midi", "grid", "arc", "hid", "keyboard layout"},
}

m.len = #m.list

-- Linux desktop: while serialosc has the grid (the note of lua/core/menu.lua) there is one more entry, with the guide in short lines and the stop without a terminal (docs/port/KNOWN-ISSUES.md 31)
local desktop = os.getenv("NORNS_PLATFORM") ~= nil
local vm_poll_start, vm_poll_stop -- the VIRMIDI page's poll (defined below)
local BASE_LIST = {"midi", "grid", "arc", "hid", "keyboard layout"}

-- Linux desktop: a name that is wider than its room is cut with ".." (a USB device can have a very long name); the device build draws it as before
local function clip(s, room)
  s = tostring(s)
  if not desktop or screen.text_extents(s) <= room then return s end
  local n = #s
  while n > 1 and screen.text_extents(s:sub(1, n) .. "..") > room do n = n - 1 end
  return s:sub(1, n) .. ".."
end

-- Windows build (docs/port/phase-m4.md): one more entry, the MIDI routes page (ports held by other programs, virtual cables, the OSC input, the route tests: lua/core/menu/midiwin.lua)
local function is_windows() return _norns ~= nil and _norns.midi_status ~= nil end
-- Windows: the number of ports with a problem (a port another program holds, a monome that did not answer) on the grid page
local function grid_problem_count()
  if not (_norns and _norns.grid_status) then return 0 end
  local n = 0
  for _ in tostring(_norns.grid_status()):gmatch("\nnote=") do n = n + 1 end
  if tostring(_norns.grid_status()):sub(1, 5) == "note=" then n = n + 1 end
  return n
end
local function midi_held_count()
  local n = 0
  for _ in tostring(_norns.midi_status()):gmatch("\nnote=") do n = n + 1 end
  return n
end
-- Linux desktop (docs/port/phase-m37.md): the MIDI ports that another program holds (Reaper has the raw port open): skipped, tried again by themselves. the names, and how many
local function midi_busy()
  if not (_norns and _norns.midi_skipped) then return 0, {} end
  local n, text = _norns.midi_skipped()
  local names = {}
  for line in tostring(text or ""):gmatch("[^\n]+") do
    -- M70: the program that has the port (the end of the line, "[reaper]", when Linux can tell) follows the name
    local who = line:match("%[([^%]]+)%]%s*$")
    names[#names + 1] = (line:match("^(.-): ") or line) .. (who and (" (" .. who .. ")") or "")
  end
  return n or 0, names
end
local function list_label(name)
  if name == "midi" and not is_windows() then
    local n = midi_busy()
    if n > 0 then return "midi: " .. n .. " busy" end
  end
  if is_windows() and name == "midi routes" then
    local n = midi_held_count()
    if n > 0 then return "midi: " .. n .. " held" end
  end
  if is_windows() and name == "grid ports" then
    local n = grid_problem_count()
    if n > 0 then return "grid: " .. n .. " problem" .. (n > 1 and "s" or "") end
  end
  return name
end

local function sync_list()
  if is_windows() then
    -- M53 C4: "grid ports" and "midi routes" are not entries here any more: SYSTEM > PORTS shows them and opens the two pages (their code below is the one PORTS goes through, DEVICES keeps the modes for a page that is
    -- opened by id)
    if #m.list ~= #BASE_LIST then
      m.list = {table.unpack(BASE_LIST)}
      if m.mode == "type" then m.len = #m.list end
    end
    return
  end
  if not desktop then return end
  local want = {table.unpack(BASE_LIST)}
  if _menu.grid_note then want[#want + 1] = "serialosc" end
  -- the ALSA raw MIDI route for Reaper (alsa_midi_out_to= is set): the guide, the load without a terminal, the Reaper entry (lua/core/virmidi.lua)
  if require('core/virmidi').configured() then want[#want + 1] = "virmidi" end
  if #want ~= #m.list then
    m.list = want
    if m.mode == "type" then
      m.len = #m.list
      if m.pos > m.len then m.pos = m.len end
    end
  end
  -- the setting went: leave the VIRMIDI pages
  if (m.mode == "virmidi" or m.mode == "confirm_virmidi") and not require('core/virmidi').configured() then
    if vm_poll_stop then vm_poll_stop() end
    m.mode = "type"
    m.len = #m.list
    m.pos = math.min(m.pos, m.len)
    if m.pos < 1 then m.pos = 1 end
  end
  -- serialosc is gone: leave its pages
  if not _menu.grid_note and (m.mode == "serialosc" or m.mode == "confirm_serialosc") then
    m.mode = "type"
    m.len = #m.list
    m.pos = math.min(m.pos, m.len)
    if m.pos < 1 then m.pos = 1 end
  end
end

-- words to lines no wider than `width` pixels, measured with the screen's own font (screen.text_extents); a word wider than the line is cut between characters
local function fits(t, width) return screen.text_extents(t) <= width end
local function wrap(text, width)
  width = width or 124
  local out = {}
  for para in (text .. "\n"):gmatch("(.-)\n") do
    local line = ""
    for word in para:gmatch("%S+") do
      local try = #line == 0 and word or (line .. " " .. word)
      if fits(try, width) then
        line = try
      else
        if #line > 0 then out[#out + 1] = line; line = "" end
        while not fits(word, width) and #word > 1 do
          local n = #word - 1
          while n > 1 and not fits(word:sub(1, n), width) do n = n - 1 end
          out[#out + 1] = word:sub(1, n)
          word = word:sub(n + 1)
        end
        line = word
      end
    end
    if #line > 0 then out[#out + 1] = line end
  end
  return out
end

function m.refresh()
  m.options = {
    midi = {"none"},
    grid = {"none"},
    arc = {"none"},
    hid = {"none"},
  }
  m.options["keyboard layout"] = {}

  -- create midi list
  for _, device in pairs(midi.devices) do
    table.insert(m.options.midi, device.name)
  end
  -- Linux desktop: a name is listed once (the same grid twice came from a device event that was treated as a new device: docs/port/KNOWN-ISSUES.md 31)
  local desktop = os.getenv("NORNS_PLATFORM") ~= nil
  local function add_unique(list, name)
    if desktop then
      for _, n in ipairs(list) do if n == name then return end end
    end
    table.insert(list, name)
  end
  for _, device in pairs(grid.devices) do
    add_unique(m.options.grid, device.name)
  end
  -- Linux desktop and Windows (M50 stage 4): "virtual grid" is a choice even while the virtual grid is closed: it sets the slot it takes when it is opened (the only place to choose it since M53 C1)
  if grid.set_virtual_slot then
    local there = false
    for _, n in ipairs(m.options.grid) do if n:find("^virtual grid") then there = true end end
    if not there then table.insert(m.options.grid, "virtual grid") end
  end
  for _, device in pairs(arc.devices) do
    add_unique(m.options.arc, device.name)
  end
  -- the plug-in's norns (P2b): the real grids and arcs that are plugged in and free are listed too (a device is opened when a slot names it, not before)
  if _norns.companion_dev_candidates then
    local cd = require 'core/companion_devices'
    for _, label in ipairs(cd.candidates(m.options.grid)) do add_unique(m.options.grid, label) end
    for _, label in ipairs(cd.candidates(m.options.arc)) do add_unique(m.options.arc, label) end
  end
  for _, device in pairs(hid.devices) do
    table.insert(m.options.hid, device.name)
  end
  for layout, _ in pairs(keyboard.keymap) do
    table.insert(m.options["keyboard layout"], layout)
  end
  table.sort(m.options["keyboard layout"])
end

-- M70 (Linux desktop and Windows; the Mac and the device draw the list as before): an entry whose device is saved or mapped to the slot but is not connected now reads "(not connected)" after its name (M71: "(shared)" when the grid is shared with another program). a slot
-- is "not connected" when it has a name other than "none" and no device (vport.device is set by update_devices for exactly the devices that are listed now, so a connected device is never marked)
local NOT_CONNECTED = "(not connected)"
local function marks_on() return os.getenv("NORNS_PLATFORM") == "linux" or os.getenv("NORNS_PLATFORM") == "windows" end
local function vports_of(section)
  if section == "midi" then return midi.vports end
  if section == "grid" then return grid.vports end
  if section == "arc" then return arc.vports end
  if section == "hid" then return hid.vports end
  return nil
end
-- M71: the names of the real grids that are shared with other programs now (SYSTEM > DEVICES > PORTS: SHARE). a shared grid is not in the list of devices: scripts do not get it
local SHARED = "(shared)"
local function shared_names()
  local t = {}
  if not (_norns and _norns.share_real_list) then return t end
  local ok, text = pcall(_norns.share_real_list)
  if not ok or type(text) ~= "string" then return t end
  for line in text:gmatch("[^\n]+") do
    local f = {}
    for part in (line .. "\t"):gmatch("([^\t]*)\t") do f[#f + 1] = part end
    if f[5] == "on" and f[2] and f[2] ~= "" then t[f[2] .. " " .. f[1]] = true end -- (the name of the slot: grid.lua writes the name and the serial)
  end
  return t
end
--- the text of one entry: the name (cut when it is too wide, so that the mark stays) and the mark
local MARK_MARGIN = 8 -- pixels kept free at the right: the drawn text is a little wider than text_extents says for some fonts and names (M71: "(not connecte" was seen cut on long names)
local function entry_name(vp, room)
  if not marks_on() then return clip(vp.name, room) end -- (the Mac and the device: as before)
  if vp.name ~= "none" and vp.device == nil then
    local mark = " " .. (shared_names()[vp.name] and SHARED or ((_norns.companion_dev_note and require('core/companion_devices').mark(vp.name)) or NOT_CONNECTED))
    local avail = room - MARK_MARGIN
    local name = tostring(vp.name)
    -- the name is shortened, never the mark: measured on the whole text, so that what is drawn is what was measured
    if screen.text_extents(name .. mark) > avail then
      local n = #name
      while n > 1 and screen.text_extents(name:sub(1, n) .. ".." .. mark) > avail do n = n - 1 end
      name = name:sub(1, n) .. ".."
    end
    return name .. mark
  end
  return clip(vp.name, room)
end
-- the list is redrawn when a device comes or goes while it is shown (a timer of half a second looks at the names and the devices of the slots; it ends when the list is left)
local list_sig = nil
local onoff_word_sig -- (set below, where the word is known)
local function list_signature(section)
  local vps, t = vports_of(section), {}
  if vps then for i = 1, #vps do t[#t + 1] = tostring(vps[i].name) .. (vps[i].device ~= nil and "+" or "-") .. (section == "midi" and (onoff_word_sig and onoff_word_sig(i) or "") or "") end end
  return table.concat(t, "|")
end
local function list_poll_tick()
  if not (m.mode == "list" or m.mode == "select") or not vports_of(m.section) then
    if _menu.timer and _menu.timer.stop then _menu.timer:stop() end
    return
  end
  local sig = list_signature(m.section)
  if sig ~= list_sig then
    list_sig = sig
    _menu.redraw()
  end
end
local function list_poll_start()
  if not marks_on() or not _menu.timer then return end
  list_sig = list_signature(m.section)
  _menu.timer.time = 0.5
  _menu.timer.count = -1
  _menu.timer.event = list_poll_tick
  _menu.timer:start()
end

-- P2r (Windows): the word on the right of a MIDI row, `on` or `off`, and E3 switches the device of the row on or off at once (the device keeps its slot; _norns.midi_is_off / midi_set_off).
-- Nothing is added to the page but the word. A device that is not a driver's (the OSC input), a slot with no device and every other build: no word. The word that was asked for is shown at once, the device
-- itself comes back from its short leave (the ports are closed or opened) within a second
local function onoff_on() return _norns ~= nil and _norns.midi_is_off ~= nil and _norns.midi_set_off ~= nil end
local pending = {}   -- vport number -> {off = wanted state, at = time}
local function onoff_now() return (util and util.time and util.time()) or os.clock() end
local PENDING_SECONDS = 3
-- MIDI PORTS step 1: a port that is on but did not open is not a device of the list; the MIDI layer keeps its reason ("name: held by another program (its output)", "name: ... (WinMM code n)"): the row says
-- `held` or `fail n` (n = the code WinMM answered) instead of nothing. The text is asked once in a while, not at every redraw
local note_cache = {at = -1000, text = ""}
local function open_note_word(name)
  if not (name and name ~= "none" and _norns and _norns.midi_status) then return nil end
  local t = onoff_now()
  if t - note_cache.at > 0.5 then
    note_cache.at = t
    note_cache.text = tostring(_norns.midi_status())
  end
  for line in note_cache.text:gmatch("[^\n]+") do
    local body = line:match("^note=(.*)$")
    if body and body:sub(1, #name + 2) == name .. ": " then
      local rest = body:sub(#name + 3)
      if rest:sub(1, 4) == "held" then return "held" end
      local code = rest:match("code (%d+)")
      return code and ("fail " .. code) or "fail"
    end
  end
  return nil
end
local function onoff_word(i)
  if not onoff_on() then return nil end
  local vp = midi.vports[i]
  local dev = vp and vp.device
  if vp and (dev == nil or dev.dev == nil) then
    local w = open_note_word(vp.name)
    if w then return w end
  end
  local actual = nil
  if dev and dev.dev ~= nil then actual = _norns.midi_is_off(dev.dev) end -- (true, false or nil: not `and ... or`, which would turn false into nil)
  -- P2s: what the shared file says wins when it is not the same (another program switched this port: the device of the slot is replaced only at the next scan, up to 2 s later)
  if actual ~= nil and _norns.midi_port_off ~= nil and vp.name then
    local f = _norns.midi_port_off(vp.name)
    if f ~= nil then actual = (f == true or f == 1) end
  end
  local p = pending[i]
  if p then
    if actual == p.off or onoff_now() - p.at > PENDING_SECONDS then pending[i] = nil
    else return p.off and "off" or "on" end
  end
  if actual == nil then
    -- the device is on its short leave (a switch in progress) or is not a driver's: the word asked for, if any
    return nil
  end
  return actual and "off" or "on"
end
m.onoff_word = onoff_word
local last_e3 = -1000
local E3_GAP = 0.35   -- one turn of the knob is several ticks: the first one switches, the others of the same turn do not
local function onoff_toggle(i)
  if not onoff_on() then return false end
  local vp = midi.vports[i]
  local dev = vp and vp.device
  if (not dev or dev.dev == nil) and vp and open_note_word(vp.name) and _norns.midi_set_off_label then
    -- MIDI PORTS step 1: the port is on but did not open (held, or an error): the row has no device; E3 switches it off by its name (the file), as for any row
    if _norns.midi_set_off_label(vp.name, true) then
      pending[i] = {off = true, at = onoff_now()}
      return true
    end
    return false
  end
  if not dev or dev.dev == nil then return false end
  local actual = _norns.midi_is_off(dev.dev)
  if actual == nil then return false end
  local p = pending[i]
  local now_off = p and p.off or actual
  local want = not now_off
  if _norns.midi_set_off(dev.dev, want) then
    pending[i] = {off = want, at = onoff_now()}
    return true
  end
  return false
end
m.onoff_toggle = onoff_toggle
onoff_word_sig = function(i) return onoff_word(i) or "" end

-- MIDI PANIC (the plug-in's norns only: _norns.midi_panic exists there and nowhere else): a row "PANIC" above slot 1 of the MIDI list (E2 up from slot 1). K3 or E3 on it silences every output that is on
local function panic_on() return _norns ~= nil and _norns.midi_panic ~= nil end
local function panic_fire()
  if not panic_on() then return false end
  _norns.midi_panic()
  m.panic_at = onoff_now()
  return true
end
m.panic_fire = panic_fire
m.panic_on = panic_on

local function set_len_for_list()
  if m.section == "midi" then
    m.len = 16
  else
    m.len = 4
  end
  list_poll_start()
end

-- Linux desktop and Windows (M51): a slot chosen here is written to system.state at once. it was written only at the next script load, SLEEP or RESTART, so a Verdandi that was closed after the choice
-- started with the old slots (the real grid back in slot 1). the Mac and the device keep the upstream way
local save_at_once = os.getenv("NORNS_PLATFORM") == "linux" or os.getenv("NORNS_PLATFORM") == "windows"
local function keep_slots()
  if not save_at_once then return end
  if not (norns and norns.state and norns.state.save_state) then return end
  local ok, err = pcall(norns.state.save_state)
  if not ok then print("devices: the slots were not saved: " .. tostring(err)) end
end

local function check_and_rename(dev_type,pos,name)
  for i = 1,#dev_type.vports do
    if i ~= pos and dev_type.vports[i].name == name then
      dev_type.vports[i].name = "none"
    end
  end
end

m.key = function(n,z)
  if m.mode == "wingrid" then
    local page = require 'core/menu/gridwin'
    if page.key(n, z) == "back" then
      page.deinit()
      m.mode = "type"
      m.len = #m.list
      m.pos = #m.list - 1
    end
    _menu.redraw()
    return
  end
  if m.mode == "winmidi" then
    local page = require 'core/menu/midiwin'
    if page.key(n, z) == "back" then
      page.deinit()
      m.mode = "type"
      m.len = #m.list
      m.pos = #m.list
    end
    _menu.redraw()
    return
  end
  sync_list()
  if m.mode == "virmidi" then
    if z ~= 1 then return end
    local V = require 'core/virmidi'
    if n == 2 then
      if m.result then m.result = nil
      else m.mode = "type"; m.len = #m.list; m.pos = #m.list; vm_poll_stop() end
    elseif n == 3 then
      if V.wants_module(V.to()) and not V.loaded() then
        if V.load_status() ~= "running" then m.mode = "confirm_virmidi" end
      else
        m.result = m.result == nil and wrap(table.concat(V.permanent_lines(), "\n")) or nil
      end
    end
    _menu.redraw()
    return
  elseif m.mode == "confirm_virmidi" then
    if z ~= 1 then return end
    if n == 2 then
      m.mode = "virmidi"
    elseif n == 3 then
      require('core/virmidi').start_load()
      m.mode = "virmidi"
      vm_poll_start()
    end
    _menu.redraw()
    return
  end
  if m.mode == "serialosc" then
    if z ~= 1 then return end
    if n == 2 then m.mode = "type"; m.len = #m.list; m.pos = #m.list; m.result = nil
    elseif n == 3 then m.mode = "confirm_serialosc" end
    _menu.redraw()
    return
  elseif m.mode == "confirm_serialosc" then
    if z ~= 1 then return end
    if n == 2 then
      m.mode = "serialosc"
    elseif n == 3 then
      local S = require 'core/serialosc_stop'
      if S.stop() then m.result = wrap("STOPPED. UNPLUG AND REPLUG THE GRID.")
      else m.result = wrap("FAILED: NEEDS A PASSWORD. TYPE IN A TERMINAL:\n" .. S.COMMAND) end
      m.mode = "serialosc"
    end
    _menu.redraw()
    return
  end
  if m.mode == "type" then
    if n==2 and z==1 then
      _menu.set_page("SYSTEM")
    elseif n==3 and z==1 then
      m.section = m.list[m.pos]
      if is_windows() and m.section == "midi routes" then
        m.mode = "winmidi"
        require('core/menu/midiwin').init()
        _menu.redraw()
        return
      elseif is_windows() and m.section == "grid ports" then
        m.mode = "wingrid"
        require('core/menu/gridwin').init()
        _menu.redraw()
        return
      elseif m.section == "virmidi" then
        m.mode = "virmidi"
        m.result = nil
        if require('core/virmidi').load_status() == "running" then vm_poll_start() end -- a load that was started before: keep watching it
        _menu.redraw()
        return
      elseif m.section == "serialosc" then
        m.mode = "serialosc"
        m.result = nil
        _menu.redraw()
        return
      elseif m.section == "keyboard layout" then
        m.refresh()
        m.mode = "select"
        m.len = #m.options[m.section]
        m.pos = tabutil.key(m.options["keyboard layout"], keyboard.selected_map)
      else
        m.mode = "list"
        set_len_for_list()
        m.pos = 1
      end
      _menu.redraw()
    end
  elseif m.mode == "list" then
    if n==2 and z==1 then
      m.mode = "type"
      m.len = #m.list
      m.pos = 1
      _menu.redraw()
    elseif n==3 and z==1 and m.section == "midi" and m.pos == 0 and panic_on() then
      panic_fire()
      _menu.redraw()
    elseif n==3 and z==1 then
      m.last_pos = m.pos
      m.refresh()
      m.mode = "select"
      m.setpos = m.pos
      m.len = #m.options[m.section]
      m.pos = 1
      _menu.redraw()
    end
  elseif m.mode == "select" then
    if n==2 and z==1 then
      if m.section == "keyboard layout" then
        m.mode = "type"
        m.len = #m.list
        m.pos = 1
      else
        m.mode = "list"
        set_len_for_list()
        m.pos = m.last_pos
      end
      _menu.redraw()
    elseif n==3 and z==1 then
      local s = m.options[m.section][m.pos]
      local target_mode = "list"
      if m.section == "midi" then
        midi.vports[m.setpos].name = s
        check_and_rename(midi,m.setpos,s)
        midi.update_devices()
        keep_slots()
      elseif m.section == "grid" and grid.set_virtual_slot and s:find("^virtual grid") then
        -- Linux desktop and Windows (M50 stage 4): the virtual grid is not a device that is set in a slot like the others: this is the setting of the slot it takes (M53 C1: not in PARAMS any more), with its rules for the other grids
        grid.set_virtual_slot(m.setpos)
      elseif m.section == "grid" then
        if _norns.companion_dev_slots then require('core/companion_devices').release("grid", grid.vports[m.setpos].name) end -- the plug-in's norns only (P2z): the device leaves its slot, so it is not held open any more
        grid.vports[m.setpos].name = s
        check_and_rename(grid,m.setpos,s)
        grid.update_devices()
        keep_slots()
      elseif m.section == "arc" then
        if _norns.companion_dev_slots then require('core/companion_devices').release("arc", arc.vports[m.setpos].name) end -- (P2z)
        arc.vports[m.setpos].name = s
        check_and_rename(arc,m.setpos,s)
        arc.update_devices()
        keep_slots()
      elseif m.section == "hid" then
        hid.vports[m.setpos].name = s
        check_and_rename(hid,m.setpos,s)
        hid.update_devices()
        keep_slots()
      elseif m.section == "keyboard layout" then
        keyboard.set_map(s, true)
        target_mode = "type"
      end
      if target_mode == "type" then
        m.mode = "type"
        m.len = #m.list
        m.pos = 1
      else
        m.mode = "list"
        set_len_for_list()
        m.pos = m.last_pos
      end
      _menu.redraw()
    end
  end
end

m.enc = function(n,delta)
  if m.mode == "wingrid" then
    require('core/menu/gridwin').enc(n, delta)
    return
  end
  if m.mode == "winmidi" then
    require('core/menu/midiwin').enc(n, delta)
    return
  end
  sync_list()
  if m.mode == "serialosc" or m.mode == "confirm_serialosc" or m.mode == "virmidi" or m.mode == "confirm_virmidi" then return end
  if n==3 and m.mode == "list" and m.section == "midi" and m.pos == 0 and panic_on() then
    local t = onoff_now()
    if t - last_e3 >= E3_GAP then
      panic_fire()
      _menu.redraw()
    end
    last_e3 = t
    return
  end
  if n==3 and m.mode == "list" and m.section == "midi" and onoff_on() then
    -- P2r: E3 switches the device of this row on or off (one switch per turn of the knob)
    local t = onoff_now()
    if t - last_e3 >= E3_GAP then
      if onoff_toggle(m.pos) then _menu.redraw() end
    end
    last_e3 = t
    return
  end
  if n==2 then
    prev_pos = m.pos
    m.pos = util.clamp(m.pos + delta, (m.mode == "list" and m.section == "midi" and panic_on()) and 0 or 1, m.len)
    if prev_pos ~= m.pos then
      _menu.redraw()
    end
  end
end

local function redraw_select(do_show_all_if_fit, do_uppercase)
  screen.clear()

  if do_show_all_if_fit==nil then do_show_all_if_fit = true end
  if do_uppercase==nil then do_uppercase = false end
  local len = tabutil.count(m.options[m.section])

  if do_show_all_if_fit and len <= 6 then --  -> no scroll
    for i=1,len do
      local line = m.options[m.section][i]
      if do_uppercase then line = string.upper(line) end
      screen.level(i==m.pos and 15 or 4)
      screen.move(20,10*i)
      screen.text(clip(line, 107))
    end
  else --  -> scroll & selected item is always at pos 3
    for i=1,6 do
      if (i > 2 - m.pos + 1) and (i < m.len - m.pos + 3 + 1) then
        local line = m.options[m.section][i+m.pos-2 - 1]
        if do_uppercase then line = string.upper(line) end
        screen.level(i==3 and 15 or 4)
        screen.move(20,10*i)
        screen.text(clip(line, 107))
      end
    end
  end

  screen.update()
end

local function redraw_serialosc()
  screen.clear()
  screen.aa(0)
  screen.level(15)
  screen.move(0, 8)
  screen.text("SERIALOSC")
  local S = require 'core/serialosc_stop'
  if m.mode == "confirm_serialosc" then
    local l = {"STOP SERIALOSC?", "OTHER PROGRAMS LOSE", "THEIR GRIDS UNTIL IT", "STARTS AGAIN."}
    for i, t in ipairs(l) do screen.level(i == 1 and 15 or 6); screen.move(0, 8 + 10 * i); screen.text(t) end
    screen.level(4); screen.move(0, 62); screen.text("K3 YES  K2 NO")
  else
    local y = 18
    screen.level(6)
    for _, t in ipairs(m.result or wrap(_menu.grid_note or "")) do
      if y <= 52 then screen.move(0, y); screen.text(t); y = y + 8 end
    end
    screen.level(4); screen.move(0, 62); screen.text("K3 STOP IT  K2 BACK")
  end
  screen.update()
end

-- the page does not wait for a key press: while a load runs (the password dialog is a person, pkexec's answer comes later) a poll of one second looks at the module and the answer of the command,
-- and redraws when something changed (loaded, failed, why); it stops when the load is not running any more and when the page is left
local vm_signature = nil
local function vm_signature_now()
  local V = require 'core/virmidi'
  local count = 0
  if _norns and _norns.alsa_midi_link then count = _norns.alsa_midi_link() end
  local hw = V.hw_entries and V.hw_entries() or {}
  return table.concat({tostring(V.loaded()), tostring(V.load_status()), tostring(V.load_detail and V.load_detail() or ""), tostring(count), table.concat(hw, ",")}, "|")
end
vm_poll_stop = function()
  if _menu.timer and _menu.timer.stop then _menu.timer:stop() end
end
local function vm_poll_tick()
  local sig = vm_signature_now()
  if sig ~= vm_signature then
    vm_signature = sig
    _menu.redraw()
  end
  local V = require 'core/virmidi'
  if V.load_status() ~= "running" then vm_poll_stop() end
end
vm_poll_start = function()
  if not desktop or not _menu.timer then return end
  vm_signature = vm_signature_now()
  _menu.timer.time = 1
  _menu.timer.count = -1
  _menu.timer.event = vm_poll_tick
  _menu.timer:start()
end

-- SYSTEM > DEVICES > VIRMIDI: Reaper reads raw MIDI only; the kernel's virtual MIDI card (snd-virmidi) is the bridge. what is the state, the question before loading it (no terminal: the desktop's password dialog), the Reaper
-- entry to enable, and how to keep it after a reboot
local function redraw_virmidi()
  local V = require 'core/virmidi'
  screen.clear()
  screen.aa(0)
  screen.level(15)
  screen.move(0, 8)
  screen.text("VIRMIDI")
  local function put(text, level, y0)
    local y = y0 or 18
    screen.level(level or 6)
    for _, t in ipairs(wrap(text)) do
      if y <= 52 then screen.move(0, y); screen.text(t); y = y + 8 end
    end
    return y
  end
  if m.mode == "confirm_virmidi" then
    put("LOAD SND-VIRMIDI?\nIT NEEDS ADMIN RIGHTS: A PASSWORD DIALOG MAY OPEN.", 8)
    screen.level(4); screen.move(0, 62); screen.text("K3 YES  K2 NO")
    screen.update()
    return
  end
  local to = V.to()
  local count, names = 0, ""
  if _norns.alsa_midi_link then count, names = _norns.alsa_midi_link() end
  local keys = "K2 BACK"
  if m.result then
    put(table.concat(m.result, "\n"))
    keys = "K2 BACK"
  elseif V.wants_module(to) and not V.loaded() then
    local st = V.load_status()
    if st == "running" then
      put("WAITING FOR THE PASSWORD DIALOG...")
      keys = "K2 BACK"
    elseif st == "failed" then
      -- what happened in plain words (the dialog was closed, nobody to ask, no answer in time ...) and the command to type instead
      put(table.concat(V.failure_lines(V.load_detail()), "\n"), 8)
      keys = "K3 TRY AGAIN  K2 BACK"
    else
      put(table.concat(V.guide_lines(), "\n"))
      keys = "K3 LOAD IT  K2 BACK"
    end
  else
    local y = 18
    if V.wants_module(to) then y = put("LOADED.", 8, y) end
    if count > 0 then
      local first = names:match("^[^,]+") or names
      y = put("CONNECTED: " .. names, 6, y)
      y = put("REAPER: ENABLE " .. V.reaper_entry(first), 15, y)
      local hw = V.reaper_hw(first)
      if hw then y = put("(" .. hw .. ")", 6, y) end
    else
      y = put("WAITING FOR A PORT NAMED " .. to, 6, y)
      -- loaded, and not connected yet: the entry for Reaper follows the card and its device index (hw:VirMIDI,<device>)
      local hw = V.hw_entries and V.hw_entries() or {}
      if V.wants_module(to) and #hw > 0 then y = put("REAPER: ENABLE " .. hw[1], 15, y) end
    end
    keys = "K3 KEEP AFTER REBOOT  K2 BACK"
  end
  screen.level(4); screen.move(0, 62); screen.text(clip(keys:sub(1, 25), 127))
  screen.update()
end

m.redraw = function()
  sync_list()
  if m.mode == "wingrid" then
    require('core/menu/gridwin').redraw()
    return
  end
  if m.mode == "winmidi" then
    require('core/menu/midiwin').redraw()
    return
  end
  if m.mode == "virmidi" or m.mode == "confirm_virmidi" then
    redraw_virmidi()
    return
  end
  if m.mode == "serialosc" or m.mode == "confirm_serialosc" then
    redraw_serialosc()
    return
  end
  if m.mode == "select" then
    local do_show_all_if_fit = false
    local do_uppercase = (m.section == "keyboard layout")
    redraw_select(do_show_all_if_fit, do_uppercase)
    return
  end

  local y_offset = 0
  if not (m.mode == "type")
    and not (m.section == "midi" and m.mode == "list")
    and (4<m.pos) then
    y_offset = 10*(4-m.pos)
  elseif m.mode ~= "type" then
    y_offset = 20
  end
  screen.clear()
  if m.mode == "list" then
    screen.move(0,10)
    screen.level(4)
    screen.text(string.upper(m.section))
    if m.section == "midi" and panic_on() and m.pos > 0 then
      screen.move(127, 10)
      screen.level(2)
      screen.text_right("E2 UP: PANIC")
      screen.move(0, 10)
    end
    -- Linux: a port that another program holds is skipped (and added by itself when it is free): said at the right of the title
    if m.section == "midi" then
      local n, names = midi_busy()
      if n > 0 then
        screen.move(127, 10)
        screen.level(15)
        screen.text_right(clip("BUSY: " .. table.concat(names, ", "), 100))
        screen.move(0, 10)
      end
    end
    -- Linux: the optional MIDI auto-connect (audio.conf midi_in_from=), under the title of the MIDI list
    if m.section == "midi" and _norns.midi_in_status then
      local on, count, names = _norns.midi_in_status()
      -- M39: the default (nothing in audio.conf) is on for everyone: its row shows only while a program is linked, "none yet" is for a list the user wrote
      if on and (count > 0 or os.getenv("NORNS_MIDI_IN_FROM_DEFAULT") ~= "1") then
        screen.move(0,20)
        screen.level(3)
        screen.text(clip("AUTO-LINK: " .. (count > 0 and (count .. " linked") or "none yet"), 127))
      end
    end
  end
  for i=1,m.len do
    screen.move(0,10*i+y_offset)
    if(i==m.pos) then
      screen.level(15)
    else
      screen.level(4)
    end
    if m.mode == "type" then
      screen.text(string.upper(list_label(m.list[i])) .. " >")
      if m.list[i] == "keyboard layout" then
        screen.move(127,10*i+y_offset)
        local used = screen.text_extents(string.upper(m.list[i]) .. " >") + 4
        screen.text_right(clip(string.upper(keyboard.selected_map), 127 - used))
      end
    elseif m.mode == "list" then
      if m.section == "midi" then
        for j = 1,4 do
          screen.move(0,10*j+20)
          if m.pos+(j-1) == 0 then
            -- the PANIC row: the same font; "SENT" for a moment after it was pressed
            screen.level(j == 1 and 15 or 3)
            screen.text("PANIC")
            screen.move(127, 10*j+20)
            screen.text_right((m.panic_at and onoff_now() - m.panic_at < 1.2) and "SENT" or "K3")
          elseif m.pos+(j-1) <= m.len then
            local prefix = m.pos+(j-1)..". "
            if j == 1 then
              screen.level(15)
            else
              screen.level(3)
            end
            local word = onoff_word(m.pos+(j-1))
            if marks_on() then
              local room = 127 - screen.text_extents(prefix)
              if word then room = room - screen.text_extents(word) - 6 end
              screen.text(prefix .. entry_name(midi.vports[m.pos+(j-1)], room))
            else
              screen.text(clip(prefix .. midi.vports[m.pos+(j-1)].name, 127))
            end
            if word then
              screen.move(127, 10*j+20)
              screen.text_right(word)
            end
          end
        end
      elseif m.section == "grid" then
        screen.text(i..".")
        screen.move(8,10*i+y_offset)
        screen.text(entry_name(grid.vports[i], 119))
      elseif m.section == "arc" then
        screen.text(i..".")
        screen.move(8,10*i+y_offset)
        screen.text(entry_name(arc.vports[i], 119))
      elseif m.section == "hid" then
        screen.text(i..".")
        screen.move(8,10*i+y_offset)
        screen.text(entry_name(hid.vports[i], 119))
      end
    end
  end
  screen.update()
end

m.init = function()
  m.pos = 1
  m.mode = "type"
  m.result = nil
  sync_list()
  m.len = #m.list
end

m.deinit = function()
  if vm_poll_stop then vm_poll_stop() end
  if m.mode == "winmidi" then require('core/menu/midiwin').deinit() end
  if m.mode == "wingrid" then require('core/menu/gridwin').deinit() end
end

return m
