-- Sparks and confetti thrown on the beat, a node swinging on each left burst, and a puppet (node 0 with two arms and two legs)
-- that steps to the beat, jumps across the stage at tier 2 and sways in free play (SYOW: the spawn f_801e2808, the bursts
-- f_801e258c / f_801e26cc, the confetti f_801e24ec, the puppet f_801e2c38 with its easing f_801e32fc and steps f_801e35e4,
-- the sprites f_801e1e34, the swing 0x801e20d8; .claude/docs/decomp/overlay_stages.md). params: min_nodes, swing = { node, parent },
-- arms = { left, right }, legs = { left, right }, sprites = { { tim, u, v, w, h } } by sprite index. The sparks are a
-- retained set of turned billboards the engine draws (.claude/docs/engine/CONTENT.md "Retained objects").
local s16, u8, idiv, asr = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.asr

local M = {}

local SPARKS = 96

local sin12 = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096
local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end
local function rand(self) return self.rng:next() end
local function rnd_mod(self, n) return rand(self) % n end                   -- f_801e3898
local function rnd_sym(self, n)                                             -- f_801e3850: 0 for a rand() of 0
	local v = rand(self)
	return v ~= 0 and v % (2 * n) - n or 0
end
local function v3(a, b, c) return { a, b, c } end

-- f_801e2808: the first free record from `from` on takes the spark (the records are made once: show_init); its index, or
-- SPARKS with none free
local function spawn(self, px, py, pz, vx, vy, vz, kind, from)
	local spark = self.spark
	for k = from or 0, SPARKS - 1 do
		local p = spark[k]
		if not p.alive then
			p.alive, p.fresh, p.kind, p.bounces, p.angle = true, true, kind, 0, rand(self) & 0xfff
			if kind == 1 then
				p.idx, p.row, p.size, p.grav, p.rot = rnd_mod(self, 2) + 2, 0, 0x80, 2, 0
				p.row = rnd_mod(self, 3)
				p.rot = rnd_sym(self, 0xc0)
			elseif kind == 0 then
				local r = rnd_mod(self, 4)
				p.idx, p.row, p.size, p.grav = r ~= 0 and 1 or 0, r ~= 0 and r - 1 or 0, 0x38, 2
				p.rot = rnd_sym(self, 0x100)
			else
				p.idx, p.row, p.size, p.grav = rnd_mod(self, 2) + 4, 0, 0x80, 1
				p.rot = rnd_sym(self, 0x40)
			end
			local pos, vel = p.pos, p.vel
			pos[1], pos[2], pos[3], vel[1], vel[2], vel[3] = px, py, pz, vx, vy, vz
			return k
		end
	end
	return SPARKS
end

-- the left burst (kind 1) and the swing
local function burst_left(self)
	local a = rnd_sym(self, 0x100)
	local b = rnd_sym(self, 0x80)
	local c = (b + 0x100) & 0xfff
	spawn(self, -0xa00, 400, -0xc00, s16(idiv(sin12(c + 0x400) * 0x30, 4096)), s16(idiv(sin12(a + 0x400) * 0x40, 4096)), s16(idiv(sin12(c) * 0x30, 4096)), 1)
	self.swing = -0x666
end

-- the right burst (kind 2)
local function burst_right(self)
	local a = rnd_sym(self, 0x40)
	local b = rnd_sym(self, 0x20)
	local c = (b + 0x700) & 0xfff
	spawn(self, 0xb00, 400, -0xe00, s16(idiv(sin12(c + 0x400) * 0x30, 4096)), s16(idiv(sin12(a + 0x180) * 0x48, 4096)), s16(idiv(sin12(c) * 0x30, 4096)), 2)
end

-- confetti (kind 0); no record frees between two of a throw, so each search goes on from the one before's
local function confetti(self, n)
	local k = 0
	for _ = 1, n do
		local vx = rnd_sym(self, 0xe)
		local vy = rnd_mod(self, 0x10) + 0x18
		local vz = rnd_mod(self, 0x18) + 0x28   -- 0x801e253c: a0 = 0x18, the second draw's constant and the third's modulus
		k = spawn(self, 0, 0x460, -0xf00, vx, vy, vz, 0, k)
	end
end

local BOUNCE = { [0] = { 2, 0x100 }, { 3, 0xc0 }, { 3, 0x40 } }   -- by kind: the bounce's speed divisor, the new spin's range

