-- Six stars circling the left hand, then thrown at the other dancer (KERY's char_event_b 0x801dbda0: argument 0 the stars
-- 0x801dc1e8, 2 the throw 0x801dc9d0; the per-frame 0x801dce64 -> 0x801dc0b8: 0x801dc570 / 0x801dc6c4 the orbit,
-- 0x801dc8f8 / 0x801dca74 / 0x801dcc80 the flight). Drawn with the EXE's billboard from the shared sheet.
local s16, s32, u16, idiv, imod, asr, rand, sin = bust.math.s16, bust.math.s32, bust.math.u16, bust.math.idiv, bust.math.imod, bust.math.asr, bust.math.rand, bust.math.sin

local HAND_PARENT, HAND_DEFAULT = 19, 20   -- the left hand slot: node 19's first child (20 / 24 / 26 by the hand commands)

local M = {}

local function x4(v) return s16(v << 2) end   -- the original's sll 18 / sra 16
local function s8(v) return ((v + 0x80) & 0xff) - 0x80 end

local function blank()
	return { active = 0, drawn = false, pos = { 0, 0, 0 }, vel = { 0, 0, 0 }, start = { 0, 0, 0 }, target = { 0, 0, 0 }, angle = 0,
		orbit_t = 0, angle_speed = 0, dist = 0, ease = 0, axis = 0, sign = 0, pick = 0, radius_div = 0 }
end

local function hand_pos(ctx)
	local node = bust.dancer.hand(ctx.body.which, HAND_PARENT)
	if node == 0 then node = HAND_DEFAULT end
	local x, y, z = bust.dancer.point(ctx.body.which, node, 0, 0, 0)
	if not x then return { 0, 0, 0 } end
	return { x, y, z }
end

function M.init(self)
	self.set, self.tex_u, self.tex_v = bust.draw.billboards(6), 0, 0
	self.star = {}
	for k = 1, 6 do self.star[k] = blank() end
	self.count, self.rate, self.timer, self.mode, self.arrived, self.accel, self.time, self.on = 0, 0, 0, 0, 0, 0, 0, false
end

-- star k, far out around the hand (offsets x4) with its own orbit
local function spawn(self, k, ctx)
	local hp = hand_pos(ctx)
	local ra = imod(rand(), 0x200) + 0x100
	local sx = imod(rand(), 2)
	local x = ra + u16(hp[1]) - 2 * s16(ra) * sx
	local rb = imod(rand(), 0x200) + 0x100
	local sz = imod(rand(), 2)
	local z = rb + u16(hp[3]) - 2 * s16(rb) * sz
	local y = imod(rand(), 0x200)
	local s = { active = 1, drawn = false, pos = { x4(x), x4(y), x4(z) }, vel = { 0, 0, 0 }, start = {}, target = { 0, 0, 0 },
		orbit_t = 0, dist = 0, radius_div = 1 }
	for c = 1, 3 do   -- an offset the throw overwrites
		local m = imod(rand(), c == 2 and 0x40 or 0x80)
		s.start[c] = x4(m * (imod(rand(), 2) * -2 + 1))
	end
	s.angle = u16(imod(rand(), 0x1000))
	s.axis = imod(rand(), 2)
	s.pick = imod(rand(), 4)
	s.ease = s16(s.pick + 6)
	s.angle_speed = s16((4 - s.pick) * 0x1c)
	s.sign = imod(rand(), 2)
	self.star[k] = s
end

function M.event(self, ctx, arg, timer, ev)
	if arg == 0 then
		for k = 1, 6 do spawn(self, k, ctx) end
		self.count, self.rate, self.mode, self.timer, self.arrived, self.accel, self.time = 1, 1, 0, 0, 0, 0, 0
		self.on = true
	elseif arg == 2 then
		self.time = timer
		for k = 1, 6 do
			local s = self.star[k]
			do
				s.angle = 0
				s.ease = s16(s.pick * 2 + 0x30)
				for c = 1, 3 do s.start[c] = s.pos[c]; s.target[c] = s16(ev.other[c]) end
				local dx, dy, dz = s.target[1] - s.start[1], s.target[2] - s.start[2], s.target[3] - s.start[3]
				s.dist = s16(bust.math.sqrt0(s32(dx * dx + dy * dy + dz * dz)))   -- SquareRoot0 (0x801dc9d0)
				if s.dist < 1 then s.active = 0 end
				local t = timer ~= 0 and timer or 1
				self.accel = s16(idiv((s.dist - s.ease * t) * 2, t * t))
			end
		end
		self.mode = 1
	end
