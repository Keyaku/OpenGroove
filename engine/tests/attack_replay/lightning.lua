-- STRI's lightning (scripts/effects/lightning.lua) against the overlay: 20 beams of 0x1c at 0x801dbd24 (+0 state u8, +2 age,
-- +4 timer, +8 burst, +0xa / +0x10 the two ends, +0x16 the target, s16), 40 sparks of 0x20 at 0x801dbf54 (+0 on, +2 frame,
-- +4 position and +0x10 velocity 20.12, +0x1c size), the rings' next indices 0x801dbd1c / 0x801dbd1d. The beams' ends come
-- from the hand nodes, which the capture does not hold: they are not compared.
local BEAM, SPARK = 0x801dbd24, 0x801dbf54

local function beam_at(a)
	if rd8(a) == 0 then return { state = 0 } end
	return { state = rd8(a), age = s16(a + 2), timer = s32(a + 4), burst = s16(a + 8) ~= 0,
		a = { s16(a + 0xa), s16(a + 0xc), s16(a + 0xe) }, b = { s16(a + 0x10), s16(a + 0x12), s16(a + 0x14) },
		target = { s16(a + 0x16), s16(a + 0x18), s16(a + 0x1a) } }
end

local function spark_at(a)
	if s16(a) == 0 then return { on = false } end
	return { on = true, frame = s16(a + 2), pos = { s32(a + 4), s32(a + 8), s32(a + 0xc) },
		vel = { s32(a + 0x10), s32(a + 0x14), s32(a + 0x18) }, size = s32(a + 0x1c) }
end

local function load(self)
	for i = 1, 20 do self.beam[i] = beam_at(BEAM + 0x1c * (i - 1)); self.beam_drawn[i] = { state = 0 } end
	for i = 1, 40 do self.bolt[i] = spark_at(SPARK + 0x20 * (i - 1)); self.bolt_drawn[i] = { on = false } end
	self.beam_next, self.bolt_next = rd8(0x801dbd1c) + 1, rd8(0x801dbd1d) + 1
end

local function cmp(what, want, have, skip)
	local on_w = want.on or (want.state and want.state ~= 0)
	local on_h = have.on or (have.state and have.state ~= 0)
	if not on_w then return on_h and (what .. " on") or nil end
	if not on_h then return what .. " off" end
	for k, v in pairs(want) do
		if not (skip and skip[k]) then
			local h = have[k]
			if type(v) == "table" then
				for j = 1, #v do if h[j] ~= v[j] then return string.format("%s.%s[%d] %s/%s", what, k, j, tostring(h[j]), tostring(v[j])) end end
			elseif h ~= v then return string.format("%s.%s %s/%s", what, k, tostring(h), tostring(v)) end
		end
	end
	return nil
end

local function diff(self)
	for i = 1, 20 do
		local e = cmp("beam" .. i, beam_at(BEAM + 0x1c * (i - 1)), self.beam[i], { a = true, b = true })
		if e then return e end
	end
	for i = 1, 40 do local e = cmp("spark" .. i, spark_at(SPARK + 0x20 * (i - 1)), self.bolt[i]); if e then return e end end
	if self.beam_next ~= rd8(0x801dbd1c) + 1 then return "beam_next " .. self.beam_next end
	if self.bolt_next ~= rd8(0x801dbd1d) + 1 then return "bolt_next " .. self.bolt_next end
	return nil
end
