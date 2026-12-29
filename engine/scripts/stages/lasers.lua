-- KITY's lasers and their sparks (f_801e1dc4, called from the frame function 0x801e303c after the bands; Ghidra of the
-- overlay, .claude/docs/decomp/overlay_stages.md "The lasers"):
--   * while the score tier is above 0, a sweep: two beams from the back wall (+-600, 2200, -5100) to a point on the floor
--     that swings over 10 frames from the angle 0x500 to 0 (x +-sin(a) x 2000, z -cos(a) x 3000), drawn as an additive
--     line (0, 0x80, 0xff) and an additive gouraud triangle to the beam's last point (0, 0, 0x80) / (0, 0, 0x20) / black;
--     the first sweep also spawns sparks at the beams' ends (4 a frame) and 5 at the sweep's end;
--   * the sparks (f_801e2618, 128 records): a delay, then 16 cells of the shared sheet (kyotu00, its palette row = the
--     cell) over their duration while they move, then a fade; additive billboards (0x80035b50);
--   * from tier 2, every 8 ticks, a falling sprite (f_801e2878 / f_801e2970, 128 records): from y 0x1068 down 10 a tick,
--     swaying on two sines, spinning; TIM 0's page with TIM 8's palette, a rotated additive billboard (0x80036c08).
-- params: cells (0x801e4b00: 16 x { u8 u, pad, u8 v, pad, s16 w, s16 h }), sprites (0x801e4b80: 4 cells as above, then
-- the cell index by kind x 2 + age >> 4 at +0x20, which reads on past the table as the original does), sheet (the shared
-- sheet's archive entry), image_tim / clut_tim. The beams (gouraud triangles with their bright edge), the sparks and the
-- falling sprites are retained sets the engine draws (.claude/docs/engine/CONTENT.md "Retained objects"), written after each frame.
local idiv, s16, u16, asr = bust.math.idiv, bust.math.s16, bust.math.u16, bust.math.asr

local M = {}

local SPARKS, SPRITES = 128, 128


local rsin = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096
local function rcos(a) return rsin(a + 0x400) end
local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end

-- f_801e2c30 / f_801e2c78: rand() % 2n - n and rand() % n, 0 when rand() gives 0 (the rand() is drawn either way)
local function srand(self, n) if n == 0 then return 0 end local r = self.rng:next() if r == 0 then return 0 end return r % (2 * n) - n end
local function urand(self, n) if n == 0 then return 0 end local r = self.rng:next() if r == 0 then return 0 end return r % n end

local function u8at(t, i) return t[i + 1] or 0 end
local function s16at(t, i) return s16((t[i + 1] or 0) | ((t[i + 2] or 0) << 8)) end
-- the cell at byte o of a table of cells: u, v, w, h
local function cell_at(t, o) return u8at(t, o), u8at(t, o + 2), s16at(t, o + 4), s16at(t, o + 6) end

function M.init(self, ctx)
	self.rng = bust.math.shared_rng() or bust.math.rng(1)
	self.state, self.angle, self.done, self.timer = 0, 0, false, 0
	self.prev = { { 0, 0, 0 }, { 0, 0, 0 } }
	self.beams = {}
	self.sparks, self.sprites = {}, {}
	-- the records are made once with every field (a table that gains fields later is laid out again each time)
	for i = 0, SPARKS - 1 do
		self.sparks[i] = { alive = false, on = false, cell = 0, fade = 0, scale = 0, timer = 0, dur = 0, marks = 0, pos = { 0, 0, 0 }, vel = { 0, 0, 0 } }
	end
	for i = 0, SPRITES - 1 do
		self.sprites[i] = { alive = false, fade = 0, age = 0, kind = 0, row = 0, scale = 0, spin = 0, ax = 0, az = 0, dax = 0, daz = 0, rx = 0, rz = 0,
			cx = 0, y = 0, cz = 0 }
	end
	-- what the sets show: a record is taken off once, when its spark, sprite or beam ends
	self.beam_on, self.spark_on, self.sprite_on = {}, {}, {}
	-- each beam's three points, written a frame of a sweep (self.beams lists the ones to draw)
	self.beam_pts = { { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } } }
	local p = self.params
	self.sheet = bust.vram.texture(p.sheet[1], p.sheet[2])
	self.sprite_tex = bust.vram.composed_texture(p.image_tim, p.clut_tim)
	-- the beams: the three points projected, drawn when none sets the error flag and the nearest is in the window, at the
	-- 0x80035b50 bin of the nearest; a triangle (0, 0, 0x80) / (0, 0, 0x20) / black and the line p0 -> p1 (0, 0x80, 0xff);
	-- the sparks: the EXE's billboard (0x80035b50), cell c of the shared sheet with its palette row c; the falling sprites:
	-- its turned billboard (0x80036c08) on two sines, TIM 0's page with TIM 8's palette
	self.beam_set = bust.scene.tris(2, { depth = "ot" })
	self.spark_set = bust.scene.billboards(SPARKS, { depth = "ot", otz = "floor" })
	self.sprite_set = bust.scene.billboards(SPRITES, { depth = "ot", turn = 0x10000, swing = true })