end

-- the velocity toward the hand plus the star's own circle (radius 4096 / radius_div, which grows to 12)
local function orbit_vel(s, dt, hp)
	if s.orbit_t < 0x201 and s.radius_div < 12 then s.orbit_t = 0; s.radius_div = s8(s.radius_div + dt) end
	local d = s.radius_div ~= 0 and s.radius_div or 1
	local a12 = s.angle & 0xfff
	s.orbit_t = s16(s.orbit_t + dt)
	local c, sn = idiv(sin(a12 + 0x400), d), idiv(sin(a12), d)
	local sa = s16(s.angle)
	local half = asr(sa - asr(sa, 31), 1) & 0xfff
	local s2, c2 = sin(half), sin(half + 0x400)
	local ax, nax, sg = s.axis, s.axis ~ 1, s.sign * -2 + 1
	local e = s.ease ~= 0 and s.ease or 1
	s.vel[1] = s16(idiv((hp[1] + (c * ax + sn * nax) * sg) - s.pos[1], e))
	s.vel[2] = s16(idiv((hp[2] + idiv(s2, d) * ax + idiv(c2, d) * nax) - s.pos[2], e))
	s.vel[3] = s16(idiv((hp[3] + (sn * ax + c * nax) * sg) - s.pos[3], e))
end

-- the flight, uniformly accelerated along the line, ended at the target
local function fly(self, s, dt)
	local acc, dist = self.accel, s.dist ~= 0 and s.dist or 1
	local d = { s.target[1] - s.start[1], s.target[2] - s.start[2], s.target[3] - s.start[3] }
	local old = { s.vel[1], s.vel[2], s.vel[3] }
	s.ease = s16(s.ease + acc * dt)
	for c = 1, 3 do s.vel[c] = s16(idiv(d[c] * s.ease, dist)) end
	for c = 1, 3 do s.pos[c] = s16(s.pos[c] + old[c] * dt + idiv(idiv(d[c] * acc, dist) * dt * dt, 2)) end
	local ex, ey, ez = s.pos[1] - s.start[1], s.pos[2] - s.start[2], s.pos[3] - s.start[3]
	if bust.math.sqrt0(s32(ex * ex + ey * ey + ez * ez)) >= s.dist then   -- SquareRoot0 (0x801dcc80)
		for c = 1, 3 do s.pos[c] = s.target[c] end
		s.active = 0
		self.arrived = self.arrived + dt
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	local any = false
	local hp = hand_pos(ctx)
	for k = 1, 6 do self.star[k].drawn = false end
	for k = 1, math.min(self.count, 6) do
		local s = self.star[k]
		if s.active > 0 then
			any = true
			s.drawn = true
			if self.mode == 0 then
				s.angle = u16(s.angle + s.angle_speed * dt)
				orbit_vel(s, dt, hp)
				local y = u16(s.pos[2]) + s.vel[2] * dt
				s.pos[2] = s16(y)
				if y & 0x8000 ~= 0 then s.pos[2] = 0 end
				s.pos[1] = s16(s.pos[1] + s.vel[1] * dt)
				s.pos[3] = s16(s.pos[3] + s.vel[3] * dt)
			else
				fly(self, s, dt)
				if s.pos[2] < 0 then s.pos[2] = 0; s.active = 0 end
			end
		end
	end
	self.timer = self.timer + self.rate * dt
	if s16(self.timer) > 0x1f and self.count < 6 then self.rate = self.rate + 1; self.timer = 0; self.count = self.count + 1 end
	self.on = any
end

-- the shared sheet's 48 x 48 star (0x58, 0x60), row 6, scale 0xb3, additive; drawn even after the frame that ended them
-- (the original draws inside the update): a billboard set (.claude/docs/engine/CONTENT.md "Retained objects") written after the
-- hooks that change them
local function show(self)
	for k = 1, 6 do
		local s = self.star[k]
		if s.drawn then bust.draw.billboard(self.set, k, s.pos[1], s.pos[2], s.pos[3], self.tex_u + 0x58, self.tex_v + 0x60, 0x30, 0x30, 0xb3, 0x80, 6)
		else bust.draw.billboard_off(self.set, k) end
	end
end

local event, frame = M.event, M.frame
function M.event(self, ctx, ...)
	if ctx.art then self.tex_u, self.tex_v = ctx.art.tex_u, ctx.art.tex_v end
	local r = event(self, ctx, ...)
	show(self)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self) end

function M.active(self)
	if self.on then return true end
	for k = 1, 6 do if self.star[k].drawn then return true end end
	return false
end

return M
