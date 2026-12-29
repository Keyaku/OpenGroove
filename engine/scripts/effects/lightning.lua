-- Two beams from the hands and sparks at the target (STRI's char_event_b 0x801db998 -> 0x801daae8, the beams 0x801da894;
-- the per-frame 0x801db9b8 -> 0x801daba0; the sparks 0x801da7f4, drawn with the EXE's billboard). params: hands (the two
-- hand nodes), cue (the burst's).
local s16, idiv, imod, rand = bust.math.s16, bust.math.idiv, bust.math.imod, bust.math.rand

local BEAMS, BOLTS = 20, 40

local M = {}

local function rnd_signed(n)   -- rand() % (2n) - n, 0 when rand() is 0 (0x801dc190)
	local r = n ~= 0 and rand() or 0
	return r ~= 0 and imod(r, 2 * n) - n or 0
end

local function rnd(n)          -- rand() % n, 0 when rand() is 0 (0x801dc1d8)
	local r = n ~= 0 and rand() or 0
	return r ~= 0 and imod(r, n) or 0
end

function M.init(self)
	self.beam, self.beam_drawn, self.bolt, self.bolt_drawn = {}, {}, {}, {}
	for i = 1, BEAMS do self.beam[i] = { state = 0 }; self.beam_drawn[i] = { state = 0, age = 0, a = { 0, 0, 0 }, b = { 0, 0, 0 } } end
	for i = 1, BOLTS do self.bolt[i] = { on = false }; self.bolt_drawn[i] = { on = false, frame = 0, size = 0, pos = { 0, 0, 0 } } end
	self.beams_set, self.bolts_set = bust.draw.bands(BEAMS, { width = 0x1200 }), bust.draw.billboards(BOLTS)
	self.beam_next, self.bolt_next = 1, 1
end

-- a beam out of hand `hand`, the next record of the ring
local function beam(self, ctx, hand, timer, other)
	local b = { state = 1, age = 0, timer = timer, burst = true, a = { 0, 0, 0 }, b = { 0, 0, 0 } }
	self.beam[self.beam_next] = b
	self.beam_next = self.beam_next % BEAMS + 1
	local node = self.params.hands[hand]
	local v = ctx.art.vec
	local x, y, z = bust.dancer.point(ctx.body.which, node, v[1][1], v[1][2], v[1][3])
	if x then b.a = { s16(x), s16(y), s16(z) } end
	x, y, z = bust.dancer.point(ctx.body.which, node, v[2][1], v[2][2], v[2][3])
	if x then b.b = { s16(x), s16(y), s16(z) } end
	b.target = { s16(other[1]), 1000, s16(other[3]) }
end

function M.event(self, ctx, arg, timer, ev)
	if not ctx.art then return nil end
	for hand = 1, 2 do beam(self, ctx, hand, 0x14, ev.other) end
end

local function bolt(self, pos, vel, size)
	self.bolt[self.bolt_next] = { on = true, frame = 0, pos = pos, vel = vel, size = size }
	self.bolt_next = self.bolt_next % BOLTS + 1
end

-- three frames drawn, then the timer; at its end the cue and three sparks at the target (two from the floor, one at its
-- height)
local function beam_frame(self, b, dt)
	if b.state == 1 then
		b.age = b.age + 1
		if b.age > 2 then b.state = 2 end
	end
	b.timer = b.timer - dt
	if b.timer >= 1 then return end
	if b.burst then
		bust.sound.cue(self.params.cue, -1)
		local t = b.target
		for k = 1, 3 do
			local pos, vel = {}, {}
			if k < 3 then
				pos[1] = (t[1] + rnd_signed(0x200)) * 0x1000
				pos[2] = 100   -- not shifted to 20.12: at the floor
				pos[3] = (t[3] + rnd_signed(0x200)) * 0x1000
				vel[1] = rnd_signed(0x1000) << 5
				vel[2] = rnd(0x1000) << 7
				vel[3] = rnd_signed(0x1000) << 5
			else
				pos[1] = (t[1] + rnd_signed(0x100)) * 0x1000
				pos[2] = (t[2] + rnd_signed(0x100)) * 0x1000
				pos[3] = (t[3] + rnd_signed(0x100)) * 0x1000
				vel[1] = rnd_signed(0x1000) << 7
				vel[2] = rnd_signed(0x1000) << 5
				vel[3] = rnd_signed(0x1000) << 7
			end
			bolt(self, pos, vel, 0x140)
		end
	end
	b.state = 0
end

-- The drawn records: what the draw reads of each beam and bolt, as it was before this frame moved it. Written in place:
-- a frame makes no table.
function M.frame(self, ctx, dt)
	for i = 1, BEAMS do
		local b, d = self.beam[i], self.beam_drawn[i]
		d.state = b.state
		if b.state ~= 0 then
			local a, e, da, de = b.a, b.b, d.a, d.b
			d.age = b.age
			da[1], da[2], da[3], de[1], de[2], de[3] = a[1], a[2], a[3], e[1], e[2], e[3]
			beam_frame(self, b, dt)
		end
	end
	for i = 1, BOLTS do
		local o, d = self.bolt[i], self.bolt_drawn[i]
		d.on = o.on
		if o.on then
			local p, dp = o.pos, d.pos
			d.frame, d.size = o.frame, o.size
			dp[1], dp[2], dp[3] = p[1], p[2], p[3]
			o.frame = o.frame + 1
			if o.frame < 4 then
				for _ = 1, dt do for c = 1, 3 do p[c] = p[c] + o.vel[c] end end
			else
				o.on = false
			end
		end
	end
end

local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end

-- the beams: a strip between the projected ends, widened across the screen direction by 0x1200 / otz, the palette row
-- its age; the sparks: the EXE's billboard, 16 x 16 from u 0x40 + 16 a frame
-- the beams (bands 0x1200 / otz wide at each end, u 0 to 0xc0 along, v 0 / 0x18 across, additive, row = the age) and
-- the bolts (the EXE's billboard, 16 x 16 cells from u 0x40, the art's row by frame), as they were before the frame moved
-- them: two sets (.claude/docs/engine/CONTENT.md "Retained objects") written after the hooks that change them
local ROWS = {}   -- the art's rows by side, from the event's art (not the state: the look-ahead copies that)
local NO_ROWS = { 0, 0, 0, 0 }
local function show(self)
	local rows = ROWS[self.side] or NO_ROWS
	for i = 1, BEAMS do
		local b = self.beam_drawn[i]
		if b.state == 1 then bust.draw.band(self.beams_set, i, b.a[1], b.a[2], b.a[3], b.b[1], b.b[2], b.b[3], 0, 0xc0, 0, 0x18, b.age, 1)
		else bust.draw.band_off(self.beams_set, i) end
	end
	for i = 1, BOLTS do
		local o = self.bolt_drawn[i]
		if o.on then
			bust.draw.billboard(self.bolts_set, i, idiv(o.pos[1], 4096), idiv(o.pos[2], 4096), idiv(o.pos[3], 4096), (o.frame * 0x10 + 0x40) & 0xff, 0,
				0x10, 0x10, o.size, 0x80, rows[(o.frame & 3) + 1])
		else bust.draw.billboard_off(self.bolts_set, i) end
	end
end

local event, frame = M.event, M.frame
function M.event(self, ctx, ...)
	if ctx.art then local r = ctx.art.rows ROWS[self.side] = { r[1], r[2], r[3], r[4] } end
	local r = event(self, ctx, ...)
	show(self)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self) end

function M.active(self)
	for i = 1, BEAMS do if self.beam[i].state ~= 0 or self.beam_drawn[i].state ~= 0 then return true end end
	for i = 1, BOLTS do if self.bolt[i].on or self.bolt_drawn[i].on then return true end end
	return false
end

return M
