-- A stack of roots that sways, pulses, twists and bounces through a cycle of acts at the top score tier (GAS's
-- containers: the per-frame f_801e2340 runs f_801e29e4 at tier 2; .claude/docs/decomp/overlay_stages.md "GAS's container show").
-- params: first, count (the root slots, 3 and 9), amp ({ 0xc0, -0x60, 0xc0 }), limit (0x80).
-- Each root's matrix is [R | T] and its scale (stage ctx + 0x1c, 0x600 at rest) applies to its own geometry; a root's T.y
-- follows the one under it so the stack stays standing (+0x38 = T.y + (rest_y(k+1) - rest_y(k)) * sy / 0x600).
local idiv, asr, s16, u16 = bust.math.idiv, bust.math.asr, bust.math.s16, bust.math.u16

local M = {}

local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local rsin = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096
local LIFT = { 0, 0, 0, 1, -1 }   -- the twist's sign by the five-step counter (f_801e3260's local table)

-- f_801e4660: identity, the rest translation, scale 0x600; the counters
local function reset(self)
	local p = self.params
	for i = 0, p.count - 1 do
		local r = self.root[i]
		r.s = { 0x600, 0x600, 0x600 }
		r.rot = { 0, 0, 0 }
		r.phase = 0
		r.t = { r.rest[1], r.rest[2], r.rest[3] }
	end
	self.act, self.step, self.cnt, self.limit = 0, 0, 0, p.limit
	self.a, self.c, self.b, self.f6, self.f8 = 0, 0xc00, 0, 0, 0
end

function M.init(self, ctx)
	self.on = false
	local p = self.params
	self.root = {}
	for i = 0, p.count - 1 do
		local n = bust.mesh.root_node(p.first + i)
		if not n or n < 0 then return end
		local w = bust.mesh.node_world(n)
		local x, y, z = bust.math.transform(w, 0, 0, 0)
		self.root[i] = { node = n, rest = { lround(x), lround(y), lround(z) } }
	end
	-- the root under the first (its T.x starts the sway chain) and over the last (its T.y follows the stack)
	local below = bust.mesh.root_node(p.first - 1)
	self.below_x = 0
	if below and below >= 0 then self.below_x = lround(bust.math.transform(bust.mesh.node_world(below), 0, 0, 0)) end
	reset(self)
	self.on = true
end

local function scale_of(base, s) return asr(base * 4096 + s, 12) end

-- the stack: root k + 1's T.y from root k's and its scale y
local function stack(self, from)
	local p = self.params
	for i = from, p.count - 2 do
		local r, up = self.root[i], self.root[i + 1]
		up.t[2] = r.t[2] + idiv((up.rest[2] - r.rest[2]) * r.s[2], 0x600)
	end
end

-- act 0, step 0 (f_801e2abc): the next root flips its x / z scale over half a turn, the turned ones keep turning
local function flip_in(self, dt)
	local f6 = self.f6
	local i = 8 - f6
	local r = self.root[i]
	r.phase = s16(r.phase + dt * 0x40)
	if r.phase > 0x1ff then
		r.phase = 0x200
		self.f6 = self.f6 + 1
		self.step = self.step + idiv(self.f6, 2)
	end
	local s = rsin(r.phase) * 0x300
	r.s[1], r.s[3] = scale_of(0x600, s), scale_of(0x600, s)
	for j = 12 - f6, 12 - self.f8 - 1 do
		local q = self.root[j - 3]
		q.phase = s16(q.phase + dt * 0x40)
		local t = rsin(q.phase) * 0x300
		q.s[1], q.s[3] = scale_of(0x600, t), scale_of(0x600, t)
	end
end

-- act 0, step 1 (f_801e2cd4): all turn; the bottom one finishes a whole turn, then the next; after three the act ends
local function flip_out(self, dt)
	local j = 11 - self.f6
	while j < 11 - self.f8 do
		local q = self.root[j - 3]
		q.phase = s16(q.phase + dt * 0x40)
		local t = rsin(q.phase) * 0x300
		q.s[1], q.s[3] = scale_of(0x600, t), scale_of(0x600, t)
		j = j + 1
	end
	local q = self.root[j - 3]
	q.phase = s16(q.phase + dt * 0x40)
	if q.phase > 0x7ff then
		q.phase = 0
		self.f8 = self.f8 + 1
		if self.f8 > 2 then
			local n = self.cnt + 1
			self.cnt = n * (n ~ 1)
			self.f8, self.f6, self.step = 0, 0, 0
			self.act = self.act + n
		end
	end
	local t = rsin(q.phase) * 0x300
	q.s[1], q.s[3] = scale_of(0x600, t), scale_of(0x600, t)
end

-- act 2, steps 0 and 2 (FUN_801e301c): a sideways shake growing up the stack and dying out over 32 ticks
local function shake(self, dt)
	self.cnt = self.cnt + dt
	local amp = 4 - (self.cnt >> 3)
	local live = amp > 0
	if not live then
		local k = idiv(self.step + 1, 3)
		amp, self.cnt = 0, 0
		self.step = (self.step + 1) * (k ~ 1)
		self.act = self.act + k
		self.limit = self.limit - 0x20 - (k << 5)
	end
	for j = 3, 11 do
		local r = self.root[j - 3]
		r.phase = live and s16(r.phase + dt * 0x100) or 0
		r.t[1] = asr(r.rest[1] * 4096 + rsin(r.phase) * amp * j * 4, 12)
	end
