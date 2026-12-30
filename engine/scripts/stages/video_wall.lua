-- Two walls of eight retextured screens built from a data node's corners, whose tiles light up at random when the tier
-- changes and throw sparks (HEAT's overlay: the panels 0x801e4548, the queue 0x801e3604 / 0x801e307c, the lit tile's
-- sparks f_801e208c / f_801e238c, the tiles 0x801e2e58; .claude/docs/decomp/overlay_stages.md "HEAT's overlay layers"). Unlit
-- tiles play a 12-frame animation over TIMs 1..3; a lit one keeps TIM 5. The panorama waits for the first lit tile. The
-- tiles (world quads) and the sparks (turned billboards) are retained sets the engine draws (.claude/docs/engine/CONTENT.md
-- "Retained objects").
-- params: node (the data node: 4 corners per panel), cue = { slot, cue } (a lit tile's, at most every 0x1e frames), seed.
local s16, u8, u16, idiv, imod, asr = bust.math.s16, bust.math.u8, bust.math.u16, bust.math.idiv, bust.math.imod, bust.math.asr

local WALLS, PANELS, TILES = 2, 8, 16
local VTAB = { 0, 48, 64, 80, 128 }   -- the tile rows' v edges (0x801e4a9c); the walls are 128 apart
local SPARK_UV = { { 0, 0xa0, 0x10, 0x10 }, { 0, 0xb0, 0x10, 0x10 }, { 0x10, 0xb0, 8, 8 }, { 0x10, 0xb8, 8, 8 } }   -- 0x801e4a7c

local M = {}

local sin12 = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096

local function rnd_mod(self, n) return n ~= 0 and imod(self.rng:next(), n) or 0 end   -- f_801e284c
local function rnd_sym(self, n)                                                          -- f_801e2804
	if n == 0 then return 0 end
	local v = self.rng:next()
	return v ~= 0 and imod(v, 2 * n) - n or 0
end

local function scaled(v) return { asr(v[1] * 3, 3), asr(v[2] * 3, 3), asr(v[3] * 3, 3) } end
local function lerp12(a, b, w0, w1) return { asr(a[1] * w0 + b[1] * w1, 12), asr(a[2] * w0 + b[2] * w1, 12), asr(a[3] * w0 + b[3] * w1, 12) } end

-- the walls from the data node's vertices (4 corners a panel, 64 of them)
function M.build(self, d)
	self.on = false
	if not d or #d < 64 then return end
	self.rng = bust.math.shared_rng() or bust.math.rng(self.params.seed)   -- the game's one rand()
	self.vert, self.lit = {}, {}
	for wall = 0, WALLS - 1 do
		self.vert[wall], self.lit[wall] = {}, {}
		for k = 0, PANELS - 1 do
			local g = {}
			local base = 4 * wall + 8 * k
			-- corners 0, 1, 3, 2 of the source go to (0,0), (0,4), (4,0), (4,4)
			g[0], g[4], g[20], g[24] = scaled(d[base + 1]), scaled(d[base + 2]), scaled(d[base + 4]), scaled(d[base + 3])
			local rw = { { 0xa00, 0x600 }, { 0x800, 0x800 }, { 0x600, 0xa00 } }
			for r = 1, 3 do
				g[r * 5] = lerp12(g[0], g[20], rw[r][1], rw[r][2])
				g[r * 5 + 4] = lerp12(g[4], g[24], rw[r][1], rw[r][2])
			end
			local cw = { { 0xc00, 0x400 }, { 0x800, 0x800 }, { 0x400, 0xc00 } }
			for r = 0, 4 do for c = 1, 3 do g[r * 5 + c] = lerp12(g[r * 5], g[r * 5 + 4], cw[c][1], cw[c][2]) end end
			self.vert[wall][k] = g
			self.lit[wall][k] = {}
			for t = 0, TILES - 1 do self.lit[wall][k][t] = false end
		end
	end
	self.pending, self.lit_any, self.frame_idx, self.tier_prev, self.cue_wait = 0, false, 0, 0, 0
	self.tiles, self.lit_count = nil, 0   -- the tiles' list (build_tiles) is made anew
	self.spark, self.spark_next = {}, 0
	for k = 0, 95 do   -- made once with every field, reused
		self.spark[k] = { alive = false, fresh = false, phase = 0, age = 0, size = 0, angle = 0, idx = 0, drawn_size = 0, drawn_row = 0,
			pos = { 0, 0, 0 }, vel = { 0, 0, 0 } }
	end
	self.on = true
end


-- eight sparks around a lit tile's centre (x, y, z), and the glass cue, only for a centre on screen (0x801e2104..0x801e213c):
-- no GTE error and -0x80 <= sx <= 0x280, -0x80 <= sy <= 0x170 on the console's 512 frame, the x range widened by the
-- projection's shift on a wider one. Without a view (a test's harness) every tile counts as on screen.
local function on_screen(x, y, z)
	local sx, sy, _, _, ferr = bust.view.project(x, y, z)
	if not sx then return true end
	return not ferr and sx >= -0x80 and sx <= 0x280 + 2 * bust.view.x_shift() and sy >= -0x80 and sy <= 0x170
