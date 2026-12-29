-- A ship (node 0's subtree) that spins, swells on tier-triggered sequences and shakes, then hangs a grid of light beams;
-- glows round it, sparks thrown from it, a tractor line from it while no beam hangs, and the floor's and the dancers' blink
-- (PINK's per-frame 0x801e2980: the root's matrix rebuilt every frame, the beams f_801e27e0, the sparks f_801e2168, the
-- tractor 0x801e2680 / 0x801e2514, the floor's palette flip 0x801e2164 and the colour column 0x801e3308;
-- .claude/docs/decomp/overlay_stages.md "PINK's ship"). The glows, beams, tractor and sparks are retained sets the engine draws
-- (.claude/docs/engine/CONTENT.md "Retained objects"): the beams in a rig on node 0 that follows the ship's turn, swell and shake
-- between ticks, the tractor following it. params: glow_node (a data node's points), blink_bit, floor_rows = { on, off },
-- light_col (the dancers' second colour column while the bit is set).
local s16, u8, idiv, asr = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.asr

local M = {}

local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end
local rsin = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096
local function rcos(a) return rsin(a + 0x400) end

local function next_rand(self)
	if self.shared then return self.shared:next() end   -- the game's one rand()
	self.rng = (self.rng * 1103515245 + 12345) & 0xffffffff
	return (self.rng >> 16) & 0x7fff
end

function M.init(self, ctx)
	self.state, self.t, self.phase, self.speed, self.rot, self.shake, self.pend, self.pend_flag = 0, 0, 0, 0x1000, 0, 0, 0, 0   -- setup: speed 0x1000 (0x801e3444)
	self.scale, self.rng, self.beam, self.seen2, self.dx, self.dz, self.tdx, self.tdy = 0x1000, 1, 0, false, 0, 0, 0, 0
	self.shared = bust.math.shared_rng()
	-- the records are made once and reused: a burst of 128 in one frame makes no table
	self.part = {}
	for k = 0, 127 do self.part[k] = { alive = false, fresh = false, flag = 0, x = 0, y = 0, z = 0, vx = 0, vy = 0, vz = 0 } end
	local w = bust.mesh.node_world(0)
	self.on = w ~= nil
	if not self.on then return end
	self.rest, self.ship, self.mat = { bust.math.transform(w, 0, 0, 0) }, { 0, 0, 0 }, {}   -- mat: the root's matrix, written a frame
	M.make_sets(self, ctx)
end

-- the root's matrix: RotMatrixY then the scale about the rest point, with the shake
function M.matrix(self)
	return bust.math.yaw_scale(self.rest[1], self.rest[2], self.rest[3], self.rot, self.scale, self.dx, self.dz, self.mat)
end

function M.step(self, tier, dt, ticks)
	-- the far end of the tractor line (the original calls rand() twice a frame while no beam hangs)
	if self.beam == 0 then
		local v = next_rand(self) - 0x3fff
		self.tdx = idiv(1000 * v, 32768) * 4
		self.tdy = idiv(200 * next_rand(self), 32768) * 4
	end
	if tier == 1 and self.state == 0 then self.state = 1 end
	if tier > 1 then self.seen2 = true end
	local a = 0
	if self.state == 0 then
		self.scale = 0x1000
	else
		if self.state == 1 then self.t, self.state = 0, 2 end
		if self.state == 2 then
			self.t = self.t + dt
			if self.t < 0x20 then a, self.phase = self.t * 0x18, 1
			elseif self.t < 0x80 then
				self.speed, a = 0, 0x300
				if self.phase ~= 2 then self.shake, self.pend, self.pend_flag = 0x800, 64, 0 end
				self.phase = 2
			elseif self.t < 0xa0 then a, self.phase = (0xa0 - self.t) * 0x18, 3
			else
				a, self.t = 0, 0
				if self.seen2 then self.state = 3 end
				self.phase = 4
			end
		elseif self.state == 3 then
			self.t = self.t + dt
			if self.t < 0x30 then a, self.phase = self.t * 0x18, 1
			elseif self.t < 0xb0 then
				self.speed = 0
				if self.phase ~= 2 then self.shake, self.pend, self.pend_flag = 0x1000, 128, 1 end
				a, self.beam, self.phase = 0x480, 1, 2   -- set every frame of the phase; the timer below adds dt
				self.broken = true   -- the hold clears node broken_node's type: it stays undrawn
			elseif self.t < 0x1b0 then a, self.phase = ((0x1b0 - self.t) * 0x480) >> 8, 3
			else a, self.state, self.phase = 0, 4, 4 end
		end
		self.scale = 0x2000 - rcos(a)
	end
	-- the spin: the angle by speed * dt * 0x10 >> 12, the speed up by dt * 0x80 to 0x1000 (0x40 to 0x800 under the beams)
	self.rot = s16(self.rot + s16((dt * self.speed * 0x10) >> 12))
	local sp = self.speed + dt * (self.beam ~= 0 and 0x40 or 0x80)
	local cap = self.beam ~= 0 and 0x800 or 0x1000
	self.speed = (sp & 0xffff) > cap and cap or (sp & 0xffff)
	-- the shake: x / z offsets from two sines of the frame counter, decaying by dt * 0x80
	self.dx, self.dz = 0, 0
	if self.shake > 0 then
		self.dx = asr(asr(rsin(((ticks * 0x2d0) & 0x1ff0) >> 1), 6) * self.shake, 12)
		self.dz = asr(asr(rsin(((ticks * 0x230) & 0x1ff0) >> 1), 6) * self.shake, 12)
		self.shake = s16(self.shake - dt * 0x80)
	end
	-- the beam timer counts up by dt and stops at the byte's top (0x801e30dc)
	if self.beam ~= 0 then
		local nb = u8(self.beam + dt)
		if nb > self.beam then self.beam = nb end
	end
end

function M.bursts(self, ship, dt)
	local part = self.part
	if self.pend > 0 then
		local h = self.scale * 800
		if h < 0 then h = h + 0xfff end
		local x, y, z, flag = s16(ship[1]), s16(ship[2] + s16(asr(h, 12))), s16(ship[3]), self.pend_flag
		-- each takes the first free record: the search goes on from the one before's
		local k = 0
		while self.pend > 0 do
			while k < 128 and part[k].alive do k = k + 1 end
			if k == 128 then self.pend = 0 break end
			local p = part[k]
			p.alive, p.fresh, p.flag, p.x, p.y, p.z = true, true, flag, x, y, z
			p.vx = s16(asr(next_rand(self) - 0x3fff, 8))
			p.vy = s16(-(next_rand(self) >> 11))
			p.vz = s16(asr(next_rand(self) - 0x3fff, 7))
			self.pend = self.pend - 1
		end
	end
	for k = 0, 127 do
		local p = part[k]
		if p.alive then
			local vy = s16(p.vy - 4 * dt)
			local y = s16(p.y + vy * dt)
			p.vy, p.x, p.z, p.y = vy, s16(p.x + p.vx * dt), s16(p.z + p.vz * dt), y
			if y < 0 then p.alive = false end
		end
	end
end

-- the glows: an additive 64 x 64 billboard of TIM 1 (u 0, v 0x80, scale 0x80) at every point of the glow node, CLUT row
-- ((point pad + ticks / 29) & 3) + 2, 0x40 bins nearer; the beams: an 8 x 8 grid in the ship's frame, each an additive
-- triangle from (x, 0x202, z) to (2x, 0x202 + 8 len, 2z), x, z = -200 + 50 k: the near end 2 (0x1000 / otz + 1) px wide in
-- (0xc4, 0xc4, 0x20), the far end a black point; the tractor line: 15 additive one-pixel segments in (0, 0x20, 0xff) from
-- the ship to the point picked this frame, at OT otz - 0x60; the sparks: a flat quad per live particle, half size
-- 0x1999 / otz by 0x1000 / otz, grey or gold, opaque, at OT otz - 0x60. In that order.
local function glow_rows(self, tick)
	local ph = tick // 29
	if ph == self.glow_ph then return end
	self.glow_ph = ph
	for i = 1, #self.glow_pad do bust.scene.billboard_row(self.glow, i, ((self.glow_pad[i] + ph) & 3) + 2) end
end

function M.make_sets(self, ctx)
	local d = bust.mesh.node_vertices(self.params.glow_node)
	if d and #d > 0 then
		-- billboard_draw (otz - 0x60) given the OT 0x100 slots back (0x801e2b54: the head - 0x400 bytes)
		self.glow, self.glow_pad = bust.scene.billboards(#d, { bins = 0x160, otz = "int" }), {}
		for i = 1, #d do
			local v = d[i]
			self.glow_pad[i] = v[4] & 0xffffffff
			bust.scene.billboard(self.glow, i, idiv(v[1] * 0x600, 4096), idiv(v[2] * 0x600, 4096), idiv(v[3] * 0x600, 4096), 0, 0x80, 64, 64,
				0x80, 2, 1, 0, "additive")
		end
		glow_rows(self, ctx.tick or 0)
	end
	self.rig = bust.scene.rig(0)
	self.beams = bust.scene.lines(64, { rig = self.rig, style = "taper", width = 0x1000, bins = 0x60 })
	self.tractor = bust.scene.lines(15, { follow = self.rig, bins = 0x60 })
	self.sparks = bust.scene.billboards(128, { bins = 0x60, otz = "int", error = false })
	self.beams_len, self.tractor_on, self.spark_on = 0, false, {}
end

local function show_beams(self)
	local len = M.beam_len(self)
	if len == self.beams_len then return end
	self.beams_len = len
	local k = 0
	for i = 0, 7 do
		for j = 0, 7 do
			k = k + 1
			if len == 0 then bust.scene.line_off(self.beams, k)
			else
				local x, z = -200 + 50 * j, -200 + 50 * i
				bust.scene.line(self.beams, k, x, 0x202, z, 2 * x, 0x202 + 8 * len, 2 * z, "additive", 0xc4, 0xc4, 0x20, 0, 0, 0)
			end
		end
	end
end

local function show_tractor(self, ship)
	local pt = M.tractor_points(self, ship)
	if pt then
		for i = 0, 14 do
			local p, q = pt[i], pt[i + 1]
			bust.scene.line(self.tractor, i + 1, p[1], p[2], p[3], q[1], q[2], q[3], "additive", 0, 0x20, 0xff)
		end
	elseif self.tractor_on then
		for i = 1, 15 do bust.scene.line_off(self.tractor, i) end
	end
	self.tractor_on = pt ~= nil
end

local GOLD, GREY = { 0xde, 0xb4, 0x10 }, { 0x30, 0x30, 0x30 }
local function show_sparks(self)
	local set, on = self.sparks, self.spark_on
	for k = 0, 127 do
		local p = self.part[k]
		if p.alive then
			if p.fresh then
				p.fresh = false
				bust.scene.billboard(set, k + 1, p.x, p.y, p.z, 0, 0, 0, 0, 0, 0, -1, 0, "opaque")
				bust.scene.billboard_size(set, k + 1, 0x1999, 0x1000)
				local c = p.flag ~= 0 and GOLD or GREY
				bust.scene.billboard_colour(set, k + 1, c[1], c[2], c[3])
			else
				bust.scene.billboard_at(set, k + 1, p.x, p.y, p.z)
			end
			on[k] = true
		elseif on[k] then
			bust.scene.billboard_off(set, k + 1)
			on[k] = nil
		end
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	M.step(self, ctx.tier, dt, ctx.tick)
	local m = M.matrix(self)
	bust.scene.rig_yaw_scale(self.rig, self.rot, self.scale, self.dx, self.dz)
	local x, y, z = bust.math.transform(m, self.rest[1], self.rest[2], self.rest[3])
	local ship = self.ship
	ship[1], ship[2], ship[3] = trunc(x), trunc(y), trunc(z)
	M.bursts(self, ship, dt)
	bust.mesh.subtree(0, m)
	if self.broken and self.params.broken_node then bust.mesh.hide(self.params.broken_node) end
	show_beams(self)
	show_tractor(self, ship)
	show_sparks(self)
end

function M.tick(self, ctx)
	if self.glow then glow_rows(self, ctx.tick) end
end

function M.after_lights(self, ctx)
	if not self.on then return end
	local p = self.params
	local blink = ((ctx.tick >> p.blink_bit) & 1) ~= 0
	bust.stage.floor_row(blink and p.floor_rows[1] or p.floor_rows[2])
	if blink and bust.light.on() then
		for i = 1, 2 do bust.light.column(i, 2, p.light_col[1], p.light_col[2], p.light_col[3]) end
	end
end

function M.beam_len(self)
	if self.beam == 0 then return 0 end
	local n = self.beam - 0x3c
	if n <= 0 then return 0 end
	return n > 0x78 and 0x78 or n
end

-- the tractor line's 16 points from the ship to the far end (none under the beams), in a list kept between frames
function M.tractor_points(self, ship)
	if self.beam ~= 0 then return nil end
	local pt = self.pt
	if not pt then
		pt = {}
		for n = 0, 15 do pt[n] = { 0, 0, 0 } end
		self.pt = pt
	end
	local a = pt[0]
	local ax, ay, az = s16(ship[1]), s16(ship[2] + idiv(self.scale, 4)), s16(ship[3])
	local bx, by, bz = s16(ax + self.tdx), s16(ay + self.tdy), s16(az + 16000)
	a[1], a[2], a[3] = ax, ay, az
	for n = 0, 14 do
		local q, wa, wb = pt[n + 1], 15 - n, n + 1
		q[1] = s16(idiv(ax * wa, 16) + idiv(bx * wb, 16))
		q[2] = s16(idiv(ay * wa, 16) + idiv(by * wb, 16))
		q[3] = s16(idiv(az * wa, 16) + idiv(bz * wb, 16))
	end
	return pt
end

return M