end

-- f_801e25d0: the first free spark, its state 0, its cell 0, its fade 0x80
local function new_spark(self)
	for i = 0, SPARKS - 1 do
		local s = self.sparks[i]
		if not s.alive then
			s.alive, s.on, s.cell, s.fade = true, false, 0, 0x80
			return s
		end
	end
	return nil
end

local function spark(self, x, z, scale, delay, dur, vx, vy, vz)
	local s = new_spark(self)
	if not s then return end
	s.scale, s.timer, s.dur = scale, delay, dur
	local pos, vel = s.pos, s.vel
	pos[1], pos[2], pos[3], vel[1], vel[2], vel[3] = x, 0, z, vx, vy, vz
	s.marks = 0
end

local function show(self)
	local p, scene = self.params, bust.scene
	local beam_set, beam_on = self.beam_set, self.beam_on
	for b = 1, 2 do
		local q = self.beams[b]
		if q then
			scene.tri(beam_set, b, q[1][1], q[1][2], q[1][3], q[2][1], q[2][2], q[2][3], q[3][1], q[3][2], q[3][3], "additive",
				0, 0, 0x80, 0, 0, 0x20, 0, 0, 0, 0, 0x80, 0xff)
			beam_on[b] = true
		elseif beam_on[b] then
			scene.tri_off(beam_set, b)
			beam_on[b] = false
		end
	end
	local set, on, sheet, cells = self.spark_set, self.spark_on, self.sheet, p.cells
	for i = 0, SPARKS - 1 do
		local s, n = self.sparks[i], i + 1
		if sheet ~= 0 and s.alive and s.on then
			local u, v, w, h = cell_at(cells, s.cell * 8)
			local pos, fade = s.pos, s.fade & 0xff
			if (s.marks or 0) <= 1 then   -- placed anew until its second move (a spawn: not blended before it)
				scene.billboard(set, n, pos[1], pos[2], pos[3], u, v, w, h, s.scale, s.cell, -1, sheet, "additive")
			else
				scene.billboard_at(set, n, pos[1], pos[2], pos[3])
				scene.billboard_cell(set, n, u, v, w, h)
				scene.billboard_row(set, n, s.cell)
			end
			scene.billboard_colour(set, n, fade, fade, fade)
			on[i] = true
		elseif on[i] then
			scene.billboard_off(set, n)
			on[i] = false
		end
	end
	set, on, cells = self.sprite_set, self.sprite_on, p.sprites
	local tex = self.sprite_tex
	for i = 0, SPRITES - 1 do
		local f, n = self.sprites[i], i + 1
		if tex ~= 0 and f.alive then
			local u, v, w, h = cell_at(cells, u8at(cells, 0x20 + (f.age >> 4) + f.kind * 2) * 8)
			local fade = f.fade & 0xff
			scene.billboard_at(set, n, 0, f.y, 0, f.spin, f.ax, f.az)
			scene.billboard_cell(set, n, u, v, w, h)
			scene.billboard_colour(set, n, fade, fade, fade)
			scene.billboard_show(set, n, true)
			on[i] = true
		elseif on[i] then
			scene.billboard_off(set, n)
			on[i] = false
		end
	end
end

