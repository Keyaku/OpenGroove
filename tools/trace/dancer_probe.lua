-- dancer_probe.lua: pick a dancer at the select screen (DANCER_SLOT Down presses, the select's list order) and, once the battle runs,
-- write the player-1 CharStruct's per-dancer tables: dancer id, node map (+0x36b4, 30 bytes), shadow body-node list (+0x36d2, 16 bytes),
-- head nodes (+0x36f2/3), aim/floor. DANCER_UNLOCK=1 sets the four unlock bytes (slots 10..13); the shadow list is read as 24 bytes. Driven by mode_index (0x800674ec): 10 menu, 12 select, 14 battle.
--   env: DANCER_SLOT (0..9), DANCER_OUT (/tmp/dancer_probe), DANCER_WAIT (frames in the battle before dumping, 400)
local slot = tonumber(os.getenv('DANCER_SLOT')) or 0
local out = os.getenv('DANCER_OUT') or '/tmp/dancer_probe'
local wait = tonumber(os.getenv('DANCER_WAIT')) or 400
os.execute('mkdir -p ' .. out)
local mem = PCSX.getMemPtr()
local pad = PCSX.SIO0.slots[1].pads[1]
local function u8(a) return mem[bit.band(a, 0x1fffff)] end
local function u32(a) return u8(a) + u8(a + 1) * 256 + u8(a + 2) * 65536 + u8(a + 3) * 16777216 end
local DOWN, START = 6, 3
local frames, inMode, plan = 0, { }, nil
local lastMode, modeFrames = -1, 0
local function press(b, at) plan[#plan + 1] = { b, at } end
PCSX.Events.createEventListener('GPU::Vsync', function()
	frames = frames + 1
	local mode = u32(0x800674ec) % 65536
	if mode ~= lastMode then lastMode, modeFrames = mode, 0 else modeFrames = modeFrames + 1 end
	-- unlock the secret dancers (record bytes 0x80051c14..17) so slots 10..13 can be chosen
	if os.getenv('DANCER_UNLOCK') and (mode == 10 or mode == 12) then for a = 0x80051c14, 0x80051c17 do mem[bit.band(a, 0x1fffff)] = 1 end end
	-- the intro, title and menu: Start taps until the select shows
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
		local ch = u32(0x800693e8)
		local f = io.open(out .. '/slot' .. slot .. '.txt', 'w')
		f:write(string.format('slot %d moveset %d %d ch %08x\n', slot, u32(0x80068770), u32(0x80068774), ch))
		local function row(off, n) local t = {}; for i = 0, n - 1 do t[#t + 1] = u8(ch + off + i) end; return table.concat(t, ' ') end
		f:write('nodemap ' .. row(0x36b4, 30) .. '\n')
		f:write('shadow ' .. row(0x36d2, 24) .. '\n')
		f:write('tail ' .. row(0x36e2, 16) .. '\n')
		f:write('heads ' .. row(0x36f2, 2) .. '\n')
		f:close()
		PCSX.quit(0)
	end
	if frames > 12000 then PCSX.quit(1) end
end)
