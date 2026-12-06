-- pair_probe.lua: choose a dancer at the select (DANCER_SLOT Down presses, DANCER_UNLOCK=1 for slots 10..13) and, in the battle, dump
-- the four char-struct slots (0x800693e8 / ec / f0 / f4): pointer, kind (+2), side (+3), flag5 (+5), root position (+0x36f4..0x3700), clip index,
-- so the kind-10 partner's placement and the special dancers' flags can be read. Same driving as dancer_probe.lua.
--   env: DANCER_SLOT, DANCER_OUT (/tmp/pair_probe), DANCER_WAIT (400), DANCER_UNLOCK
local slot = tonumber(os.getenv('DANCER_SLOT')) or 0
local out = os.getenv('DANCER_OUT') or '/tmp/pair_probe'
local wait = tonumber(os.getenv('DANCER_WAIT')) or 400
os.execute('mkdir -p ' .. out)
local mem = PCSX.getMemPtr()
local pad = PCSX.SIO0.slots[1].pads[1]
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function u32(a) return u8(a) + u8(a + 1) * 256 + u8(a + 2) * 65536 + u8(a + 3) * 16777216 end
local function s32(a) local v = u32(a); if v >= 2147483648 then v = v - 4294967296 end; return v end
local DOWN, START = 6, 3
local frames, lastMode, modeFrames = 0, -1, 0
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = u32(0x800674ec) % 65536
	if mode ~= lastMode then lastMode, modeFrames = mode, 0 else modeFrames = modeFrames + 1 end
	if os.getenv('DANCER_UNLOCK') and (mode == 10 or mode == 12) then for a = 0x80051c14, 0x80051c17 do mem[bit.band(a, 0x1fffff)] = 1 end end
	if mode ~= 12 and mode ~= 14 then
		if frames % 240 == 1 then pad.setOverride(START) end
		if frames % 240 == 6 then pad.clearOverride(START) end
	elseif mode == 12 then
		local t = modeFrames
		for i = 1, slot do
			if t == 120 + 20 * i then pad.setOverride(DOWN) end
			if t == 120 + 20 * i + 6 then pad.clearOverride(DOWN) end
		end
		local confirm = 120 + 20 * (slot + 1) + 40
		if t == confirm then pad.setOverride(START) end
		if t == confirm + 6 then pad.clearOverride(START) end
	elseif mode == 14 and modeFrames == wait then
		local f = io.open(out .. '/slot' .. slot .. '.txt', 'w')
		f:write(string.format('slot %d moveset %d %d stage %d\n', slot, u32(0x80068770), u32(0x80068774), u8(0x80097a78)))
		for i, a in ipairs({ 0x800693e8, 0x800693ec, 0x800693f0, 0x800693f4 }) do
			local ch = u32(a)
			if ch >= 0x80000000 and ch < 0x80200000 then
				f:write(string.format('%08x ch %08x kind %d side %d flag5 %d root %d %d %d extra %d clip %d\n', a, ch, u8(ch + 2), u8(ch + 3), u8(ch + 5),
					s32(ch + 0x36f4), s32(ch + 0x36f8), s32(ch + 0x36fc), s32(ch + 0x3700), s32(ch + 0x43f0)))
			else
				f:write(string.format('%08x ch %08x (none)\n', a, ch))
			end
		end
		f:close()
		PCSX.quit(0)
	end
	if frames > 12000 then PCSX.quit(1) end
end)
