-- A prop thrown from the hand round an arc to the other's chest and back, with a glow (KITY's char_event_b 0x801dbafc; the
-- per-frame 0x801dc55c -> 0x801dbd28: the prop 0x801dc008, the glow 0x801dc110). params: hand_parent, hand_node (the
-- hand slot and its default child), prop_scale, prop_tilt.
local s16, idiv, imod, asr, sin = bust.math.s16, bust.math.idiv, bust.math.imod, bust.math.asr, bust.math.sin

local M = {}

local function ratan2_s(y, x) return s16(bust.math.ratan2(y, x)) end

function M.init(self)
	self.on, self.drew = false, false
	self.pos, self.centre, self.start, self.target, self.glow = { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }
	self.rot, self.glow_off = { 0, 0, 0 }, { 0, 0, 0 }
	self.set = bust.draw.discs(1, { radius = 30000, aspect = { 0x200, 0x140 }, bias = 4 })
	self.phase, self.yphase, self.angle0, self.radius, self.ry, self.rate = 0, 0, 0, 0, 0, 0
end

local function hand_node(self, ctx)
	local node = bust.dancer.hand(ctx.body.which, self.params.hand_parent)
	return node ~= 0 and node or self.params.hand_node
end

local function hand(self, ctx)
	if not ctx.body then return { 0, 0, 0 } end
	local x, y, z = bust.dancer.point(ctx.body.which, hand_node(self, ctx), 0, 0, 0)
	if not x then return { 0, 0, 0 } end
	return { x, y, z }
end

local function arc(self)
	local dx, dz, dy = self.start[1] - self.centre[1], self.start[3] - self.centre[3], self.start[2] - self.centre[2]
	self.radius = s16(bust.math.sqrt0(bust.math.s32((dx * dx + dz * dz) & 0xffffffff)))
	self.ry = s16(dy < 0 and -dy or dy)
end

local function angle0(self)
	self.angle0 = s16(imod(ratan2_s(self.start[3] - self.centre[3], self.start[1] - self.centre[1]) + 0x1000, 0x1000))
end

-- from the hand's node at the other's second node, round the midpoint; 0x800 / timer a tick
function M.event(self, ctx, arg, timer)
	self.pos = hand(self, ctx)
	self.target = { 0, 0, 0 }
	if ctx.target then
		local x, y, z = bust.dancer.point(ctx.target.which, ctx.target.chest, 0, 0, 0)
		if x then self.target = { x, y, z } end
	end
	for c = 1, 3 do self.centre[c] = self.pos[c] + idiv(self.target[c] - self.pos[c], 2); self.start[c] = self.pos[c] end
	self.rot = { self.params.prop_tilt, s16(0x400 - ratan2_s(self.centre[3] - self.pos[3], self.centre[1] - self.pos[1])), 0 }
	angle0(self)
	self.phase, self.yphase = 0, 0
	arc(self)
	self.rate = s16(idiv(0x800, timer > 0 and timer or 1))
	if ctx.art then local v = ctx.art.vec[1]; self.glow_off = { v[1], v[2], v[3] } end
	self.on = true
end

function M.frame(self, ctx, dt)
	self.drew = false
	bust.dancer.prop(false)
	if not self.on then return end
	self.yphase = s16(imod(self.yphase + self.rate * dt, 0x1000))
	self.phase = s16(self.phase + self.rate * dt)
	if self.phase > 0x7ff then   -- the way back: round the midpoint to the hand as it is now
		self.start = hand(self, ctx)
		for c = 1, 3 do self.centre[c] = self.start[c] + idiv(self.target[c] - self.start[c], 2) end
		angle0(self)
	end
	if self.phase > 0xfff then self.phase, self.on, self.yphase = 0, false, 0 end
	arc(self)
	local yoff = self.target[2] <= self.start[2] and 0x400 or 0xc00
	local u = (self.phase + self.angle0) & 0xfff
	self.pos[1] = asr(self.centre[1] * 0x1000 + sin(u + 0x400) * self.radius, 12)
	self.pos[2] = asr(self.centre[2] * 0x1000 + sin((self.yphase + yoff) & 0xfff) * self.ry, 12)
	self.pos[3] = asr(self.centre[3] * 0x1000 + sin(u) * self.radius, 12)
	self.rot[3] = s16(self.rot[3] - 0x100 * dt)
	-- the prop: RotMatrix(tilt, facing the centre, the spin), its scale
	self.rot[2] = s16(0x400 - ratan2_s(self.centre[3] - self.pos[3], self.centre[1] - self.pos[1]))
	local sc = self.params.prop_scale
	bust.dancer.prop(true, self.pos[1], self.pos[2], self.pos[3], sc, sc, sc, self.rot[1], self.rot[2], self.rot[3])
	-- the glow's point: the glow offset through the hand node's rotation, at the prop
	local p0, p1 = { 0, 0, 0 }, { 0, 0, 0 }
	if ctx.body then
		local node = hand_node(self, ctx)
		local x, y, z = bust.dancer.point(ctx.body.which, node, 0, 0, 0)
		if x then p0 = { x, y, z } end
		x, y, z = bust.dancer.point(ctx.body.which, node, self.glow_off[1], self.glow_off[2], self.glow_off[3])
		if x then p1 = { x, y, z } end
	end
	for c = 1, 3 do self.glow[c] = self.pos[c] + (p1[c] - p0[c]) end
	self.drew = true
end

-- a disc of 16 additive flat triangles round the glow's screen point, 30000 / otz across (x by 0x200 / 0x140), red
-- (0xff, 0xa0, 0xa0) to black, at OT otz + 4: a disc set (.claude/docs/engine/CONTENT.md "Retained objects") written after the
-- frame
local frame = M.frame
function M.frame(self, ctx, dt)
	frame(self, ctx, dt)
	if self.drew then bust.draw.disc(self.set, 1, self.glow[1], self.glow[2], self.glow[3], 0xff, 0xa0, 0xa0, 0, 0, 0, 1)
	else bust.draw.disc_off(self.set, 1) end
end

function M.active(self) return self.on or self.drew end

return M
