-- norns configuration

-- add some stuff to package.path
-- this consists of search patterns lua will use for require('foo')

-- where HOME is not /home/we (the macOS port), lua sees a virtual /home/we
dofile(os.getenv('HOME')..'/norns/lua/core/virtual_home.lua')

local home = os.getenv('HOME')
local norns = home..'/norns/lua'
local sys = norns..'/?.lua;'
local core = norns..'/core/?.lua;'
local engine = norns..'/engine/?.lua;'
local params = norns..'/core/params/?.lua;'
local lib = norns..'/lib/?.lua;'
local softcut = norns..'/softcut/?.lua;'
local dust = home..'/dust/code/?.lua;'

package.path = sys..core..engine..params..lib..softcut..dust..package.path
-- print('package.path: ' .. package.path)

-- must be done after package path is set
local tu = require 'tabutil'

_path = {}
_path.home = home
_path.extn = norns..'/extn/'
_path.dust = home..'/dust/'
_path.code = _path.dust..'code/'
_path.audio = _path.dust..'audio/'
_path.tape = _path.audio..'tape/'
-- the plug-in's norns (P2d): the samples (dust/audio) are shared by every instance, the tape recordings are the instance's own (dust/tape inside its own folder), so two instances never record into one folder
if os.getenv('VERDANDI_COMPANION_ACTIVE') then _path.tape = _path.dust..'tape/' end
_path.data = _path.dust..'data/'
-- where the system's own files are (system.state, system.mods, ...). On norns and in the standalone: in dust/data, as always.
-- In the plug-in (P2e) dust/data is ONE folder shared by every instance (script data and psets), so the system's files, which belong to ONE instance, are in that instance's own working folder: <home>/system/
_path.system = _path.data
if os.getenv('VERDANDI_COMPANION_ACTIVE') then _path.system = home..'/system/' end
_path.favorites = _path.system..'system.favorites'
_path.enabled_mods = _path.system..'system.mods'
_path.keyboard_layout = _path.system..'system.kbd_layout'
_path.display_settings = _path.system..'system.display'
