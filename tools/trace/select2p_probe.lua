-- select2p_probe.lua: reach the versus select (main menu item 1; pad 2 connected at runtime, as select2p_dump.lua), stop tapping,
-- log its state words at every vsync, and dump the RAM over a range of frames (for tools/overlay/select_frame.py --ovl SELECT2P
-- --entry 0x8009d298).
--   pcsx-redux -cli -interpreter -bios <BIOS> -iso <cue> -run -dofile tools/trace/select2p_probe.lua
-- env: PROBE_OUT (/tmp/s2p_probe), PROBE_AFTER (frames logged after the select begins, 300), PROBE_DUMP_FROM / PROBE_DUMP_TO
-- (frame range of ram_<n>.bin dumps, none by default), PROBE_P1 / PROBE_P2 (frames at which pad 1 / pad 2 tap Start),
-- PROBE_P1B (a second Start tap of pad 1: the stage pick); PROBE_MODE_ADDR the mode word for another edition (NTSC-U 0x80067494;
-- the logged overlay words are PAL's addresses, the dumps are right on either).
local ffi = require('ffi')
ffi.cdef[[
typedef struct FILE FILE;
FILE *fopen(const char *path, const char *mode);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
int fclose(FILE *f);
]]
local out = os.getenv('PROBE_OUT') or '/tmp/s2p_probe'
local after = tonumber(os.getenv('PROBE_AFTER')) or 300
local dfrom = tonumber(os.getenv('PROBE_DUMP_FROM')) or -1
local dto = tonumber(os.getenv('PROBE_DUMP_TO')) or -2
local tap = { tonumber(os.getenv('PROBE_P1')), tonumber(os.getenv('PROBE_P2')), tonumber(os.getenv('PROBE_P1B')) }
os.execute('mkdir -p ' .. out)
local mem = PCSX.getMemPtr()
local MODE = tonumber(os.getenv('PROBE_MODE_ADDR') or '') or 0x800674ec
local pad1 = PCSX.SIO0.slots[1].pads[1]
local pad2 = PCSX.SIO0.slots[2].pads[1]
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function s16(a) local v = u8(a) + u8(a + 1) * 256; if v >= 0x8000 then v = v - 0x10000 end; return v end
local function dump_ram(path)
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(PCSX.getMemPtr(), 1, 0x200000, f); ffi.C.fclose(f) end
end
-- A LuaJIT collection stalls the dynarec (.claude/docs/PcsxRedux.md).
collectgarbage('stop')
local DOWN, START = 6, 3
pcall(function() PCSX.settings.pads[2].Connected = true end)
local frames, lastMode, modeFrames, seen = 0, -1, 0, -1
local log = io.open(out .. '/log.txt', 'w')
log:write('frame mode state sub phase0 phase1 cell0 cell1 stagepos\n')
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = s16(MODE)
	if mode ~= lastMode then lastMode, modeFrames = mode, 0 else modeFrames = modeFrames + 1 end
	if seen < 0 then
		if mode == 15 or mode == 16 then
			seen = frames
		elseif mode ~= 10 then
			if frames % 240 == 1 then pad1.setOverride(START) end
			if frames % 240 == 6 then pad1.clearOverride(START) end
		else
			if modeFrames == 200 then pad1.setOverride(DOWN) end
			if modeFrames == 206 then pad1.clearOverride(DOWN) end
			if modeFrames == 260 then pad1.setOverride(START) end
			if modeFrames == 266 then pad1.clearOverride(START) end
		end
		if frames > 12000 then log:write('the versus select was not reached\n'); log:close(); PCSX.quit(1) end
		if seen < 0 then return end
	end
	local n = frames - seen
	local pads = { pad1, pad2, pad1 }
	for i = 1, 3 do
		if tap[i] then
			if n == tap[i] then pads[i].setOverride(START) elseif n == tap[i] + 4 then pads[i].clearOverride(START) end
		end
	end
	log:write(string.format('%d %d %d %d %d %d %d %d %d\n', n, mode, u8(0x800a350e), u8(0x800a350f), s16(0x800a3508) % 256,
		math.floor(s16(0x800a3508) / 256) % 256, u8(0x800a350a), u8(0x800a350b), u8(0x800a3511)))
	if n >= dfrom and n <= dto then dump_ram(string.format('%s/ram_%d.bin', out, n)) end
	if n >= after then log:close(); PCSX.quit(0) end
end)
