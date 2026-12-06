-- SYOW's rain (scripts/effects/rain.lua, SYOW's parameters) against the overlay (Ghidra of 0x801db2a4 / 0x801db45c and the
-- capture): 3 slots of 8 drops of 0x28 at A.drops: +0 position, +8 slide x / vy / slide z (s16), +0x10 mode, +0x12
-- divisor, +0x16 bounces, +0x1a angle, +0x1c spin, +0x1e direction, +0x20 brightness (s16), +0x24 on, +0x25 fading,
-- +0x26 palette row (u8); the slots' state (0x18 at A.slots): +0 spawn timer, +2 spawn angle, +4 done, +8 voice timer,
-- +0xa interval, +0x10 the event's timer, +0x14 elapsed (s16), +0xc voice playing, +0xd bounce count, +0xe on (u8); on
-- A.on, the slot A.slot. The script's d[2] is a bounce's scratch (the original keeps only vy): not compared. The voice flag follows the audio (cleared when the bounce voice ends): not compared.
-- PET's copy at its own addresses (.claude/docs/decomp/overlay_dancers.md "PET's attack"): the drops, the slots' state, on, the slot
local A = DANCER == 'PET' and { drops = 0x801dbe74, slots = 0x801dc234, on = 0x801dc27c, slot = 0x801dc27d }
	or { drops = 0x801dd63c, slots = 0x801dd9fc, on = 0x801dda44, slot = 0x801dda45 }

local function drop_at(a)
	return { active = rd8(a + 0x24) ~= 0, mode = s16(a + 0x10), fade = rd8(a + 0x25), row = rd8(a + 0x26),
		pos = { s16(a), s16(a + 2), s16(a + 4) }, d = { s16(a + 8), false, s16(a + 0xc) }, vy = s16(a + 0xa), div = s16(a + 0x12),
		bounces = s16(a + 0x16), angle = s16(a + 0x1a), spin = s16(a + 0x1c), dir = s16(a + 0x1e), bright = s16(a + 0x20) }
end

local function slot_at(i)
	local a = A.slots + 0x18 * i
	return { on = rd8(a + 0xe) ~= 0, done = s16(a + 4) ~= 0, timer = s16(a), rate_angle = s16(a + 2), voice_timer = s16(a + 8),
		interval = s16(a + 0xa), t = s16(a + 0x10), bounce_count = rd8(a + 0xd), elapsed = s16(a + 0x14) }
end

local function load(self)
	for i = 1, 3 do
		local r = self.rain[i]
		for k, v in pairs(slot_at(i - 1)) do r[k] = v end
		r.voice = rd8(A.slots + 0x18 * (i - 1) + 0xc) ~= 0
		for k = 1, 8 do
			local d = drop_at(A.drops + 0x140 * (i - 1) + 0x28 * (k - 1))
			d.d[2] = d.vy
			r.drop[k] = d
		end
	end
	self.on, self.slot = rd8(A.on) ~= 0, rd8(A.slot)
end

local function cmp(what, want, have)
	for k, v in pairs(want) do
		local h = have[k]
		if type(v) == "table" then
			for j = 1, 3 do if v[j] ~= false and h[j] ~= v[j] then return string.format("%s.%s[%d] %s/%s", what, k, j, tostring(h[j]), tostring(v[j])) end end
		elseif h ~= v then return string.format("%s.%s %s/%s", what, k, tostring(h), tostring(v)) end
	end
	return nil
end

local function diff(self)
	if self.on ~= (rd8(A.on) ~= 0) then return "on " .. tostring(self.on) end
	if self.slot ~= rd8(A.slot) then return "slot " .. self.slot end
	for i = 1, 3 do
		local want = slot_at(i - 1)
		if want.on or self.rain[i].on then
			local e = cmp("slot" .. i, want, self.rain[i])
			if e then return e end
			for k = 1, 8 do
				local dw = drop_at(A.drops + 0x140 * (i - 1) + 0x28 * (k - 1))
				if dw.active or self.rain[i].drop[k].active then
					e = cmp(string.format("slot%d.drop%d", i, k), dw, self.rain[i].drop[k])
					if e then return e end
				end
			end
		end
	end
	return nil
end
