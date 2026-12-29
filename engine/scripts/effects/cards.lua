-- A card held, tossed, then dealt as three cards that drop on the other's head (PINK's char_event_b 0x801daf18:
-- argument 0 a card in the right hand, 2 tossed; the per-frame 0x801dc330 -> 0x801db3c8, the modes 0x801dc5ec: 0x801db524
-- held, 0x801db620 the toss and the deal, 0x801dba70 the drop, 0x801dbc9c the rest, 0x801dbd38 the fade; 0x801dbe1c the
-- card). params: cue (the toss's), bounce_cue, bounce_voice (the voice slot the bounce restarts, + the hand's slot).
local s16, u8, idiv, imod, rand = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.imod, bust.math.rand

local HAND_PARENT, HAND_DEFAULT = 17, 18     -- node 17's first child: 18 / 20 / 22 by the hand commands 4 / 5 / 6
local ROWS = { 1, 4, 2, 3 }                  -- each face's palette row (0x801dc5d8)
local DROP_DELAY = { 0, 12, 22 }             -- 0x801dc614
local FACE_UV = { { 128, 0 }, { 160, 0 }, { 192, 0 }, { 224, 0 } }   -- 0x801dc620

local M = {}

local function blank()
	return { active = false, mode = 0, kind = 0, pos = { 0, 0, 0 }, vy = 0, scale = 0, rot = { 0, 0, 0 }, bright = 0, abr = 0,
		row = 0, timer = 0 }
end

local function copy(c)
	local o = {}
	for k, v in pairs(c) do o[k] = type(v) == "table" and { v[1], v[2], v[3] } or v end
	return o
end

function M.init(self)
	self.hands = {}
	for h = 1, 2 do self.hands[h] = { card = { blank(), blank(), blank() }, t = 0, pool = { 0, 1, 2, 3 } } end
	self.slot, self.on = 0, false
	self.set, self.corner = bust.draw.quads(12, { upto = true }), {}
end

local function hand_point(ctx)
	local node = bust.dancer.hand(ctx.body.which, HAND_PARENT)
	if node == 0 then node = HAND_DEFAULT end
	local x, y, z = bust.dancer.point(ctx.body.which, node, 0, -4096, -4096)   -- the VECTOR (s32) at 0x801dc5dc / 0x801dc600
	if not x then return { 0, 0, 0 } end
	return { x, y, z }
end

-- deal one face out of the pool's first n
local function deal(h, c, n)
	local r = imod(rand(), n)
	c.kind = h.pool[r + 1]
	c.row = ROWS[(c.kind & 3) + 1]
	-- the rest shift down over it, the pool keeping its four bytes (0x801daf18 / 0x801db620: i < n - 1; the last deal, n 2, shifts none)
	if n > 2 then for i = r, n - 2 do h.pool[i + 1] = h.pool[i + 2] end end
end

local function tilt() return s16(imod(rand(), 2) * -0x200 + 0x100) end

function M.event(self, ctx, arg, timer)
	local cue = nil
	if arg == 0 then
		self.slot = (self.slot + (self.on and 1 or 0)) & 1
		local h = self.hands[self.slot + 1]
		local c = blank()
		h.card[1] = c
		c.active = true
		h.card[2].active, h.card[3].active = false, false
		c.pos = hand_point(ctx)
		c.rot[2], c.bright = 0x800, 0x80
		h.pool = { 0, 1, 2, 3 }
		deal(h, c, 4)
		c.mode, c.scale = 0, 0x800
	elseif arg == 2 then
		local h = self.hands[self.slot + 1]
		cue = self.params.cue
		h.t = timer
		h.card[1].vy, h.card[1].mode = 0x80, 1
		h.card[1].rot[3] = tilt()
	end
	self.on = true
	return cue
end

