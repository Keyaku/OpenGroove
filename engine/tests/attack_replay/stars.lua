-- KERY's stars (scripts/effects/stars.lua) against the overlay (Ghidra of 0x801dc1e8 / 0x801dc9d0 / 0x801dc0b8): 6 stars of
-- 0x34 at 0x801dd128: +0 position, +8 velocity, +0x10 start, +0x18 target (s16 x 3), +0x20 angle, +0x22 orbit timer,
-- +0x24 angle speed, +0x26 distance, +0x28 ease / speed (s16), +0x2c active, +0x2d axis, +0x2e radius divisor, +0x2f sign,
-- +0x30 pick (u8); the spawn timer 0x801dd260, its rate 0x801dd262, the stars shown 0x801dd264, the acceleration 0x801dd268,
-- the arrivals 0x801dd26a (s16), the mode 0x801dd26d, any on 0x801dd26f (u8).
local STAR = 0x801dd128

local function v3(a) return { s16(a), s16(a + 2), s16(a + 4) } end

local function star_at(a)
	return { active = s8(a + 0x2c), pos = v3(a), vel = v3(a + 8), start = v3(a + 0x10), target = v3(a + 0x18), angle = rd16(a + 0x20),
		orbit_t = s16(a + 0x22), angle_speed = s16(a + 0x24), dist = s16(a + 0x26), ease = s16(a + 0x28), axis = rd8(a + 0x2d),
		radius_div = s8(a + 0x2e), sign = rd8(a + 0x2f), pick = rd8(a + 0x30) }
end

local function globals()
	return { timer = s16(0x801dd260), rate = s16(0x801dd262), count = s16(0x801dd264), accel = s16(0x801dd268),
		arrived = s16(0x801dd26a), mode = rd8(0x801dd26d), on = rd8(0x801dd26f) ~= 0 }
end

local function load(self)
	for k = 1, 6 do local s = star_at(STAR + 0x34 * (k - 1)); s.drawn = false; self.star[k] = s end
	for k, v in pairs(globals()) do self[k] = v end
end

local function diff(self)
	local any = false
	for i = 1, 6 do if star_at(STAR + 0x34 * (i - 1)).active > 0 then any = true end end
	for k, v in pairs(globals()) do
		local h = self[k]
		if k == "on" and not any and self.count == 0 then h = v end   -- the round's init sets it before any star
		if k == "timer" then h = h and bust.math.s16(h) end
		if h ~= v then return string.format("%s %s/%s", k, tostring(h), tostring(v)) end
	end
	for i = 1, 6 do
		local want, have = star_at(STAR + 0x34 * (i - 1)), self.star[i]
		if want.active > 0 or have.active > 0 then
			for k, v in pairs(want) do
				local h = have[k]
				if type(v) == "table" then
					for j = 1, 3 do if h[j] ~= v[j] then return string.format("star%d.%s[%d] %s/%s", i, k, j, tostring(h[j]), tostring(v[j])) end end
				elseif h ~= v then return string.format("star%d.%s %s/%s", i, k, tostring(h), tostring(v)) end
			end
		end
	end
	return nil
end