-- The motion runs for every live spark, up to 96 a frame, so its s16 casts are written in place, not called
-- (bust.math.s16): the 16 bits under a moved sign.
local function step_sparks(self, dt)
	local spark = self.spark
	for k = 0, SPARKS - 1 do
		local p = spark[k]
		if p.alive then
			local pos, vel = p.pos, p.vel
			local x, y, z, vx, vy, vz, angle, rot, grav = pos[1], pos[2], pos[3], vel[1], vel[2], vel[3], p.angle, p.rot, p.grav
			for _ = 1, dt do
				x, y, z = ((x + vx + 0x8000) & 0xffff) - 0x8000, ((y + vy + 0x8000) & 0xffff) - 0x8000, ((z + vz + 0x8000) & 0xffff) - 0x8000
				if y < 0 then y = 0 end
				angle = (angle + rot) & 0xfff
				vy = ((vy - grav + 0x8000) & 0xffff) - 0x8000
			end
			pos[1], pos[2], pos[3], vel[2], p.angle = x, y, z, vy, angle
			if p.bounces > 2 then p.alive = false
			elseif vy < 0 and y <= 0 then
				local b = BOUNCE[p.kind]
				vel[2] = s16(idiv(-vy, b[1]))
				p.rot = rnd_sym(self, b[2])
				p.angle = rand(self) & 0xfff
				p.bounces = u8(p.bounces + 1)
			end
		end
	end
end

-- 0x801e4e94, 0x801e4ecc
local TAB_A = { 2, 2, -2, -2, 2, 2, -2, -2, 2, -2, -2, 2, 2, -2, -2, 2, 0, 2, 0, -1, 0, 2, 0, -1, 2, 0, -1, 0, 2, 0, -1, 0, 2, -2, -1, 1, 1, -1, -2, 2, -2, 2, 1, -1, -1, 1, 2, -2, 0, 0, -2, -2, 0, 0, -2, -2 }
local TAB_B = { 1, -1, -1, 1, 1, -1, -1, 1, -1, 0, 0, 0, -1, 0, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0 }

local function ease(cur, tgt, d) return s16(cur + s16(idiv(tgt - cur, d))) end
local function ease3(cur, tgt, d)
	cur[1], cur[2], cur[3] = ease(cur[1], tgt[1], d), ease(cur[2], tgt[2], d), ease(cur[3], tgt[3], d)
end

-- one pass of the easing per dt
local function ease_all(self, dt)
	if self.pstate == 1 then return end
	local pos, tgt, eul, etgt, acur, atgt, bcur, btgt = self.pos, self.tgt, self.eul, self.etgt, self.acur, self.atgt, self.bcur, self.btgt
	for _ = 1, dt do
		ease3(pos, tgt, 0x14) ease3(eul, etgt, 0x14)
		ease3(acur[1], atgt[1], 0xe) ease3(acur[2], atgt[2], 0xe)
		ease3(bcur[1], btgt[1], 0xe) ease3(bcur[2], btgt[2], 0xe)
	end
end

local function rerandom(self)
	self.r7 = rnd_mod(self, 7)
	self.r5 = rnd_mod(self, 5)
end

-- the next step of the dance towards (px, pz); mode 1 is the sweep
local function dance_step(self, px, pz, mode)
	if mode == 1 then self.etgt[2] = (self.beats & 1) == 0 and 0x100 or -0x500
	else self.etgt[2] = (self.beats & 1) == 0 and -0x100 or -0x300 end
	local r = rnd_mod(self, 0x100)
	local vx, vz = ((px - 0x200) - (px + 0x220)) * (r + 1), ((pz - 0x200) - (pz + 0x200)) * (r + 1)
	self.tgt[1] = s16((px + 0x220) + idiv(vx < 0 and vx + 0xff or vx, 256))
	self.tgt[3] = s16((pz + 0x200) + idiv(vz < 0 and vz + 0xff or vz, 256))
	self.pstep = u8(self.pstep + 1)
	if self.pstep > 3 then self.pstep = 0 rerandom(self) end
	for i = 0, 1 do
		local a = s16(TAB_A[i + self.pstep * 2 + self.r7 * 8 + 1] * 0x180 + 0x4c0)
		self.atgt[i + 1][3] = i == 0 and s16(-a) or a
		self.btgt[i + 1][1], self.btgt[i + 1][3] = 0, 0
		if mode ~= 0 then
			local v = TAB_B[i + self.pstep * 2 + self.r5 * 8 + 1]
			if v == 1 or v == -1 then self.btgt[i + 1][1] = s16(v * 0x380)
			elseif v == 2 or v == -2 then
				local b = s16(asr(v - (v < 0 and -1 or 0), 1) * 0x380)
				self.btgt[i + 1][3] = i == 0 and s16(-b) or b
			end
		end
	end
end

local function limbs(self, a0, a1)
	self.acur, self.atgt, self.bcur, self.btgt = {}, {}, {}, {}
	for j = 1, 2 do
		self.acur[j], self.atgt[j], self.bcur[j], self.btgt[j] = v3(0, 0, 0), v3(0, 0, 0), v3(0, 0, 0), v3(0, 0, 0)
	end
	self.atgt[1][3], self.atgt[2][3] = a0, a1
	self.acur[1][3], self.acur[2][3] = a0, a1
