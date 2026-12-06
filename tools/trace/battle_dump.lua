-- battle_dump.lua: a 1P battle against the opponent (and on the stage) BD_STAGE, with the score held (BD_SCORE) to drive the
-- score tier, dumping chosen RAM regions every battle frame from BD_FROM to BD_TO into dump.bin. From the main menu on, every
-- entry of the ladder table (0x80054ce8, 48 bytes) is BD_STAGE; the first dancer of the select is picked. Driven by
-- mode_index (0x800674ec).
--   env: BD_OUT (/tmp/battle_dump), BD_STAGE (2), BD_SCORE ("frame:score,...", player 1's score 0x80068798 from each battle
--   frame on), BD_FROM (0), BD_TO (2000), BD_REGIONS ("addr:len,...": an address is hex, or stage+off (from *0x80097a2c),
--   p1+off / p2+off (the CharStructs at 0x800693e8 / 0x800693f0), q1+off / q2+off (their partners, 0x800693ec / 0x800693f4), smat+off (the stage's
--   node matrices, *(*0x80097a2c + 0x14), 0x20 a node), sscl+off (their scales, *(*0x80097a2c + 0x1c));
--   off and len hex; a suffix @stride*count repeats the
--   region count times at that stride, e.g. p1+58:4@100*16 for word +0x58 of nodes 0..15), BD_RAM (a battle frame at which
--   the whole 2 MB RAM is written to ram.bin), BD_VRAM ("frame,frame,...": the VRAM to vram_<frame>.bin, the displayed
--   frame included), BD_GPU ("frame,...": a GPU dump of BD_GPU_LEN (3) vsyncs from each, gpu_<frame>.dump, for
--   tools/overlay/ot_packets.py --gpudump), BD_RAMS ("frame,...": the RAM to ram_<frame>.bin), BD_POKE ("0xADDR=val:size" or "0xADDR|val:size", hex addr, decimal or 0x val,
--   size 1 / 2 / 4: written or ORed every battle frame from BD_POKE_FROM (0); e.g. 0x800687ca|0x10:2 holds player 2's
--   steal-pending flag so the CPU rolls its special), BD_WATCH ("base+off:len,...", as a region: a write breakpoint on each,
--   set at battle frame BD_WATCH_FROM (BD_FROM) and logged up to BD_WATCH_TO (BD_TO) to watch.txt: frame, pc, ra, address)
--   BD_FX ("kind" or "kind:delay"): each time a dancer's effect of that kind starts (CharStruct +0x4730, .claude/docs/mechanics/Effects.md),
--   a GPU dump, the RAM and the VRAM delay (30) battle frames into it, as BD_GPU / BD_RAMS / BD_VRAM write them; fx.txt lists them.
--   BD_ON ("0xADDR=VALUE" or "0xADDR=VALUE:delay"): the same three dumps delay (0) frames after the byte at ADDR takes VALUE.
--   BD_SLOT: player 1's dancer, Down presses down the select's list (list order 0 2 1 3 4 5 8 6 9 7, then the unlocked
--   slots), BD_LANG (0..4, E F G I S): the language byte 0x80061498 held from boot (the PAL disc's menus and battle words
--   follow it), BD_UNLOCK=1 sets the four unlock bytes (0x80051c14..17) in modes 10 / 12 so slots 10..13 can be chosen.
--   BD_PLAY=1: a scripted player 1 (.claude/docs/mechanics/Timing.md, the confirm gate; engine/src/game/turn.c): it predicts the
--   confirm pulse (gate 0x8006875c bit 0x2, four beats apart) and lands its face press 5 frames before it (the matcher scans
--   the newest 10 pad samples and takes the newest fresh face press, age 5 the centre). In a free section (gate turn bits
--   0) it presses triangle, the free lists' attack (code 110, every move set's slot 7) while its stock (PlayerState +0xe)
--   lasts (BD_PLAY_ATTACK=0: never; BD_PLAY_MISS=N: every Nth pulse it presses nothing, a missed move; BD_PLAY_MESSY=SEED: a
--   careless player, four pulses of ten: nothing, another code of the list, a random command, a lone face button, the
--   press up to 14 frames early or 5 late, the face step twice), then the free list's plain moves (codes 1..0x23, 0x80056cf4 by move
--   set): after the last move, the code at its row index when the level allows it, else the one after, which builds the
--   combo (decomp/c_80022958_moves.c); in its own turn it enters the step record of the chain's next move from its turn list in RAM (0x80056d2c by move
--   set 0x80068770: a code ending in 0 when flag 0x20 is clear, else the last code +0x8 plus one), d-pad steps one frame
--   each with a release between, then the face step. BD_PLAY_LOG: its log (default BD_OUT/play.txt).
-- A block per frame: u32 battle frame, the BIOS rand seed (0x9010), the score tier (0x8006876c), frame_dt (0x80077540),
-- then the regions in order (zeros for a missing base). dump.txt lists the regions.
-- A LuaJIT collection stalls the dynarec build (.claude/docs/PcsxRedux.md): the collector stays off and the dump goes through fwrite.
collectgarbage('stop')
local ffi = require('ffi')
pcall(ffi.cdef, 'void *fopen(const char *, const char *); size_t fwrite(const void *, size_t, size_t, void *); int fclose(void *);')
local out = os.getenv('BD_OUT') or '/tmp/battle_dump'
local stage = tonumber(os.getenv('BD_STAGE')) or 2
local from = tonumber(os.getenv('BD_FROM')) or 0
local to = tonumber(os.getenv('BD_TO')) or 2000
local ramat = tonumber(os.getenv('BD_RAM') or '')
local gpuat = {}    -- BD_GPU="frame,frame,...": a pcsx-redux GPU dump (every GP0 word) of BD_GPU_LEN vsyncs from each, gpu_<frame>.dump
for n in string.gmatch(os.getenv('BD_GPU') or '', '%d+') do gpuat[tonumber(n)] = true end
local gpu_len = tonumber(os.getenv('BD_GPU_LEN')) or 3
local gpu_stop = -1
local fx_kind, fx_delay = (os.getenv('BD_FX') or ''):match('^(%d+):?(%d*)$')
fx_kind, fx_delay = tonumber(fx_kind), tonumber(fx_delay) or 30
local fx_prev = { 0, 0 }
local on_addr, on_val, on_delay = (os.getenv('BD_ON') or ''):match('^0x(%x+)=(%d+):?(%d*)$')
on_addr, on_val, on_delay = on_addr and tonumber(on_addr, 16), tonumber(on_val), tonumber(on_delay) or 0
local on_prev = -1
local flog = (fx_kind or on_addr) and io.open(out .. '/fx.txt', 'w') or nil
local ramsat = {}   -- BD_RAMS="frame,frame,...": the whole RAM to ram_<frame>.bin at those battle frames
for n in string.gmatch(os.getenv('BD_RAMS') or '', '%d+') do ramsat[tonumber(n)] = true end
local vramat = {}   -- BD_VRAM="frame,frame,...": the 1024 x 512 16-bit VRAM to vram_<frame>.bin at those battle frames
for n in string.gmatch(os.getenv('BD_VRAM') or '', '%d+') do vramat[tonumber(n)] = true end
local pokes = {}
for a, op, v, sz in string.gmatch(os.getenv('BD_POKE') or '', '0x(%x+)([=|])(%w+):(%d)') do
	pokes[#pokes + 1] = { addr = tonumber(a, 16), op = op, val = tonumber(v), size = tonumber(sz) }
end
local poke_from = tonumber(os.getenv('BD_POKE_FROM')) or 0
local scores = {}
for f, v in string.gmatch(os.getenv('BD_SCORE') or '', '(%d+):(%d+)') do scores[#scores + 1] = { tonumber(f), tonumber(v) } end
local regions = {}
for spec in string.gmatch(os.getenv('BD_REGIONS') or '0x80069180:0x280', '[^,]+') do
	local body, stride, count = spec:match('^(.-)@(%x+)%*(%d+)$')
	if not body then body, stride, count = spec, '0', '1' end
	local r
	local base, off, len = body:match('^(%a+%d?)%+(%x+):(%x+)$')
	if base then
		r = { base = base, off = tonumber(off, 16), len = tonumber(len, 16) }
	else
		local a, l = body:match('^0x(%x+):0x(%x+)$')
		r = { base = 'abs', off = tonumber(a, 16), len = tonumber(l, 16) }
	end
	r.stride, r.count = tonumber(stride, 16), tonumber(count)
	regions[#regions + 1] = r
end
os.execute('mkdir -p ' .. out)
local mem = PCSX.getMemPtr()
local pad = PCSX.SIO0.slots[1].pads[1]
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function u32(a) return u8(a) + u8(a + 1) * 256 + u8(a + 2) * 65536 + u8(a + 3) * 16777216 end
local function w8(a, v) mem[bit.band(a, 0x1fffff)] = v end
local txt = io.open(out .. '/dump.txt', 'w')
for _, r in ipairs(regions) do txt:write(string.format('%s+%x:%x@%x*%d\n', r.base, r.off, r.len, r.stride, r.count)) end
txt:close()
local f = ffi.C.fopen(out .. '/dump.bin', 'wb')
local head = ffi.new('uint32_t[4]')
local zero = ffi.new('uint8_t[?]', 0x10000)
local START = 3
local pick_slot = tonumber(os.getenv('BD_SLOT')) or 0
local unlock = os.getenv('BD_UNLOCK') == '1'
local lang = tonumber(os.getenv('BD_LANG') or '')
local play = os.getenv('BD_PLAY') == '1'
local attack = os.getenv('BD_PLAY_ATTACK') ~= '0'
local miss = tonumber(os.getenv('BD_PLAY_MISS')) or 0
local messy = tonumber(os.getenv('BD_PLAY_MESSY') or '')
local messy_state = messy or 0
-- the messy player's own generator (not the game's rand)
local function mrand(n)
	messy_state = (messy_state * 1103515245 + 12345) % 2147483648
	return math.floor(messy_state / 65536) % n
end
local plog = play and io.open(os.getenv('BD_PLAY_LOG') or (out .. '/play.txt'), 'w') or nil
local BTN = { [0x10] = 4, [0x20] = 5, [0x40] = 6, [0x80] = 7, [1] = 12, [2] = 13, [4] = 14, [8] = 15 }   -- step nibble -> pad bit
local function s16(a) local v = u8(a) + u8(a + 1) * 256 return v >= 0x8000 and v - 0x10000 or v end
local function s32(a) local v = u32(a) return v >= 0x80000000 and v - 0x100000000 or v end

-- the matcher list `base` (u32[10] slot pointers, each to { u32 steps, s32 code } until a null): { code = { steps } }
local function read_list(base)
	local moves = {}
	for slot = 0, 9 do
		local q = u32(base + 4 * slot)
		if q ~= 0xffffffff and q ~= 0 then
			while u32(q) ~= 0 do
				local sp, code = u32(q), s32(q + 4)
				local steps = {}
				for i = 1, 40 do local b = u8(sp + i) if b == 0xff then break end steps[#steps + 1] = b end
				if not moves[code] then moves[code] = steps end
				q = q + 8
			end
		end
	end
	return moves
end

local P = { queue = {}, pulses = {}, prev_gate = 0, next_pulse = nil, turn_list = nil, decided = nil }
-- the pad actions to come: { frame, bit, press }
local function schedule(at, steps)
	local t = at - 2 * (#steps - 1)
	for i, b in ipairs(steps) do
		local bitn = BTN[b]
		if bitn then
			P.queue[#P.queue + 1] = { t, bitn, true }
			P.queue[#P.queue + 1] = { t + 1, bitn, false }
		end
		t = t + 2
	end
end

-- move_row_index and move_level_info's level byte (decomp/c_80022958_moves.c): the codes stand in rows by level (1 | 2 3 | 4 5 6 | ...)
local function row_index(move)
	if move < 1 or move > 0x1c then return -10 end
	if move >= 0x16 then return move + 7 end
	local row, tri = 1, 1
	while row < 0x16 do
		if move <= tri then return row + move end
		row = row + 1
		tri = tri + row
	end
	return row + move
end
local function level_need(move)
	if move < 1 or move > 0x24 then return 99 end
	if move > 0x1c then return (0x723 - move) % 256 end
	local row, tri = 1, 1
	while move > tri do row = row + 1 tri = tri + row end
	return tri - move
end

local function play_frame(mf)
	local gate = u32(0x8006875c)
	-- the pulse lasts a game frame (two vsyncs): its rising edges, four beats apart, give the next one
	local rise = bit.band(gate, 2) ~= 0 and bit.band(P.prev_gate, 2) == 0
	P.prev_gate = gate
	if rise then
		P.pulses[#P.pulses + 1] = mf
		local n = #P.pulses
		if n >= 2 then
			local period = P.pulses[n] - P.pulses[n - 1]
			if period > 40 and period < 200 then P.period = period end
		end
		if P.period then P.next_pulse = mf + P.period end
	end
	if not P.turn_list then
		P.turn_list = read_list(u32(0x80056d2c + 4 * u32(0x80068770)))
		P.free_list = read_list(u32(0x80056cf4 + 4 * u32(0x80068770)))
	end
	-- one input per pulse: decided 2 * 20 frames ahead, aimed at age 5
	if P.next_pulse and P.decided ~= P.next_pulse and mf >= P.next_pulse - 40 then
		P.decided = P.next_pulse
		local turn = bit.band(bit.rshift(gate, 2), 3)
		local flags, last, stock = u8(0x800687b6) + u8(0x800687b7) * 256, s16(0x800687b8), s16(0x800687be)
		local steps, what
		if turn == 0 then
			if stock > 0 and attack then steps, what = { 1 }, 'attack'
			else
				-- the free rule (score_move_result 0x80022204): after the last move, the code at its row index (the level-gated
				-- one, a level higher) or the one after it builds the combo; with no last move, code 1
				local last_code, level = s16(0x800687b0), s16(0x800687c0)
				local prev = row_index(last_code)
				local c = 1
				if prev > 0 and P.free_list[prev] and level_need(prev) <= level then c = prev
				elseif prev > 0 and P.free_list[prev + 1] and level_need(prev + 1) <= level then c = prev + 1 end
				steps, what = P.free_list[c], 'free move ' .. c .. ' (after ' .. last_code .. ', level ' .. level .. ')'
			end
		elseif turn == 1 then
			local want = nil
			if bit.band(flags, 0x20) ~= 0 and P.turn_list[last + 1] then want = last + 1
			else for c = 0, 200, 10 do if P.turn_list[c] then want = c break end end end
			if want then steps, what = P.turn_list[want], 'move ' .. want end
		end
		P.planned = (P.planned or 0) + 1
		if miss > 0 and P.planned % miss == 0 then steps, what = nil, 'missed (' .. (what or 'none') .. ')' end
		local at = P.next_pulse - 5
		if messy and turn ~= 2 then
			local list, codes = turn == 0 and P.free_list or P.turn_list, {}
			for c in pairs(list) do codes[#codes + 1] = c end
			table.sort(codes)
			local dpad, face = { 0x10, 0x20, 0x40, 0x80 }, { 1, 2, 4, 8 }
			local r = mrand(10)
			if r == 4 then steps, what = nil, 'messy: nothing'
			elseif r == 5 and #codes > 0 then
				local c = codes[mrand(#codes) + 1]
				steps, what = list[c], 'messy: list code ' .. c
			elseif r == 6 then
				steps = {}
				for _ = 1, mrand(4) do steps[#steps + 1] = dpad[mrand(4) + 1] end
				steps[#steps + 1] = face[mrand(4) + 1]
				what = 'messy: garbage of ' .. #steps
			elseif r == 7 then steps, what = { face[mrand(4) + 1] }, 'messy: a face button'
			elseif r == 8 then at = at - 14 + mrand(20) what = 'messy: timing ' .. (at - P.next_pulse) .. ', ' .. (what or 'none')
			elseif r == 9 and steps then
				local twice = {}
				for _, b in ipairs(steps) do twice[#twice + 1] = b end
				twice[#twice + 1] = steps[#steps]
				steps, what = twice, 'messy: face twice, ' .. (what or 'none')
			end
		end
		if steps then schedule(at, steps) end
		if plog then plog:write(string.format('%d: pulse at %d turn %d flags %04x last %d stock %d -> %s\n', mf, P.next_pulse, turn, flags, last,
			stock, what or 'none')) plog:flush() end
	end
	for i = #P.queue, 1, -1 do
		local q = P.queue[i]
		if q[1] <= mf then
			if q[3] then pad.setOverride(q[2]) else pad.clearOverride(q[2]) end
			table.remove(P.queue, i)
		end
	end
	if plog and rise then plog:write(string.format('%d: pulse; gate %02x flags %04x code %d stock %d clips %d %d; p2 flags %04x\n', mf,
		bit.band(gate, 0xff), u8(0x800687b6) + u8(0x800687b7) * 256, s16(0x800687b8), s16(0x800687be), u32(u32(0x800693e8) + 0x43f0),
		u32(u32(0x800693f0) + 0x43f0), u8(0x800687ca) + u8(0x800687cb) * 256)) plog:flush() end
end

local watches = {}
for b, o, l in string.gmatch(os.getenv('BD_WATCH') or '', '(%a+%d?)%+(%x+):(%x+)') do watches[#watches + 1] = { base = b, off = tonumber(o, 16), len = tonumber(l, 16) } end
local watch_from = tonumber(os.getenv('BD_WATCH_FROM')) or from
local watch_to = tonumber(os.getenv('BD_WATCH_TO')) or to
local wlog = #watches > 0 and io.open(out .. '/watch.txt', 'w') or nil

local frames, lastMode, modeFrames, picked = 0, -1, 0, false
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = u32(0x800674ec) % 65536
	if mode ~= lastMode then lastMode, modeFrames = mode, 0 else modeFrames = modeFrames + 1 end
	if lang then w8(0x80061498, lang) end
	if mode == 10 or mode == 12 then for a = 0x80054ce8, 0x80054ce8 + 47 do w8(a, stage) end end
	if unlock and (mode == 10 or mode == 12) then for a = 0x80051c14, 0x80051c17 do w8(a, 1) end end   -- slots 10..13
	if mode ~= 12 and mode ~= 14 then
		if not picked then
			if frames % 240 == 1 then pad.setOverride(START) end
			if frames % 240 == 6 then pad.clearOverride(START) end
		end
	elseif mode == 12 then
		for i = 1, pick_slot do   -- BD_SLOT: Down presses down the select's list
			if modeFrames == 120 + 20 * i then pad.setOverride(6) end
			if modeFrames == 126 + 20 * i then pad.clearOverride(6) end
		end
		local at = 200 + 20 * pick_slot
		if modeFrames == at then pad.setOverride(START) end
		if modeFrames == at + 6 then pad.clearOverride(START); picked = true end
	elseif mode == 14 then
		if play then play_frame(modeFrames) end
		for _, sc in ipairs(scores) do
			if modeFrames >= sc[1] then for i = 0, 3 do w8(0x80068798 + i, bit.band(bit.rshift(sc[2], 8 * i), 0xff)) end end
		end
		if modeFrames >= poke_from then
			for _, k in ipairs(pokes) do
				local cur = 0
				for b = 0, k.size - 1 do cur = cur + u8(k.addr + b) * 256 ^ b end
				local v = k.op == '=' and k.val or bit.bor(cur, k.val)
				for b = 0, k.size - 1 do w8(k.addr + b, bit.band(bit.rshift(v, 8 * b), 0xff)) end
			end
		end
		if wlog and modeFrames == watch_from then
			for _, w in ipairs(watches) do
				local p = w.base == 'p1' and u32(0x800693e8) or w.base == 'p2' and u32(0x800693f0) or w.base == 'q1' and u32(0x800693ec) or
					w.base == 'q2' and u32(0x800693f4) or w.base == 'stage' and u32(0x80097a2c) or 0
				local a = w.base == 'abs' and w.off or p + w.off
				PCSX.addBreakpoint(a, 'Write', w.len, 'bd_watch', function(addr)
					if modeFrames <= watch_to then
						local r = PCSX.getRegisters()
						wlog:write(string.format('%d pc %08x ra %08x addr %08x\n', modeFrames, r.pc, r.GPR.n.ra, a))
					end
					return true
				end)
			end
		end
		if modeFrames >= from and modeFrames <= to then
			head[0], head[1], head[2], head[3] = modeFrames, u32(0x9010), u8(0x8006876c), u32(0x80077540)
			ffi.C.fwrite(head, 16, 1, f)
			for _, r in ipairs(regions) do
				local b = 0
				if r.base == 'abs' then b = r.off
				else
					local p = r.base == 'stage' and u32(0x80097a2c) or r.base == 'p1' and u32(0x800693e8) or r.base == 'p2' and u32(0x800693f0) or
						r.base == 'q1' and u32(0x800693ec) or r.base == 'q2' and u32(0x800693f4) or
						r.base == 'smat' and u32(0x80097a2c) ~= 0 and u32(u32(0x80097a2c) + 0x14) or
						r.base == 'sscl' and u32(0x80097a2c) ~= 0 and u32(u32(0x80097a2c) + 0x1c) or 0
					if p ~= 0 then b = p + r.off end
				end
				for k = 0, r.count - 1 do
					if b ~= 0 then ffi.C.fwrite(mem + bit.band(b + k * r.stride, 0x1fffff), r.len, 1, f) else ffi.C.fwrite(zero, r.len, 1, f) end
				end
			end
		end
		if ramat and modeFrames == ramat then
			local rf = ffi.C.fopen(out .. '/ram.bin', 'wb')
			ffi.C.fwrite(mem, 0x200000, 1, rf)
			ffi.C.fclose(rf)
		end
		if fx_kind then   -- BD_FX: a dancer's effect starts: the GPU dump, the RAM and the VRAM fx_delay frames into it
			for i, base in ipairs({ 0x800693e8, 0x800693f0 }) do
				local c = u32(base)
				local k = c ~= 0 and u32(c + 0x4730) or 0
				if k == fx_kind and fx_prev[i] ~= k then
					local at = modeFrames + fx_delay
					gpuat[at], ramsat[at], vramat[at] = true, true, true
					if flog then flog:write(string.format('%d: player %d kind %d, dumps at %d\n', modeFrames, i, k, at)) flog:flush() end
				end
				fx_prev[i] = k
			end
		end
		if on_addr then   -- BD_ON: the byte takes the value: the dumps on_delay frames on
			local v = u8(on_addr)
			if v == on_val and on_prev ~= v then
				local at = modeFrames + on_delay
				gpuat[at], ramsat[at], vramat[at] = true, true, true
				if flog then flog:write(string.format('%d: byte %08x = %d, dumps at %d\n', modeFrames, on_addr, v, at)) flog:flush() end
			end
			on_prev = v
		end
		if modeFrames == gpu_stop then PCSX.GPU.stopDump(); gpu_stop = -1 end
		if gpuat[modeFrames] and gpu_stop < 0 then
			PCSX.GPU.startDump(string.format('%s/gpu_%d.dump', out, modeFrames))
			gpu_stop = modeFrames + gpu_len
		end
		if ramsat[modeFrames] then
			local rf = ffi.C.fopen(string.format('%s/ram_%d.bin', out, modeFrames), 'wb')
			ffi.C.fwrite(mem, 0x200000, 1, rf)
			ffi.C.fclose(rf)
		end
		if vramat[modeFrames] then
			local v = PCSX.GPU.getVRAM()
			local vf = ffi.C.fopen(string.format('%s/vram_%d.bin', out, modeFrames), 'wb')
			ffi.C.fwrite(v.data, 1, v.size, vf)
			ffi.C.fclose(vf)
		end
		if modeFrames >= to then ffi.C.fclose(f); if plog then plog:close() end if wlog then wlog:close() end PCSX.quit(0) end
	end
	if frames > 30000 then ffi.C.fclose(f); PCSX.quit(1) end
end)
