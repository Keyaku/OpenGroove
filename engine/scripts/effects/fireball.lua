-- A fireball that swells at the dancer, flies up, comes down on the other and lands in a ring of fire with flames (HEAT's
-- char_event_b 0x801dc720 -> 0x801daa88; the per-frame 0x801dc864 -> 0x801dac9c: the balls 0x801dae10, the rings
-- 0x801db6c4 / 0x801db728, the flames 0x801dbcac / 0x801dbda0). params: cue (the start's).
local s16, u8, idiv, imod, rand, sin, cos = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.imod, bust.math.rand, bust.math.sin, bust.math.cos

local BALLS, RINGS, SPARKS = 3, 3, 72

local M = {}

local function rnd_signed(n) local r = n ~= 0 and rand() or 0; return r ~= 0 and imod(r, 2 * n) - n or 0 end
local function rnd(n) local r = n ~= 0 and rand() or 0; return r ~= 0 and imod(r, n) or 0 end
local function div0(a, b) return b ~= 0 and idiv(a, b) or 0 end

-- the records are made once with every field and written in place (.claude/docs/engine/RESOURCES.md item 7)
function M.init(self)
	self.ball, self.ball_drawn, self.ring, self.spark = {}, {}, {}, {}
	for i = 1, BALLS do
		self.ball[i] = { on = false, phase = 0, t = 0, left = 0, frame = 0, low = false, flip = false, bright = 0, w = 0, h = 0, w_to = 0, h_to = 0,
			ease = 0, pos = { 0, 0, 0 }, target = { 0, 0, 0 }, intensity = 0 }
		self.ball_drawn[i] = { on = false, phase = 0, frame = 0, low = false, flip = false, bright = 0, w = 0, h = 0, pos = { 0, 0, 0 } }
	end
	for i = 1, RINGS do
		self.ring[i] = { on = false, age = 0, intensity = 0, bright = 0, rise = 0, v_ext = 0, radius = 0, height = 0, x = 0, z = 0 }
	end
	for i = 1, SPARKS do
		self.spark[i] = { on = false, state = 0, frame = 0, bright = 0, v_ext = 0, size = 0, mirror = false, pos = { 0, 0, 0 }, vel = { 0, 0, 0 } }
	end
	self.balls, self.rings, self.flames = bust.draw.sprites(BALLS), bust.draw.quads(RINGS * 8, { bias = -500 }), bust.draw.sprites(SPARKS, { mx = 3, dx = 4 })
	self.inner, self.outer = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }   -- a ring's 8 corners, x and z
end

-- the first free fireball
function M.event(self, ctx, arg, timer, ev)
	local own, other = ev.own, ev.other
	for i = 1, BALLS do
		local b = self.ball[i]
		if not b.on then
			local ground = ctx.target and ctx.target.beam_ground
			b.on, b.phase, b.t, b.left, b.frame, b.low, b.flip = true, 0, timer, idiv(timer, 4), 0, false, false
			b.bright, b.w, b.h, b.w_to, b.h_to, b.ease = 0x80000, 1, 1, 500, 600, 15
			local pos, target = b.pos, b.target
			pos[1], pos[2], pos[3] = s16(own[1]), ctx.small and s16(own[2] - 0x80) or 0, s16(own[3])
			target[1], target[2], target[3] = s16(other[1]), (ctx.small and not ground) and s16(other[2]) or 0, s16(other[3])
			b.intensity = ev.other_scale
			return self.params.cue
		end
	end
	return nil
end

-- a flame at its `pos` (20.12) going its `vel`, two steps ahead
local function spark(s)
	s.on, s.state, s.frame, s.bright, s.v_ext, s.size = true, 0, 0, 0x80, 0x72, 0x78
	s.mirror = (rand() & 1) ~= 0
	local pos, vel = s.pos, s.vel
	for _ = 1, 2 do for k = 1, 3 do pos[k] = pos[k] + vel[k] end end
end

-- the landing: a ring of fire and 24 flames around the target
local function land(self, b)
	for i = 1, RINGS do
		local r = self.ring[i]
		if not r.on then
			r.on, r.age, r.intensity, r.bright, r.rise, r.v_ext = true, 0, b.intensity, 0x80, b.intensity * 2, 0x1f
			r.radius, r.height, r.x, r.z = b.intensity * 4 + 100, 0, b.target[1], b.target[3]
			break
		end
	end
	local made = 0
	for i = 1, SPARKS do
		local s = self.spark[i]
		if not s.on then
			local pos, vel = s.pos, s.vel
			pos[1] = (b.target[1] + rnd_signed(0x200)) * 0x1000
			made = made + 1
			pos[2] = b.target[2] + 100   -- not shifted to 20.12 like x and z: the flames start at the floor
			pos[3] = (b.target[3] + rnd_signed(0x200)) * 0x1000
			vel[1] = rnd_signed(0x1000) * 0x18
			vel[2] = rnd(0x1000) * 0x30
			vel[3] = rnd_signed(0x1000) * 0x18
			spark(s)
			if made > 0x17 then break end
		end
	end
