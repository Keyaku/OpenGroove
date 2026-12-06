-- A bottle (a chain of nodes) whose milk column rises and falls, and from the first score tier a squash and pour cycle
-- (KERY's per-frame f_801e27b4: the level f_801e1ef0, the sequence 0x801e3a58 = f_801e28e4, f_801e29b4, f_801e2c04,
-- f_801e2e6c; .claude/docs/decomp/overlay_stages.md "KERY's bottle") and the drops from its teat (f_801e3080: spawned by
-- f_801e36c0, stepped and drawn by f_801e3388 through billboard_draw 0x80036030).
-- params: points (the data node: point 0 the axis, points 1..5 the segments' rims), bottle (the squashed node), first
-- (the first segment node; four of them), drop = { tim, row, u, v } (the drops' cell: descriptor 0x8005856c's u / v
-- minus 0x3a, CLUT + 0x380). The drops are a retained billboard set the engine draws (.claude/docs/engine/CONTENT.md "Retained
-- objects"), moved each game frame.
local idiv, asr, s16, u16 = bust.math.idiv, bust.math.asr, bust.math.s16, bust.math.u16

local M = {}

local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local function rsin(a) return lround(math.sin((a & 0xfff) * math.pi / 2048.0) * 4096.0) end

-- the integer square root (SquareRoot0, 0x8004a5e0)
local function isqrt(v) return math.floor(math.sqrt(v)) end

local function y6(p) return asr(p[2] * 0x600, 12) end

function M.init(self, ctx)
	self.on = false
	local p = self.params
	local d = bust.mesh.node_vertices(p.points)
	if not d or #d < 6 or bust.mesh.node_count() <= p.first + 3 then return end
	-- f_801e1ef0(0): the column's height, the segments' heights and bottoms, the rims' radius ratios
	self.total = u16(y6(d[6]) - y6(d[2]))
	self.seg_h, self.seg_b, self.ratio = {}, {}, {}
	for k = 0, 3 do
		self.seg_h[k] = u16(y6(d[k + 3]) - y6(d[k + 2]))
		self.seg_b[k] = u16(y6(d[k + 2]) - y6(d[2]))
		local ax, az = d[k + 2][1] - d[1][1], d[k + 2][3] - d[1][3]
		local bx, bz = d[k + 3][1] - d[1][1], d[k + 3][3] - d[1][3]
		local r1, r2 = isqrt(ax * ax + az * az), isqrt(bx * bx + bz * bz)
		self.ratio[k] = r2 ~= 0 and idiv(r1 << 12, r2) or 0x1000
	end
	self.seg_b[4] = 0xffff
	-- f_801e35c0's setup: a 0x800, state 0, the slosh timer 0, speed 0x80
	self.a, self.state, self.slosh, self.speed = 0x800, 0, 0, 0x80
	self.squash = { 0x1000, 0x1000, 0x1000 }
	self.scale = {}
	self.axis = d[1]
	self.base_y = bust.mesh.node_translation(p.bottle)[2]   -- node 1's y (+0x11c, * 0x600 >> 12)
	-- the drops: two groups of 64 records (0x801e3ad8, 0xf00 a group), the count 0x801e58dc, the dead count 0x801e58da,
	-- the heading 0x801e58de, the flag 0x801e58e6
	self.rng = bust.math.shared_rng() or bust.math.rng(1)   -- the game's one rand()
	self.drops = { [0] = {}, [1] = {} }
	self.count, self.dead, self.heading, self.flag = 0, 0, 0, 0
	self.teat = { 0, 0, 0 }
	if p.drop then self.drop_set, self.drop_on, self.show_n = bust.scene.billboards(128, 0x60), {}, 0 end
	self.on = true
end

-- f_801e1ef0(1, level): the segments under the level full, the one at it filled to the fraction (its rim radius lerped),
-- the ones over it flat (x and z keep the current segment's ratio: the original's loop reads one ratio)
function M.level(self, level)
	local u = (self.total * (level & 0xffffffff)) >> 12
	u = u & 0xffffffff
	local b = 0
	while b < 3 and u > self.seg_b[b + 1] do b = b + 1 end
	local frac = self.seg_h[b] ~= 0 and (((u - self.seg_b[b]) & 0xffffffff) * 0x1000) // self.seg_h[b] or 0
	frac = frac & 0xffffffff
	for j = 0, 3 do
		if j < b then self.scale[j] = { 0x1000, 0x1000, 0x1000 }
		elseif j == b then
			local xz = ((self.ratio[b] * (0x1000 - frac) + frac * 0x1000) >> 12) & 0xffffffff
			self.scale[j] = { xz, frac, xz }
		else self.scale[j] = { self.ratio[b], 0, self.ratio[b] } end
	end
end

local function tsin(frame) return rsin((frame & 0x3f) * 0x40) end

function M.frame(self, ctx, dt)
	if not self.on then return end
	local frame = ctx.tick   -- the level's ripple indexes the sine table by game_ticks & 0x3f (0x801e280c: the full tick)
	local a = s16(self.a)
	local level
	if ctx.tier < 1 then
		level = asr(tsin(frame) * (0x200 - idiv(a - 0x800, 2)) + rsin(a - idiv(a, 0x800) * 0x800) * 0xa00 + 0x1000000, 13)
	elseif self.state == 0 then   -- f_801e28e4: a slosh over 64 ticks
		self.slosh = self.slosh + dt
		local t = self.slosh
		if t > 0x3f then t, self.slosh, self.state = 0x40, 0, 1 end
		level = asr(tsin(frame) * (t * -8 + 0x400) + rsin(self.a) * 0x1000 + 0x1000000, 13)
	elseif self.state == 1 then   -- f_801e29b4: the rise to 0xc00, the bottle squashed
		local sp = 0x44 - idiv(s16(self.a) - 0x800, 16)
		self.a = u16(self.a + sp * dt)
		if s16(self.a) > 0xbff then self.a, self.state = 0xc00, 2 end
		a = s16(self.a)
		level = asr(tsin(frame) * (0x200 - idiv(a - 0x800, 2)) + rsin(a - idiv(a, 0x800) * 0x800) * 0xa00 + 0x1000000, 13)
		local s = rsin(self.a)
		self.squash = { 0x1000 - idiv(s, 2), 0x1000 + idiv(s, 2), 0x1000 - idiv(s, 2) }
	elseif self.state == 2 then   -- f_801e2c04: on to 0x1400, the pour
		local sp = asr(s16(self.a) - 0xc00, 5) + 0x20
		self.a = u16(self.a + sp * dt)
		local v = s16(self.a)
		if v > 0x13ff then v, self.a, self.state = 0x1400, 0x400, 3 end
		self.flag = self.flag | (idiv(v - 0xc00, 0x500) & 0xff)
		local w = v - idiv(v, 0x800) * 0x800
		level = asr(rsin(w) * (asr(v, 12) * 0x600 + 0xa00) + 0x1000000, 13)
		local s = rsin(self.a)
		self.squash = { 0x1000 - idiv(s, 2), idiv(s, asr(v, 12) * 2 + 2) + 0x1000, 0x1000 - idiv(s, 2) }
	else                           -- f_801e2e6c: back to 0x800, the cycle again
		local sp = asr(s16(self.a) - 0x400, 5) + 0x10
		self.a = u16(self.a + sp * dt)
		local v = s16(self.a)
		if v > 0x7ff then v, self.a, self.state = 0x800, 0x800, 0 end
		level = asr(tsin(frame) * (v - 0x400) + rsin(self.a) * 0x1000 + 0x1000000, 13)
		local s = rsin(self.a)
		self.squash = { 0x1000 - idiv(s, 2), idiv(s, 4) + 0x1000, 0x1000 - idiv(s, 2) }
	end
	M.level(self, level)
	if ctx.tier >= 1 then
		-- the teat (0x801e3ac8 / cc / d0): the axis point's x and z, its y lerped from node 1's by the squash
		local ax = self.axis
		local ty = asr(ax[2] * 0x600, 12)
		self.teat = { asr(ax[1] * 3, 3), asr((ty - self.base_y) * self.squash[2], 12) + self.base_y, asr(ax[3] * 3, 3) }
		self.shown = nil
		-- f_801e27b4: after the sequence, f_801e3080 while the pour's flag (0x801e58e6) is up: the drops spawn, fall and
		-- fade until the last of group 1 is gone
		if self.flag > 0 then M.drops(self, dt) end
		M.show_drops(self)
	end
	-- the chain's worlds: each node's rest local down from the bottle, its own scale (node + 8) on its own matrix
	local p = self.params
	if not self.chain then M.chain(self) end
	local W = self.chain_top
	local acc, sm = self.chain_acc, self.chain_scale   -- kept 3 x 4 tables (row-major): no table a frame
	for k, node in ipairs(self.chain) do
		local loc = self.chain_loc[k]
		local s = node == p.bottle and self.squash or (node >= p.first and node <= p.first + 3 and self.scale[node - p.first]) or nil
		-- the scale composes down the chain, translations included (the real game's node matrices: node 1's
		-- squash carries into nodes 2..6, node 5's scale multiplies node 4's, node 5 sits at node 4's top as scaled): each
		-- segment's top follows the milk below it.
		W = W and bust.math.mat_mul(W, loc, acc) or loc
		if s then
			sm[1], sm[6], sm[11] = s[1] / 4096, s[2] / 4096, s[3] / 4096
			W = bust.math.mat_mul(W, sm, acc)
		end
		bust.mesh.world(node, W)
	end
end

-- the chain from the bottle down to the last segment, each node's rest local under the one before (the rest's): found once
function M.chain(self)
	local p = self.params
	local par = bust.mesh.node_parent(p.bottle)
	self.chain_top = par >= 0 and bust.mesh.node_world(par) or nil
	local prev_rest = self.chain_top
	local chain, loc = { p.bottle }, {}
	local n = p.bottle
	for _ = 1, 32 do
		if n == p.first + 3 then break end
		local found = false
		for c = 0, bust.mesh.node_count() - 1 do
			if bust.mesh.node_parent(c) == n then n = c; chain[#chain + 1] = c; found = true; break end
		end
		if not found then break end
	end
	for k, node in ipairs(chain) do
		local rest = bust.mesh.node_world(node)
		loc[k] = prev_rest and bust.math.mat_mul(bust.math.mat_inv(prev_rest), rest) or rest
		prev_rest = rest
	end
	self.chain, self.chain_loc = chain, loc
	self.chain_acc, self.chain_scale = {}, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }
end

local function rnd(self, n) return self.rng:next() % n end

-- f_801e36c0(group, i): a drop at the teat, its heading the group's side of 0x801e58de +- 0x200
function M.spawn(self, g, i)
	local t = self.teat
	local ang = (self.heading + g * 0x800 + rnd(self, 0x400) - 0x200) & 0xfff
	local d = { x = t[1], y = t[2], z = t[3], vx = rsin(ang + 0x400) * 2, vz = rsin(ang) * 2, slot = g * 64 + i + 1, fresh = true }
	d.sx = rnd(self, 8) + 4
	d.vy = rnd(self, 16) + 0x80
	d.sz = rnd(self, 8) + 4
	d.fade = 0xff
	d.phase = s16(self.rng:next() >> 3)
	d.min = rnd(self, 3) + 3
	self.drops[g][i] = d
end

-- f_801e3388(group, i): the step (y under a pull of 4 a tick, flat at 0), the fade by 2 a tick (dead under its floor:
-- the dead count takes the group's index), the colour from the phase
function M.step(self, g, d, dt)
	local vy = d.vy
	d.vy = d.vy - dt * 4
	d.x = asr(d.x * 0x1000 + d.vx * d.sx * 4, 12)
	d.y = d.y + vy * dt + ((dt * dt * 4) >> 1)
	d.z = asr(d.z * 0x1000 + d.vz * d.sz * 4, 12)
	if d.y < 1 then d.y, d.fade = 0, 0 end
	d.fade = s16(d.fade - dt * 2)
	if d.fade < d.min then d.fade, self.dead = 0, self.dead + g end
	local ph = d.phase + dt * 0x200
	d.phase = s16(ph - idiv(ph, 0x800) * 0x800)
	d.shade = idiv(rsin(d.phase & 0xfff) * d.fade, 4096) & 0xff
	d.size = idiv(d.fade, d.min)
end

-- f_801e3080: 4 more a tick up to 0x40 in each group, every live one stepped; once the group-1 deaths reach the count,
-- all cleared, a new heading and the flag down
function M.drops(self, dt)
	local old = self.count
	self.count = s16(self.count + dt * 4)
	if self.count > 0x3f then self.count = 0x40 end
	for g = 0, 1 do for i = old, self.count - 1 do M.spawn(self, g, i) end end
	self.shown = {}
	for g = 0, 1 do
		for i = self.dead, self.count - 1 do
			local d = self.drops[g][i]
			if d then M.step(self, g, d, dt); self.shown[#self.shown + 1] = d end
		end
	end
	if idiv(self.dead, self.count) > 0 then
		self.count, self.dead, self.flag = 0, 0, 0
		self.heading = s16(self.rng:next() >> 3)
	end
end

local NONE = {}

-- billboard_draw: 0x3a x 0x3a, additive, grey = the drop's colour, scale its size, 0x60 OT bins nearer: the drops stepped
-- this frame on, the others off
function M.show_drops(self)
	local set, q = self.drop_set, self.params.drop
	if not set then return end
	local on = self.drop_on
	self.show_n = self.show_n + 1
	local n = self.show_n
	for _, d in ipairs(self.shown or NONE) do
		local k = d.slot
		if d.fresh then
			d.fresh, d.drawn_size = nil, d.size
			bust.scene.billboard(set, k, s16(d.x), s16(d.y), s16(d.z), q.u, q.v, 0x3a, 0x3a, d.size, q.row, q.tim, 0, "additive", d.shade)
		else
			bust.scene.billboard_at(set, k, d.x, d.y, d.z)
			if d.size ~= d.drawn_size then bust.scene.billboard_scale(set, k, d.size) d.drawn_size = d.size end
			bust.scene.billboard_colour(set, k, d.shade, d.shade, d.shade)
		end
		on[k] = n
	end
	for k = 1, 128 do
		local v = on[k]
		if v and v ~= n then bust.scene.billboard_off(set, k) on[k] = nil end
	end
end

return M
