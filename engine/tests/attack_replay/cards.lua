-- PINK's cards (scripts/effects/cards.lua) against the overlay (Ghidra of 0x801daf18, 0x801db620, 0x801dba70, 0x801dbc9c,
-- 0x801dbd38): two slots of 0xe4 at 0x801dc64c, three cards of 0x4c each: +0 position (s32 x 3), +0x14 y velocity,
-- +0x20 eulers (s16 x 3), +0x28 scale, +0x2c brightness, +0x30 ABR argument, +0x3e palette row, +0x40 timer (s16),
-- +0x42 active, +0x48 face, +0x49 mode (u8); the slot's timer 0x801dc824 (s32 x 2), its face pool 0x801dc81c (u8 x 4 x 2),
-- the slot 0x801dc819, on 0x801dc818.
local SLOT = 0x801dc64c

local function card_at(a)
	return { active = rd8(a + 0x42) ~= 0, mode = rd8(a + 0x49), kind = rd8(a + 0x48), pos = { s32(a), s32(a + 4), s32(a + 8) },
		vy = s32(a + 0x14), scale = s32(a + 0x28), rot = { s16(a + 0x20), s16(a + 0x22), s16(a + 0x24) }, bright = s16(a + 0x2c),
		abr = s16(a + 0x30), row = s16(a + 0x3e), timer = s16(a + 0x40) }
end

local function load(self)
	for h = 1, 2 do
		local hd = self.hands[h]
		for c = 1, 3 do hd.card[c] = card_at(SLOT + 0xe4 * (h - 1) + 0x4c * (c - 1)) end
		hd.t = s32(0x801dc824 + 4 * (h - 1))
		hd.pool = {}
		for k = 1, 4 do hd.pool[k] = rd8(0x801dc81c + 4 * (h - 1) + k - 1) end
	end
	self.slot, self.on = rd8(0x801dc819), rd8(0x801dc818) ~= 0
end

local function diff(self)
	if self.slot ~= rd8(0x801dc819) then return "slot " .. self.slot end
	if self.on ~= (rd8(0x801dc818) ~= 0) then return "on " .. tostring(self.on) end
	for h = 1, 2 do
		local hd = self.hands[h]
		local any = false
		for c = 1, 3 do if hd.card[c].active or card_at(SLOT + 0xe4 * (h - 1) + 0x4c * (c - 1)).active then any = true end end
		if not any then goto next end   -- a round's start zeroes the whole block, the pool included
		if hd.t ~= s32(0x801dc824 + 4 * (h - 1)) then return string.format("hand%d.t %d/%d", h, hd.t, s32(0x801dc824 + 4 * (h - 1))) end
		for k = 1, 4 do
			if hd.pool[k] ~= rd8(0x801dc81c + 4 * (h - 1) + k - 1) then return string.format("hand%d.pool[%d]", h, k) end
		end
		for c = 1, 3 do
			local want, have = card_at(SLOT + 0xe4 * (h - 1) + 0x4c * (c - 1)), hd.card[c]
			if want.active or have.active then
				for k, v in pairs(want) do
					local x = have[k]
					if type(v) == "table" then
						for j = 1, 3 do if x[j] ~= v[j] then return string.format("hand%d.card%d.%s[%d] %s/%s", h, c, k, j, tostring(x[j]), tostring(v[j])) end end
					elseif x ~= v then return string.format("hand%d.card%d.%s %s/%s", h, c, k, tostring(x), tostring(v)) end
				end
			end
		end
		::next::
	end
	return nil
end

-- the right hand's node (0x801dc641: node 17's first child, 18 / 20 / 22 by the hand commands 4 / 5 / 6)
local function hand_node() return rd8(0x801dc641) end