end

function M.puppet_init(self, rest)
	self.pstate, self.pstep = 0, 0xff
	rerandom(self)
	self.pcount = 0
	self.pos, self.tgt, self.rest = v3(rest[1], rest[2], rest[3]), v3(rest[1], rest[2], rest[3]), v3(rest[1], rest[2], rest[3])
	self.vel, self.eul, self.etgt = v3(0, 0, 0), v3(0, -0x200, 0), v3(0, -0x200, 0)
	limbs(self, -0x4c0, 0x4c0)
end

function M.show_init(self)
	self.spark = {}
	for k = 0, SPARKS - 1 do
		self.spark[k] = { alive = false, fresh = false, kind = 0, bounces = 0, angle = 0, idx = 0, row = 0, size = 0, grav = 0, rot = 0, pos = v3(0, 0, 0), vel = v3(0, 0, 0) }
	end
	self.beats, self.t_burst, self.t_confetti, self.swing = 0, 0, 0, 0
	self.rng = bust.math.shared_rng() or bust.math.rng(1)   -- the game's one rand()
end

-- the puppet's state machine
local function puppet_frame(self, tier, dt, beat, free_play)
	local st = self.pstate
	if st == 0 then
		if beat then
			if tier < 2 or (self.beats & 3) ~= 1 then dance_step(self, self.rest[1], self.rest[3], 0)
			else   -- the jump
				self.vel[2] = 0x45
				self.tgt[1], self.etgt[1], self.tgt[3], self.etgt[2], self.etgt[3], self.eul[3] = 0x700, 0, -0x900, 0, -0x400, -0x400
				self.vel[1] = s16(idiv(0x700 - self.pos[1], 0x2e))
				self.tgt[2] = self.rest[2]
				self.vel[3] = s16(idiv(-0x900 - self.pos[3], 0x2e))
				for i = 1, 2 do
					self.atgt[i][1], self.acur[i][1] = 0, 0
					self.atgt[i][3] = i == 1 and -0x666 or 0x666
					self.btgt[i][1], self.bcur[i][1], self.btgt[i][3], self.bcur[i][3] = 0, 0, 0, 0
					self.acur[i][3] = self.atgt[i][3]
				end
				self.pstep = 0xff
				rerandom(self)
				self.pcount, self.pstate = 0, 1
			end
		end
		if self.pstate == 0 then ease_all(self, dt) end
		if free_play then self.pstate = 4 end
	elseif st == 1 then
		for _ = 1, dt do
			for k = 1, 3 do self.pos[k] = s16(self.pos[k] + self.vel[k]) end
			self.vel[2] = s16(self.vel[2] - 3)
			self.pcount = self.pcount + 1
			if self.pcount > 0x16 then
				self.etgt[1], self.etgt[2], self.etgt[3] = 0, 0, 0
				for j = 1, 2 do self.atgt[j][1], self.atgt[j][3] = 0, j == 1 and -0x333 or 0x333 end
			end
			for k = 1, 3 do self.eul[k] = ease(self.eul[k], self.etgt[k], 10) end
		end
		if self.pos[2] < self.rest[2] then self.pos[2], self.etgt[1], self.eul[1], self.pstate = self.rest[2], 0, 0, 2 end
	elseif st == 2 then
		if beat and (self.beats & 3) == 0 then self.pstate = 3 end
		ease_all(self, dt)
		if free_play then self.pstate = 4 end
	elseif st == 3 then
		if beat then dance_step(self, 0x700, -0x900, 1) end
		if self.pstate == 3 then ease_all(self, dt) end
		if free_play then self.pstate = 4 end
	else   -- free play: the sway
		if st == 4 then
			self.eul = v3(0, -0x200, 0)
			for j = 1, 2 do self.acur[j][1], self.acur[j][2], self.bcur[j][1], self.bcur[j][2] = 0, 0, 0, 0 end
			self.acur[1][3], self.acur[2][3] = -0x666, 0x666
			self.pcount, self.pstate = 0, 5
		end
		if dt ~= 0 then
			self.pcount = (self.pcount + dt * 0x16) & 0xfff
			local v = idiv(sin12(self.pcount) * 0x300, 4096)
			self.eul[3] = s16(v)
			if v < 1 then self.bcur[2][3], self.bcur[1][3] = s16(-v), s16(idiv(v, 10))
			else self.bcur[1][3], self.bcur[2][3] = s16(-v), s16(idiv(v, 10)) end
		end
	end
end

