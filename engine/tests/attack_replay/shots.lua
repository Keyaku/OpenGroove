-- ROBO's shots (scripts/effects/shots.lua) against the overlay (Ghidra of 0x801daa1c / 0x801db150; .claude/docs/decomp/
-- overlay_dancers.md "ROBO's attack"): 8 shots of 0x4c at 0x801dcbbc: +0 position, +0x10 velocity (s32 x 3), +0x20
-- brightness, +0x24 age, +0x28 eulers (s16 x 3), +0x30 scale; the cages (0xe0 at 0x801dce1c): +4 top, +0x10 brightness,
-- +0x14 timer, +0x18 angle; their sparks (0x20 at 0x801dcfdc): +0x14 scale, +0x18 sub, +0x1a frame (s16), +0x1c count;
-- on 0x801dd01c, the cues 0x801dd020..22, the phase 0x801dd023 (u8), the first shot 0x801dd024, the count 0x801dd028,
-- the flight time 0x801dd02c, the volume 0x801dd03a (s16), the state 0x801dd03c, the events 0x801dd040, the second
-- record 0x801dd042.
local function v3(a) return { s32(a), s32(a + 4), s32(a + 8) } end

local function shot_at(a)
	return { pos = v3(a), vel = v3(a + 0x10), bright = s32(a + 0x20), age = s32(a + 0x24),
		rot = { s16(a + 0x28), s16(a + 0x2a), s16(a + 0x2c) }, scale = s32(a + 0x30) }
end

local function rec_at(k)
	local a, sp = 0x801dce1c + 0xe0 * k, 0x801dcfdc + 0x20 * k
	return { top = s32(a + 4), bright = s32(a + 0x10), timer = s32(a + 0x14), angle = s32(a + 0x18), spark_sub = s16(sp + 0x18),
		spark_frame = s16(sp + 0x1a), spark_count = s32(sp + 0x1c) }
end

local function globals()
	return { on = rd8(0x801dd01c) ~= 0, phase = rd8(0x801dd023), first = s32(0x801dd024), count = s32(0x801dd028),
		t = s32(0x801dd02c), volume = s16(0x801dd03a), state = s32(0x801dd03c), events = s32(0x801dd040) }
end

local function load(self)
	for k, v in pairs(globals()) do self[k] = v end
	self.cued = { rd8(0x801dd020) ~= 0, rd8(0x801dd021) ~= 0, rd8(0x801dd022) ~= 0 }
	for k = 1, 8 do self.shot[k] = shot_at(0x801dcbbc + 0x4c * (k - 1)) end
	self.recs = rd8(0x801dd042) + 1
	for k = 1, 2 do
		local r = rec_at(k - 1)
		local o = self.rec[k]
		for f, v in pairs(r) do o[f] = v end
	end
	self.spark_scale = s32(0x801dcfdc + 0x14)
	self.vec = { s32(0x801dc9ac), s32(0x801dc9b0), s32(0x801dc9b4) }   -- the shot's offset through the head node (a VECTOR)
end

local function cmp(what, want, have)
	for k, v in pairs(want) do
		local h = have[k]
		if type(v) == "table" then
			for j = 1, 3 do if h[j] ~= v[j] then return string.format("%s.%s[%d] %s/%s", what, k, j, tostring(h[j]), tostring(v[j])) end end
		elseif h ~= v then return string.format("%s.%s %s/%s", what, k, tostring(h), tostring(v)) end
	end
	return nil
end

local function diff(self)
	local g = globals()
	if not g.on and not self.on then return nil end
	local e = cmp("", g, self)
	if e then return e end
	for k = 1, 8 do e = cmp("shot" .. k, shot_at(0x801dcbbc + 0x4c * (k - 1)), self.shot[k]); if e then return e end end
	for k = 1, self.recs do e = cmp("rec" .. k, rec_at(k - 1), self.rec[k]); if e then return e end end
	return nil
end
