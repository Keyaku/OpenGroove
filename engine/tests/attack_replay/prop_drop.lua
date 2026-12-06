-- GAS's falling prop (scripts/effects/prop_drop.lua) against the overlay (.claude/docs/decomp/overlay_dancers.md "GAS's attack"),
-- record 1 only: the fall (0x801dd1bc: +4 y, +0x14 vy, +0x28 timer), the ring (0x801dd39c: +4 height, +0x14 rise, +0x20
-- brightness, +0x28 timer), the outer radius 0x801ddfe4, the v extent 0x801ddfec, landed 0x801ddf9e, on 0x801ddf9c (u8),
-- elapsed 0x801ddff4, the delay 0x801ddff8, the state 0x801de000 (s32). The bubbles are not compared.
local function state()
	return { on = rd8(0x801ddf9c) ~= 0, elapsed = s32(0x801ddff4), delay = s32(0x801ddff8) }   -- the state 0x801de000 lies past the captured window
end

local function rec()
	return { landed = rd8(0x801ddf9e) ~= 0, y = s32(0x801dd1bc + 4), vy = s32(0x801dd1bc + 0x14), timer = s32(0x801dd1bc + 0x28),
		ring_h = s32(0x801dd39c + 4), ring_vel = s32(0x801dd39c + 0x14), ring_bright = s32(0x801dd39c + 0x20),
		ring_timer = s32(0x801dd39c + 0x28), ring_r2 = s32(0x801ddfe4), ring_vext = s32(0x801ddfec) }
end

local function load(self)
	for k, v in pairs(state()) do self[k] = v end
	for k, v in pairs(rec()) do self.rec[1][k] = v end
	-- the target is player 1, HEAT, in every capture: its char scale 128 and placement y 0 (CharStruct + 0x43cc)
	self.recs, self.rec[1].scale, self.rec[1].base = 1, 128, 0
	-- a record loaded as landed has its bubbles started, as the landing does (they are not captured)
	local r = self.rec[1]
	if r.landed and r.bub_count == 0 then r.bub_first, r.bub_count = 0, 1 end
end

local function diff(self)
	local g = state()
	if not g.on and not self.on then return nil end
	for k, v in pairs(g) do if self[k] ~= v then return string.format("%s %s/%s", k, tostring(self[k]), tostring(v)) end end
	for k, v in pairs(rec()) do
		if self.rec[1][k] ~= v then return string.format("rec1.%s %s/%s", k, tostring(self.rec[1][k]), tostring(v)) end
	end
	return nil
end
