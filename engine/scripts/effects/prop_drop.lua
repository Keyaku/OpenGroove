-- A prop dropped on the other dancer (and its companion), a splash ring and bubbles, and a puff of smoke from the hand
-- (GAS's char_event_b 0x801dab1c; the per-frame 0x801dafcc: 0x801db530 the fall 0x801db650 and the prop 0x801db7a8, the
-- ring 0x801dbaa4 / 0x801dc1f8 / 0x801dc670, the bubbles 0x801dad04 / 0x801dbca4 / 0x801dc004, the state 0x801db360; the
-- smoke 0x801dc8e4 / 0x801dcb44 on a hand command). params: event (the argument that drops), land_cue, bubble_cue,
-- bubble_voice (+ the side), smoke_cmd, smoke_node.
local s16, u8, idiv, imod, asr, rand, sin, cos = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.imod, bust.math.asr, bust.math.rand, bust.math.sin, bust.math.cos

local M = {}


local function blank_rec()
	local r = { scale = 0, yscale = 0, landed = false, x = 0, y = 0, z = 0, vy = 0, timer = 0, ring_timer = 0, ring_bright = 0,
		ring_h = 0, ring_vel = 0, ring_r2 = 0, ring_vext = 0, bub = {}, bub_first = 0, bub_count = 0, drew_ring = false,
		drew_bubbles = false, opos = { 0, 0, 0 }, base = 0, dancer = -1 }
	for i = 1, 4 do r.bub[i] = { pos = { 0, 0, 0 }, vx = 0, vy = 0, scale = 0, age = 0 } end
	return r
end

function M.init(self)
	self.on, self.state, self.delay, self.elapsed, self.bub_cued, self.bub_t, self.recs = false, 0, 0, 0, false, 0, 0
	self.rec = { blank_rec(), blank_rec() }
	self.smoke, self.puff, self.puff_first, self.puff_count = 0, {}, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }
	for g = 1, 4 do
		self.puff[g] = {}
		for i = 1, 8 do self.puff[g][i] = { pos = { 0, 0, 0 }, vel = { 0, 0, 0 }, bright = 0, scale = 0, age = 0, frame = 0 } end
	end
	self.prop_on, self.prop2_on = false, false
	self.rings, self.bubs = {}, {}
	for rr = 1, 2 do self.rings[rr] = bust.draw.quads(8, { bias = -500, floor1 = true }); self.bubs[rr] = bust.draw.billboards(4) end
	self.smoke_set = bust.draw.billboards(32)
	self.inn, self.ou = {}, {}
end

function M.event(self, ctx, arg, timer, ev)
	if arg ~= self.params.event then return nil end
	self.delay = timer - 0x10
	self.on = true
	self.recs = ctx.companion and 2 or 1
	for k = 1, self.recs do
		local o = k == 2 and ctx.companion or ctx.target
		local rc = self.rec[k]
		rc.dancer = o and o.dancer or -1
		local od = (rc.dancer >= 0 and rc.dancer < 14) and rc.dancer or 0
		rc.yscale = ctx.art and ctx.art.tab[od + 1] * 4 or 0x1000
		rc.scale = k == 2 and ctx.companion.scale or ev.other_scale
		rc.base = o and o.home[2] or 0
		rc.vy, rc.timer, rc.y = 0, 0, rc.base + 0x1000
		rc.ring_timer, rc.ring_bright, rc.ring_h = 0, 0x80, rc.base
		rc.ring_vel, rc.ring_r2, rc.ring_vext = rc.scale * 2, rc.scale * 4 + 100, 0x1f
		rc.landed = false
	end
	self.elapsed, self.state, self.bub_cued, self.bub_t = 0, -1, false, 0
end

-- the bubbles' start: the body's head node translation plus its matrix's column 1 x (1, 2, -2), and the target's offset
local function head(o)
	local t, c = { 0, 0, 0 }, { 0, 0, 0 }
	if o then
		local x, y, z = bust.dancer.point(o.which, o.head, 0, 0, 0)
		if x then t = { x, y, z } end
		x, y, z = bust.dancer.point(o.which, o.head, 0, 4096, 0)
		if x then c = { x, y, z } end
	end
	local out = { t[1] + (c[1] - t[1]), t[2] + (c[2] - t[2]) * 2, t[3] - (c[3] - t[3]) * 2 }
	if o then for k = 1, 3 do out[k] = out[k] + o.head_offset[k] end end
	return out
