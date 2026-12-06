-- A rain of drops over the other dancer that fall, bounce outward spinning and fade (PET's char_event_b 0x801daa94; the
-- per-frame 0x801dbc7c -> 0x801dae6c: the spawns 0x801db810 / 0x801dacb4, the drops falling 0x801db09c and bouncing
-- 0x801db498; drawn with the EXE's rotated billboard 0x80036c08; SYOW's 0x801db084 / 0x801dd020 the same). params: cue
-- (the bounce's), voice (the voice slot it restarts, + the side), size (the drops' scale).
local s16, u8, u16, idiv, imod, asr, rand, sin = bust.math.s16, bust.math.u8, bust.math.u16, bust.math.idiv, bust.math.imod, bust.math.asr, bust.math.rand, bust.math.sin

local ROWS = { 2, 6, 7 }   -- 0x801dbe48 (SYOW's 0x801dd560: the same)

local M = {}

local function blank_drop()
	return { active = false, mode = 0, fade = 0, row = 0, pos = { 0, 0, 0 }, d = { 0, 0, 0 }, vy = 0, div = 0, bounces = 0,
		angle = 0, spin = 0, dir = 0, bright = 0 }
end

function M.init(self)
	self.rain = {}
	for i = 1, 3 do
		local r = { drop = {}, on = false, done = false, voice = false, timer = 0, rate_angle = 0, voice_timer = 0, interval = 0,
			bounce_count = 0, t = 0, elapsed = 0 }
		for k = 1, 8 do r.drop[k] = blank_drop() end
		self.rain[i] = r
	end
	self.slot, self.on = 0, false
	self.set, self.tex_u, self.tex_v = bust.draw.billboards(24, { turned = true }), 0, 0
end

local function cue(self, ctx) bust.sound.cue(self.params.cue, self.params.voice + (ctx.side & 1)) end

-- a drop on a circle of 256 around the other dancer at its head's height + 0x6c0
local function spawn(r, k, target, other_pos)
	local rr = rand() & 0xffffffff
	local head = { 0, 0, 0 }
	if target then
		local x, y, z = bust.dancer.point(target.which, target.head, 0, 0, 0)
		if x then head = { x, y, z } end
	end
	local d = blank_drop()
	d.pos[1] = s16(asr((other_pos[1] * 0x1000 + sin((rr & 0xfff) + 0x400) * 0x100) * 0x10, 16))
	d.pos[2] = s16(head[2] + 0x6c0)
	d.pos[3] = s16(asr(other_pos[3] * 0x1000 + sin(rr & 0xfff) * 0x100, 12) - 0x200)
	d.div, d.bright = 0x100, 0x80
	d.row = ROWS[imod(rand(), 3) + 1]
	r.drop[k] = d
	return d
end

function M.event(self, ctx, arg, timer, ev)
	self.slot = imod(self.slot + (self.on and 1 or 0), 3)
	local r = self.rain[self.slot + 1]
	for k = 1, 8 do r.drop[k].active = false end
	spawn(r, 1, ctx.target, ev.other).active = true
	r.bounce_count, r.rate_angle, r.timer, r.done = 0, 0, 0, false
	r.interval, r.voice, r.voice_timer, r.elapsed, r.t, r.on = 0x400, true, 0, 0, timer, true
	self.on = true
end

local function drop_frame(self, ctx, r, d, dt)
	if d.mode == 0 then   -- falling
		local g = dt * 6
		d.pos[2] = s16(d.pos[2] - (d.vy * dt + ((dt * g) >> 1)))
		d.vy = s16(d.vy + g)
		if d.pos[2] < 1 then d.pos[2] = 0 end
		if d.pos[2] < 1 then
			cue(self, ctx)
			r.voice, r.voice_timer = true, 0
			r.bounce_count = u8(r.bounce_count + 1)
			local rr = rand() & 0xffffffff
			d.d[1] = s16(sin((rr & 0xfff) + 0x400))
			d.d[2] = s16(idiv(d.vy * 6, 10))
			d.vy = d.d[2]   -- one field: the bounce's upward speed (the capture)
			d.d[3] = s16(sin(rr & 0xfff))
			local dx = d.d[1]
			if dx == 0 then d.dir = s16(imod(rand(), 2) * -2 + 1) else d.dir = s16(idiv(dx, dx < 0 and -dx or dx)) end
			d.bounces = s16(d.bounces + 1)
			d.spin = s16(d.dir << 7)
			d.active = ((d.bounces >> 2) ~ 1) ~= 0
			d.mode = 1
		end
		return
	end
	-- bouncing outward, spinning
	d.pos[2] = s16(d.pos[2] + d.vy * dt + ((dt * dt * 6) >> 1))
	d.vy = s16(d.vy - dt * 6)
	if d.pos[2] < 0 then d.pos[2] = 0 end
	d.angle = s16(d.angle + d.spin * dt)
	local dv = d.div ~= 0 and d.div or 1
	d.pos[1] = s16(d.pos[1] + idiv(d.d[1], dv) * dt * 4)
	d.pos[3] = s16(d.pos[3] + idiv(d.d[3], dv) * dt * 4)
	if d.fade ~= 0 then   -- 0x801dba04
		d.bright = s16(d.bright - dt * 4)
		if d.bright < 1 then d.bright, d.active = 0, false end
	end
	if d.pos[2] < 1 then
		if not r.voice then
			cue(self, ctx)
			r.voice, r.voice_timer = true, 0
		elseif 0x1c - asr(sin(r.interval & 0xfff) * 3, 9) <= r.voice_timer then
			cue(self, ctx)
			r.voice_timer = 0
			local iv = u16(r.interval) + (r.bounce_count >> 3) * 0x100
			r.interval = s16(iv > 0x7ff and 0x800 or iv)
		end
		local before = d.bounces
		local avy = d.vy < 0 and -d.vy or d.vy
		d.div = s16(d.div + 0x80)
		d.bounces = s16(d.bounces + 1)
		d.d[2] = s16(idiv(avy * 7, 10))
		d.vy = d.d[2]
		d.spin = s16(idiv(d.dir << 6, before ~= 0 and before or 1))
		d.active = d.active and ((d.bounces >> 2) ~ 1) ~= 0
		if d.bounces > 0 then d.fade = 1 end
	end
end

function M.frame(self, ctx, dt)
	local other_pos = ctx.target and ctx.target.pos or { 0, 0, 0 }
	if not self.on then return end
	local on = 0
	for i = 1, 3 do
		local r = self.rain[i]
		if r.on then
			r.elapsed = r.elapsed + dt
			if r.elapsed >= r.t - 0x18 then
				r.voice_timer = s16(r.voice_timer + dt)
				local any = false
				for k = 1, 8 do if r.drop[k].active then any = true; drop_frame(self, ctx, r, r.drop[k], dt) end end
				r.timer = s16(r.timer + dt)
				if not r.done and asr(sin((r.rate_angle + 0x400) & 0xfff) * -10 + 0xe000, 12) <= r.timer then
					r.done = true   -- the next free drop, or done
					for k = 1, 8 do
						if not r.drop[k].active then spawn(r, k, ctx.target, other_pos).active = true; r.done = false; break end
					end
					r.rate_angle = s16(r.rate_angle + 0x92 > 0x400 and 0x400 or r.rate_angle + 0x92)
					r.timer = 0
				end
				if r.done and not any then r.on = false end
			end
			if r.on then on = on + 1 end
		end
	end
	if on == 0 then self.on, self.slot = false, 0 end
end

-- the drops: the effect texture's 64 x 26 cell (tex_u, tex_v + 0x38) turned by their angle, scale params.size, grey their
-- brightness, additive while they fade, else opaque; a turned billboard set (.claude/docs/engine/CONTENT.md "Retained objects")
-- written after the hooks that change them
local ADD, OPAQUE = { abr = 1 }, { abr = -1 }
local function show(self)
	for i = 1, 3 do
		local r = self.rain[i]
		local due = r.on and r.elapsed >= r.t - 0x18
		for k = 1, 8 do
			local d, n = r.drop[k], (i - 1) * 8 + k
			if due and d.active then
				bust.draw.billboard(self.set, n, d.pos[1], d.pos[2], d.pos[3], self.tex_u, self.tex_v + 0x38, 0x40, 0x1a, self.params.size, u8(d.bright),
					d.row, d.fade ~= 0 and ADD or OPAQUE)
				bust.draw.billboard_turn(self.set, n, d.angle)
			else
				bust.draw.billboard_off(self.set, n)
			end
		end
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

function M.active(self) return self.on end

return M
