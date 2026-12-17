-- plugin stage P2c, CI only: a mod that says it was loaded (the test enables it in system.mods and looks for the line after the project is reopened)
local mod = require 'core/mods'
mod.hook.register("system_post_startup", "p2c_mod", function() print("P2C MOD LOADED") end)
