-- make_state.lua: boot the disc, tap Start through the intro, title and main menu (a tap every 240 frames), and save a state
-- at frame STATE_FRAME (default 3900: the ladder battle's mode 14 is running by about frame 3120).
--   pcsx-redux -cli -interpreter -bios <BIOS> -iso <cue> -run -dofile tools/trace/make_state.lua
-- env: STATE_FRAME, STATE_OUT (default proprietary/re/savestates/bag_battle.sstate, git-ignored), STATE_TAP (240)
-- Load it with tools/trace/loadstate.lua's loadState(path) on the first vsync. The state must be loaded by the same build that made it.
local ffi = require('ffi')
local at = tonumber(os.getenv('STATE_FRAME')) or 3900
local out = os.getenv('STATE_OUT') or 'proprietary/re/savestates/bag_battle.sstate'
local tapEvery = tonumber(os.getenv('STATE_TAP')) or 240
local frames = 0
local pad = PCSX.SIO0.slots[1].pads[1]
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	if frames % tapEvery == 1 then pad.setOverride(3) end
	if frames % tapEvery == 6 then pad.clearOverride(3) end
	if frames == at then
		local slice = PCSX.createSaveState()
		local f = Support.File.open(out, 'TRUNCATE')
		f:writeMoveSlice(slice)
		f:close()
		PCSX.log('saved state to ' .. out)
		PCSX.quit(0)
	end
end)