end

local function spawn_sparks(self, x, y, z)
	if not on_screen(x, y, z) then return end
	if self.cue_wait < 1 then   -- 0x801e22bc: at most one cue per 0x1e frames
		self.cue_wait = 0x1e
		bust.sound.play(self.params.cue[1], self.params.cue[2])
	end
	local base = bust.math.ratan2(z, x) & 0xfff
	for _ = 1, 8 do
		local s = self.spark[self.spark_next]   -- the next record of the ring, whatever it holds
		local pos, vel = s.pos, s.vel
		s.alive, s.fresh, s.phase, s.age = true, true, 0, 0
		rnd_mod(self, 4)   -- byte 3, unused
		s.size = s16(rnd_mod(self, 300) + 100)
		s.angle = u16(rnd_mod(self, 0x1000))
		s.idx = rnd_mod(self, 4)
		pos[1] = (x + rnd_sym(self, 400)) * 0x1000
		pos[2] = (y + rnd_sym(self, 800)) * 0x1000
		pos[3] = (z + rnd_sym(self, 400)) * 0x1000
		local a = (((base + 0x800) & 0xfff) + rnd_sym(self, 0x140)) & 0xfff
		vel[1] = (rnd_mod(self, 200) + 10) * sin12(a + 0x400)
		vel[2] = rnd_mod(self, 10) << 12
		vel[3] = (rnd_mod(self, 200) + 10) * sin12(a)
		self.spark_next = (self.spark_next + 1) % 96
	end
end

-- the sparks: TIM 5's sprite cells (its CLUT and page words 0x80058100 / 02, read at 0x801e25c0 / 0x801e2600), turned, drawn while falling and every other frame once bounced; additive. A spark at
-- its first frame stands at its whole units, after it where its 20.12 place is.
local function show_sparks(self)
	local set, on = self.spark_set, self.spark_on
	if not set then return end
	for k = 0, 95 do
		local s, i = self.spark[k], k + 1
		if s.alive then
			local uv = SPARK_UV[(s.idx & 3) + 1]
			local row = 5 + (s.phase == 0 and (s.age & 1) or (s.age & 2))
			if s.fresh then
				s.fresh, s.drawn_size, s.drawn_row = false, s.size, row
				bust.scene.billboard(set, i, idiv(s.pos[1], 0x1000), idiv(s.pos[2], 0x1000), idiv(s.pos[3], 0x1000), uv[1], uv[2], uv[3], uv[4], s.size,
					row, 5, 0, "additive")
				bust.scene.billboard_turn(set, i, s.angle)
			else
				bust.scene.billboard_at(set, i, s.pos[1] / 0x1000, s.pos[2] / 0x1000, s.pos[3] / 0x1000, s.angle)
				if s.size ~= s.drawn_size then bust.scene.billboard_scale(set, i, s.size) s.drawn_size = s.size end
				if row ~= s.drawn_row then bust.scene.billboard_row(set, i, row) s.drawn_row = row end
			end
			bust.scene.billboard_show(set, i, s.phase == 0 or (s.phase == 1 and (s.age & 1) == 0))
			on[k] = true
		elseif on[k] then
			bust.scene.billboard_off(set, i)
			on[k] = false
		end
	end
end

local function step_sparks(self)
	for k = 0, 95 do
		local s = self.spark[k]
		if s.alive then
			for j = 1, 3 do s.pos[j] = s.pos[j] + s.vel[j] end
			if s.phase == 0 then
				s.vel[2] = s.vel[2] - 0xf000
				if s.pos[2] < 1 then
					s.vel[1] = rnd_sym(self, 0x3c) * 0x1000
					s.vel[3] = rnd_sym(self, 0x3c) * 0x1000
					s.vel[2] = idiv(-s.vel[2], 6)
					s.angle = u16(rnd_mod(self, 0x1000))
					s.size = s16(idiv(s.size, 2))
					s.phase = 1
				end
			elseif s.phase == 1 then
				s.vel[2] = s.vel[2] - 0x7000
				if s.vel[2] < 0 and s.pos[2] < 1 then s.alive = false end
			end
			s.age = (s.age + 1) & 0xff
		end
	end
