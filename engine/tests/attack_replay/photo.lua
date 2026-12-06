-- HIRO's flash and photo (scripts/effects/photo.lua) against the overlay (Ghidra of 0x801da834 / 0x801da91c): 3 records of
-- 0x90 at 0x801dc570: +0 on, +2 phase (s16), +4 counter, +8 start, +0x18 position (s32 x 3, 20.12), +0x2c the fall speed,
-- +0x48 the hand's rotation, +0x68 the view copy, +0x88 angle, +0x8a angle 2, +0x8c scale (s16); the trigger 0x801dc720.
-- Phases 1 and 2 move in view space (the camera's VIEW, 0x80061410, is not in the capture): their positions are not
-- compared.
local function flash_at(a)
	if s16(a) == 0 then return { on = false } end
	return { on = true, phase = s16(a + 2), count = s32(a + 4), start = { s32(a + 8), s32(a + 0xc), s32(a + 0x10) },
		pos = { s32(a + 0x18), s32(a + 0x1c), s32(a + 0x20) }, vy = s32(a + 0x2c), angle = s16(a + 0x88), angle2 = s16(a + 0x8a),
		scale = s16(a + 0x8c) }
end

local function load(self)
	for i = 1, 3 do
		local f = flash_at(0x801dc570 + 0x90 * (i - 1))
		local o = self.flash[i]
		for k, v in pairs(f) do o[k] = v end
		o.view_space = f.on and f.phase >= 1 and f.phase <= 2
		for r = 1, 9 do o.rot[r] = s16(0x801dc570 + 0x90 * (i - 1) + 0x48 + 2 * (r - 1)) end
	end
	self.go = rd8(0x801dc720) ~= 0
end

local function diff(self)
	if self.go ~= (rd8(0x801dc720) ~= 0) then return "go " .. tostring(self.go) end
	for i = 1, 3 do
		local want, have = flash_at(0x801dc570 + 0x90 * (i - 1)), self.flash[i]
		if want.on ~= have.on then return string.format("flash%d.on %s", i, tostring(have.on)) end
		if want.on then
			local skip = want.phase >= 1 and want.phase <= 2
			for k, v in pairs(want) do
				if not (skip and (k == "pos" or k == "start")) and k ~= "start" then
					local h = have[k]
					if type(v) == "table" then
						for j = 1, 3 do if h[j] ~= v[j] then return string.format("flash%d.%s[%d] %s/%s", i, k, j, tostring(h[j]), tostring(v[j])) end end
					elseif h ~= v then return string.format("flash%d.%s %s/%s", i, k, tostring(h), tostring(v)) end
				end
			end
		end
	end
	return nil
end

-- the right hand's node (0x801dc561: node 17's first child)
local function hand_node() return rd8(0x801dc561) end
