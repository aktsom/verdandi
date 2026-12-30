-- State

local state = {}
state.script = ''
state.path = _path.code
state.lib = _path.code
state.data = _path.data
state.name = ''
state.shortname = ''
state.clean_shutdown = false
state.battery_warning = 1

state.mix = {}
state.mix.output = 0
state.mix.input = 0
state.mix.monitor = 0
-- the plug-in's norns (S3, D-S3-1): the monitor starts at -inf. A track in Live's Sidechain chooser is norns' audio input and plays in Live too: at norns' own default (0 dB) it would be heard twice.
-- This is only the first value: a level the owner sets is saved with the instance (system.state, below, and the project's snapshot) and read back by state.resume, which overwrites it. A hardware norns,
-- macOS, Linux and the standalone do not have VERDANDI_COMPANION_ACTIVE and keep 0.
if os.getenv("VERDANDI_COMPANION_ACTIVE") then state.mix.monitor = -math.huge end
state.mix.engine = 0
state.mix.cut = 0
state.mix.tape = 0
state.mix.monitor_mode = 1
state.mix.headphone_gain = 40
state.mix.aux = 2
state.mix.ins = 1

state.mix.rev_eng_input = -9
state.mix.rev_cut_input = -9
state.mix.rev_monitor_input = -math.huge
state.mix.rev_tape_input = -math.huge
state.mix.rev_return_level = 0
state.mix.rev_pre_delay = 60
state.mix.rev_lf_fc = 200
state.mix.rev_low_time = 6
state.mix.rev_mid_time = 6
state.mix.rev_hf_damping = 6000

state.mix.comp_mix = 1
state.mix.comp_ratio = 4
state.mix.comp_threshold = -18
state.mix.comp_attack = 5
state.mix.comp_release = 50
state.mix.comp_pre_gain = 0
state.mix.comp_post_gain = 9

state.mix.cut_input_adc = 0
state.mix.cut_input_eng = 0
state.mix.cut_input_tape = -math.huge
-- the SINGLE plug-in's norns only (voice outputs; the two older plug-ins and every other build get no such key): 1 main mix, 2 separate, 3 main + out. Nothing is added to other builds' state or file
if _norns and _norns.companion_voice_status and (_norns.companion_voice_status()) then
  state.mix.voice_out = 1
end

state.clock = {}
state.clock.source = 1
state.clock.tempo = 90
state.clock.link_quantum = 4
state.clock.link_start_stop_sync = 1
state.clock.midi_out = {}
state.clock.midi_in = 1 -- all clock input enabled
state.clock.crow_out = 1
state.clock.crow_out_div = 4
state.clock.crow_in_div = 4

-- read state.lua and set parameters back to stored vals.
state.resume = function()
  -- restore state object
  local f = io.open(_path.system..'system.state')
  if f ~= nil then
    io.close(f)
    dofile(_path.system..'system.state')
  end

  -- the plug-in's companion (norns inside a DAW track): the clock source is "midi" at every start. The plug-in makes MIDI clock from the host's tempo and transport on the device "Verdandi host", so
  -- a norns that listens to MIDI clock follows the DAW with no setting, as a hardware norns does. (A saved "internal" from an earlier session would keep it from following; it can be chosen again in PARAMS > CLOCK.)
  if os.getenv("VERDANDI_COMPANION_ACTIVE") then
    state.clock.source = 2
  end

  -- the plug-in's norns (P2b): the project's record of this instance's real grids and arcs decides the slots, not the home's system.state (the home is named by the order the instances were made in, which moves)
  if _norns.companion_dev_wanted then require('core/companion_devices').apply_project() end

  -- Linux desktop and Windows (M50 stage 4): the slot the virtual grid takes, and no virtual grid among the saved slots (an older version could save its name)
  if grid.clean_virtual_names then grid.clean_virtual_names() end
  if grid.load_virtual_slot then grid.load_virtual_slot() end

  -- if previously-saved state.clock.midi_out is a number,
  -- make it a table
  if type(state.clock.midi_out) == 'number' then
    state.clock.midi_out = {}
  end

  -- update vports
  midi.update_devices()
  grid.update_devices()
  arc.update_devices()
  hid.update_devices()

  -- only resume the script if we shut down cleanly. The plug-in's norns (P2c) loads the script that was loaded also when the last run did not end with SLEEP or RESTART: closing a project, or a DAW that
  -- ends, is not a shutdown that norns is told about, and a saved project must come back as it was. (A sequencer that was running does not resume unless the script saves that itself.)
  -- the plug-in's norns (P2d): the project's saved params wait for the script's start-up (they are applied when it is done); ParamSet.read is noted from here on
  local csnap = _norns.companion_snapshot_put and require('core/companion_snapshot') or nil
  if csnap then csnap.install(); csnap.begin_restore() end

  if (state.clean_shutdown or os.getenv("VERDANDI_COMPANION_ACTIVE")) and state.script ~= '' then
    -- resume last file
    local f = io.open(state.script, "r")
    if f ~= nil then
      io.close(f)
      print("last file loaded: " .. state.script)
      norns.script.load()
    else
      norns.script.clear()
      norns.scripterror("NO SCRIPT")
      if csnap then csnap.abandon("the script is not there") end
    end
    -- reset clean_shutdown flag and save state so that
    -- if the script causes a crash we don't restart into it
    state.clean_shutdown = false
    state.save_state()
  else
    norns.script.clear()
    norns.scripterror("NO SCRIPT")
    if csnap then csnap.abandon("no script is resumed") end
  end

  -- the plug-in's norns (P2c): the snapshot of this instance's settings goes to the plug-in, which keeps it in the project
  if _norns.companion_snapshot_put then require('core/companion_snapshot').start() end
  -- the SINGLE plug-in's norns only (version 13): LIVE MAP reads the project's map and follows the mapped params
  if _norns.companion_lmap_cap and _norns.companion_lmap_cap() then local lm = require('core/livemap'); lm.install(); lm.start() end
end

-- save current norns state to system.pset and system.state
state.save = function()
  state.save_state()
end

state.save_state = function()
  local fd=io.open(_path.system .. "system.state","w+")
  io.output(fd)
  io.write("-- norns system state\n")
  io.write("norns.state.clean_shutdown = " .. (state.clean_shutdown and "true" or "false") .. "\n")
  io.write("norns.state.script = '" .. state.script .. "'\n")
  io.write("norns.state.name = '" .. state.name .. "'\n")
  io.write("norns.state.shortname = '" .. state.shortname .. "'\n")
  io.write("norns.state.path = '" .. state.path .. "'\n")
  io.write("norns.state.data = '" .. state.data .. "'\n")
  io.write("norns.state.battery_warning = " .. state.battery_warning .. "\n")
  io.write("norns.state.mix.output = " .. norns.state.mix.output .. "\n")
  io.write("norns.state.mix.input = " .. norns.state.mix.input .. "\n")
  io.write("norns.state.mix.monitor = " .. norns.state.mix.monitor .. "\n")
  io.write("norns.state.mix.engine = " .. norns.state.mix.engine .. "\n")
  io.write("norns.state.mix.cut = " .. norns.state.mix.cut .. "\n")
  io.write("norns.state.mix.tape = " .. norns.state.mix.tape .. "\n")
  io.write("norns.state.mix.aux = " .. norns.state.mix.aux .. "\n")
  io.write("norns.state.mix.ins = " .. norns.state.mix.ins .. "\n")
  io.write("norns.state.mix.monitor_mode = " .. norns.state.mix.monitor_mode .. "\n")
  io.write("norns.state.mix.headphone_gain = " .. norns.state.mix.headphone_gain .. "\n")
  io.write("norns.state.mix.rev_eng_input = " .. norns.state.mix.rev_eng_input .. "\n")
  io.write("norns.state.mix.rev_cut_input = " .. norns.state.mix.rev_cut_input .. "\n")
  io.write("norns.state.mix.rev_monitor_input = " .. norns.state.mix.rev_monitor_input .. "\n")
  io.write("norns.state.mix.rev_tape_input = " .. norns.state.mix.rev_tape_input .. "\n")
  io.write("norns.state.mix.rev_return_level = " .. norns.state.mix.rev_return_level .. "\n")
  io.write("norns.state.mix.rev_pre_delay = " .. norns.state.mix.rev_pre_delay .. "\n")
  io.write("norns.state.mix.rev_lf_fc = " .. norns.state.mix.rev_lf_fc .. "\n")
  io.write("norns.state.mix.rev_low_time = " .. norns.state.mix.rev_low_time .. "\n")
  io.write("norns.state.mix.rev_mid_time = " .. norns.state.mix.rev_mid_time .. "\n")
  io.write("norns.state.mix.rev_hf_damping = " .. norns.state.mix.rev_hf_damping .. "\n")
  io.write("norns.state.mix.comp_mix = " .. norns.state.mix.comp_mix .. "\n")
  io.write("norns.state.mix.comp_ratio = " .. norns.state.mix.comp_ratio .. "\n")
  io.write("norns.state.mix.comp_threshold = " .. norns.state.mix.comp_threshold .. "\n")
  io.write("norns.state.mix.comp_attack = " .. norns.state.mix.comp_attack .. "\n")
  io.write("norns.state.mix.comp_release = " .. norns.state.mix.comp_release .. "\n")
  io.write("norns.state.mix.comp_pre_gain = " .. norns.state.mix.comp_pre_gain .. "\n")
  io.write("norns.state.mix.comp_post_gain = " .. norns.state.mix.comp_post_gain .. "\n")
  io.write("norns.state.mix.cut_input_adc = " .. norns.state.mix.cut_input_adc .. "\n")
  io.write("norns.state.mix.cut_input_eng = " .. norns.state.mix.cut_input_eng .. "\n")
  io.write("norns.state.mix.cut_input_tape = " .. norns.state.mix.cut_input_tape .. "\n")
  if norns.state.mix.voice_out then -- the plug-in's norns only (the other builds never have it)
    io.write("norns.state.mix.voice_out = " .. norns.state.mix.voice_out .. "\n")
  end
  io.write("norns.state.clock.source = " .. norns.state.clock.source .. "\n")
  io.write("norns.state.clock.tempo = " .. norns.state.clock.tempo .. "\n")
  io.write("norns.state.clock.link_quantum = " .. norns.state.clock.link_quantum .. "\n")
  io.write("norns.state.clock.link_start_stop_sync = " .. norns.state.clock.link_start_stop_sync .. "\n")
  for i = 1,16 do
    io.write("norns.state.clock.midi_out["..i.."] = " .. norns.state.clock.midi_out[i] .. "\n")
  end
  io.write("norns.state.clock.midi_in = " .. norns.state.clock.midi_in .. "\n")
  io.write("norns.state.clock.crow_out = " .. norns.state.clock.crow_out .. "\n")
  io.write("norns.state.clock.crow_out_div = " .. norns.state.clock.crow_out_div .. "\n")
  io.write("norns.state.clock.crow_in_div = " .. norns.state.clock.crow_in_div .. "\n")
  for i=1,16 do
    io.write("midi.vports[" .. i .. "].name = '" .. midi.vports[i].name .. "'\n")
  end
  for i=1,4 do
    io.write("grid.vports[" .. i .. "].name = '" .. (grid.persistent_name and grid.persistent_name(i) or grid.vports[i].name) .. "'\n")
  end
  if grid.set_virtual_slot then
    io.write("norns.state.grid_virtual_slot = " .. tostring(grid.vslot) .. "\n")
  end
  for i=1,4 do
    io.write("arc.vports[" .. i .. "].name = '" .. arc.vports[i].name .. "'\n")
  end
  for i=1,4 do
    io.write("hid.vports[" .. i .. "].name = '" .. hid.vports[i].name .. "'\n")
  end
  io.close(fd)
end

return state
