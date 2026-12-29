-- HEAT's fireball (scripts/effects/fireball.lua) against the overlay: 3 balls of 0x44 at 0x801dcac0, 3 rings of 0x3c at
-- 0x801dd7f0, 72 flames of 0x2c at 0x801dcb90 (.claude/docs/decomp/overlay_dancers.md). A ball's moving position is +0x38; +0x12
-- keeps where it started.
local BALL, RING, FLAME = 0x801dcac0, 0x801dd7f0, 0x801dcb90

local function ball_at(a)
	if s16(a) == 0 then return { on = false } end
	return { on = true, phase = s16(a + 2), t = s32(a + 4), left = s32(a + 8), frame = s16(a + 0xc), low = s16(a + 0xe) ~= 0,
		flip = s16(a + 0x10) ~= 0, pos = { s16(a + 0x38), s16(a + 0x3a), s16(a + 0x3c) },   -- +0x12 keeps the start
		target = { s16(a + 0x18), s16(a + 0x1a), s16(a + 0x1c) }, bright = s32(a + 0x20), w = s32(a + 0x24), h = s32(a + 0x28),
		w_to = s32(a + 0x2c), h_to = s32(a + 0x30), ease = s32(a + 0x34), intensity = s32(a + 0x40) }
end

local function ring_at(a)
	if s16(a) == 0 then return { on = false } end
	return { on = true, age = s16(a + 2), bright = s32(a + 4), radius = s32(a + 8), v_ext = s32(a + 0xc), height = s32(a + 0x14),
		rise = s32(a + 0x24), x = s16(a + 0x30), z = s16(a + 0x34), intensity = s32(a + 0x38) }
end

local function flame_at(a)
	if rd8(a) == 0 then return { on = false } end
	return { on = true, state = rd8(a + 1), frame = rd8(a + 2), bright = rd8(a + 3), v_ext = rd8(a + 4), mirror = rd8(a + 5) ~= 0,
		size = s32(a + 8), pos = { s32(a + 0xc), s32(a + 0x10), s32(a + 0x14) }, vel = { s32(a + 0x1c), s32(a + 0x20), s32(a + 0x24) } }
end

local function all()
	local b, r, f = {}, {}, {}
	for i = 1, 3 do b[i] = ball_at(BALL + 0x44 * (i - 1)); r[i] = ring_at(RING + 0x3c * (i - 1)) end
	for i = 1, 72 do f[i] = flame_at(FLAME + 0x2c * (i - 1)) end
	return b, r, f
end

-- the effect keeps its records and writes them in place: the capture's fields go into them
local function into(rec, cap)
	for k, v in pairs(cap) do
		if type(v) == "table" then
			for j = 1, #v do rec[k][j] = v[j] end
		else
			rec[k] = v
		end
	end
end

local function load(self)
	local b, r, f = all()
	for i = 1, 3 do into(self.ball[i], b[i]); into(self.ring[i], r[i]); self.ball_drawn[i].on = false end
	for i = 1, 72 do into(self.spark[i], f[i]) end
end

local function cmp(what, want, have)
	if not want.on then
		if have.on and not (have.phase == 6) then return what .. " on" end
		return nil
	end
	if not have.on then return what .. " off" end
	for k, v in pairs(want) do
		local h = have[k]
		if type(v) == "table" then
			for j = 1, #v do if h[j] ~= v[j] then return string.format("%s.%s[%d] %s/%s", what, k, j, tostring(h[j]), tostring(v[j])) end end
		elseif h ~= v then return string.format("%s.%s %s/%s", what, k, tostring(h), tostring(v)) end
	end
	return nil
end

local function diff(self)
	local b, r, f = all()
	for i = 1, 3 do
		local e = cmp("ball" .. i, b[i], self.ball[i]) or cmp("ring" .. i, r[i], self.ring[i])
		if e then return e end
	end
	for i = 1, 72 do local e = cmp("flame" .. i, f[i], self.spark[i]); if e then return e end end
	return nil
end
