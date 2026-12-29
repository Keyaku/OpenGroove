-- Eight shots from the head at the other dancer, a cage of walls rising round it (and round its companion), then sparks
-- (ROBO's char_event_b 0x801daa1c; the per-frame 0x801dad30: the state 0x801daf14, the phases 0x801db35c: the shots
-- 0x801db150 / 0x801db5dc / 0x801db99c, the cage 0x801dbc68 / 0x801dbe00 / 0x801dc17c, the sparks 0x801dc3d0). params: cues
-- (the shots', the cage's, the sparks'), voice (the first of the side's three voice slots, + 3 for side 1), volume.
local s16, s32, u8, idiv, asr, sin, cos = bust.math.s16, bust.math.s32, bust.math.u8, bust.math.idiv, bust.math.asr, bust.math.sin, bust.math.cos

local M = {}

local function div0(a, b) return b ~= 0 and idiv(a, b) or 0 end

local function slot(self, ctx, k) return self.params.voice + 3 * (ctx.side & 1) + (k - 1) end
local function cue(self, ctx, k) bust.sound.cue(self.params.cues[k], slot(self, ctx, k)) end
local function voice(self, ctx, k, l, r) bust.sound.voice(slot(self, ctx, k), l, r) end

local function blank_rec()
	return { radius = 0, timer = 0, angle = 0, bright = 0, top = 0, base = 0, opos = { 0, 0, 0 }, spark_sub = 0, spark_frame = 0,
		spark_count = 0 }
end

local function blank_shot() return { pos = { 0, 0, 0 }, vel = { 0, 0, 0 }, bright = 0, age = 0, scale = 0, rot = { 0, 0, 0 } } end

function M.init(self)
	self.on, self.phase, self.state, self.drawn = false, 0, 0, 0
	self.shot = {}
	for k = 1, 8 do self.shot[k] = blank_shot() end
	self.first, self.count, self.t, self.vec = 0, 0, 0, { 0, 0, 0 }
	self.recs, self.rec = 0, { blank_rec(), blank_rec() }
	self.spark_scale, self.volume, self.cued, self.events = 0, 0, { false, false, false }, 0
	self.quads, self.sparks = bust.draw.quads(16), bust.draw.billboards(2)
	self.corner, self.px, self.pz = {}, {}, {}
end

