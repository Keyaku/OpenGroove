-- Drops that fall in a burst from above the back of the set, splash on the floor and fade (STRI's frame function
-- 0x801e2654 -> f_801e1d74; .claude/docs/decomp/overlay_stages.md "STRI's drops"):
--   * from the first score tier, a burst every 300 ticks (the timer 0x801e3744 counts down by dt, not while paused): a side
--     u(0x60) >> 4 shared by the burst, and 48 drops spawned (f_801e1e60) into the first free of 96 records (0x801e2b44,
--     0x20 bytes);
--   * a drop (f_801e1fd4) waits index x 2 frames, falls (its cell 5 -> 11 every 5 frames, size + 5 a tick, brightness down
--     4 a tick and never over its height's share), splashes at the floor in a random direction (cell 12 -> 15 every 3
--     frames, size + 2 a tick, a twelfth of its speed lost a tick) and fades 1 a tick;
--   * drawn with the EXE's billboard (0x80035b50), additive, grey = the brightness, a cell of the shared sheet.
-- params: cells (0x801e2ab4: 16 x { u8 u, pad, u8 v, pad, s16 w, s16 h }), sheet (an archive entry, or "common": the shared
-- effects sheet), row (its palette row). The drops are a retained billboard set the engine draws (.claude/docs/engine/CONTENT.md
-- "Retained objects").
local idiv, s16, u16 = bust.math.idiv, bust.math.s16, bust.math.u16

local M = {}

local DROPS, BURST, PERIOD = 96, 48, 300


local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local function rsin(a) return lround(math.sin((a & 0xfff) * math.pi / 2048.0) * 4096.0) end
local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end

-- f_801e242c / f_801e2474: rand() % 2n - n and rand() % n, 0 when rand() gives 0 (the rand() is drawn either way)
local function srand(self, n) if n == 0 then return 0 end local r = self.rng:next() if r == 0 then return 0 end return r % (2 * n) - n end
local function urand(self, n) if n == 0 then return 0 end local r = self.rng:next() if r == 0 then return 0 end return r % n end

local function u8at(t, i) return t[i + 1] or 0 end
local function s16at(t, i) return s16((t[i + 1] or 0) | ((t[i + 2] or 0) << 8)) end

function M.init(self, ctx)
	self.rng = bust.math.shared_rng() or bust.math.rng(1)
	self.timer = 0
	self.drops = {}
	for i = 0, DROPS - 1 do self.drops[i] = { alive = false } end
	local p = self.params
	local sh = p.sheet
	self.sheet = type(sh) == "table" and bust.vram.texture(sh[1], sh[2]) or sh and bust.vram.texture(sh) or 0
	-- the EXE's billboard (0x80035b50): half sizes w x scale x 32 / 5 and h x scale x 4 over otz (through f32), kept for
	-- 0x60 <= otz < 0x1060 and a centre without the GTE's error flag, at its bin of the otz; additive, grey = the brightness
	if self.sheet ~= 0 and p.cells then self.set = bust.scene.billboards(DROPS, { depth = "ot", otz = "floor" }) end
end

-- f_801e1e60(i, side): the first free record
local function spawn(self, i, side)
	for k = 0, DROPS - 1 do
		local d = self.drops[k]
		if not d.alive then
			d.alive, d.state, d.cell, d.bright, d.delay = true, 0, 5, 0xff, i * 2
			local x = s16(srand(self, 0x14) + 0x9c4)
			local z = s16(srand(self, 0x14) - 0x190)
			d.speed = urand(self, 0x6e) + 0x19
			d.size = u16(urand(self, 0x14) + 0x28)
			local vx = s16(trunc(-d.speed * rsin(0x680) / 4096))
			local vy = s16(trunc(d.speed * rsin(0x280) / 4096))
			if (side & 1) ~= 0 then x, vx = s16(-x), s16(-vx) end
			z = s16(z - trunc(side / 2) * 0x7d0)
			d.pos, d.vel, d.marks = { x, -0x9c4, z }, { vx, vy, 0 }, 0
			return
		end
	end