local function card_frame(self, ctx, slot, k, dt)
	local h = self.hands[slot + 1]
	local c = h.card[k]
	local m = c.mode
	if m == 0 then   -- held: at the hand
		c.pos = hand_point(ctx)
	elseif m == 1 then   -- tossed up: decelerating; after 3 ticks it deals three cards above the other's head
		local g, v = dt * dt * 6, c.vy * dt
		c.vy = c.vy - dt * 6
		c.pos[2] = c.pos[2] + v + (g >> 1)
		if c.vy < 0 then c.vy = 0 end
		c.timer = s16(c.timer + dt)
		if c.timer > 3 then
			h.t = h.t - c.timer
			c.timer, c.vy = 0, 0
			c.scale = c.scale << 3
			c.pos[2] = ((c.scale << 7) >> 12) + ((h.t * h.t * 0x40) >> 1)
			local head = { 0, 0, 0 }
			if ctx.target then
				local x, y, z = bust.dancer.point(ctx.target.which, ctx.target.head, 0, 0, 0)
				if x then head = { x, y, z } end
			end
			c.pos[1], c.pos[3] = head[1], head[3] + 0x200
			c.rot[2], c.mode = 0, 2
			local c1, c2 = copy(c), copy(c)
			h.card[2], h.card[3] = c1, c2
			c1.active, c2.active = true, true
			c1.pos[1], c1.pos[3], c1.rot[2] = head[1] - 0x200, head[3], 0xe00
			c1.rot[3], c1.timer = tilt(), 0
			deal(h, c1, 3)
			c2.pos[1], c2.pos[3], c2.rot[2] = head[1] + 0x200, head[3], 0x200
			c2.rot[3], c2.timer = tilt(), 0
			deal(h, c2, 2)
		end
	elseif m == 2 then   -- the drop, after the card's delay; at rest the bounce cue
		c.timer = s16(c.timer + dt)
		if c.timer < DROP_DELAY[k] then return end
		local v, g = c.vy * dt, dt * dt * 0x40
		c.vy = c.vy + dt * 0x40
		c.timer = DROP_DELAY[k]
		c.pos[2] = c.pos[2] - (v + (g >> 1))
		local rest = (c.scale << 7) >> 12
		if c.pos[2] <= rest then
			bust.sound.cue(self.params.bounce_cue, self.params.bounce_voice + slot)
			c.timer, c.mode, c.pos[2] = 0, 3, rest
		end
	elseif m == 3 then   -- the rest, then the fade
		c.timer = s16(c.timer + dt)
		if c.timer > 0x1f then c.abr, c.mode = 2, 4 end
	elseif m == 4 then
		c.bright = s16(c.bright - dt * 4)
		if c.bright <= 0 then c.bright, c.active = 0, false end
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	local any = false
	for slot = 0, 1 do
		for k = 1, 3 do
			local c = self.hands[slot + 1].card[k]
			if c.active then card_frame(self, ctx, slot, k, dt) end
			if self.hands[slot + 1].card[k].active then any = true end
		end
	end
	if not any then self.on, self.slot = false, 0 end
end

local CORNERS = { { -0x40, 0x80 }, { 0x40, 0x80 }, { -0x40, -0x80 }, { 0x40, -0x80 } }

-- a 128 x 256 quad (model units, before the card's scale) through RotMatrix(rot), the position and the scale; the front's
-- face cell or, turned away (NCLIP < 0), the back (u - 0x80, v + 0x40); 32 x 64 texels; drawn while (otz - 0x60) & 0xffffffff
-- is at most 0x1000. A quad set, two records a card (0x801dbd38 draws a card in mode 4 again, ABR 2, row 5), written after
-- the hooks that change them (.claude/docs/engine/CONTENT.md "Retained objects")
local ART = {}   -- the effect texture's origin by side, from the event's art (not the state: the look-ahead copies that)
local function card_quad(self, n, c, art, abr, row)
	local w = self.corner
	for k = 1, 4 do
		local wx, wy, wz = bust.math.rotate(c.rot[1], c.rot[2], c.rot[3], CORNERS[k][1], CORNERS[k][2], 0, c.scale)
		w[3 * k - 2], w[3 * k - 1], w[3 * k] = c.pos[1] + wx, c.pos[2] + wy, c.pos[3] + wz
	end
	local f = FACE_UV[(c.kind & 3) + 1]
	local u, v = art.tex_u + f[1], art.tex_v + f[2]
	bust.draw.quad(self.set, n, w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], u, u + 0x1f, v, v + 0x3f, u8(c.bright), row,
		abr ~= 0 and abr - 1 or -1)
	local bu, bv = art.tex_u - 0x80, art.tex_v + 0x40
	bust.draw.quad_back(self.set, n, bu, bu + 0x1f, bv, bv + 0x3f)
end

local NO_ART = { tex_u = 0, tex_v = 0 }
local function show(self)
	local art = ART[self.side] or NO_ART
	for slot = 0, 1 do
		for k = 1, 3 do
			local c = self.hands[slot + 1].card[k]
			local n = (slot * 3 + k - 1) * 2 + 1
			if c.active and not (c.mode == 2 and c.timer < DROP_DELAY[k]) then   -- not dropped yet: not drawn
				card_quad(self, n, c, art, c.abr, c.row)
				if c.mode == 4 then card_quad(self, n + 1, c, art, 3, 5) else bust.draw.quad_off(self.set, n + 1) end
			else
				bust.draw.quad_off(self.set, n)
				bust.draw.quad_off(self.set, n + 1)
			end
		end
	end
end

local event, frame = M.event, M.frame
function M.event(self, ctx, ...)
	if ctx.art then ART[self.side] = { tex_u = ctx.art.tex_u, tex_v = ctx.art.tex_v } end
	local r = event(self, ctx, ...)
	show(self)
	return r
end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self) end

function M.active(self) return self.on end

return M