end

local function bubbles_start(rc, o)
	for i = 1, 4 do
		local r = rand()
		local b = rc.bub[i]
		b.vy, b.age = 6, 0
		b.vx = 0xc - s16(imod(r, 0x19))
		b.scale = (rc.scale >> 1) + 0x14 - 5 * (i - 1)
	end
	rc.bub[1].pos = head(o)
	rc.bub_first, rc.bub_count = 0, 1
end

local function drop_frame(self, ctx, dt)
	for k = 1, 2 do self.rec[k].drew_ring, self.rec[k].drew_bubbles = false, false end
	self.prop_on, self.prop2_on = false, false
	bust.dancer.prop(false)
	bust.dancer.prop2(false)
	if not self.on then return end
	self.elapsed = self.elapsed + dt
	if self.elapsed <= self.delay then return end
	local bodies = { ctx.target, ctx.companion }
	for k = 1, self.recs do
		local rc, o = self.rec[k], bodies[k]
		if o then rc.opos = { o.pos[1], o.pos[2], o.pos[3] } end
		if rc.landed then
			rc.timer = rc.timer + dt
			if rc.ring_bright > 0 then
				rc.ring_timer = rc.ring_timer + dt
				local dec = (rc.scale >> 3) * dt
				rc.ring_vel = math.max(rc.ring_vel - dec, 0)
				rc.ring_h = rc.ring_h + dt * (rc.ring_vel + (dec >> 1))
				rc.ring_r2 = rc.ring_r2 + 100 + rc.scale * dt
				if rc.ring_timer > 5 then
					rc.ring_bright = math.max(rc.ring_bright - 16 * dt, 0)
					rc.ring_vext = math.min(rc.ring_vext + 4 * dt, 0x3f)
				end
				rc.drew_ring = true
			end
			if rc.timer > 0x20 then   -- counted in frames
				if rc.bub_count < 4 and rc.bub[rc.bub_count].age > 8 then rc.bub[rc.bub_count + 1].pos = head(o); rc.bub_count = rc.bub_count + 1 end
				for i = rc.bub_first, rc.bub_count - 1 do
					local b = rc.bub[i + 1]
					if b.age < 0x11 then
						b.pos[2] = b.pos[2] + b.vy
						if (b.age >> 1) == 0 then b.pos[1] = b.pos[1] + b.vx end
					else
						rc.bub_first = i + 1
					end
					b.age = b.age + 1
				end
				if rc.bub_first == 4 then bubbles_start(rc, o) end
				-- the cue again past 0x20 ticks or on a 1-in-32 rand() (the timer gains dt per record)
				self.bub_t = self.bub_t + dt
				if not self.bub_cued then
					bust.sound.cue(self.params.bubble_cue, self.params.bubble_voice + (ctx.side & 1))
					self.bub_cued = true
				end
				if self.bub_t > 0x20 or (rand() & 0x1f) == 0 then self.bub_cued, self.bub_t = false, 0 end
				rc.drew_bubbles = true
			end
		else
			rc.vy = rc.vy + 32 * dt
			rc.y = rc.y - dt * (rc.vy + 16 * dt)
			rc.x, rc.z = rc.opos[1], rc.opos[3]
			if rc.y < rc.base then
				rc.y, rc.landed = rc.base, true
				bust.dancer.pin(k - 1, 1)   -- the body is not steered home
				for j = 1, self.recs do bubbles_start(self.rec[j], bodies[j]) end   -- every record's
			end
		end
		-- record 0's prop, record 1's the second copy
		local add = ctx.small and 600 or (o and o.prop_scale_add ~= 0) and o.prop_scale_add or 0xe6
		local sx = rc.scale * 0xc + add
		if k == 2 then self.prop2_on = true; bust.dancer.prop2(true, rc.x, rc.y, rc.z, sx, rc.yscale, sx)
		else self.prop_on = true; bust.dancer.prop(true, rc.x, rc.y, rc.z, sx, rc.yscale, sx) end
	end
	local tg = ctx.target
	if self.state == -1 and ctx.gate & 2 ~= 0 then self.state = 0 end
	if self.state == 0 then self.state = 1
	elseif self.state == 1 then
		bust.sound.cue(self.params.land_cue, -1)
		self.state = (tg and tg.flags & 0x80 ~= 0) and 2 or 3
	elseif self.state == 2 then
		if not tg or tg.countdown < 1 then self.on = false; for k = 1, self.recs do bust.dancer.pin(k - 1, 2) end end
	elseif self.state == 3 then
		self.on = false
		for k = 1, self.recs do bust.dancer.pin(k - 1, 2) end
	end
