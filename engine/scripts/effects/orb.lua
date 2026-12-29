-- An orb summoned above the dancer and thrown at the other (FRIE's char_event_b 0x801dbc94; the per-frame 0x801dbf40 ->
-- 0x801dc1d0: 0x801dc2d4 the flight, 0x801dc3d0 the fade, 0x801dc4dc the draw). params: cue (the throw's).
local s16, sin, idiv, asr = bust.math.s16, bust.math.sin, bust.math.idiv, bust.math.asr

local M = {}

function M.init(self)
	self.on, self.mode = false, 0
	self.pos, self.start, self.delta = { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }
	self.size, self.amp, self.t, self.speed, self.reveal, self.age = 0, 0, 0, 0, 0, 0
	self.corner = { 0, 0, 0, 0 }
	self.cued = false
	self.draws, self.ndraws = { 0, 0, 0, 0 }, 0   -- the frame's draws, up to two: each its ABR and its row
	self.abr_bits = 0   -- the ABR bits the draws OR into the descriptor's tpage, kept for the round
	self.set = bust.draw.sprites(2, { bias = -0xc4 })
end

-- argument 1 summons the orb above the dancer, 3 throws it at the other; any argument is kept as the mode
function M.event(self, ctx, arg, timer, ev)
	local own, other = ev.own, ev.other
	self.mode = arg
	if arg == 1 then
		self.pos = { own[1], own[2] + 600, own[3] + 300 }
		self.on = true
		self.corner = { 0xff, 0xff, 0xff, 0xff }
		self.size, self.age, self.reveal = 0x80, 0, 0
	elseif arg == 3 then
		self.pos = { own[1], own[2] + 300, own[3] + 300 }
		self.speed = timer ~= 0 and idiv(0x400, timer) or 0x400
		for k = 1, 3 do self.delta[k] = other[k] - own[k]; self.start[k] = self.pos[k] end
		self.cued, self.t, self.amp, self.age = false, 0, 0x80, 0
	end
end

local function draw_call(self, abr, row)
	if abr ~= 0 then self.abr_bits = self.abr_bits | (abr - 1) end
	local n = self.ndraws
	if n < 2 then self.draws[2 * n + 1], self.draws[2 * n + 2], self.ndraws = abr, row, n + 1 end
end

-- the corners fade 16 a tick, the far pair 16 ticks after the near one; the orb ends when the far pair is out
local function fade(self, side, dt)
	local c = self.corner
	self.age = self.age + dt
	local first = side == 0 and 1 or 2
	local second = side == 0 and 2 or 1
	c[first] = c[first] - dt * 0x10
	c[first + 2] = c[first + 2] - dt * 0x10
	local later = c[second]
	if self.age > 0x10 then
		c[second] = c[second] - dt * 0x10
		c[second + 2] = c[second + 2] - dt * 0x10
		later = c[second]
	end
	if later < 0 then self.on = false end
	for k = 1, 4 do if c[k] < 0 then c[k] = 0 end end
end

function M.frame(self, ctx, dt)
	self.ndraws = 0
	if not self.on then return end
	if self.mode == 1 then
		self.reveal = math.min(self.reveal + dt * 2, 0x40)
		draw_call(self, 0, 1)
	elseif self.mode == 3 then
		if self.t == 0x400 then
			fade(self, ctx.side, dt)
			draw_call(self, 2, 1)
			draw_call(self, 3, 2)
		else
			if not self.cued then bust.sound.cue(self.params.cue, -1); self.cued = true end
			-- a quarter sine from the start to the other dancer, the size swelling with it
			self.t = self.t + self.speed * dt
			if self.t > 0x3ff then self.t = 0x400 end
			local sn = sin(self.t)
			for k = 1, 3 do self.pos[k] = self.start[k] + asr(sn * self.delta[k], 12) end
			self.size = ((sn * self.amp) >> 12) + 0x80
			draw_call(self, 0, 1)
		end
	end
end

-- a gouraud quad of the descriptor's 64 x 64 cell (u + 0 / 0x40 by the mode, v - 0x40; side 0 mirrored), the corners'
-- brightness its four colours, the ABR bits ORed in so far; OT otz - 0xc4: a sprite set (.claude/docs/engine/CONTENT.md "Retained
-- objects") written after the hooks that change it
local ART = {}   -- the effect texture's origin by side, from the event's art (not the state: the look-ahead copies that)
local NO_ART = { tex_u = 0, tex_v = 0 }
local function show(self, ctx)
	local art = ART[self.side] or NO_ART
	local n = self.ndraws
	if n > 0 then
		local u0 = art.tex_u + (self.mode == 1 and 0 or 0x40)
		local u1 = u0 + 0x3f
		local v0 = art.tex_v - 0x40
		local v1 = self.mode == 1 and art.tex_v - 0x41 + self.reveal or art.tex_v - 1
		local ya, yb = -1, 1
		if self.mode == 1 then ya, yb = 0, 2 end
		local ul, ur = u0, u1
		if ctx.side == 0 then ul, ur = u1, u0 end
		local c, d = self.corner, self.draws
		for k = 1, n do
			bust.draw.sprite(self.set, k, s16(self.pos[1]), s16(self.pos[2]), s16(self.pos[3]), idiv(self.size << 11, 5), self.reveal * self.size * 4,
				ul, ur, v0, v1, 0, d[2 * k], d[2 * k - 1] ~= 0 and self.abr_bits or -1, ya, yb)
			bust.draw.sprite_shades(self.set, k, c[1], c[2], c[3], c[4])
		end
	end
	for k = n + 1, 2 do bust.draw.sprite_off(self.set, k) end
end

local event, frame = M.event, M.frame
function M.event(self, ctx, ...)
	if ctx.art then ART[self.side] = { tex_u = ctx.art.tex_u, tex_v = ctx.art.tex_v } end
	local r = event(self, ctx, ...)
	show(self, ctx)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self, ctx) end

function M.active(self) return self.on or self.ndraws > 0 end

return M