end

-- f_801e1fd4's step
local function step(self, d, dt, tick)
	if d.state == 0 then
		d.delay = d.delay - dt
		if d.delay <= 0 then d.delay, d.state = 0, 1 end
		return
	end
	d.marks = (d.marks or 0) + 1
	if d.state == 1 then
		d.delay = d.delay + 1
		if d.delay >= 5 then
			d.delay = 0
			if d.cell < 11 then d.cell = math.min(d.cell + 1, 11) end
		end
		for _ = 1, dt do
			d.size = u16(d.size + 5)
			for c = 1, 3 do d.pos[c] = s16(d.pos[c] + d.vel[c]) end
		end
		if d.pos[2] >= 0 then   -- the floor: a splash in a random direction
			d.pos[2] = 0
			local a = urand(self, 0x1000) & 0xfff
			d.vel = { s16(trunc(d.speed * rsin(a + 0x400) * 2 / 4096)), 0, s16(trunc(d.speed * rsin(a) * 2 / 4096)) }
			d.delay, d.state = 0, 2
		end
		if d.bright > 0x20 then d.bright = s16(d.bright - dt * 4) end
		local lim = trunc(-d.pos[2] * 223 / 2500) + 0x20   -- dimmer nearer the floor
		if lim < d.bright then d.bright = lim end
	else
		d.delay = d.delay + 1
		if d.delay >= 3 then
			d.delay = 0
			if d.cell < 15 then d.cell = math.min(d.cell + 1, 15) end
		end
		for _ = 1, dt do
			d.size = u16(d.size + 2)
			d.pos[1] = s16(d.pos[1] + d.vel[1])
			d.pos[3] = s16(d.pos[3] + d.vel[3])
			d.vel[1] = s16(d.vel[1] - trunc(d.vel[1] / 12))
			d.vel[3] = s16(d.vel[3] - trunc(d.vel[3] / 12))
		end
		d.bright = s16(d.bright - dt)
		if d.bright <= 0 then d.bright, d.alive = 0, false end
	end
end

-- the drops falling or splashing and not dark on, the others off; a drop is placed anew until its second step (not blended
-- before it), then moved
local function show(self)
	local set, p = self.set, self.params
	if not set then return end
	for i = 0, DROPS - 1 do
		local d = self.drops[i]
		if d.alive and d.state ~= 0 and d.bright ~= 0 then
			local o = d.cell * 8
			local u, v, w, h = u8at(p.cells, o), u8at(p.cells, o + 2), s16at(p.cells, o + 4), s16at(p.cells, o + 6)
			if (d.marks or 0) <= 1 then
				bust.scene.billboard(set, i + 1, d.pos[1], d.pos[2], d.pos[3], u, v, w, h, s16(d.size), p.row or 0, -1, self.sheet, "additive")
			else
				bust.scene.billboard_at(set, i + 1, d.pos[1], d.pos[2], d.pos[3])
				bust.scene.billboard_cell(set, i + 1, u, v, w, h)
				bust.scene.billboard_scale(set, i + 1, s16(d.size))
			end
			local b = d.bright & 0xff
			bust.scene.billboard_colour(set, i + 1, b, b, b)
		else
			bust.scene.billboard_off(set, i + 1)
		end
	end
end

function M.frame(self, ctx, dt)
	if dt == 0 then return end   -- the frame function is not run while paused
	if ctx.tier > 0 then
		if self.timer <= 0 then
			local side = urand(self, 0x60) >> 4
			for i = 0, BURST - 1 do spawn(self, i, side) end
			self.timer = PERIOD
		else
			self.timer = s16(self.timer - dt)
		end
	end
	for i = 0, DROPS - 1 do
		local d = self.drops[i]
		if d.alive then step(self, d, dt, ctx.tick) end
	end
	show(self)
end

return M
