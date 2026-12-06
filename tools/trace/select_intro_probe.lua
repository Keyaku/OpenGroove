-- select_intro_probe.lua: boot the disc, tap Start through to the 1P dancer select (mode 12), stop tapping, and log the
-- select's intro words at every vsync (.claude/docs/decomp/overlay_select.md "The intro").
--   pcsx-redux -cli -interpreter -bios <BIOS> -iso <cue> -run -dofile tools/trace/select_intro_probe.lua
-- env: PROBE_OUT (default /tmp/select_intro), PROBE_AFTER (frames logged after reaching mode 12, default 240); the 2 MB RAM
-- is written to PROBE_OUT/ram.bin on the last frame (the select idle, for tools/overlay/select_offsets.py); PROBE_CONFIRM=n taps Start
-- n frames after mode 12 (the confirm sequence: curtains 0x801ca84c, phase 0x801ca86d, the view modes 0x801ca85c..); PROBE_DUMPS=a,b,..
-- also writes PROBE_OUT/ram_<n>.bin at those frames (for tools/overlay/select_frame.py); PROBE_BACK=n taps Triangle at frame n;
-- PROBE_MODE=10 stops at the main menu instead (frames counted from its first); PROBE_VRAM=1 writes vram_<n>.bin (1024 x 512
-- x 16 bit, the displayed frame included) beside each ram_<n>.bin
-- Another edition (.claude/docs/engine/REGIONS.md): PROBE_MODE_ADDR the mode word (NTSC-U 0x80067494, PAL 0x800674ec) and PROBE_SHIFT the
-- select overlay's BSS shift added to the logged 0x801ca8xx words (NTSC-U SELECT -0x278); the dumps need neither
local ffi = require('ffi')
ffi.cdef[[
typedef struct FILE FILE;
FILE *fopen(const char *path, const char *mode);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
int fclose(FILE *f);
]]
-- The RAM straight from the emulator's buffer (a 2 MB Lua string per dump stalled the emulator after three).
local function dump_ram(path)
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(PCSX.getMemPtr(), 1, 0x200000, f); ffi.C.fclose(f) end
end
local function dump_vram(path)
	local v = PCSX.GPU.getVRAM()
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(v.data, 1, v.size, f); ffi.C.fclose(f) end
end
local out = os.getenv('PROBE_OUT') or '/tmp/select_intro'
local after = tonumber(os.getenv('PROBE_AFTER')) or 240
local confirm = tonumber(os.getenv('PROBE_CONFIRM'))
local target = tonumber(os.getenv('PROBE_MODE')) or 12   -- the mode to stop at (10: the main menu)
local back = tonumber(os.getenv('PROBE_BACK'))   -- a Triangle tap at this frame (the back-out path)
local TRIANGLE = 12
-- PROBE_TAPS="frame:button,...": button taps (4 frames) at frames after the target mode (buttons by bit: Start 3, Up 4,
-- Right 5, Down 6, Left 7, Triangle 12, Circle 13, Cross 14, Square 15)
-- PROBE_TAPLEN: the taps' length in frames (default 4)
local taps = {}
local taplen = tonumber(os.getenv('PROBE_TAPLEN')) or 4
for f, b in string.gmatch(os.getenv('PROBE_TAPS') or '', '(%d+):(%d+)') do taps[#taps + 1] = { tonumber(f), tonumber(b) } end
local dumps = {}
for n in string.gmatch(os.getenv('PROBE_DUMPS') or '', '%d+') do dumps[tonumber(n)] = true end
os.execute('mkdir -p ' .. out)
local log = assert(io.open(out .. '/log.txt', 'w'))
local frames, seen = 0, -1
local pad = PCSX.SIO0.slots[1].pads[1]
local START = 3
local mem = PCSX.getMemPtr()
local MODE = tonumber(os.getenv('PROBE_MODE_ADDR') or '') or 0x800674ec
local SHIFT = tonumber(os.getenv('PROBE_SHIFT') or '') or 0

local function rd16(a) if a ~= MODE and a >= 0x801c0000 then a = a + SHIFT end; local o = bit.band(a, 0x1fffff); local v = mem[o] + mem[o + 1] * 256; if v >= 0x8000 then v = v - 0x10000 end; return v end
local function rd8(a) if a >= 0x801c0000 then a = a + SHIFT end; return mem[bit.band(a, 0x1fffff)] end

log:write('frame state sub dt a850 w818 a82c y81e y822 y826 dx80c dy80e amp834 dir830 a838 noise86e c84c c84e ph86d m866 m85c m85d m860 m861 mode a848 a84a dir864 dir865 shown86c cur808\n')
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = rd16(MODE)
	if seen < 0 then
		if mode == target then seen = frames; pad.clearOverride(START)
		elseif frames % 240 == 1 then pad.setOverride(START)
		elseif frames % 240 == 6 then pad.clearOverride(START) end
		if frames > 20000 then log:write('mode 12 not reached\n'); log:close(); PCSX.quit(1) end
		return
	end
	local n = frames - seen
	if confirm then
		if n == confirm then pad.setOverride(START) elseif n == confirm + 4 then pad.clearOverride(START) end
	end
	if back then
		if n == back then pad.setOverride(TRIANGLE) elseif n == back + 4 then pad.clearOverride(TRIANGLE) end
	end
	for _, t in ipairs(taps) do
		if n == t[1] then pad.setOverride(t[2]) elseif n == t[1] + taplen then pad.clearOverride(t[2]) end
	end
	log:write(string.format('%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n', n, rd8(0x801ca828), rd16(0x801ca82a),
		rd16(0x801ca82e), rd16(0x801ca850), rd16(0x801ca818), rd16(0x801ca82c), rd16(0x801ca81e), rd16(0x801ca822), rd16(0x801ca826),
		rd16(0x801ca80c), rd16(0x801ca80e), rd16(0x801ca834), rd16(0x801ca830), rd16(0x801ca838), rd8(0x801ca86e),
		rd16(0x801ca84c), rd16(0x801ca84e), rd8(0x801ca86d), rd8(0x801ca866), rd8(0x801ca85c), rd8(0x801ca85d), rd8(0x801ca860), rd8(0x801ca861), rd16(MODE),
		rd16(0x801ca848), rd16(0x801ca84a), rd8(0x801ca864), rd8(0x801ca865), rd8(0x801ca86c), rd16(0x801ca808)))
	if dumps[n] then
		dump_ram(string.format('%s/ram_%d.bin', out, n))
		if os.getenv('PROBE_VRAM') then dump_vram(string.format('%s/vram_%d.bin', out, n)) end
	end
	if frames - seen >= after then
		dump_ram(out .. '/ram.bin')
		log:close()
		PCSX.quit(0)
	end
end)