end

-- a wait of `limit` ticks (LAB_801e31a0 inside act 2; 0x801e2f48 / f_801e2f58 between the acts)
local function wait_step(self, dt)
	self.cnt = self.cnt + dt
	if self.cnt >= self.limit then self.cnt, self.step = 0, self.step + 1 end
end

local function wait_act(self, dt)
	self.cnt = self.cnt + dt
	if self.cnt >= self.limit then
		self.cnt, self.act = 0, self.act + 1
		if self.act > 5 then reset(self) end
	end
end

-- act 4, step 0 (f_801e3260): squash and stretch over two half-turns, a twist about z growing up the stack, a sway
local function twist(self, dt)
	self.a = u16(self.a + dt * 0x80)
	local n = s16(self.a) >> 11
	if s16(self.a) > 0xfff then
		self.cnt = self.cnt + 1
		n, self.a = 0, 0
		self.step = self.step + idiv(self.cnt, 5)
	end
	local c = (self.c + dt * 0x80) & 0xffff
	self.b = (self.b + (c >> 12)) % 5
	self.c = c & 0xfff
	local L = LIFT[self.b + 1]
	local sa, sc = rsin(self.a), rsin(self.c)
	local prev_x = self.below_x
	for j = 3, 11 do
		local r = self.root[j - 3]
		r.rot[1], r.rot[2], r.rot[3] = 0, 0, asr(sc * L * -0x40 * (j - 3), 12)
		r.s[1] = scale_of(0x600, sa * (2 - n) * 0xc0 * 4)
		r.s[2] = scale_of(0x600, sa * (2 - n) * -0x60 * 4)
		r.s[3] = scale_of(0x600, sa * (2 - n) * 0xc0 * 4)
		r.t[1] = asr(prev_x * 4096 + sc * j * 0xc * L * 4, 12)
		prev_x = r.t[1]
	end
	stack(self, 0)
end

local function pulse(self, k)   -- the scales by rsin(a) * amp * k
	local p = self.params
	local sa = rsin(self.a)
	for j = 3, 11 do
		local r = self.root[j - 3]
		for ax = 1, 3 do r.s[ax] = scale_of(0x600, sa * p.amp[ax] * k) end
	end
end

-- act 4, step 1 (f_801e3874): a pulse over a quarter turn
local function pulse_in(self, dt)
	self.a = u16(self.a + dt * 0x20)
	if s16(self.a) > 0x3ff then self.a, self.cnt, self.c, self.step = 0x400, 0, 0, self.step + 1 end
	pulse(self, 0xc)
	stack(self, 0)
end

-- act 4, step 2 (f_801e3b70): the pulse back and forth with a sway up the stack
local function pulse_sway(self, dt)
	self.c = s16(self.c + dt * 0x100)
	self.a = u16(self.a + dt * 0x40)
	if s16(self.a) > 0xbff then self.a, self.c, self.step = 0xc00, 0, self.step + 1 end
	pulse(self, (idiv(s16(self.a), 0x800) * -2 + 3) * 4)
	local prev_x = self.below_x
	for j = 3, 11 do
		local r = self.root[j - 3]
		r.t[1] = asr(prev_x * 4096 + rsin(self.c + idiv(j, 6) * 0x800) * 0x180, 12)
		prev_x = r.t[1]
	end
	stack(self, 0)
end

-- act 4, step 3 (FUN_801e3fa8): the last pulse; the act ends
local function pulse_out(self, dt)
	self.a = u16(self.a + dt * 0x40)
	if s16(self.a) > 0xfff then self.a, self.limit, self.act = 0, 0x80, self.act + 1 end
	pulse(self, 4)
	stack(self, 0)
end

local ACTS = {
	[0] = { flip_in, flip_out },
	[2] = { shake, wait_step, shake },
	[4] = { twist, pulse_in, pulse_sway, pulse_out },
}

function M.frame(self, ctx, dt)
	if not self.on then return end
	if ctx.tier == 2 and dt ~= 0 then
		local a = ACTS[self.act]
		if a then
			local f = a[self.step + 1]
			if f then f(self, dt) end
		else
			wait_act(self, dt)
		end
	end
	-- the roots' matrices: T x R x (scale / 0x600) about the rest point
	local p = self.params
	local R, S, m = self.R, self.S, self.m   -- kept 3 x 4 tables: no table a frame
	if not R then
		R, S, m = {}, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, {}
		self.R, self.S, self.m = R, S, m
	end
	for i = 0, p.count - 1 do
		local r = self.root[i]
		local rot, sc, t, rest = r.rot, r.s, r.t, r.rest
		bust.math.rot_xyz(rot[1], rot[2], rot[3], 0x1000, R)
		S[1], S[6], S[11] = sc[1] / 0x600, sc[2] / 0x600, sc[3] / 0x600
		bust.math.mat_mul(R, S, m)
		local x, y, z = rest[1], rest[2], rest[3]
		m[4] = t[1] - (m[1] * x + m[2] * y + m[3] * z)
		m[8] = t[2] - (m[5] * x + m[6] * y + m[7] * z)
		m[12] = t[3] - (m[9] * x + m[10] * y + m[11] * z)
		bust.mesh.subtree(r.node, m)
	end
end

return M
