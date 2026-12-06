-- KITY's thrown prop (scripts/effects/prop_throw.lua) against the overlay (Ghidra of 0x801dbd28 / 0x801dc008): the position 0x801dc96c,
-- the centre 0x801dc97c, the return start 0x801dc9ac, the target 0x801dc9bc (s32 x 3), the eulers 0x801dc98c (s16 x 3), the
-- phase 0x801dc996, the start angle 0x801dc998, the y phase 0x801dc99a, the radius 0x801dc99e, the height 0x801dc9a0, the
-- rate 0x801dc9a2 (s16), on 0x801dc9cc. The position is computed from these each frame and not compared.
local function v3(a) return { s32(a), s32(a + 4), s32(a + 8) } end

local function state()
	return { on = rd8(0x801dc9cc) ~= 0, pos = v3(0x801dc96c), centre = v3(0x801dc97c), start = v3(0x801dc9ac), target = v3(0x801dc9bc),
		rot = { s16(0x801dc98c), s16(0x801dc98e), s16(0x801dc990) }, phase = s16(0x801dc996), angle0 = s16(0x801dc998),
		yphase = s16(0x801dc99a), radius = s16(0x801dc99e), ry = s16(0x801dc9a0), rate = s16(0x801dc9a2) }
end

local function load(self)
	for k, v in pairs(state()) do self[k] = v end
end

local function diff(self)
	local want = state()
	if not want.on and not self.on then return nil end
	for k, v in pairs(want) do
		local h = self[k]
		if type(v) == "table" then
			for j = 1, 3 do if h[j] ~= v[j] then return string.format("%s[%d] %s/%s", k, j, tostring(h[j]), tostring(v[j])) end end
		elseif h ~= v then return string.format("%s %s/%s", k, tostring(h), tostring(v)) end
	end
	return nil
end