end

local function ball_frame(self, b, dt)
	for _ = 1, dt do
		b.frame = b.frame + 1
		if b.frame > 13 then b.frame = 0 end
		b.w = b.w + div0(b.w_to - b.w, b.ease)
		b.h = b.h + div0(b.h_to - b.h, b.ease)
	end
	local ph = b.phase
	if ph == 0 then
		b.bright = b.bright + div0(0x80000, idiv(b.t, 4))
		if b.bright > 0x7ffff then b.bright = 0x80000 end
		b.left = b.left - dt
		if b.left < 1 then b.bright = 0x80000; b.left = idiv(b.t, 4) + idiv(b.t, 8); b.phase = 1 end
	elseif ph == 1 then
		b.left = b.left - dt
		if b.left > 0 then return end
		b.left = idiv(b.t, 16)
		b.phase = 2
	elseif ph == 2 then
		b.bright = b.bright - div0(0x80000, idiv(b.t, 16))
		if b.bright < 0x1000 then b.bright = 0 end
		b.left = b.left - dt
		if b.left < 1 then
			b.bright, b.left, b.flip = 0x80000, idiv(b.t, 8), true
			b.w, b.h, b.w_to, b.h_to, b.ease = 1500, 100, 300, 700, 3
			b.pos[2] = s16(b.pos[2] + 1000)
			b.phase = 3
		end
	elseif ph == 3 then
		b.bright = math.min(b.bright + 0x10000, 0xff000)
		b.left = b.left - dt
		b.pos[2] = s16(b.pos[2] + dt * 300)
		if b.left < 1 then
			b.w_to, b.w, b.h_to, b.h, b.flip = 300, 300, 900, 900, false
			local pos, target = b.pos, b.target
			pos[1], pos[2], pos[3] = target[1], s16(target[2] + idiv(b.t, 8) * 400), target[3]
			b.phase = 4
		end
	elseif ph == 4 then
		b.pos[2] = s16(b.pos[2] - dt * 200)
		if b.pos[2] <= b.target[2] then
			land(self, b)
			b.w, b.w_to, b.h_to, b.ease, b.low = 1000, 400, 100, 15, true
			b.pos[2] = b.target[2]
			b.phase = 5
		end
	elseif ph == 5 then
		b.bright = b.bright - div0(0x100000, idiv(b.t, 6))
		if idiv(b.bright, 4096) > 0 then return end
		b.phase = 6
	else
		b.on = false
	end
end

local function ring_frame(r, dt)
	local dec = (r.intensity >> 3) * dt
	r.age = r.age + dt
	r.rise = r.rise - dec
	if r.rise < 0 then r.rise = 0 end
	r.height = r.height + (r.rise + idiv(dec, 2)) * dt
	r.radius = r.radius + 100 + r.intensity * dt
	if r.age > 5 then
		r.bright = math.max(r.bright - dt * 0x10, 0)
		r.v_ext = math.min(r.v_ext + dt * 4, 0x3f)
	end
	if r.bright < 1 then r.on = false end   -- the original frees it after drawing it dark
end

local function spark_frame(s, dt)
	local k = 0
	while k < dt and s.on do
		s.frame = s.frame + 1
		if s.frame > 13 then s.frame = 0 end
		if s.state == 0 then
			s.vel[2] = s.vel[2] - 0x1000
			for i = 1, 3 do s.pos[i] = s.pos[i] + s.vel[i] end
			if s.pos[2] < 0 then s.pos[2] = 0; s.vel[2] = 0; s.state = 1 end
		elseif s.state == 1 then
			s.v_ext = u8(s.v_ext - 4)
			if s.v_ext < 0x40 then s.v_ext = 0x3f; s.state = 2 end
		elseif s.state == 2 then
			s.bright = u8(s.bright - 0x10)
			if s.bright >= 0x80 then s.bright = 0; s.state = 3 end
		else
			s.on = false
		end
		k = k + 1
	end
end

-- ball `b` as it stands, kept in `d` for the draw
local function keep_ball(d, b)
	d.on = b.on
	if not b.on then return end
	d.phase, d.frame, d.low, d.flip, d.bright, d.w, d.h = b.phase, b.frame, b.low, b.flip, b.bright, b.w, b.h
	local dp, bp = d.pos, b.pos
	dp[1], dp[2], dp[3] = bp[1], bp[2], bp[3]
end