function M.frame(self, ctx, dt)
	if dt == 0 then return end
	local beams = self.beams
	beams[1], beams[2] = nil, nil
	if self.state == 0 then
		if ctx.tier ~= 0 then self.state, self.angle = 1, 0x500 end
	elseif self.state < 3 then
		self.angle = s16(self.angle - 0x80)
		if self.angle < 1 then self.angle = 0 end
		local tx = trunc(rsin(self.angle) * 2000 / 4096)
		local tz = trunc(rcos(self.angle) * -3000 / 4096)
		for b = 0, 1 do
			local q, prev, x = self.beam_pts[b + 1], self.prev[b + 1], b == 0 and tx or -tx
			local p0, p1, p2 = q[1], q[2], q[3]
			p0[1], p0[2], p0[3] = b == 0 and 600 or -600, 0x898, -5100
			p1[1], p1[2], p1[3] = x, 0, tz
			-- the third point is the second of the frame before (the second itself at a sweep's first frame)
			if self.state == 1 then p2[1], p2[2], p2[3] = x, 0, tz else p2[1], p2[2], p2[3] = prev[1], prev[2], prev[3] end
			prev[1], prev[2], prev[3] = x, 0, tz
			beams[b + 1] = q
		end
		if self.state == 1 then self.state = 2 end
		if not self.done then
			for k = 0, 3 do
				local x = (k & 1) ~= 0 and -tx or tx
				local vx = srand(self, 0x3c)
				local vy = urand(self, 200)
				local vz = srand(self, 0x3c)
				spark(self, x, tz, 200, 0x1e, 0xf, vx, vy, vz)
			end
		end
		if self.angle < 1 then
			self.angle = 0
			if not self.done then
				for k = 0, 4 do
					local x = srand(self, 200) + trunc(rsin(0) * 2000 / 4096)
					local z = srand(self, 200) - trunc(rcos(0) * 3000 / 4096)
					local vx = srand(self, 0x1e)
					local vy = urand(self, 0x50)
					local vz = srand(self, 0x1e)
					spark(self, x, z, 500, k * 2 + 0x3c, 0x1e, vx, vy, vz)
				end
			end
			self.done, self.state = true, 0
		end
	end
	-- the sparks (f_801e2618)
	for i = 0, SPARKS - 1 do
		local s = self.sparks[i]
		if s.alive then
			if not s.on then
				s.timer = s16(s.timer - dt)
				if s.timer < 0 then s.on, s.cell, s.fade, s.timer = true, 0, 0x80, s.dur end
			else
				s.marks = (s.marks or 0) + 1
				local pos, vel = s.pos, s.vel
				pos[1], pos[2], pos[3] = s16(pos[1] + vel[1]), s16(pos[2] + vel[2]), s16(pos[3] + vel[3])
				if s.cell < 15 then
					local c = idiv((s.dur - s.timer) * 15, s.dur)
					s.cell = c < 0 and 0 or c > 15 and 15 or c
				else
					s.cell = 15
					s.fade = s16(s.fade - dt * 0x20)
					if s.fade < 0 then s.fade, s.alive = 0, false end
				end
				if s.timer > 0 then s.timer = s16(s.timer - dt); if s.timer < 1 then s.timer = 0 end end
			end
		end
	end
	-- the falling sprites: one every 8 ticks from tier 2 (f_801e2878), stepped by f_801e2970
	if ctx.tier > 1 then
		if self.timer < 1 then
			for i = 0, SPRITES - 1 do
				local f = self.sprites[i]
				if not f.alive then
					f.alive, f.fade, f.age = true, 0, 0
					f.kind = urand(self, 3)
					f.row = urand(self, 6)
					f.scale = urand(self, 0x32) + 0x32
					f.spin, f.ax, f.az = 0, 0, 0
					f.dax = 0x22 - urand(self, 0x44)
					f.daz = 0x22 - urand(self, 0x44)
					f.rx = urand(self, 300) + 200
					f.rz = urand(self, 300) + 200
					f.cx = srand(self, 0xdac)
					f.y = 0x1068
					f.cz = srand(self, 0xdac)
					if self.sprite_tex ~= 0 then   -- its record placed anew (the frame's step moves it below)
						local set, n = self.sprite_set, i + 1
						bust.scene.billboard(set, n, 0, f.y, 0, 0, 0, 0, 0, f.scale, f.row, -1, self.sprite_tex, "additive")
						bust.scene.billboard_swing(set, n, f.cx, f.cz, f.rx, f.rz)
						bust.scene.billboard_spawn(set, n, 0, f.y, 0, f.spin, f.ax, f.az)
					end
					break
				end
			end
			self.timer = 8
		else
			self.timer = self.timer - dt
		end
	end
	for i = 0, SPRITES - 1 do
		local f = self.sprites[i]
		if f.alive then
			f.age = (f.age + 1) & 0xff
			f.y = s16(f.y - dt * 10)
			if f.y < 0 then f.y = 0 end
			if f.y == 0 then
				f.fade = s16(f.fade - dt * 4)
				if f.fade < 1 then f.fade, f.alive = 0, false end
			else
				f.ax = s16(f.ax + f.dax * dt)
				f.az = s16(f.az + f.daz * dt)
				if f.fade < 0x80 then f.fade = s16(f.fade + dt * 8); if f.fade > 0x80 then f.fade = 0x80 end end
				f.spin = s16(f.spin + dt * 0x22)
			end
		end
	end
	show(self)
end


return M