-- shot k (0-based) from the head (the overlay's vector through the head node) at the other dancer, over t ticks, turned to
-- face its flight
local function shot(self, ctx, k)
	local s = self.shot[k + 1]
	local p = { 0, 0, 0 }
	local x, y, z = bust.dancer.point(ctx.body.which, ctx.body.head, self.vec[1], self.vec[2], self.vec[3])
	if x then p = { x, y, z } end
	local d = {}
	for c = 1, 3 do
		s.pos[c] = p[c]
		d[c] = (ctx.target and ctx.target.pos[c] or 0) - p[c]
		s.vel[c] = div0(d[c], self.t)
	end
	local dist = bust.math.sqrt0(s32((d[1] * d[1] + d[3] * d[3]) & 0xffffffff))
	local yaw, pitch = bust.math.ratan2(d[3], d[1]), bust.math.ratan2(d[2], dist)
	s.rot = { s16(-pitch), s16(0x400 - yaw), 0 }
end

function M.event(self, ctx, arg, timer, ev)
	if arg == 0 then self.on = true end
	if self.on then
		if ctx.art then local v = ctx.art.vec[1]; self.vec = { v[1], v[2], v[3] } end
		self.first, self.cued, self.phase, self.volume, self.state, self.count, self.t = 0, { false, false, false }, 1, self.params.volume, -1, 1, timer
		for k = 1, 8 do local s = blank_shot(); s.scale, s.bright = 0x960, 0x80; self.shot[k] = s end
		shot(self, ctx, 0)
		-- the records: the other dancer and, when out, its companion
		self.recs = ctx.companion and 2 or 1
		for k = 1, self.recs do
			local o = k == 2 and ctx.companion or ctx.target
			local r = self.rec[k]
			r.bright, r.timer, r.angle = 0x80, 0, 0
			r.top = o and o.home[2] or 0
			r.base = r.top
			r.radius = (k == 2 and ctx.companion.scale or ev.other_scale) * 4 + 200
			r.spark_sub, r.spark_frame, r.spark_count = 0, 4, 0
		end
		self.spark_scale = 0   -- set from the stage by the frame
	end
	-- a later attack cuts the earlier one's voices
	if self.events > 0 then for k = 1, 3 do voice(self, ctx, k, -1, -1) end end
	self.events = self.events + 1
end

function M.frame(self, ctx, dt)
	self.drawn = 0
	if not self.on then return end
	for k = 1, self.recs do
		local o = k == 2 and ctx.companion or (k == 1 and ctx.target or nil)
		if o then self.rec[k].opos = { o.pos[1], o.pos[2], o.pos[3] }; self.rec[k].base = o.home[2] end
	end
	if self.state == -1 and ctx.gate & 2 ~= 0 then self.state = 0 end
	local tg = ctx.target
	if self.state == 0 then self.state = 1
	elseif self.state == 1 then self.state = (tg and tg.flags & 0x80 ~= 0) and 2 or 3
	elseif self.state == 2 then
		if not tg or tg.countdown < 1 then self.on = false; for k = 1, 3 do voice(self, ctx, k, -1, -1) end end
	elseif self.state == 3 then self.on = false; voice(self, ctx, 1, -1, -1) end
	local recs = ctx.small and 1 or self.recs   -- a small world: record 0 only
	local vol = function(v) return idiv(v * 128, 127) end
	if self.phase == 1 then
		if self.count < 8 and self.shot[self.count].age > 3 then shot(self, ctx, self.count); self.count = self.count + 1 end
		if not self.cued[1] then cue(self, ctx, 1); self.cued[1] = true end
		for k = self.first, self.count - 1 do
			local s = self.shot[k + 1]
			s.age = s.age + dt
			if s.age > self.t then
				s.bright = s.bright - 32 * dt
				if s.bright < 0 then self.first = k + 1; s.bright = 0 end
			else
				s.scale = s.scale + 400 * dt
				for c = 1, 3 do s.pos[c] = s.pos[c] + s.vel[c] * dt end
			end
		end
		self.drawn = 1
		if self.first == 8 then self.phase = 2; voice(self, ctx, 1, -1, -1) end
	elseif self.phase == 2 then
		for k = 1, recs do
			local r = self.rec[k]
			r.timer = r.timer + dt
			r.angle = r.angle + 32 * dt
			if r.angle > 0x3ff then r.angle = 0x400; self.phase = 3 end
			r.top = r.base + asr(sin(r.angle & 0xfff) * 15, 4)
			if r.timer > 5 then r.bright = math.max(r.bright - 4 * dt, 0) end
		end
		self.drawn = 2
		if not self.cued[2] then
			cue(self, ctx, 2)
			voice(self, ctx, 2, vol(self.params.volume), vol(self.params.volume))
			self.cued[2] = true
		end
	elseif self.phase == 3 then
		if not self.cued[3] then cue(self, ctx, 3); self.cued[3] = true end
		self.spark_scale = ctx.small and 0x80 or 0xc0
		for k = 1, recs do
			local r = self.rec[k]
			r.spark_frame = r.spark_frame + 1
			if r.spark_frame == 0xd then
				r.spark_sub = r.spark_sub + 1
				if r.spark_sub == 4 then r.spark_sub = 0 end
				r.spark_frame = 4
				r.spark_count = r.spark_count + 1
			end
			if r.spark_count == 5 then self.phase = 4; voice(self, ctx, 3, -1, -1) end
		end
		self.drawn = 3
	end
	if self.phase > 1 then
		if self.rec[1].angle > 0x2ff then self.volume = math.max(self.volume - 6 * dt, 0) end
		voice(self, ctx, 2, vol(self.volume), vol(self.volume))
		if self.volume == 0 then voice(self, ctx, 2, -1, -1) end
	end
end

-- a quad through four world corners (RotTransPers4 + RotAverage4)
local SHOT_CORNERS = { { -0x40, 0x40 }, { 0x40, 0x40 }, { -0x40, -0x40 }, { 0x40, -0x40 } }
local SPARK_OFF = { { 0, 0 }, { 0x80, 0x80 }, { -0x80, -0x80 }, { -0x80, 0x80 }, { 0x80, -0x80 } }
local SPARK_OFF_SMALL = { 0x40, 0xc0, -0x40, 0xc0, -0x40 }
local SPARK_UV = { { 0x20, 0x18 }, { 0x60, 0x18 }, { 0xa0, 0x18 } }

-- one quad set for the shots (mode 1) or the cage's walls (mode 2), a billboard set for the sparks (mode 3), written after
-- the hooks that change them (.claude/docs/engine/CONTENT.md "Retained objects")
local ART = {}   -- the effect texture's origin by side, from the event's art (not the state: the look-ahead copies that)
local NO_ART = { tex_u = 0, tex_v = 0 }
local function show(self, ctx)
	local art = ART[self.side] or NO_ART
	local recs = ctx.small and 1 or self.recs
	local n = 0
	if self.drawn == 1 then   -- a 128 x 128 quad through RotMatrix(rot), the scale and the position; 32 x 32 texels
		for k = self.first, self.count - 1 do
			local s = self.shot[k + 1]
			local c = self.corner
			for i = 1, 4 do
				local wx, wy, wz = bust.math.rotate(s.rot[1], s.rot[2], s.rot[3], SHOT_CORNERS[i][1], SHOT_CORNERS[i][2], 0, s.scale)
				c[3 * i - 2], c[3 * i - 1], c[3 * i] = s.pos[1] + wx, s.pos[2] + wy, s.pos[3] + wz
			end
			n = n + 1
			bust.draw.quad(self.quads, n, c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10], c[11], c[12], art.tex_u, art.tex_u + 0x1f, art.tex_v,
				art.tex_v + 0x1f, u8(s.bright), 0, 1)
		end
	elseif self.drawn == 2 then   -- 8 walls on a circle round each body, palette row 3
		for rr = 1, recs do
			local r = self.rec[rr]
			local op = r.opos
			local px, pz = self.px, self.pz
			for k = 1, 8 do
				local ang = 0x200 * k
				px[k] = asr(cos(ang) * r.radius, 12) + op[1]
				pz[k] = asr(sin(ang) * r.radius, 12) + op[3]
			end
			px[9], pz[9] = px[1], pz[1]
			local top, base = s16(r.top), s16(r.base)
			for k = 1, 8 do
				n = n + 1
				bust.draw.quad(self.quads, n, s16(px[k]), top, s16(pz[k]), s16(px[k + 1]), top, s16(pz[k + 1]), s16(px[k]), base, s16(pz[k]), s16(px[k + 1]), base,
					s16(pz[k + 1]), art.tex_u, art.tex_u + 0x20, art.tex_v + 0x20, art.tex_v + 0x50, u8(r.bright), 3, 1)
			end
		end
	end
	for k = n + 1, 16 do bust.draw.quad_off(self.quads, k) end
	for rr = 1, 2 do   -- the EXE's billboard, 64 x 64, palette row = the frame
		local r = self.rec[rr]
		if self.drawn == 3 and rr <= recs and r.spark_sub < 3 then
			local op = r.opos
			local c = (r.spark_count >= 1 and r.spark_count <= 4) and r.spark_count or 0
			local y = ctx.small and r.base + SPARK_OFF_SMALL[c + 1] or op[2] + SPARK_OFF[c + 1][2]
			local uv = SPARK_UV[r.spark_sub + 1]
			bust.draw.billboard(self.sparks, rr, op[1] + SPARK_OFF[c + 1][1], y, op[3], uv[1], uv[2], 0x40, 0x40, self.spark_scale, 0x80, u8(r.spark_frame))
		else
			bust.draw.billboard_off(self.sparks, rr)
		end
	end
end

local event, frame = M.event, M.frame
function M.event(self, ctx, ...)
	if ctx.art then ART[self.side] = { tex_u = ctx.art.tex_u, tex_v = ctx.art.tex_v } end
	local r = event(self, ctx, ...)
	show(self, ctx)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self, ctx) end

function M.active(self) return self.on or self.drawn ~= 0 end

return M
