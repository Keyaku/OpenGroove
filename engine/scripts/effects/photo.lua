-- A flash at the right hand, flown at the camera, then a photo on the screen that pulses and falls off, rocking (HIRO's
-- char_event_b 0x801db9d0 -> 0x801da834: argument 0 a flash, any other its trigger; the per-frame 0x801dbbbc -> 0x801da8b8 /
-- 0x801da91c). params: cue (the photo's), hand_parent, hand_default.
local s16, u8, idiv, imod, asr, sin = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.imod, bust.math.asr, bust.math.sin

local FLASH = { { 2400, 2000, 0 }, { -2400, 2000, 0 }, { 2400, -4000, 0 }, { -2400, -4000, 0 } }   -- 0x801dc4fc
local PHOTO = { { -56, -64 }, { 56, -64 }, { -56, 64 }, { 56, 64 } }                                  -- 0x801dc524

local M = {}

local function blank()
	return { on = false, phase = 0, count = 0, start = { 0, 0, 0 }, pos = { 0, 0, 0 }, vy = 0, rot = { 0, 0, 0, 0, 0, 0, 0, 0, 0 },
		view_space = false, angle = 0, angle2 = 0, scale = 0 }
end

function M.init(self)
	self.flash = { blank(), blank(), blank() }
	self.go = false   -- the next event's trigger
	self.set, self.corner = bust.draw.quads(3), {}
end

function M.event(self, ctx, arg)
	if arg ~= 0 then   -- the trigger, while one flash is on
		for i = 1, 3 do if self.flash[i].on then self.go = true; return nil end end
		return nil
	end
	for i = 1, 3 do
		if not self.flash[i].on then self.flash[i] = blank(); self.flash[i].on = true; return nil end
	end
end

local function point(b, node, x, y, z)
	local px, py, pz = bust.dancer.point(b.which, node, x, y, z)
	if not px then return { 0, 0, 0 } end
	return { px, py, pz }
end

local function flash_frame(self, ctx, f, dt)
	local b = ctx.body
	if f.phase == 0 then   -- at the hand: its rotation, and 5000 below it along the node's y
		local p = { 0, 0, 0 }
		if b then
			local node = bust.dancer.hand(b.which, self.params.hand_parent)
			if node == 0 then node = self.params.hand_default end
			p = point(b, node, 0, -5000, 0)
			local t = point(b, node, 0, 0, 0)
			local bx, by, bz = point(b, node, 4096, 0, 0), point(b, node, 0, 4096, 0), point(b, node, 0, 0, 4096)
			for r = 1, 3 do   -- the node's rotation (with its scale), columns from the unit axes
				f.rot[(r - 1) * 3 + 1] = s16(bx[r] - t[r])
				f.rot[(r - 1) * 3 + 2] = s16(by[r] - t[r])
				f.rot[(r - 1) * 3 + 3] = s16(bz[r] - t[r])
			end
		end
		for k = 1, 3 do f.pos[k] = p[k] * 0x1000 end
		f.view_space = false
		if self.go then f.phase = 1; self.go = false end
		return
	end
	if f.phase == 1 then   -- into view space, then flown at the camera over 30 ticks
		local vw = { 0, 0, 0 }
		if b then
			local x, y, z = bust.dancer.to_view(b.which, idiv(f.pos[1], 4096), idiv(f.pos[2], 4096), idiv(f.pos[3], 4096))
			if x then vw = { x, y, z } end
		end
		for k = 1, 3 do f.start[k] = vw[k] << 12 end
		f.view_space, f.count, f.angle, f.phase = true, 0x1e, 0, 2
	end
	if f.phase == 2 then
		for _ = 1, dt do
			f.angle = s16(imod(f.angle + 0x40, 0x1000))
			local kk = math.max(0x1e - f.count, 0)
			local u = math.min(idiv(kk * 0x800, 0x1c), 0x800)
			local sn = sin(u)
			f.count = f.count - 1
			f.pos[1] = f.start[1] + idiv(-f.start[1] * kk, 0x1e) - sn * 0x100
			f.pos[2] = f.start[2] + idiv(-f.start[2] * kk, 0x1e) - sn * 0x100
			f.pos[3] = f.start[3] + idiv((0x60 - f.start[3]) * kk, 0x1e)
		end
		if f.count < 1 then
			f.pos[1], f.pos[2] = 0x80, 0x8c   -- the screen point (player 2's copy's x; player 1's is 0x180, added in the draw)
			f.angle, f.count, f.scale = -200, 0x28, 0x1000
			bust.sound.cue(self.params.cue, -1)
			f.phase = 3
		end
	elseif f.phase == 3 then   -- the photo pulses
		f.scale = f.count > 0x23 and s16(asr(sin(((f.count - 0x23) * 0x199) & 0xfff), 3) + 0x1000) or 0x1000
		f.count = f.count - dt
		if f.count < 1 then f.scale, f.vy, f.angle2, f.phase = 0x1000, 0, 0, 4 end
	elseif f.phase == 4 then   -- and falls off the screen, rocking
		for _ = 1, dt do
			f.angle2 = s16(imod(f.angle2 + 0x60, 0x1000))
			f.pos[2] = f.pos[2] + asr(f.vy, 8)
			f.vy = f.vy + 0x40
			f.angle = s16(idiv(sin(f.angle2), 16) - 200)
			if f.pos[2] > 0x154 then f.on = false; break end
		end
	else
		f.on = false
	end
end

function M.frame(self, ctx, dt)
	for i = 1, 3 do if self.flash[i].on then flash_frame(self, ctx, self.flash[i], dt) end end
end

-- each flash's quad (one set, the flashes in order: the attack draw pairs its quads by their place): the white flash, the
-- hand's rotation of the corners at the position, through VIEW or in view space, flat, opaque; or the photo, in screen
-- pixels, rotated and scaled (x twice), on top of everything. Written after the hooks that change them (.claude/docs/engine/
-- CONTENT.md "Retained objects").
local ART = {}   -- the effect texture's origin by side, from the event's art (not the state: the look-ahead copies that)
local NO_ART = { tex_u = 0, tex_v = 0 }
local function show(self)
	local art = ART[self.side] or NO_ART
	for i = 1, 3 do
		local f = self.flash[i]
		if not f.on then bust.draw.quad_off(self.set, i)
		elseif f.phase < 3 then
			local w = self.corner
			for k = 1, 4 do
				local c = FLASH[k]
				for r = 0, 2 do
					w[(k - 1) * 3 + r + 1] = idiv(f.rot[r * 3 + 1] * c[1] + f.rot[r * 3 + 2] * c[2] + f.rot[r * 3 + 3] * c[3], 4096) + idiv(f.pos[r + 1], 4096)
				end
			end
			bust.draw.quad(self.set, i, w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], 0, 0, 0, 0, 0xff, 0, -1, true,
				f.view_space)
		else
			local c, sn = sin((f.angle & 0xfff) + 0x400), sin(f.angle & 0xfff)
			local xy = self.corner
			for k = 1, 4 do
				local x = idiv(PHOTO[k][1] * c - PHOTO[k][2] * sn, 4096)
				local y = idiv(PHOTO[k][1] * sn + PHOTO[k][2] * c, 4096)
				-- the record's x is the screen x, over the opponent: player 1's copy stores 0x180 (0x801dad54), player 2's 0x80
				-- (0x801de570; the corner sum 0x801dea7c)
				local base = self.side == 1 and 0 or 0x100
				xy[2 * k - 1] = s16(base + f.pos[1] + idiv(x * f.scale * 2, 4096))
				xy[2 * k] = s16(f.pos[2] + idiv(y * f.scale, 4096))
			end
			bust.draw.quad_screen(self.set, i, xy[1], xy[2], xy[3], xy[4], xy[5], xy[6], xy[7], xy[8], u8(art.tex_u), u8(0x70 + art.tex_u), u8(0x80 + art.tex_v),
				u8(0xfe + art.tex_v), 0x80, 1, -1, 0)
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

function M.active(self)
	for i = 1, 3 do if self.flash[i].on then return true end end
	return false
end

return M
