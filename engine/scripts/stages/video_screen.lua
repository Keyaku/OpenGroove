-- A video screen of live and pattern panels, glints round it, a lens flare toward a light, a cone of light from tier 2 and a
-- spinning ball (HIRO's: the screen f_801e2464 driven from 0x801e3bcc / 0x801e3f48, the glints billboard_draw 0x80036030,
-- the flare 0x801e3bcc's tail and f_801e3008, the cone, the ball 0x801e3f38; .claude/docs/decomp/overlay_stages.md "HIRO's screen").
-- Each time bit 9 of the tick counter flips the screen takes the mode (t >> 9) % 3, mode 2 becoming 3 three times in four:
-- 0 the last frame's band of a random half (a live feed), 1 a checkerboard, 2 a stripe, 3 a present dancer's colour.
-- params: node (the data node: the glints' 16 points, the screen's corners 16..19), ball (the node turned by the counter),
-- colours (the dancer id's colour, 0x801e4694), seed, cone_tier, light (the flare's light direction, 0x801e46c0) and points
-- (the sparkles' four, 4096 = 1), capture_y (the live band's first line in the original's screen: 0x4f PAL, 0x47 NTSC-U).
local s16, u8, idiv, imod, asr = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.imod, bust.math.asr

local M = {}

function M.init(self, ctx)
	local d = bust.mesh.node_vertices(self.params.node)
	self.on = d ~= nil
	self.points = d
	self.rng = bust.math.shared_rng() or bust.math.rng(self.params.seed)   -- the game's one rand()
	self.mode, self.pic_x, self.colour = 0, 0, 0
	self.cell = {}
	for k = 0, 14 do self.cell[k] = 0 end
	if self.on then M.make_sets(self) end
end

-- the glints: an additive 67 x 66 sprite of TIM 2 at each of the node's first 16 points (x 0x600 / 4096), half sizes
-- (0x43 x 0x100 x 0x20 / 5) / otz by (0x42 x 0x100 x 4) / otz, 0x160 slots nearer (billboard_draw's otz - 0x60 in the OT 0x100 slots back, 0x801e3ee4), none for a centre with the GTE's error flag;
-- the screen: record 1 the feed (mode 0), records 2..16 the 3 x 5 cells, quads of corners TL TR BL BR, grey 0x50 / 0x40 by
-- the frame's parity, black for an empty cell, at OT otz - 0x60, drawn while 0x60 <= otz < 0x1060 (RotTransPers4, the error
-- flag not tested)
function M.make_sets(self)
	local d = self.points
	local n = math.min(#d, 16)
	if n > 0 then
		self.glints = bust.scene.billboards(n, { bins = 0x160, otz = "int" })
		for i = 1, n do
			local v = d[i]
			bust.scene.billboard(self.glints, i, idiv(v[1] * 0x600, 4096), idiv(v[2] * 0x600, 4096), idiv(v[3] * 0x600, 4096), 0, 0, 0x43, 0x42, 0x100, 0, 2, 0,
				"additive")
		end
	end
	if #d < 20 then return end
	local p = {}
	for k = 1, 4 do
		local v = d[16 + k]
		p[k] = { s16(idiv(v[1] * 0x600, 4096)), s16(idiv(v[2] * 0x600, 4096)), s16(idiv(v[3] * 0x600, 4096)) }
	end
	self.screen = bust.scene.quads(16, { bins = 0x60, error = false })
	-- the flare: the camera's forward axis dotted with the light; past sqrt(dot) > 0xf00 a full-screen additive tile of
	-- (sqrt - 0xf00) / 2 and eight hexagonal sparkles of radius 0x4000 / otz (x by 1.6) in grey v / 4, at points of the
	-- params' four (the 32-bit arithmetic of 0x801e2f6c); the cone (from params.cone_tier): sixteen spokes through
	-- RotMatrix(0x100, t << 2, 0) of radius sin(t x 0x13) / 32 + 0x200, rings stepped down to the floor in fading yellow,
	-- and the floor spot, t the drawn time
	local L = self.params.points
	self.flare = bust.scene.flares(8, { light = self.params.light, threshold = 0xf00, radius = 0x4000, aspect = 1.6 })
	for i = 0, 7 do
		local l = L[(i & 3) + 1]
		local function axis(c, add) return s16((((((l[c] * i) & 0xffffffff) >> 5) * 0xfffffffc) + add) & 0xffffffff) end
		bust.scene.flare_point(self.flare, i + 1, axis(1, 0), axis(2, 0x1000), axis(3, 0))
	end
	self.cone = bust.scene.cones(1, { tier = self.params.cone_tier })
	bust.scene.cone_show(self.cone, 1, true)
	self.feed_c = { p[1], p[2], p[4], p[3] }
	self.cell_c = {}
	local w, h = p[2][1] - p[1][1], p[3][2] - p[1][2]
	for j = 0, 2 do
		for i = 0, 4 do
			local xa, xb = p[1][1] + idiv(w * i, 5), p[1][1] + idiv(w * (i + 1), 5)
			local ya, yb = p[1][2] + idiv(h * j, 3), p[1][2] + idiv(h * (j + 1), 3)
			local z = p[1][3]
			self.cell_c[j * 5 + i] = { { xa, ya, z }, { xb, ya, z }, { xa, yb, z }, { xb, yb, z } }
		end
	end
	self.shown_cell = {}
end

-- the screen's records for this frame: the feed's band of the last frame in mode 0, else the cells
function M.show_screen(self, ctx)
	local set = self.screen
	if not set then return end
	local grey = ((ctx.tick >> 1) & 1) ~= 0 and 0x50 or 0x40
	local shown = self.shown_cell
	if self.mode == 0 then   -- the last frame's band v 0x4f..0xaf (NTSC-U 0x47..0xa7 of 240 lines) of the left or the right half
		local w, h = bust.view.screen_size()
		local ox, oy = idiv(w - 512, 2), idiv(h - 256, 2)
		local lines = bust.view.screen_lines and bust.view.screen_lines() or 256
		local by = self.params.capture_y or 0x4f
		local u0, v0, bh = ox + self.pic_x, oy + idiv(by * 256, lines), idiv(0x60 * 256, lines)
		local key = ((u0 * 0x10000 + v0) * 0x1000 + bh) * 0x100 + grey
		if shown.feed ~= key then
			local c = self.feed_c
			bust.scene.quad(set, 1, c[1], c[2], c[3], c[4], u0, u0 + 0xff, v0, v0 + bh, -1, "frame", 0, "opaque", -1, -1, grey)
			shown.feed = key
		end
		for k = 0, 14 do if shown[k] then bust.scene.quad_off(set, k + 2) shown[k] = nil end end
		return
	end
	if shown.feed then bust.scene.quad_off(set, 1) shown.feed = nil end
	for k = 0, 14 do
		local v = self.cell[k]
		local key = v <= 14 and v * 0x100 + (v == 0 and 0 or grey) or nil
		if key ~= shown[k] then
			if not key then bust.scene.quad_off(set, k + 2)
			else
				local c = self.cell_c[k]
				if v == 0 then bust.scene.quad(set, k + 2, c[1], c[2], c[3], c[4], 0, 0, 0, 0, -1, 0, 0, "opaque", -1, -1, 0)
				elseif v <= 2 then
					local u0, u1, va, vb = v == 1 and 0x80 or 0, v == 1 and 0xff or 0x7f, v == 1 and 0 or 0x7e, v == 1 and 0x81 or 0xff
					bust.scene.quad(set, k + 2, c[1], c[2], c[3], c[4], u0, u1, va, vb, 2, 0, v == 1 and 2 or 4, "opaque", -1, -1, grey)
				else
					local cc = v - 3
					local u0, va = (cc & 3) * 0x3f, (cc >> 2) << 6
					bust.scene.quad(set, k + 2, c[1], c[2], c[3], c[4], u0, u0 + 0x3e, va, va + 0x3f, 4, 0, cc, "opaque", -1, -1, grey)
				end
			end
			shown[k] = key
		end
	end
end

function M.colour_of(self, id) return (id and id >= 0 and id < 14) and self.params.colours[id + 1] or 0 end

local function flipped(t, dt, bit) return (t & bit) ~= ((t - dt) & bit) end

local function set_mode(self, mode, ids)
	self.mode = mode
	for j = 0, 2 do
		for i = 0, 4 do
			local k = j * 5 + i
			if mode == 1 then self.cell[k] = ((i + j) & 1) ~= 0 and 1 or 0
			elseif mode == 2 then self.cell[k] = (j == 1 and i >= 1 and i <= 3) and 2 or 0
			elseif mode == 3 then self.cell[k] = 0 end
		end
	end
	if mode == 0 then
		self.pic_x = (self.rng:next() & 1) << 8
	elseif mode == 3 then
		local p = self.rng:next() & 1
		if ids[p + 1] < 0 then p = p ~ 1 end
		self.colour = M.colour_of(self, ids[p + 1])
		for j = 0, 2 do for i = 0, 4 do self.cell[j * 5 + i] = ((i + j) & 1) ~= 0 and self.colour + 3 or 0 end end
	end
end

-- one step at tick t: on bit 9's flip the next mode, and the toggles
function M.step(self, t, dt, ids)
	if flipped(t, dt, 0x200) then
		local m = (t >> 9) % 3
		if m == 2 and (self.rng:next() & 3) ~= 0 then m = 3 end
		set_mode(self, m, ids)
	end
	if self.mode == 2 then
		if flipped(t, dt, 0x40) then for k = 0, 14 do self.cell[k] = self.cell[k] ~ 2 end end
	elseif self.mode == 1 then
		if flipped(t, dt, 0x40) then
			for j = 0, 2 do for i = 0, 4 do if j ~= 1 or i < 1 or i > 3 then self.cell[j * 5 + i] = self.cell[j * 5 + i] ~ 1 end end end
		end
	elseif self.mode == 3 then
		if flipped(t, dt, 0x20) then for k = 0, 14 do self.cell[k] = self.cell[k] ~= 0 and 0 or self.colour + 3 end end
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	bust.mesh.spin(self.params.ball, 0, s16(ctx.tick & 0xfff), 0)
	if not self.points or #self.points < 20 then return end
	M.step(self, ctx.tick, dt, ctx.ids)
	M.show_screen(self, ctx)
end

return M
