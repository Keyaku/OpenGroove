-- KAPO's shimmer (scripts/effects/shimmer.lua) against the overlay (.claude/docs/decomp/overlay_dancers.md "KAPO's attack"): 3
-- records of 0x1c at 0x801db254: +0 on, +1 state, +2 cued (u8), +4 timer, +8 age, +0xc phase, +0x10 amplitude (s32),
-- +0x14 the other's position (s16 x 3).
local function wave_at(a)
	if rd8(a) == 0 then return { on = false } end
	return { on = true, state = rd8(a + 1), cued = rd8(a + 2) ~= 0, t = s32(a + 4), age = s32(a + 8), phase = s32(a + 0xc),
		amp = s32(a + 0x10), pos = { s16(a + 0x14), s16(a + 0x16), s16(a + 0x18) } }
end

local function load(self)
	for i = 1, 3 do local w = wave_at(0x801db254 + 0x1c * (i - 1)); w.drew = false; self.waves[i] = w end
end

local function diff(self)
	for i = 1, 3 do
		local want, have = wave_at(0x801db254 + 0x1c * (i - 1)), self.waves[i]
		if want.on ~= have.on then return string.format("wave%d.on %s", i, tostring(have.on)) end
		if want.on then
			for k, v in pairs(want) do
				local h = have[k]
				if type(v) == "table" then
					for j = 1, 3 do if h[j] ~= v[j] then return string.format("wave%d.%s[%d] %s/%s", i, k, j, tostring(h[j]), tostring(v[j])) end end
				elseif h ~= v then return string.format("wave%d.%s %s/%s", i, k, tostring(h), tostring(v)) end
			end
		end
	end
	return nil
end