end

-- the tile's art as it is drawn now: the uv rectangle (u0 at corners 1 and 4, v0 at 1 and 2), the TIM and its CLUT row
local function tile_art(self, wall, t)
	local r, c = t >> 2, t & 3
	-- unlit: TIM (frame >> 2) + 1, u = (frame & 3) * 64 + (column & 1) * 32, 32 wide; v from the row table
	local u0 = u8((self.frame_idx & 3) * 64 + (c & 1) * 32)
	local vo = wall * 128
	return u0, u8(u0 + 31), u8(VTAB[r + 1] + vo), u8(VTAB[r + 2] - 1 + vo), (self.frame_idx >> 2) + 1, 0
end

-- a lit tile: TIM 5, its CLUT 4 rows down; u 0..31 swapped on odd columns, v by the tile, flipped for tiles 0..7
local function lit_art(t)
	local u0, u1 = 0, 0x1f
	if t & 1 ~= 0 then u0, u1 = 0x1f, 0 end
	local v0, v1
	if t >= 4 and t < 12 then v0, v1 = 0xc0, 0xcf else v0, v1 = 0xd0, 0xff end
	if t < 8 then v0, v1 = v1, v0 end
	return u0, u1, v0, v1, 5, 4
end

-- the tile as fresh values: its corners in ring order (0 1 3 2), the TIM, its CLUT row, the corners' u and v
function M.tile(self, wall, panel, t)
	local r, c = t >> 2, t & 3
	local g = self.vert[wall][panel]
	local tim, row, u0, u1, v0, v1
	if self.lit[wall][panel][t] then u0, u1, v0, v1, tim, row = lit_art(t) else u0, u1, v0, v1, tim, row = tile_art(self, wall, t) end
	return { g[r * 5 + c], g[r * 5 + c + 1], g[(r + 1) * 5 + c + 1], g[(r + 1) * 5 + c] }, tim, row, { u0, u1, u1, u0 }, { v0, v0, v1, v1 }
end

-- the tiles as one flat list (18 numbers a tile: the corners in ring order, the uvs, the TIM and its row), what the tiles'
-- set is made from. The corners are written once; when the frame's art or a lit tile changes only the six art values of
-- each tile are (an unlit tile's depend on its wall, its row and its column's parity alone).
local function build_tiles(self)
	local out = self.tiles
	local fresh = not out
	if fresh then out = {} self.tiles = out end
	local fi = self.frame_idx
	local tim = (fi >> 2) + 1
	local ua = { [0] = u8((fi & 3) * 64), u8((fi & 3) * 64 + 32) }
	local ub = { [0] = u8(ua[0] + 31), u8(ua[1] + 31) }
	local n = 0
	for wall = 0, WALLS - 1 do
		local vo = wall * 128
		local va, vb = {}, {}
		for r = 0, 3 do va[r], vb[r] = u8(VTAB[r + 1] + vo), u8(VTAB[r + 2] - 1 + vo) end
		for k = 0, PANELS - 1 do
			local g, lit = self.vert[wall][k], self.lit[wall][k]
			for t = 0, TILES - 1 do
				if fresh then
					local i = (t >> 2) * 5 + (t & 3)
					local c1, c2, c3, c4 = g[i], g[i + 1], g[i + 6], g[i + 5]
					out[n + 1], out[n + 2], out[n + 3] = c1[1], c1[2], c1[3]
					out[n + 4], out[n + 5], out[n + 6] = c2[1], c2[2], c2[3]
					out[n + 7], out[n + 8], out[n + 9] = c3[1], c3[2], c3[3]
					out[n + 10], out[n + 11], out[n + 12] = c4[1], c4[2], c4[3]
				end
				if lit[t] then
					out[n + 13], out[n + 14], out[n + 15], out[n + 16], out[n + 17], out[n + 18] = lit_art(t)
				else
					local r, c = t >> 2, t & 1
					out[n + 13], out[n + 14], out[n + 15], out[n + 16], out[n + 17], out[n + 18] = ua[c], ub[c], va[r], vb[r], tim, 0
				end
				n = n + 18
			end
		end
	end
end

M.build_tiles = build_tiles   -- for the tests

