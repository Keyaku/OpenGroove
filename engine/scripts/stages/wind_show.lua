-- From tier 1 a wind carries streaks (tier 1) or rolled strips (from tier 2) across the stage (64 slots). At tier 2 a
-- progress counter climbs to 0x1800; the prop nodes shake with its amplitude, then each in turn (a stagger of 4 ticks times
-- its index) flies away, kicked up again when a dancer stands near; the trigger prop flying sets the light set's prop
-- retarget and the dancers' wind. Three rocking nodes (children of a prop) sway on sine paths from tier 1 (FRIE's
-- f_801e2070 and callees: the spawn f_801e22f0, the wind f_801e247c; .claude/docs/decomp/overlay_stages.md "FRIE's stage show").
-- params: min_nodes, props (the nodes by index, 0x801e4a18), orbits (0x801e4a2c), trigger (the prop node whose flight sets
-- the light set's word), take_off = { index, { slot, cue, left volume, right volume }... } (the cues when that prop takes off), rise (the
-- progress cues, 0x801e4a30), strips = { tim, cells = { { u, v, w, h }... } } (the strips' TIM and cells by index).
-- The streaks and strips are retained sets the engine draws (.claude/docs/engine/CONTENT.md "Retained objects").
local s16, u16, idiv, asr = bust.math.s16, bust.math.u16, bust.math.idiv, bust.math.asr

local M = {}

local DEBRIS = 64

local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end
local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local function sin12(a) return lround(math.sin((a & 0xfff) * math.pi / 2048.0) * 4096.0) end
local function trunc12(v) return idiv(v, 4096) end
local function rand(self) return self.rng:next() end
local function rnd_mod(self, n) return rand(self) % n end                -- f_801e3290
local function rnd_sym(self, n)                                          -- f_801e3248: 0 for n 0 (no draw) or a rand() of 0
	local v = rand(self)
	return v ~= 0 and v % (2 * n) - n or 0
end

local C0, A0 = { 0x80, 0, -0x80 }, { 0x40, 0x140, 0x40 }
local GOAL_C, GOAL_A = { 0x200, 0, -0x200 }, { 0x70, 0x1c0, 0xf0 }

local function orbit_out(o)
	for k = 1, 3 do o.out[k] = s16(o.c[k] + trunc12(o.amp[k] * sin12(o.phase[k]))) end
end

-- rest: each prop's rest translation (integers)
function M.setup(self, rest)
	local p = self.params
	self.rng = bust.math.shared_rng() or bust.math.rng(1)   -- the game's one rand()
	self.mode, self.snd, self.progress, self.snd_timer, self.light3 = 0, 0, 0, 0, false
	self.debris, self.prop, self.orbit = {}, {}, {}
	for k = 0, DEBRIS - 1 do self.debris[k] = { alive = false } end
	for i = 0, #p.props - 1 do
		local r = rest[i + 1]
		self.prop[i] = { alive = true, state = 0, node = p.props[i + 1], timer = i << 2, ang = { 0, 0, 0 }, angvel = { 0, 0, 0 },
			pos = { r[1] * 0x1000, r[2] * 0x1000, r[3] * 0x1000 }, vel = { 0, 0, 0 } }
	end
	for i = 0, #p.orbits - 1 do
		local o = { active = false, node = p.orbits[i + 1], c = { C0[1], C0[2], C0[3] }, amp = { A0[1], A0[2], A0[3] }, phase = { 0, 0, 0 }, out = { 0, 0, 0 } }
		o.rate = { s16(rnd_mod(self, 0x18) + 0x10) }
		o.rate[2] = s16(rnd_mod(self, 0x10) + 5)
		o.rate[3] = s16(rnd_mod(self, 0x15) + 8)
		orbit_out(o)
		self.orbit[i] = o
	end
end

-- f_801e22f0: one streak (type 0) or strip (type 1)
local function spawn(self, type)
	for k = 0, DEBRIS - 1 do
		if not self.debris[k].alive then
			local d = { alive = true, fresh = true, type = type, size = 0xc0, pos = { 0, 0, 0 }, vel = { 0, 0, 0 } }
			d.idx = rnd_mod(self, 3)
			d.angle = s16(rnd_mod(self, 0xfff))
			d.rot = (rand(self) & 1) ~= 0 and 0x30 or -0x30
			if type == 0 then
				d.pos[1] = (rnd_sym(self, 0x200) + 0x1c00) * 0x1000
				d.pos[2] = rnd_mod(self, 0x1800) * 0x1000
				d.pos[3] = rnd_sym(self, 0x2400) * 0x1000
				d.vel[1] = (-0xa0 - rnd_mod(self, 0x10)) * 0x1000
				d.vel[2] = (-0x40 - rnd_mod(self, 2)) * 0x1000
			else
				d.pos[1] = (rnd_sym(self, 0x200) + 0x1600) * 0x1000
				d.pos[2] = rnd_mod(self, 0x1800) * 0x1000
				d.pos[3] = rnd_sym(self, 0x2400) * 0x1000
				d.vel[1] = (-0x10 - rnd_mod(self, 2)) * 0x1000
				d.vel[2] = (-0x10 - rnd_mod(self, 2)) * 0x1000
			end
			d.vel[3] = rnd_sym(self, 2) * 0x1000
			self.debris[k] = d
			return
		end
	end
end

-- f_801e247c's motion: dt passes of the wind
local function step_debris(self, dt)
	for k = 0, DEBRIS - 1 do
		local d = self.debris[k]
		if d.alive then
			for _ = 1, dt do
				local vz = d.vel[3]
				d.pos[1], d.pos[2], d.pos[3] = d.pos[1] + d.vel[1], d.pos[2] + d.vel[2], d.pos[3] + vz
				d.vel[1], d.vel[2] = d.vel[1] - 0x1000, d.vel[2] - 0x100
				d.angle = s16(d.angle + d.rot)
				d.vel[3] = vz - 0x400
				if d.pos[1] < -0x1600000 or d.pos[2] < 0 then d.alive = false break end
			end
		end
	end
end

local function decay(v)
	if v < 1 then if v < -0x20000 then return v + 0x2000 end
	elseif v > 0x20000 then return v - 0x2000 end
	return v
end

local function step_prop(self, p, dt, dancers, idx)
	if not p.alive then return end
	if dt == 0 and p.state ~= 0 then return end
	local pr = self.params
	if p.state == 0 then
		if self.mode ~= 0 then p.state = 1 end
	elseif p.state == 1 then
		local n = self.progress >> 8
		for k = 1, 3 do p.ang[k] = (n ~= 0 and rnd_sym(self, n) or 0) * 0x1000 end   -- f_801e3248 draws nothing for 0
		if self.progress ~= 0x1800 then return end
		p.timer = p.timer - dt
		if p.timer > 0 then return end
		for k = 1, 3 do p.angvel[k] = (rand(self) & 1) ~= 0 and -0x20000 or 0x20000 end
		if idx == pr.take_off[1] then for i = 2, #pr.take_off do local c = pr.take_off[i] bust.sound.play(c[1], c[2], c[3], c[4]) end end   -- 0x801e2a38
		if p.node == pr.trigger then self.light3 = true end
		p.state, p.timer = 2, 0
	elseif p.state == 2 then
		if p.timer < 1 then
			for d = 1, 2 do
				local dx = dancers[d][1] - trunc12(p.pos[1])
				local dy = dancers[d][2] - trunc12(p.pos[2])   -- the original subtracts the y word from the dancer's z
				local dz = dancers[d][2] - trunc12(p.pos[3])
				if bust.math.sqrt0(bust.math.s32((dx * dx + dy * dy + dz * dz) & 0xffffffff)) < 0x1200 then
					for k = 1, 3 do p.angvel[k] = (rand(self) & 1) ~= 0 and -0x60000 or 0x60000 end
					p.vel[3], p.timer, p.vel[1] = -0x100000, 0x3c, p.vel[1] * -2
					break
				end
			end
		else
			p.timer = math.max(p.timer - dt, 0)
		end
		p.pos[1], p.pos[3], p.pos[2] = p.pos[1] + p.vel[1], p.pos[3] + p.vel[3], p.pos[2] + p.vel[2]
		p.vel[3], p.vel[1], p.vel[2] = p.vel[3] - 0x20000, p.vel[1] - 0x20000, p.vel[2] + 0x8000
		for k = 1, 3 do p.ang[k] = p.ang[k] + p.angvel[k] end
		for k = 1, 3 do p.angvel[k] = decay(p.angvel[k]) end
		if p.pos[1] <= -0x6000001 then p.state = p.state + 1 end
	else
		p.alive = false
	end
end

local function step_orbit(self, o, tier, dt)
	if dt == 0 then return end
	if not o.active then
		if tier > 0 then o.active = true end
	else
		for k = 1, 3 do
			if o.c[k] > GOAL_C[k] then o.c[k] = o.c[k] - 1 elseif o.c[k] < GOAL_C[k] then o.c[k] = o.c[k] + 1 end
			if o.amp[k] > GOAL_A[k] then o.amp[k] = o.amp[k] - 1 elseif o.amp[k] < GOAL_A[k] then o.amp[k] = o.amp[k] + 1 end
		end
		o.rate[1] = s16(rnd_mod(self, 0x20) + 0x50)
		o.rate[2] = s16(rnd_mod(self, 0x30) + 0x60)
		o.rate[3] = s16(rnd_mod(self, 0x40) + 0x40)
	end
	for _ = 1, dt do for k = 1, 3 do o.phase[k] = u16(o.phase[k] + o.rate[k]) end end
	orbit_out(o)
end

-- one game frame; dancers: the two dancers' { x, z }
function M.step(self, tier, dt, dancers)
	if dt ~= 0 then
		if tier == 1 then for _ = 1, 3 do spawn(self, 0) end end
		if tier > 1 then for _ = 1, 2 do spawn(self, 1) end end
		step_debris(self, dt)
	end
	if self.mode == 1 then
		if self.progress < 0x1800 then
			self.snd_timer = self.snd_timer - dt
			if self.snd_timer < 1 then
				local c = self.params.rise
				if self.snd < 3 then bust.sound.play(c[1], c[2][self.snd + 1]) end
				self.snd = math.min(self.snd + 1, 2)
				self.snd_timer = 0x78
			end
			self.progress = self.progress + dt * 0x10
			if self.progress > 0x17ff then self.progress, self.mode = 0x1800, self.mode + 1 end
		end
	elseif self.mode == 0 and tier > 1 then
		self.snd, self.mode = 0, 1
	end
	for i = 0, #self.params.props - 1 do step_prop(self, self.prop[i], dt, dancers, i) end
	for i = 0, #self.params.orbits - 1 do step_orbit(self, self.orbit[i], tier, dt) end
end

-- the props: their rest linear part under RotMatrix of their angles at their position, hidden once gone; the rocking nodes:
-- their local with RotMatrix of their sway under their parent as posed (hidden with it)
local function pose(self)
	local hidden = self.hidden   -- kept: no table a frame
	if not hidden then hidden = {} self.hidden = hidden end
	for i = 0, #self.params.props - 1 do
		local p = self.prop[i]
		if p.alive then
			bust.mesh.set(p.node, trunc12(p.pos[1]), trunc12(p.pos[2]), trunc12(p.pos[3]), s16(trunc12(p.ang[1])), s16(trunc12(p.ang[2])),
				s16(trunc12(p.ang[3])))
			hidden[p.node] = nil
		else
			bust.mesh.hide(p.node)
			hidden[p.node] = true
		end
	end
	for i = 0, #self.params.orbits - 1 do
		local o = self.orbit[i]
		bust.mesh.under(o.node, -1, o.out[1], o.out[2], o.out[3])
		if hidden[bust.mesh.node_parent(o.node)] then bust.mesh.hide(o.node) end
	end
end

function M.init(self, ctx)
	self.on = bust.mesh.node_count() >= self.params.min_nodes
	if not self.on then return end
	local rest = {}
	for i, n in ipairs(self.params.props) do
		local w = bust.mesh.node_world(n)
		rest[i] = { trunc(w[4]), trunc(w[8]), trunc(w[12]) }
	end
	M.setup(self, rest)
	pose(self)
	-- the streaks: a one-pixel line in grey 0xc0, quarter blend, from the point (whole units) to one step of its velocity,
	-- kept for the nearer end's otz, at OT otz - 0x60; the strips: the cell turned by the angle, opaque, scaled by size >> 12,
	-- aspect 32 / 5, over otz
	self.streaks = bust.scene.lines(DEBRIS, { bins = 0x60, whole = true, ray = true, visible = "nearer", f32 = true })
	-- 0x80036c08 on the OT's head (0x801e2860)
	self.strips = bust.scene.billboards(DEBRIS, { turn = 0x10000, bins = 0x60, whole = true, error = false })
	self.shown = {}
end

-- the debris' records: a streak's line or a strip's billboard, moved each game frame (placed anew at its first)
local function show(self)
	if not self.streaks then return end
	local st = self.params.strips
	for k = 0, DEBRIS - 1 do
		local d, i = self.debris[k], k + 1
		local was = self.shown[k]
		if was and (not d.alive or was ~= d.type) then
			if was == 0 then bust.scene.line_off(self.streaks, i) else bust.scene.billboard_off(self.strips, i) end
			self.shown[k] = nil
		end
		if d.alive then
			local x, y, z = d.pos[1] / 0x1000, d.pos[2] / 0x1000, d.pos[3] / 0x1000
			if d.type == 0 then
				local ox, oy, oz = idiv(d.vel[1], 0x1000), idiv(d.vel[2], 0x1000), idiv(d.vel[3], 0x1000)
				if d.fresh then
					local ax, ay, az = idiv(d.pos[1], 0x1000), idiv(d.pos[2], 0x1000), idiv(d.pos[3], 0x1000)
					bust.scene.line(self.streaks, i, ax, ay, az, ax + ox, ay + oy, az + oz, "quarter", 0xc0, 0xc0, 0xc0)
				else
					bust.scene.line_at(self.streaks, i, x, y, z, x + ox, y + oy, z + oz)
				end
			elseif d.fresh then
				local t = st.cells[(d.idx % 3) + 1]
				bust.scene.billboard(self.strips, i, idiv(d.pos[1], 0x1000), idiv(d.pos[2], 0x1000), idiv(d.pos[3], 0x1000), t[1], t[2], t[3], t[4], d.size,
					0, st.tim, 0, "opaque")
				bust.scene.billboard_turn(self.strips, i, d.angle)
			else
				bust.scene.billboard_at(self.strips, i, x, y, z, d.angle)
			end
			d.fresh = nil
			self.shown[k] = d.type
		end
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	local d = ctx.dancers
	local xz = self.xz   -- the dancers' x and z, kept: no tables a frame
	if not xz then xz = { {}, {} } self.xz = xz end
	xz[1][1], xz[1][2], xz[2][1], xz[2][2] = d[1][1], d[1][3], d[2][1], d[2][3]
	M.step(self, ctx.tier, dt, xz)
	if dt > 0 then show(self) end
	pose(self)
	bust.stage.wind(self.light3)
end

function M.before_lights(self, ctx)
	if self.on then bust.light.prop(self.light3) end
end

return M
