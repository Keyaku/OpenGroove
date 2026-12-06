-- gte_dump.lua: at one vsync of a running battle, dump the 2 MB RAM and the GTE data/control registers (no breakpoints, no debugger),
-- so the matrices the light pass last used can be located in RAM offline (tools/trace/gte_locate.py).
--   env: PROBE_START (frame to dump at, 3800), PROBE_OUT (/tmp/gte_dump)
local ffi = require('ffi')
local at = tonumber(os.getenv('PROBE_START')) or 3800
local out = os.getenv('PROBE_OUT') or '/tmp/gte_dump'
os.execute('mkdir -p ' .. out)
local pad = PCSX.SIO0.slots[1].pads[1]
local frames = 0
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	if frames % 240 == 1 then pad.setOverride(3) end
	if frames % 240 == 6 then pad.clearOverride(3) end
	if frames == at or frames == at + 1 or frames == at + 2 then
		local r = PCSX.getRegisters()
		local f = io.open(string.format('%s/gte_%d.txt', out, frames), 'w')
		for i = 0, 31 do f:write(string.format('D%d %08x\n', i, r.CP2D.r[i])) end
		for i = 0, 31 do f:write(string.format('C%d %08x\n', i, r.CP2C.r[i])) end
		f:close()
		local m = io.open(string.format('%s/ram_%d.bin', out, frames), 'wb')
		m:write(ffi.string(PCSX.getMemPtr(), 0x200000))
		m:close()
	end
	if frames > at + 2 then PCSX.quit(0) end
end)