function M.frame(self, ctx, dt)
	for i = 1, BALLS do
		keep_ball(self.ball_drawn[i], self.ball[i])   -- the fireball draws before it moves
		if self.ball[i].on then ball_frame(self, self.ball[i], dt) end
	end
	for i = 1, RINGS do if self.ring[i].on then ring_frame(self.ring[i], dt) end end
	for i = 1, SPARKS do if self.spark[i].on then spark_frame(self.spark[i], dt) end end
end

-- the balls (sprites standing on their point, or hanging from it when flipped: (w << 10) / 5 / otz by h x 0x1cc / otz, a
-- quarter of it in a small world before phase 4), the rings (8 quads from the outer ring at the height to the inner ring on
-- the floor, OT otz - 0x60 - 500: in front of the fireball's) and the flames (sprites 3 / 4 as wide, standing on their
-- point): three sets in that order, written after the hooks that change them (.claude/docs/engine/CONTENT.md "Retained objects")
local ART = {}   -- the effect texture's origin and frames by side, from the event's art (not the state: the look-ahead copies that)
local function show(self, ctx)
	local art = ART[self.side]
	if not art then return end
	for i = 1, BALLS do
		local b = self.ball_drawn[i]
		if b.on then
			local w, h = b.w, b.h
			if ctx.small and b.phase < 4 then w, h = idiv(w, 4), idiv(h, 4) end
			local vh = b.low and 0x3f or 0x72
			local uv = art.uv[b.frame + 1]
			local br = idiv(b.bright, 4096)
			local v0, v1, ya, yb = uv[2], uv[2] + vh, -1, 0
			if b.flip then v0, v1, ya, yb = uv[2] + vh, uv[2], 0, 1 end
			bust.draw.sprite(self.balls, i, b.pos[1], b.pos[2], b.pos[3], idiv(w << 10, 5), h * 0x1cc, uv[1], uv[1] + 0x1f, v0, v1, u8(br > 0xff and 0xff or br), 0,
				1, ya, yb)
		else bust.draw.sprite_off(self.balls, i) end
	end
	for i = 1, RINGS do
		local r = self.ring[i]
		if r.on then
			local inner, outer = self.inner, self.outer
			local ri = r.intensity * 4 + 200
			for k = 1, 8 do
				local ang = 0x200 * k
				inner[2 * k - 1], inner[2 * k] = r.x + s16(idiv(cos(ang) * ri, 4096)), r.z + s16(idiv(sin(ang) * ri, 4096))
				outer[2 * k - 1], outer[2 * k] = r.x + s16(idiv(cos(ang) * r.radius, 4096)), r.z + s16(idiv(sin(ang) * r.radius, 4096))
			end
			local hgt = s16(r.height)
			for k = 1, 8 do
				local k1 = k % 8 + 1
				bust.draw.quad(self.rings, (i - 1) * 8 + k, outer[2 * k - 1], hgt, outer[2 * k], outer[2 * k1 - 1], hgt, outer[2 * k1], inner[2 * k - 1], 0, inner[2 * k],
					inner[2 * k1 - 1], 0, inner[2 * k1], art.tex_u - 0x40, art.tex_u - 0x29, art.tex_v + 0x78, art.tex_v + 0x78 + r.v_ext, u8(r.bright), 1, 1)
			end
		else
			for k = 1, 8 do bust.draw.quad_off(self.rings, (i - 1) * 8 + k) end
		end
	end
	for i = 1, SPARKS do
		local f = self.spark[i]
		if f.on then
			local uv = art.uv[f.frame + 1]
			bust.draw.sprite(self.flames, i, idiv(f.pos[1], 4096), idiv(f.pos[2], 4096), idiv(f.pos[3], 4096), idiv(f.size << 10, 5), f.v_ext * f.size * 4,
				uv[1], uv[1] + 0x1f, uv[2], uv[2] + f.v_ext, f.bright, 0, 1, -1, 0, f.mirror)
		else bust.draw.sprite_off(self.flames, i) end
	end
end

local event, frame = M.event, M.frame
function M.event(self, ctx, ...)
	local art = ctx.art
	if art and not (ART[self.side] and ART[self.side].of == art) then   -- an art's table is one table for the round
		local uv = {}
		for k, e in ipairs(art.uv) do uv[k] = { e[1], e[2] } end
		ART[self.side] = { of = art, tex_u = art.tex_u, tex_v = art.tex_v, uv = uv }
	end
	local r = event(self, ctx, ...)
	show(self, ctx)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self, ctx) end

function M.active(self)
	for i = 1, BALLS do if self.ball[i].on or self.ball_drawn[i].on then return true end end
	for i = 1, RINGS do if self.ring[i].on then return true end end
	for i = 1, SPARKS do if self.spark[i].on then return true end end
	return false
end

return M
