-- companion_devices_test.lua (plugin stage P2b): lua/core/companion_devices.lua against fake grid / arc modules and a fake _norns (lua5.3 plugin/tests/companion_devices_test.lua)
package.path = "lua/?.lua;" .. package.path
local fails, checks = 0, 0
local function check(c, what) checks = checks + 1; if not c then fails = fails + 1; print("FAIL: " .. what) end end

local function vp() local t = {} for i = 1, 4 do t[i] = {name = "none"} end return t end
local G = {vports = vp()}
G.persistent_name = function(i) local n = G.vports[i].name; if n:find("^virtual grid") then return "none" end return n end
local A = {vports = vp()}
package.loaded["core/grid"], package.loaded["core/arc"] = G, A

local sent, choices, wanted_rec, candidates, note = {}, {}, nil, "", ""
_norns = {
  companion_dev_slots = function(kind, text) sent[#sent + 1] = {kind, text} end,
  companion_dev_choice = function(t) choices[#choices + 1] = t end,
  companion_dev_wanted = function() return wanted_rec end,
  companion_dev_candidates = function() return candidates end,
  companion_dev_note = function() return note end,
  companion_dev_status = function() return "Real grid: none\nReal arc: none\n" end,
}
local cd = require "core/companion_devices"

-- token: the serial is the last word
check(cd.token("monome 128 m1000123") == "m1000123", "token of a full name")
check(cd.token("none") == nil and cd.token("") == nil, "none is no device")

-- changed(): the slots go to C once per change, the record is passed on
cd.changed()
check(#sent == 2 and sent[1][1] == "grid" and sent[2][1] == "arc", "the first call tells both kinds")
check(choices[#choices] == "v1", "an instance with no real device: the record is v1 alone")
local n = #sent
cd.changed()
check(#sent == n, "no change: nothing is sent again")
G.vports[1].name = "monome m1000128" -- chosen in the list (a placeholder)
cd.changed()
check(sent[#sent][1] == "grid" and sent[#sent][2]:find("monome m1000128", 1, true), "the chosen name is sent to C (only the kind that changed)")
check(choices[#choices] == "v1\ngrid1=monome m1000128", "the record has the slot")

-- adopt: the device opened, its real name replaces the placeholder in the slot; the same serial in the wrong list is cleared
A.vports[2].name = "monome m1000128"
cd.adopt("grid", "monome 128 m1000128", "m1000128")
check(G.vports[1].name == "monome 128 m1000128", "the slot takes the real name")
check(A.vports[2].name == "none", "the other kind's slot with the same serial is cleared")
-- a virtual grid in a slot is left alone
G.vports[3].name = "virtual grid m0000001"
cd.adopt("grid", "monome 128 m1000128", "m1000128")
check(G.vports[3].name == "virtual grid m0000001", "virtual names are not touched")

-- the virtual grid took slot 1 and pushed the real grid out of every slot: the real grid is still wanted (persistent_name)
G.vports[1].name = "virtual grid m0000001"
G.persistent_name = function(i) if i == 1 then return "monome 128 m1000128" end return "none" end
sent = {}
cd.changed()
local g = nil
for _, s in ipairs(sent) do if s[1] == "grid" then g = s[2] end end
check(g and g:find("monome 128 m1000128", 1, true), "a real grid behind the virtual one stays wanted")
check(choices[#choices]:find("grid1=monome 128 m1000128", 1, true) and not choices[#choices]:find("virtual", 1, true), "the record has the real name, never the virtual one")

-- apply_project: the record decides the slots
G.vports = vp(); A.vports = vp()
G.persistent_name = function(i) return G.vports[i].name end
wanted_rec = "v1\ngrid2=monome 256 m0000256\narc1=monome arc 4 m1000444"
cd.apply_project()
check(G.vports[2].name == "monome 256 m0000256" and G.vports[1].name == "none", "the record sets grid slot 2 and empties the others")
check(A.vports[1].name == "monome arc 4 m1000444", "the record sets arc slot 1")
wanted_rec = "v1"
G.vports[1].name = "monome 128 m1000128" -- what a stale system.state of another track left
cd.apply_project()
check(G.vports[1].name == "none" and G.vports[2].name == "none", "an empty record clears what system.state said: no real device")
wanted_rec = nil
G.vports[1].name = "monome 128 m1000128"
cd.apply_project()
check(G.vports[1].name == "monome 128 m1000128", "no record at all (nil): the slots stay as they were read")
wanted_rec = "garbage"
cd.apply_project()
check(G.vports[1].name == "monome 128 m1000128", "a record that is not v1 is ignored")

-- candidates: free devices, not the ones already open
candidates = "monome m1000128\tm1000128\tCOM6\tUSB Serial Device\nmonome m0000256\tm0000256\tCOM4\tUSB Serial Device\n"
local list = cd.candidates({"none", "monome 128 m1000128"})
check(#list == 1 and list[1] == "monome m0000256", "an open device is not offered a second time under its placeholder name")

-- marks
note = "in use by instance 2 (process 4711)"
check(cd.mark("monome 128 m1000128") == "(in use by 2)", "mark: in use by another instance (short: the norns screen cut the long text off)")
note = "in use by instance 12 (process 4711)"
check(cd.mark("monome 128 m1000128") == "(in use by 12)", "mark: two digits")
note = "in use by another program"
check(cd.mark("monome 128 m1000128") == "(in use by another)" or cd.mark("monome 128 m1000128") == "(held by another program)", "mark: other text stays short")
note = "in use by instance 2 (process 4711)"
note = "another program has this port open (the standalone?)"
check(cd.mark("x m1") == "(held by another program)", "mark: another program")
note = "not plugged in (kept for this instance)"
check(cd.mark("x m1") == "(not plugged in)", "mark: not plugged in")
note = ""
check(cd.mark("x m1") == nil, "no note: the page says (not connected) as before")
check(cd.mark("virtual grid m0000001") == nil, "a virtual device has no mark")

print(string.format("companion_devices_test: %d checks, %d failed", checks, fails))
os.exit(fails == 0 and 0 or 1)
