-- HAM's prop (scripts/effects/hand_prop.lua, HAM's parameters) against the overlay (.claude/docs/decomp/overlay_dancers.md "HAM's
-- attack"): position (0x801dbf50 + D), base (0x801dbf60 + D), scale (0x801dbf70 + D) (s32 x 3 each), yaw (0x801dbf80 + D), lift (0x801dbf84 + D), spin
-- (0x801dbf88 + D), rate (0x801dbf8c + D) (s32), mode (0x801dbf90 + D), on (0x801dbf91 + D), flip (0x801dbf92 + D) (u8), state (0x801dbf94 + D), wobbles
-- (0x801dbf98 + D) (s32), hits (0x801dbf9c + D) (u8). The other dancer's deformation (its CharStruct) is not in the capture.
-- SHOP's globals are HAM's moved down by 0x1d4 (.claude/docs/decomp/overlay_dancers.md "SHOP's attack")
local D = DANCER == 'SHOP' and -0x1d4 or 0

local function v3(a) return { s32(a), s32(a + 4), s32(a + 8) } end

local function state()
	return { on = rd8((0x801dbf91 + D)) ~= 0, mode = rd8((0x801dbf90 + D)), state = s32((0x801dbf94 + D)), pos = v3((0x801dbf50 + D)), base = v3((0x801dbf60 + D)),
		scale = v3((0x801dbf70 + D)), yaw = s32((0x801dbf80 + D)), lift = s32((0x801dbf84 + D)), spin = s32((0x801dbf88 + D)), rate = s32((0x801dbf8c + D)),
		flip = rd8((0x801dbf92 + D)) ~= 0, wobbles = s32((0x801dbf98 + D)), hits = rd8((0x801dbf9c + D)) }
end

local function load(self)
	for k, v in pairs(state()) do self[k] = v end
	self.vec = { s16((0x801dbf38 + D)), s16((0x801dbf3a + D)), s16((0x801dbf3c + D)) }   -- the hand vector the modes use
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

-- the node in the hand slot ((0x801dbf9e + D): 0x12 by default, the hand commands 4 / 5 / 6: 0x12 / 0x14 / 0x16)
local function hand_node() return rd8((0x801dbf9e + D)) end