local function swing_step(self, dt)
	if self.swing ~= 0 then
		self.swing = self.swing + dt * 0x14
		if self.swing > 0 then self.swing = 0 end
	end
end

-- one frame of the show; `half` (the engine's) leaves the second tick of the swing's and the puppet's motion to the odd tick
-- (M.tick), so they move at the 50 Hz of the dancers; after both ticks the state is the original's two-tick step (but where
-- a landing or a state change falls between the two)
function M.step(self, tier, dt, beat, free_play, half)
	local mdt = half and dt - 1 or dt
	if beat then self.beats = self.beats + 1 end
	if dt ~= 0 then
		swing_step(self, mdt)
		if free_play or self.beats == 0 then
			self.t_burst = self.t_burst + dt
			if self.t_burst > 0x10 then
				if tier > 0 then burst_left(self) burst_right(self) end
				self.t_burst = 0
			end
			self.t_confetti = self.t_confetti + dt
			if self.t_confetti > 0x20 then
				if tier > 1 then confetti(self, 0x14) end
				self.t_confetti = 0
			end
		elseif beat then
			if (self.beats & 1) == 0 then
				if tier > 0 then burst_left(self) end
			elseif tier > 0 then burst_right(self) end
			if (self.beats & 3) == 0 and tier > 1 then confetti(self, 0x28) end
		end
		step_sparks(self, dt)
	end
	puppet_frame(self, tier, mdt, beat, free_play)
end

function M.init(self, ctx)
	self.on = bust.mesh.node_count() > self.params.min_nodes
	self.gate = 0
	if not self.on then return end
	M.show_init(self)
	local x, y, z = bust.math.transform(bust.mesh.node_world(0), 0, 0, 0)
	M.puppet_init(self, { s16(trunc(x)), s16(trunc(y)), s16(trunc(z)) })
	-- the sparks: opaque turned sprites, the half size (w, h) turned by the angle, scaled by size >> 12, aspect 32 / 5, over otz
	-- 0x80036c08 on the OT's head (0x801e2c10): otz - 0x60
	self.set, self.shown = bust.scene.billboards(SPARKS, { turn = 0x1000, bins = 0x60, error = false }), {}
end

-- the sparks' records: placed at a spark's first frame, then moved with its turn
local function show(self)
	if not self.set then return end
	local set, spark, shown, sprites = self.set, self.spark, self.shown, self.params.sprites
	for k = 0, SPARKS - 1 do
		local sp = spark[k]
		local t = sp.alive and sprites[(sp.idx % 6) + 1]
		if t then
			local pos = sp.pos
			if sp.fresh then
				sp.fresh = false
				bust.scene.billboard(set, k + 1, pos[1], pos[2], pos[3], t[2], t[3], t[4], t[5], sp.size, sp.row, t[1], 0, "opaque")
				bust.scene.billboard_turn(set, k + 1, sp.angle)
			else
				bust.scene.billboard_at(set, k + 1, pos[1], pos[2], pos[3], sp.angle)
			end
			shown[k] = true
		elseif shown[k] then
			bust.scene.billboard_off(set, k + 1)
			shown[k] = false
		end
	end
end

-- the swing: RotMatrixX(swing) about the node's origin; the puppet: node 0 at the eased position with RotMatrix(euler) over its
-- rest linear part, the arms and legs their rest locals with RotMatrix(their euler) under it
local function limb(n, e) bust.mesh.under(n, 0, e[1], e[2], e[3]) end
local function pose(self)
	local p, pos, eul = self.params, self.pos, self.eul
	bust.mesh.hinge(p.swing[1], s16(self.swing), 0, 0, p.swing[2])
	bust.mesh.set(0, pos[1], pos[2], pos[3], eul[1], eul[2], eul[3])
	bust.mesh.under(1, 0)
	local arms, legs, acur, bcur = p.arms, p.legs, self.acur, self.bcur
	limb(arms[2], acur[2]) limb(legs[2], bcur[2]) limb(legs[1], bcur[1]) limb(arms[1], acur[1])
end

-- every tick: the gate; on the odd tick between two frames the frame's second tick of the swing and the puppet, posed again
-- (the poses set later in a frame win)
function M.tick(self, ctx)
	self.gate = self.gate | ctx.gate
	if self.on and self.half_due and (ctx.tick & 1) == 1 then
		self.half_due = false
		swing_step(self, 1)
		puppet_frame(self, ctx.tier, 1, false, self.free_play)
		pose(self)
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	self.free_play = (self.gate & bust.gate.stream_end) ~= 0
	M.step(self, ctx.tier, dt, (self.gate & bust.gate.beat) ~= 0, self.free_play, dt > 1)
	if dt ~= 0 then show(self) end
	self.half_due = dt > 1
	self.gate = 0
	pose(self)
end

return M
