-- plugin stage P1, CI only: the plug-in's full-chain test names this script in VERDANDI_COMPANION_TEST_SCRIPT. Every MIDI note-on that reaches norns through the plug-in plays PolyPerc,
-- so the test can listen on the main output: a note through the plug-in -> shared memory -> norns -> SuperCollider -> the bridge -> the pump -> the plug-in's output.
engine.name = 'PolyPerc'

local function on_event(data)
  local msg = midi.to_msg(data)
  if msg.type == 'note_on' then
    print("P1_SOUND_TEST note " .. msg.note)
    engine.hz(440 * 2 ^ ((msg.note - 69) / 12))
  end
end

function init()
  print("P1_SOUND_TEST init")
  for i = 1, 4 do
    local m = midi.connect(i)
    m.event = on_event
  end
  engine.release(2)
end
