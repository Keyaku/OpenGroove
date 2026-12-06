-- select2p_dump.lua: reach the versus select (main menu item 1; pad 2 is connected at runtime through PCSX.settings.pads[2]) and dump the 2 MB RAM there once it idles. Driven by mode_index (0x800674ec).
--   env: S2P_OUT (/tmp/s2p), S2P_WAIT (frames in the versus select before the dump, 400)
local ffi = require('ffi')
local out = os.getenv('S2P_OUT') or '/tmp/s2p'
local wait = tonumber(os.getenv('S2P_WAIT')) or 400
os.execute('mkdir -p ' .. out)
local mem = PCSX.getMemPtr()
local pad = PCSX.SIO0.slots[1].pads[1]
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function u32(a) return u8(a) + u8(a + 1) * 256 + u8(a + 2) * 65536 + u8(a + 3) * 16777216 end
local DOWN, START = 6, 3
pcall(function() PCSX.settings.pads[2].Connected = true end)   -- connect pad 2 at runtime (the menu hides the versus item with one pad)
local frames, lastMode, modeFrames = 0, -1, 0
local log = io.open(out .. '/log.txt', 'w')
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = u32(0x800674ec) % 65536
	if mode ~= lastMode then log:write(string.format('f=%d mode %d -> %d\n', frames, lastMode, mode)); log:flush(); lastMode, modeFrames = mode, 0 else modeFrames = modeFrames + 1 end
	if mode ~= 10 and mode < 15 then
		if frames % 240 == 1 then pad.setOverride(START) end
		if frames % 240 == 6 then pad.clearOverride(START) end
	elseif mode == 10 then
		-- main menu idle: Down once (to the second item), then confirm
		if modeFrames == 200 then pad.setOverride(DOWN) end
		if modeFrames == 206 then pad.clearOverride(DOWN) end
		if modeFrames == 260 then pad.setOverride(START) end
		if modeFrames == 266 then pad.clearOverride(START) end
	elseif (mode == 16 or mode == 15) and modeFrames == wait then
		local m = io.open(out .. '/ram_mode' .. mode .. '.bin', 'wb')
		m:write(ffi.string(PCSX.getMemPtr(), 0x200000))
		m:close()
		log:write('dumped at mode ' .. mode .. '\n')
		log:close()
		PCSX.quit(0)
	end
	if frames > 9000 then log:write('timeout\n'); log:close(); PCSX.quit(1) end
end)
