-- A stack of seven pieces that shakes, squashes, swings to one side and comes back piece by piece at tier 2 (HAM's 0x801e3128,
-- run from the sky band's function while 0x8006876c == 2: the states 0x801e3198, f_801e32e4, f_801e359c, f_801e389c, the
-- wobble f_801e37d4, the reset f_801e3cf4), the arms swinging on its stand (RotMatrixX of the frame counter's sine) and the
-- stand's sprites. params: slots (the root slots, bottom up), tier, arms = { { node, offset } } (offset 0x1000 subtracted
-- from the sine or 0), stand = { node, tim } (a data node's first four points: tall sprites at 1 and 4). The stand's
-- sprites are a retained billboard set the engine draws (.claude/docs/engine/CONTENT.md "Retained objects").
local s16, idiv, sin = bust.math.s16, bust.math.idiv, bust.math.sin

local DIRS = { 0, 1, -1 }

local M = {}

local function reset(self)
	local n7 = #self.params.slots
	for n = 1, n7 do
		self.t[n] = { self.rest[n][1], self.rest[n][2], self.rest[n][3] }
		self.scale[n] = { 0x600, 0x600, 0x600 }
		self.base_scale[n] = { 0x600, 0x600, 0x600 }
		self.ez[n], self.rec_ez[n], self.rec_phase[n] = 0, 0, 0
	end
	self.state, self.count, self.cur, self.phase = 0, 0, 2, 0
end

-- the stack from the pieces' rest translations (bottom up)
function M.build(self, rest)
	self.rest, self.t, self.scale, self.base_scale, self.ez, self.rec_ez, self.rec_phase = rest, {}, {}, {}, {}, {}, {}
	self.dir = 0
	reset(self)
end

-- the stand's sprites at a data node's points (scaled by 0x600 / 4096): 24 x 48 tall ones (u 0x28, row 1) at the first and
-- the fourth, 40 x 32 (row 0) at the others, half width (w x 0x40 x 0x20 / 5) / otz, 2 (h x 0x40 x 4) / otz tall up from the
-- point; opaque, at otz - 0x80 in the ordering table, 0x20 slots nearer than a face of that depth (0x80036730 links at
-- otz - 0x60 in the OT given 0x20 slots back, 0x801e27a0 and 0x801e27e8)
local function stand(self)
	local st = self.params.stand
	local d = st and bust.mesh.node_vertices(st.node)
	if not d or #d == 0 then return end
	local n = math.min(#d, 4)
	self.stand = bust.scene.billboards(n, { bins = 0x80, otz = "int", anchor = "bottom", error = false })
	for i = 1, n do
		local v = d[i]
		local tall = i == 1 or i == 4
		local bw, bh, u0 = tall and 0x18 or 0x28, tall and 0x30 or 0x20, tall and 0x28 or 0
		bust.scene.billboard(self.stand, i, idiv(v[1] * 0x600, 4096), idiv(v[2] * 0x600, 4096), idiv(v[3] * 0x600, 4096), u0, 0, bw, bh, 0x40,
			tall and 1 or 0, st.tim, 0, "opaque")
	end
end

function M.init(self, ctx)
	stand(self)
	self.on = false
	local rest = {}
	for i, slot in ipairs(self.params.slots) do
		local n = bust.mesh.root_node(slot)
		if n < 0 then return end
		local w = bust.mesh.node_translation(n)
		rest[i] = { w[1], w[2], w[3] }
		self.nodes = self.nodes or {}
		self.nodes[i] = n
	end
	M.build(self, rest)
	self.on = true
end

-- the piece's wobble on top of its tilt
local function wobble(self, dt, n)
	self.rec_phase[n] = s16(self.rec_phase[n] + dt * 0x100)
	self.ez[n] = s16(self.rec_ez[n] + s16(idiv(sin(self.rec_phase[n]) * (n - 1) * 0x20, 4096)))
end

function M.step(self, dt)
	local d = DIRS[(self.dir % 3) + 1]
	local N = #self.rest
	if self.state == 0 then
		self.count = s16(self.count + dt)
		local k, on = 8 - (self.count >> 5), 1
		if k <= 0 then on, k, self.count, self.state = 0, 0, 0, 1 end
		for n = 1, N do
			self.rec_phase[n] = s16(s16(self.rec_phase[n] + dt * 0x100) * on)
			self.t[n][1] = idiv(self.rest[n][1] * 0x1000 + sin(self.rec_phase[n]) * k * n * 4, 4096)
		end
	elseif self.state == 1 then
		self.phase = s16(self.phase + dt * 0x30)
		if self.phase > 0x7ff then self.phase, self.state = 0, 2 end
		local sn = sin(self.phase)
		for n = 2, N do
			self.scale[n][1] = idiv(self.base_scale[n][1] * 0x1000 + sn * 0x600, 4096)
			self.scale[n][2] = idiv(self.base_scale[n][2] * 0x1000 + sn * -0x300, 4096)
			self.scale[n][3] = idiv(self.base_scale[n][3] * 0x1000 + sn * 0x600, 4096)
			if n < N then   -- the piece above sits on this one's scaled height
				self.t[n + 1][2] = self.t[n][2] + idiv((self.rest[n + 1][2] - self.rest[n][2]) * self.scale[n][2], 0x600)
			end
		end
	elseif self.state == 2 then
		self.phase = s16(self.phase + dt * 0x30)
		if self.phase > 0x3ff then self.phase, self.state = 0x400, 3 end
		for n = 2, N do
			self.rec_ez[n] = s16(idiv(sin(self.phase) * d * -0x40 * (n - 1), 4096))
			wobble(self, dt, n)
			self.t[n][1] = idiv(self.rest[n][1] * 0x1000 + sin(self.phase) * d * 0x14 * (n - 1) * 4, 4096)
			self.t[n][2] = idiv(self.rest[n][2] * 0x1000 + sin(self.phase) * 0x24 * (n - 1) * 4, 4096)
		end
	else
		self.phase = s16(self.phase + dt * 0xc0)
		local done = self.phase > 0x7ff and 1 or 0
		local m = self.cur
		if done == 1 then
			self.rec_ez[m], self.ez[m], self.phase = 0, 0, 0   -- RotMatrix of the record's euler, now zero
		end
		self.rec_ez[m] = s16(idiv(sin(self.phase) * d * -0x40 * (m - 1), 4096))
		self.t[m][1] = idiv(self.rest[m][1] * 0x1000 + sin(self.phase) * d * 0x14 * (m - 1) * 4, 4096)
		self.t[m][2] = idiv(self.rest[m][2] * 0x1000 + sin(self.phase) * (m - 1) * 0x24 * 4, 4096)
		self.cur = s16(m + done)
		self.phase = s16(self.phase + done * 0x400)
		for k = self.cur, N do wobble(self, dt, k) end
		if self.cur > N then
			reset(self)
			self.dir = s16((self.dir + 1) % 3)
		end
	end
end

local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end

-- the arms at the tick and the pieces as they stand
local function pose(self, tick)
	local p = self.params
	-- the arms: RotMatrix(rest) then RotMatrixX(angle), angle (sin((ticks & 0x7f) * 0x20) - offset) / 8, about each node's origin
	if p.arms and bust.mesh.node_count() > p.arms_min_nodes then
		local sv = lround(math.sin(((tick & 0x7f) * 0x20) * math.pi / 2048.0) * 4096.0)
		for _, a in ipairs(p.arms) do bust.mesh.hinge(a[1], idiv(sv - a[2], 8), 0, 0) end
	end
	if not self.on then return end
	-- each piece: its translation, RotMatrix (z only) and scale (0x600 the rest 0.375) over its linear part
	for i, n in ipairs(self.nodes) do
		bust.mesh.set(n, { t = self.t[i], rot = { 0, 0, self.ez[i] }, scale = self.scale[i], scale_div = 0x600 })
	end
end

-- the frame steps the stack by its first tick and leaves the second to the odd tick between two frames (the engine's: the
-- motion at the dancers' 50 Hz; the step is linear in dt, so after both ticks the state is the original's two-tick step but
-- where a state changes between the two)
function M.frame(self, ctx, dt)
	self.half_due = false
	if self.on and ctx.tier == self.params.tier then
		M.step(self, dt > 1 and dt - 1 or dt)
		self.half_due = dt > 1
	end
	pose(self, ctx.tick)
end

function M.tick(self, ctx)
	if (ctx.tick & 1) ~= 1 then return end
	if self.half_due then self.half_due = false M.step(self, 1) end
	pose(self, ctx.tick)
end

return M