function M.init(self, ctx)
	M.build(self, bust.mesh.node_vertices(self.params.node))
	if not self.on then return end
	-- the tiles: opaque world quads (world_quad's clipping), their corners once; the unlit ones' set holds the animation's
	-- first frame and is flipped to the frame's (u + (frame & 3) * 64, TIM (frame >> 2) + 1), the lit ones' holds TIM 5's
	build_tiles(self)
	local n_tiles = WALLS * PANELS * TILES
	-- the tiles are linked at ((sz0 + sz3) >> 3) - 0x60 (0x801e3484) and the sparks at 0x80036c08's otz - 0x60 (0x801e2630: the head itself)
	self.unlit_set, self.lit_set = bust.scene.quads(n_tiles, { style = "world", bins = 0x60 }),
		bust.scene.quads(n_tiles, { style = "world", bins = 0x60 })
	local out, k = self.tiles, 0
	local c1, c2, c3, c4 = { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }   -- the corners asked with: a call copies them
	for wall = 0, WALLS - 1 do
		for panel = 0, PANELS - 1 do
			for t = 0, TILES - 1 do
				local n = k * 18
				for a = 1, 3 do c1[a], c2[a], c3[a], c4[a] = out[n + a], out[n + 3 + a], out[n + 6 + a], out[n + 9 + a] end
				bust.scene.quad(self.unlit_set, k + 1, c1, c2, c3, c4, out[n + 13], out[n + 14], out[n + 15], out[n + 16], out[n + 17], 0, out[n + 18], "opaque")
				local u0, u1, v0, v1, tim, row = lit_art(t)
				bust.scene.quad(self.lit_set, k + 1, c1, c2, c3, c4, u0, u1, v0, v1, tim, 0, row, "opaque")
				bust.scene.quad_off(self.lit_set, k + 1)
				k = k + 1
			end
		end
	end
	self.tiles = nil   -- the sets hold the tiles from here on: 4,608 numbers, 128 KiB, a round would keep for nothing
	self.tiles_for, self.tiles_lit = 0, self.lit_count
	self.spark_set, self.spark_on = bust.scene.billboards(96, { turn = 0x10000, bins = 0x60, error = false }), {}
end

-- the tiles for this frame: the unlit set at the animation's frame, and each tile in the set of its state when one was lit
local function show_tiles(self)
	if not self.unlit_set then return end
	local fi = self.frame_idx
	if fi ~= self.tiles_for then
		self.tiles_for = fi
		bust.scene.quads_flip(self.unlit_set, (fi & 3) * 64, 0, (fi >> 2) + 1)
	end
	if self.tiles_lit == self.lit_count then return end
	local one = self.lit_count == self.tiles_lit + 1 and self.lit_last   -- one tile lit since: it alone changes sets
	self.tiles_lit = self.lit_count
	if one then
		bust.scene.quad_show(self.unlit_set, one, false)
		bust.scene.quad_show(self.lit_set, one, true)
		return
	end
	local k = 1
	for wall = 0, WALLS - 1 do
		for panel = 0, PANELS - 1 do
			local lit = self.lit[wall][panel]
			for t = 0, TILES - 1 do
				bust.scene.quad_show(self.unlit_set, k, not lit[t])
				bust.scene.quad_show(self.lit_set, k, lit[t])
				k = k + 1
			end
		end
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	-- 0x40 on a tier change, 0x20 when the new tier is 1
	if ctx.tier ~= self.tier_prev then self.pending = self.pending + (ctx.tier == 1 and 0x20 or 0x40) end
	self.tier_prev = ctx.tier
	-- with a queue, on an even rand() up to eight tries at a random unlit tile
	if self.pending ~= 0 and (self.rng:next() & 1) == 0 then
		for _ = 1, 8 do
			local a = self.rng:next() & 1
			local b = self.rng:next() & 7
			local c = self.rng:next() & 15
			if not self.lit[a][b][c] then
				self.lit[a][b][c] = true
				self.lit_count = (self.lit_count or 0) + 1   -- the drawn sets follow (show_tiles)
				self.lit_last = (a * PANELS + b) * TILES + c + 1
				if not self.lit_any then self.lit_any = true; bust.stage.release_panorama() end
				-- the tile's centre, the mean of its corners 0 and 3
				local g = self.vert[a][b]
				local r, cc = c >> 2, c & 3
				local p0, p3 = g[r * 5 + cc], g[(r + 1) * 5 + cc + 1]
				spawn_sparks(self, asr(p0[1] + p3[1], 1), asr(p0[2] + p3[2], 1), asr(p0[3] + p3[3], 1))
				self.pending = self.pending - 1
				break
			end
		end
	end
	self.frame_idx = (ctx.tick >> 1) % 12
	self.cue_wait = self.cue_wait - 2
	step_sparks(self)
	show_tiles(self)
	show_sparks(self)
end



return M
