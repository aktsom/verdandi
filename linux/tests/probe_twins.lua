-- linux/tests/twins_boot_test.sh: the real script twins (a clone of its repository in dust/code/twins) on a norns that starts with an EMPTY SuperCollider extension folder and the shipped PortedPlugins pack:
-- the launcher copied the engine the script carries (lib/plugin: Twins.sc.in and Twins.so.in) before sclang started; twins' own installer must find it installed (no screen) and the engine must load
#sleep 6
print("PROBE engines before", table.concat(engine.names or {}, ","))
norns.script.load("/home/we/dust/code/twins/twins.lua")
#sleep 16
print("PROBE script name", tostring(norns.state.name))
print("PROBE engine", tostring(engine.name))
print("PROBE engines", table.concat(engine.names or {}, ","))
print("PROBE twins done")
