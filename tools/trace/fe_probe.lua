-- fe_probe.lua: boot a disc, tap Start until a mode is reached, then play a scripted tap list and dump RAM (and VRAM) at
-- chosen frames, for tools/overlay/ot_packets.py (the frame's GPU packets walked from the ordering table).
--   pcsx-redux -cli -bios <BIOS> -iso <cue> -run -dofile tools/trace/fe_probe.lua
-- env:
--   PROBE_OUT      output directory (default /tmp/fe_probe): log.txt, ram_<n>.bin, vram_<n>.bin
--   PROBE_MODE     the mode to reach (default 10, the main menu); frames below count from its first frame
--   PROBE_MODE_ADDR the mode word (PAL 0x800674ec, NTSC-U 0x80067494, Japanese 0x80075ecc; default the Japanese)
--   PROBE_OT_ADDR  the two pending-OT words logged each frame (Japanese 0x80098748, PAL 0x80067508; default the Japanese)
--   PROBE_TAPS     "frame:button,...": taps after the target (buttons by bit: Select 0, Start 3, Up 4, Right 5, Down 6,
--                  Left 7, L2 8, R2 9, L1 10, R1 11, Triangle 12, Circle 13, Cross 14, Square 15)
--   PROBE_TAPLEN   tap length in frames (default 4)
--   PROBE_DUMPS    "a,b,..": frames to dump at
--   PROBE_END      the last frame (default the last dump + 1)
--   PROBE_HOLD     "button": held from the target on (e.g. 0 to hold Select)
--   PROBE_WATCH    "addr:size,...": extra words logged every frame (size 1, 2 or 4)
--   PROBE_POKE     "frame:addr:size:value,...": RAM writes at frames after the target (size 1, 2 or 4; e.g. a scene change on
--                  the Japanese disc: next mode 0x80086164 (4), overlay 0x80088680 (1), scene kind 0x8006e9fe (2), mode 0x1d)
--   PROBE_PAD2     1: pad 2 connected (the versus item of the main menu needs it)
--   PROBE_GPU      "a,b,..": frames at which a pcsx-redux GPU dump (every GP0 word, the text pass included) records the
--                  next vsyncs into gpu_<n>.dump (tools/overlay/ot_packets.py --gpudump); PROBE_GPU_LEN vsyncs (3)
collectgarbage('stop')
local ffi = require('ffi')
ffi.cdef[[
typedef struct FILE FILE;
FILE *fopen(const char *path, const char *mode);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
int fclose(FILE *f);
]]
local mem = PCSX.getMemPtr()
local function dump_ram(path)
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(mem, 1, 0x200000, f); ffi.C.fclose(f) end
end
local function dump_vram(path)
	local v = PCSX.GPU.getVRAM()
	local f = ffi.C.fopen(path, 'wb')
	if f ~= nil then ffi.C.fwrite(v.data, 1, v.size, f); ffi.C.fclose(f) end
end
local function rd(a, n)
	local o = bit.band(a, 0x1fffff)
	local v = 0
	for i = n - 1, 0, -1 do v = v * 256 + mem[o + i] end
	return v
end
local out = os.getenv('PROBE_OUT') or '/tmp/fe_probe'
local target = tonumber(os.getenv('PROBE_MODE')) or 10
local MODE = tonumber(os.getenv('PROBE_MODE_ADDR') or '') or 0x80075ecc
local OT = tonumber(os.getenv('PROBE_OT_ADDR') or '') or 0x80098748
local taplen = tonumber(os.getenv('PROBE_TAPLEN')) or 4
local taps, dumps, watch = {}, {}, {}
for f, b in string.gmatch(os.getenv('PROBE_TAPS') or '', '(%d+):(%d+)') do taps[#taps + 1] = { tonumber(f), tonumber(b) } end
local last = 0
for n in string.gmatch(os.getenv('PROBE_DUMPS') or '', '%d+') do dumps[tonumber(n)] = true; if tonumber(n) > last then last = tonumber(n) end end
for a, s in string.gmatch(os.getenv('PROBE_WATCH') or '', '(%w+):(%d)') do watch[#watch + 1] = { tonumber(a), tonumber(s) } end
local pokes = {}
for f, a, z, v in string.gmatch(os.getenv('PROBE_POKE') or '', '(%d+):(%w+):(%d):(%w+)') do pokes[#pokes + 1] = { tonumber(f), tonumber(a), tonumber(z), tonumber(v) } end
local gpu = {}
for n in string.gmatch(os.getenv('PROBE_GPU') or '', '%d+') do gpu[tonumber(n)] = true; if tonumber(n) + 12 > last then last = tonumber(n) + 12 end end
local gpu_stop = -1
local gpu_len = tonumber(os.getenv('PROBE_GPU_LEN')) or 3   -- vsyncs a GPU dump records
local stop = tonumber(os.getenv('PROBE_END')) or (last + 1)
local hold = tonumber(os.getenv('PROBE_HOLD') or '')
os.execute('mkdir -p ' .. out)
local log = assert(io.open(out .. '/log.txt', 'w'))
local pad = PCSX.SIO0.slots[1].pads[1]
if os.getenv('PROBE_PAD2') == '1' then pcall(function() PCSX.settings.pads[2].Connected = true end) end
local frames, seen, lastmode = 0, -1, -1
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = rd(MODE, 4)
	if mode ~= lastmode then log:write(string.format('frame %d mode %d\n', frames, mode)); lastmode = mode end
	if seen < 0 then
		if mode == target then
			seen = frames; pad.clearOverride(3)
			if hold then pad.setOverride(hold) end
		elseif frames % 240 == 1 then pad.setOverride(3)
		elseif frames % 240 == 6 then pad.clearOverride(3) end
		if frames > 30000 then log:write('target mode not reached\n'); log:close(); PCSX.quit(1) end
		return
	end
	local n = frames - seen
	for _, p in ipairs(pokes) do
		if n == p[1] then
			local o, v = bit.band(p[2], 0x1fffff), p[4]
			for i = 0, p[3] - 1 do mem[o + i] = bit.band(bit.rshift(v, 8 * i), 0xff) end
		end
	end
	for _, t in ipairs(taps) do
		if n == t[1] then pad.setOverride(t[2]) elseif n == t[1] + taplen then pad.clearOverride(t[2]) end
	end
	local s = string.format('%d m%d ot %08x %08x', n, mode, rd(OT, 4), rd(OT + 4, 4))
	for _, w in ipairs(watch) do s = s .. string.format(' %x', rd(w[1], w[2])) end
	log:write(s .. '\n')
	if n == gpu_stop then PCSX.GPU.stopDump() end
	if gpu[n] then PCSX.GPU.startDump(string.format('%s/gpu_%d.dump', out, n)); gpu_stop = n + gpu_len end
	if dumps[n] then
		dump_ram(string.format('%s/ram_%d.bin', out, n))
		dump_vram(string.format('%s/vram_%d.bin', out, n))
	end
	if n >= stop then log:close(); PCSX.quit(0) end
end)
