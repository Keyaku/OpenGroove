-- select_probe.lua: boot the disc, tap Start through the title and the main menu, and sample the overlay words
-- and screenshots on the way to the dancer select.
--   pcsx-redux -cli -interpreter -bios <BIOS> -iso <cue> -run -dofile tools/trace/select_probe.lua
-- env: PROBE_SHOTS=1 also writes a PPM every 600 frames (off by default: the path is flaky and images are costly), PROBE_FRAMES (default 9000), PROBE_OUT (default /tmp/select_probe), PROBE_TAP (frames between Start taps, 240)
local ffi = require('ffi')
local limit = tonumber(os.getenv('PROBE_FRAMES')) or 9000
local out = os.getenv('PROBE_OUT') or '/tmp/select_probe'
local tapEvery = tonumber(os.getenv('PROBE_TAP')) or 240
os.execute('mkdir -p ' .. out)
local log = assert(io.open(out .. '/log.txt', 'w'))
local frames = 0
local pad = PCSX.SIO0.slots[1].pads[1]
local START = 3
local mem = PCSX.getMemPtr()

local function rd16(a) local o = bit.band(a, 0x1fffff); return mem[o] + mem[o + 1] * 256 end
local function rd8(a) return mem[bit.band(a, 0x1fffff)] end

local function shot(name)
	local ss = PCSX.GPU.takeScreenShot()
	local f = assert(io.open(out .. '/' .. name .. '.ppm', 'wb'))
	f:write(string.format('P6\n%d %d\n255\n', ss.width, ss.height))
	local s = ffi.string(ffi.cast('uint8_t*', ss.data.data), ss.data.size)
	if ss.bpp == 'BPP_24' or tostring(ss.bpp):find('24') then
		f:write(s)
	else
		local t = {}
		for i = 0, ss.width * ss.height - 1 do
			local lo, hi = s:byte(i * 2 + 1, i * 2 + 2)
			local v = lo + hi * 256
			t[#t + 1] = string.char((v % 32) * 8, (math.floor(v / 32) % 32) * 8, (math.floor(v / 1024) % 32) * 8)
		end
		f:write(table.concat(t))
	end
	f:close()
end

PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	if frames % tapEvery == 1 then pad.setOverride(START) end
	if frames % tapEvery == 6 then pad.clearOverride(START) end
	if frames % 120 == 0 then
		log:write(string.format('f=%d mode=%d pc=%08x menu=%d/%d sel=%d/%d origin=%d,%d,%d,%d,%d,%d\n', frames, rd16(0x800674ec),
			PCSX.getRegisters().pc, rd8(0x801a44da), rd16(0x801a44dc), rd8(0x801ca828), rd16(0x801ca82a),
			rd16(0x801ca81c), rd16(0x801ca81e), rd16(0x801ca820), rd16(0x801ca822), rd16(0x801ca824), rd16(0x801ca826)))
		log:flush()
	end
	if os.getenv('PROBE_SHOTS') and frames % 600 == 0 then shot(string.format('f%05d', frames)) end
	if frames >= limit then log:close(); PCSX.quit(0) end
end)
