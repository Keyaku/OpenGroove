-- light_trace.lua: log the light state of a running battle over time (no debugger): the P1 / P2 dancer light blocks (direction matrix +0x4400,
-- colour matrix +0x4420, back colour +0x4440, from the pointers at 0x800693e8 / 0x800693f0) and the stage light 0, every PROBE_EVERY frames.
--   env: PROBE_START (3300), PROBE_FRAMES (4800), PROBE_EVERY (15), PROBE_OUT (/tmp/light_trace)
local start = tonumber(os.getenv('PROBE_START')) or 3300
local limit = tonumber(os.getenv('PROBE_FRAMES')) or 4800
local every = tonumber(os.getenv('PROBE_EVERY')) or 15
local out = os.getenv('PROBE_OUT') or '/tmp/light_trace'
os.execute('mkdir -p ' .. out)
local log = assert(io.open(out .. '/trace.txt', 'w'))
local mem = PCSX.getMemPtr()
local pad = PCSX.SIO0.slots[1].pads[1]
local frames = 0
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function s16(a) local v = u8(a) + u8(a + 1) * 256; if v >= 32768 then v = v - 65536 end; return v end
local function u32(a) return u8(a) + u8(a + 1) * 256 + u8(a + 2) * 65536 + u8(a + 3) * 16777216 end
local function words(base, off, n) local t = {}; for i = 0, n - 1 do t[#t + 1] = s16(base + off + 2 * i) end; return table.concat(t, ' ') end
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	if frames % 240 == 1 then pad.setOverride(3) end
	if frames % 240 == 6 then pad.clearOverride(3) end
	if frames >= start and frames % every == 0 then
		local b1, b2, ctx = u32(0x800693e8), u32(0x800693f0), u32(0x80097a2c)
		log:write(string.format('f=%d mode=%d\n', frames, u32(0x800674ec)))
		for i, b in ipairs({ b1, b2 }) do
			if b >= 0x80000000 and b < 0x80200000 then
				log:write(string.format('  P%d dir %s | lcm %s | bk %d %d %d\n', i, words(b, 0x4400, 9), words(b, 0x4420, 9), u8(b + 0x4440), u8(b + 0x4441), u8(b + 0x4442)))
			end
		end
		if ctx >= 0x80000000 and ctx < 0x80200000 then
			log:write(string.format('  S0 dir %s | lcm %s | bk %d %d %d\n', words(ctx, 0x20, 9), words(ctx, 0x40, 9), u8(ctx + 0x60), u8(ctx + 0x61), u8(ctx + 0x62)))
		end
		log:flush()
	end
	if frames >= limit then log:close(); PCSX.quit(0) end
end)
