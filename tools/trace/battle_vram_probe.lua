-- battle_vram_probe.lua: boot the disc, tap Start through to the 1P dancer select (mode 12), confirm the default dancer, and
-- once the ladder battle runs (mode 14) write the VRAM (1024 x 512 x 16 bit) and the RAM at chosen battle frames, for a
-- side-by-side with the engine (tools/trace/vram_to_png.py turns a dump into the displayed frame).
--   pcsx-redux -cli -interpreter -bios <BIOS> -iso <cue> -run -dofile tools/trace/battle_vram_probe.lua
-- env: PROBE_OUT (default /tmp/battle_vram), PROBE_FRAMES (battle frames to dump, default "300,600,900"), PROBE_MODE (the
-- mode whose frames are counted, default 14: the ladder battle)
local ffi = require('ffi')
ffi.cdef[[
typedef struct FILE FILE;
FILE *fopen(const char *path, const char *mode);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
int fclose(FILE *f);
]]
local function dump_ram(path)
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(PCSX.getMemPtr(), 1, 0x200000, f); ffi.C.fclose(f) end
end
-- The VRAM straight from the slice's buffer: File:write(slice) goes through tostring(), a 2 MB Lua string that stalled the
-- emulator after the first dump. The slice is 2 MB: 1024 x 512 x 16-bit pixels, then pcsx-redux's own second half.
local function dump_vram(path)
	local s = PCSX.GPU.getVRAM()
	local data, size = s.data, s.size   -- the slice's raw pointer and length (fileffimeta.lua)
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(data, 1, size, f); ffi.C.fclose(f) end
end
local out = os.getenv('PROBE_OUT') or '/tmp/battle_vram'
local target = tonumber(os.getenv('PROBE_MODE')) or 14
local want, last = {}, 0
for n in string.gmatch(os.getenv('PROBE_FRAMES') or '300,600,900', '%d+') do
	n = tonumber(n); want[n] = true; if n > last then last = n end
end
os.execute('mkdir -p ' .. out)
local log = assert(io.open(out .. '/log.txt', 'w'))
local pad = PCSX.SIO0.slots[1].pads[1]
local START = 3
local mem = PCSX.getMemPtr()
local function rd16(a) local o = bit.band(a, 0x1fffff); local v = mem[o] + mem[o + 1] * 256; if v >= 0x8000 then v = v - 0x10000 end; return v end
local frames, seen = 0, -1
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = rd16(0x800674ec)
	if seen < 0 then
		-- Start taps every 120 frames get through the logos, the title, the menu (item 0) and the select's confirm.
		if mode == target then seen = frames; pad.clearOverride(START); log:write('battle at frame ' .. frames .. '\n')
		elseif frames % 120 == 1 then pad.setOverride(START)
		elseif frames % 120 == 6 then pad.clearOverride(START) end
		if frames > 30000 then log:write('battle not reached\n'); log:close(); PCSX.quit(1) end
		return
	end
	local n = frames - seen
	if want[n] then
		dump_vram(string.format('%s/vram_%d.bin', out, n))
		dump_ram(string.format('%s/ram_%d.bin', out, n))
		log:write(string.format('dumped %d (mode %d)\n', n, mode))
		log:flush()
	end
	if n >= last then log:close(); PCSX.quit(0) end
end)
