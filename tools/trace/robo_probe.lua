-- robo_probe.lua: a battle on ROBO's stage (11) against the special ROBO. From the main menu on, every entry of the ladder table
-- (0x80054ce8, 4 rows x 12 bytes) is 11, so the first opponent and stage are ROBO's; picks the first dancer. In the battle,
-- every ROBO_EVERY frames it writes the stage overlay's robot records (0x801e5f24, 12 x 0x48), its spawner words
-- (0x801e7084..0x801e7095), the light flash counter (0x801e5f10), the score tier (0x8006876c), the stage struct's node words
-- (+0xf0) and matrices (*(0x80097a2c + 0x14) + node * 0x20) of nodes 0..13, and the four dancer slots' A_POS / A_XFORM_T; at
-- the frames in ROBO_RAM it also writes the 2 MB RAM. Driven by mode_index (0x800674ec).
-- ROBO_SCORE ("frame:score,...") holds player 1's score (0x80068798) from each battle frame on, to drive the score tier.
-- ROBO_INJECT (a battle frame) overwrites the twelve records there with eight kind-1 robots standing (sub-state 3) around the
-- centre, four of them within 0x300, so a tier-2 spawner raises the burst flag at once; from ROBO_FINE on every frame is
-- written to fine.bin, one 0x11c0-byte block per frame: u32 battle frame, u32 rand seed, u32 tier, u32 frame_dt, the
-- special ROBO's A_POS x / z and A_XFORM_T.y (s32, 0x7fffffff without one), 0x801e5f00..0x801e70a0 (records, smoke,
-- spawner) and padding (text logging every frame stalled the dynarec). Each battle line carries the BIOS rand() seed (0x9010, from the SCPH7502 rand at ROM 0x2200); smoke particles
-- (0x801e6284, 128 x 0x1c) are written when alive.
--   env: ROBO_OUT (/tmp/robo_probe), ROBO_EVERY (50), ROBO_END (3000 battle frames), ROBO_RAM ("600,1200"), ROBO_SCORE (""),
-- ROBO_NOBILL=1 makes the EXE billboard 0x80035b50 return at the injection (the emulator stalls drawing the burst smoke).
--   ROBO_INJECT (none), ROBO_FINE (none), ROBO_NOBILL (none)
local out = os.getenv('ROBO_OUT') or '/tmp/robo_probe'
local every = tonumber(os.getenv('ROBO_EVERY')) or 50
local stop = tonumber(os.getenv('ROBO_END')) or 3000
local rams = {}
for v in string.gmatch(os.getenv('ROBO_RAM') or '600,1200', '%d+') do rams[tonumber(v)] = true end
local scores = {}
for f, v in string.gmatch(os.getenv('ROBO_SCORE') or '', '(%d+):(%d+)') do scores[#scores + 1] = { tonumber(f), tonumber(v) } end
local inject = tonumber(os.getenv('ROBO_INJECT') or '')
local fine = tonumber(os.getenv('ROBO_FINE') or '')
local nobill = os.getenv('ROBO_NOBILL') == '1'
os.execute('mkdir -p ' .. out)
local mem = PCSX.getMemPtr()
local pad = PCSX.SIO0.slots[1].pads[1]
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function u16(a) return u8(a) + u8(a + 1) * 256 end
local function s16(a) local v = u16(a); if v >= 32768 then v = v - 65536 end; return v end
local function u32(a) return u8(a) + u8(a + 1) * 256 + u8(a + 2) * 65536 + u8(a + 3) * 16777216 end
local function s32(a) local v = u32(a); if v >= 2147483648 then v = v - 4294967296 end; return v end
local function w8(a, v) mem[bit.band(a, 0x1fffff)] = v end
local function w16(a, v) w8(a, bit.band(v, 0xff)); w8(a + 1, bit.band(bit.rshift(v, 8), 0xff)) end
local function w32(a, v) w16(a, bit.band(v, 0xffff)); w16(a + 2, bit.band(bit.rshift(v, 16), 0xffff)) end
local function hex(a, n) local t = {}; for i = 0, n - 1 do t[#t + 1] = string.format('%02x', u8(a + i)) end; return table.concat(t) end
local START = 3
-- A LuaJIT collection during the battle stalled the dynarec build of pcsx-redux (deterministically, sooner the more the probe
-- logged); the probe's garbage is small, so the collector stays off.
collectgarbage('stop')
local frames, lastMode, modeFrames, picked = 0, -1, 0, false
local log = io.open(out .. '/robo.txt', 'w')
pcall(ffi.cdef, 'void *fopen(const char *, const char *); size_t fwrite(const void *, size_t, size_t, void *); int fclose(void *);')
local finef = fine and ffi.C.fopen(out .. '/fine.bin', 'wb')
local fineh = ffi.new('uint32_t[8]')
-- ROBO_CUES=1: written to cues.txt in the battle: the robots' step / burst volumes (0x801e708e / 0x801e7092) whenever they
-- change (their ramps mark the first beat and the stream's end), the gate's stream-end and music-idle bits (0x8006875c & 0x440)
-- with mode_substate (0x800674f0) and the music clock (0x80077534) whenever they change, the music clock every 500 frames,
-- and from frame 1100 every 25 frames the view matrix (0x80061410), the GTE's control words and each live robot's place.
local cues = os.getenv('ROBO_CUES') == '1' and io.open(out .. '/cues.txt', 'w')
local last_vol, last_gate = -1, -1
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = u32(0x800674ec) % 65536
	if mode ~= lastMode then
		log:write(string.format('frame %d mode %d\n', frames, mode)); log:flush()
		lastMode, modeFrames = mode, 0
	else modeFrames = modeFrames + 1 end
	if mode == 10 or mode == 12 then for a = 0x80054ce8, 0x80054ce8 + 47 do w8(a, 11) end end
	if mode ~= 12 and mode ~= 14 then
		if not picked then
			if frames % 240 == 1 then pad.setOverride(START) end
			if frames % 240 == 6 then pad.clearOverride(START) end
		end
	elseif mode == 12 then
		if modeFrames == 200 then pad.setOverride(START) end
		if modeFrames == 206 then pad.clearOverride(START); picked = true end
	elseif mode == 14 then
		if cues then
			local g = bit.band(u32(0x8006875c), 0x440) * 256 + u32(0x800674f0) % 256
			if modeFrames % 25 == 0 and modeFrames >= 1100 then   -- the camera matrix the on-screen check loads, the GTE's control words, the robots' places
				local ok, r = pcall(PCSX.getRegisters)
				local c = {}
				if ok then for i = 0, 31 do c[#c + 1] = string.format('%x', r.CP2C.r[i]) end end
				cues:write(string.format('%d cam %s cp2c %s\n', modeFrames, hex(0x80061410, 0x20), table.concat(c, ',')))
				for k = 0, 11 do
					local a = 0x801e5f24 + k * 0x48
					if u8(a) ~= 0 then cues:write(string.format('%d robot %d alive %d vis %d pos %d %d %d\n', modeFrames, k, u8(a), u8(a + 1), s32(a + 0x18), s32(a + 0x1c), s32(a + 0x20))) end
				end
			end
			if modeFrames % 500 == 0 then cues:write(string.format('%d music_clock %d substate %d\n', modeFrames, s32(0x80077534), u32(0x800674f0) % 256)); cues:flush() end
			if g ~= last_gate then last_gate = g; cues:write(string.format('%d gate %x substate %d music_clock %d\n', modeFrames, bit.band(u32(0x8006875c), 0x440), u32(0x800674f0) % 256, s32(0x80077534))) end
			local v = u16(0x801e708e) * 65536 + u16(0x801e7092)
			if v ~= last_vol then last_vol = v; cues:write(string.format('%d volumes %d %d\n', modeFrames, u16(0x801e708e), u16(0x801e7092))) end
		end
		for _, sc in ipairs(scores) do
			if modeFrames >= sc[1] then
				local v = sc[2]
				for i = 0, 3 do w8(0x80068798 + i, bit.band(bit.rshift(v, 8 * i), 0xff)) end
			end
		end
		if inject and modeFrames == inject then
			if nobill then w32(0x80035b50, 0x03e00008); w32(0x80035b54, 0); PCSX.invalidateCache() end
			for r = 0, 11 do
				local a = 0x801e5f24 + r * 0x48
				for i = 0, 0x47 do if i ~= 6 and i ~= 7 then w8(a + i, 0) end end
				if r < 8 then
					local ang = r * 0x200 + 0x100
					local rad = r < 4 and 0x200 or 0x500
					local x = math.floor(rad * math.cos(ang * math.pi / 2048))
					local z = math.floor(rad * math.sin(ang * math.pi / 2048))
					w8(a, 1); w8(a + 1, 1); w8(a + 2, 1); w8(a + 3, 3); w16(a + 4, r % 4)
					w16(a + 0xa, ang); w16(a + 0xc, ang); w16(a + 0x10, ang)
					w32(a + 0x18, x); w32(a + 0x20, z); w32(a + 0x28, x); w32(a + 0x30, z); w32(a + 0x38, x); w32(a + 0x40, z)
				end
			end
		end
		if fine and modeFrames >= fine then
			local sx, sz, sy = 0x7fffffff, 0x7fffffff, 0x7fffffff
			for k = 0, 3 do
				local ch = u32(0x800693e8 + 4 * k)
				if ch ~= 0 and u8(ch + 2) == 11 and u8(ch + 5) == 1 then sx, sz, sy = u32(ch + 0x36f4), u32(ch + 0x36fc), u32(ch + 0x43a0) end
			end
			fineh[0], fineh[1], fineh[2], fineh[3], fineh[4], fineh[5], fineh[6] = modeFrames, u32(0x9010), u8(0x8006876c), u32(0x80077540), sx, sz, sy
			ffi.C.fwrite(fineh, 32, 1, finef)
			ffi.C.fwrite(mem + 0x1e5f00, 0x11a0, 1, finef)
		end
		if modeFrames % every == 0 then
			log:write(string.format('battle %d stage %d moveset %d %d tier %d flash %d spawner %s seed %08x dt %d\n', modeFrames, u16(0x80068752),
				u32(0x80068770), u32(0x80068774), u8(0x8006876c), u16(0x801e5f10), hex(0x801e7084, 18), u32(0x9010), u32(0x80077540)))
			for k = 0, 3 do
				local ch = u32(0x800693e8 + 4 * k)
				if ch ~= 0 then
					log:write(string.format(' slot %d id %d side %d flag5 %d pos %d %d %d xform %d %d %d\n', k, u8(ch + 2), u8(ch + 3), u8(ch + 5),
						s32(ch + 0x36f4), s32(ch + 0x36f8), s32(ch + 0x36fc), s32(ch + 0x439c), s32(ch + 0x43a0), s32(ch + 0x43a4)))
				end
			end
			for r = 0, 11 do
				local a = 0x801e5f24 + r * 0x48
				if u8(a) ~= 0 then log:write(string.format(' robot %d %s\n', r, hex(a, 0x48))) end
			end
			for i = 0, 127 do
				local a = 0x801e6284 + i * 0x1c
				if u8(a) ~= 0 then log:write(string.format(' smoke %d %s\n', i, hex(a, 0x1c))) end
			end
			local st = u32(0x80097a2c)
			local nodes, mats = u32(st + 0xc), u32(st + 0x14)
			for n = 0, 13 do
				log:write(string.format(' node %d f0 %d m %s\n', n, u32(nodes + n * 0x100 + 0xf0), hex(mats + n * 0x20, 0x20)))
			end
			log:flush()
		end
		if rams[modeFrames] then
			local m = io.open(out .. '/ram_' .. modeFrames .. '.bin', 'wb')
			m:write(ffi.string(PCSX.getMemPtr(), 0x200000))
			m:close()
		end
		if modeFrames >= stop then if cues then cues:close() end; log:close(); if finef then ffi.C.fclose(finef) end; PCSX.quit(0) end
	end
	if fine and frames % 60 == 0 then
		local ok, pc = pcall(function() return PCSX.getRegisters().pc end)
		log:write(string.format('tick %d mode %d pc %s\n', frames, mode, ok and string.format('%08x', pc) or '?')); log:flush()
	end
	if frames > 20000 then log:write('timeout\n'); log:close(); PCSX.quit(1) end
end)