end

-- group g's 8 puffs at the smoke node through the offset points[g], each flying along -y (groups 1, 2) or -z (3, 4) turned
-- by three random angles, at (rand() >> 10) + CH / 2
function M.hand(self, ctx, cmd)
	if cmd ~= self.params.smoke_cmd then return end
	self.smoke = 1
	local scale = ctx.body and ctx.body.scale or 0x84
	for g = 1, 4 do
		local p = { 0, 0, 0 }
		if ctx.art then
			local v = ctx.art.points[g]
			local x, y, z = bust.dancer.point(ctx.body.which, self.params.smoke_node, v[1], v[2], v[3])
			if x then p = { x, y, z } end
		end
		for i = 1, 8 do
			local f = self.puff[g][i]
			f.pos = { p[1], p[2], p[3] }
			f.bright, f.scale = 0x80, scale
			local k = (rand() >> 10) + (f.scale >> 1)
			local ang = {}
			for c = 1, 3 do ang[c] = s16(asr(0x4000 - rand(), 7)) end
			local dx, dy, dz
			if g < 3 then dx, dy, dz = bust.math.rotate_xyz(ang[1], ang[2], ang[3], 0, -4096, 0)
			else dx, dy, dz = bust.math.rotate_xyz(ang[1], ang[2], ang[3], 0, 0, -4096) end
			f.vel = { dx * k, dy * k, dz * k }
			f.age, f.frame = 0, 0
		end
		self.puff_first[g], self.puff_count[g] = 0, 1
	end
end

-- while the run counter is 1: each live puff moves (vel >> 12) and slows by (CH / 2 - 6) / (CH / 2), ages, takes the cell
-- age / 4 (up to 15), fades by 2 a tick and, CH above 100, grows a unit a tick; one more puff a frame; a group spent bumps
-- the counter (the smoke stops)
local function smoke_frame(self, ctx, dt)
	if self.smoke ~= 1 then return end
	local ch = ctx.body and ctx.body.scale or 0x84
	local half = (ch >> 1) ~= 0 and (ch >> 1) or 1
	for g = 1, 4 do
		for i = self.puff_first[g], self.puff_count[g] - 1 do
			local f = self.puff[g][i + 1]
			for c = 1, 3 do f.pos[c] = f.pos[c] + asr(f.vel[c], 12); f.vel[c] = idiv(f.vel[c] * (half - 6), half) end
			f.age = f.age + dt
			f.frame = math.min(idiv(f.age, 4), 15)
			f.bright = f.bright - 2 * dt
			if ch > 100 then f.scale = f.scale + dt end
			if f.bright < 0 then f.bright = 0; self.puff_first[g] = i + 1 end
		end
		self.puff_count[g] = math.min(self.puff_count[g] + 1, 8)
	end
	for g = 1, 4 do if self.puff_first[g] == 8 then self.smoke = self.smoke + 1 end end
	if self.smoke == 4 then self.smoke = 0 end
end

function M.frame(self, ctx, dt)
	drop_frame(self, ctx, dt)
	smoke_frame(self, ctx, dt)
end

-- per record its ring (8 quads from the outer ring at the height to the inner on the floor, palette row 15, OT - 500 and
-- at least 1) and its bubbles (the EXE's billboard, 32 x 32, palette row 14), then the smoke (the shared sheet's cells, row
-- 11): sets in that order (the attack draw pairs its quads by their place), written after the hooks that change them
-- (.claude/docs/engine/CONTENT.md "Retained objects")
local ART = {}   -- the effect texture's origin and cells by side, from the event's art (not the state: the look-ahead copies that)
local NO_ART = { tex_u = 0, tex_v = 0, cells = {} }
local function show(self)
	local art = ART[self.side] or NO_ART
	for rr = 1, 2 do
		local rc, ring, bub = self.rec[rr], self.rings[rr], self.bubs[rr]
		local on = rr <= self.recs
		if on and rc.drew_ring then
			local r1 = rc.scale * 4 + 200
			local inn, ou = self.inn, self.ou
			for k = 1, 8 do
				local ang = 0x200 * k
				inn[2 * k - 1], inn[2 * k] = asr(cos(ang) * r1, 12) + rc.opos[1], asr(sin(ang) * r1, 12) + rc.opos[3]
				ou[2 * k - 1], ou[2 * k] = asr(cos(ang) * rc.ring_r2, 12) + rc.opos[1], asr(sin(ang) * rc.ring_r2, 12) + rc.opos[3]
			end
			inn[17], inn[18], ou[17], ou[18] = inn[1], inn[2], ou[1], ou[2]
			local h, b = s16(rc.ring_h), s16(rc.base)
			local u0, u1, v0, v1 = u8(art.tex_u - 0x52), u8(art.tex_u - 0x33), art.tex_v, u8(art.tex_v + rc.ring_vext)
			for k = 1, 8 do
				bust.draw.quad(ring, k, s16(ou[2 * k - 1]), h, s16(ou[2 * k]), s16(ou[2 * k + 1]), h, s16(ou[2 * k + 2]), s16(inn[2 * k - 1]), b, s16(inn[2 * k]),
					s16(inn[2 * k + 1]), b, s16(inn[2 * k + 2]), u0, u1, v0, v1, u8(rc.ring_bright), 15, 1)
			end
		else
			for k = 1, 8 do bust.draw.quad_off(ring, k) end
		end
		for i = 0, 3 do
			local b = rc.bub[i + 1]
			if on and rc.drew_bubbles and i >= rc.bub_first and i < rc.bub_count then
				bust.draw.billboard(bub, i + 1, b.pos[1], b.pos[2], b.pos[3], u8(art.tex_u - 0x3e), u8(art.tex_v - 0x60), 0x20, 0x20, b.scale, 0x80, 14)
			else
				bust.draw.billboard_off(bub, i + 1)
			end
		end
	end
	for g = 1, 4 do
		for i = 0, 7 do
			local n = (g - 1) * 8 + i + 1
			local f = self.puff[g][i + 1]
			local c = art.cells[(f.frame & 15) + 1]
			if self.smoke >= 1 and i >= self.puff_first[g] and i < self.puff_count[g] and c then
				bust.draw.billboard(self.smoke_set, n, f.pos[1], f.pos[2], f.pos[3], c[1], c[2], c[3], c[4], f.scale, u8(f.bright), 11, true)
			else
				bust.draw.billboard_off(self.smoke_set, n)
			end
		end
	end
end

local event, frame, hand_hook = M.event, M.frame, M.hand
-- the art, from whichever call brings it first: the smoke's hand command comes before the round's first attack
local function keep_art(self, ctx)
	if not ctx.art then return end
	local cells = {}
	for k, c in ipairs(ctx.art.cells) do cells[k] = { c[1], c[2], c[3], c[4] } end
	ART[self.side] = { tex_u = ctx.art.tex_u, tex_v = ctx.art.tex_v, cells = cells }
end
-- a round's effect starts without the round before's art
local init = M.init
function M.init(self, ...)
	ART[self.side] = nil
	return init(self, ...)
end
function M.event(self, ctx, ...)
	keep_art(self, ctx)
	local r = event(self, ctx, ...)
	show(self)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self) end
function M.hand(self, ctx, cmd)
	if cmd == self.params.smoke_cmd then keep_art(self, ctx) end
	hand_hook(self, ctx, cmd)
	show(self)
end

function M.active(self) return self.on or self.prop_on or self.prop2_on or self.smoke == 1 end

return M
