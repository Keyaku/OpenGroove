-- A floor of patterns in CLUT rows that also lights each dancer by the tile under it (HIRO's f_801e1f04 builds the 12 x 12
-- map 0x801e4740, f_801e1d24 writes the floor's palettes, f_801e1da0 the dancers' light; the per-frame 0x801e3c98 starts
-- pattern 2 at tier 1 and 3 at the other tiers). params: grid (tiles across), first_row (the plain row), colours (the light
-- per row from first_row, 0x801e467c), tile (the tile size), origin (the grid's half extent).
local M = {}

local idiv = bust.math.idiv

-- the patterns: 0 plain, 1 a checkerboard, 2 rings from the edge, 3 a spiral walk from a corner
local function build(self)
	local m, t, mode = self.map, self.t, self.mode
	if mode == 0 then
		for i = 1, 144 do m[i] = 8 end
	elseif mode == 1 then
		local c = t >> 10
		for r = 0, 11 do
			for k = 0, 11 do m[r * 12 + k + 1] = ((r + k + (t >> 6)) & 1) == 0 and (c + 2) % 5 + 9 or c % 5 + 9 end
		end
	elseif mode == 2 then   -- rings from the outside in, each a step further round the five colours
		local n, col = 11, (t >> 5) % 5
		for ring = 0, 5 do
			local v, x, y = col + 9, ring, ring
			for _ = 1, n do m[y * 12 + x + 1] = v; y = y + 1 end
			for _ = 1, n do m[y * 12 + x + 1] = v; x = x + 1 end
			for _ = 1, n do m[y * 12 + x + 1] = v; y = y - 1 end
			for _ = 1, n do m[y * 12 + x + 1] = v; x = x - 1 end
			col = col + 1 > 4 and 0 or col + 1
			n = n - 2
		end
	elseif mode == 3 then   -- as long as t % 80 (at most 0x47), in two colours; every 400 the axes swap
		local a, b = t // 0x50, t // 400
		local steps = t % 0x50
		if steps > 0x48 then steps = 0x47 end
		local dir, x, y, lim0, lim1, lim2, lim3 = 0, 0, 0, 0xb, 10, 1, 2
		repeat
			local p, q = y, x
			if b & 1 ~= 0 then p, q = q, p end
			m[q + p * 12 + 1] = (a - b * 5 + 9) & 0xff
			local o = (0xb - p) * 12 - q + 0xb
			if o >= 0 and o < 144 then m[o + 1] = (a + 2) % 5 + 9 end
			steps = steps - 1
			if dir == 0 then x = x + 1; if x > lim0 then dir, x, y, lim0 = 1, lim0, y + 1, lim0 - 2 end
			elseif dir == 1 then y = y + 1; if y > lim1 then dir, x, y, lim1 = 2, x - 1, lim1, lim1 - 2 end
			elseif dir == 2 then x = x - 1; if x < lim2 then dir, x, y, lim2 = 3, lim2, y - 1, lim2 + 2 end
			else y = y - 1; if y < lim3 then dir, x, y, lim3 = 0, x + 1, lim3, lim3 + 2 end end
		until steps < 0
	end
end

-- the map's row under (xi, zi), the plain row off the grid
function M.row(self, xi, zi)
	if xi < 0 or xi > 11 or zi < 0 or zi > 11 then return self.params.first_row end
	return self.map[zi + xi * 12 + 1]
end

-- the light colour (5-bit r, g, b) at world (x, z)
function M.light(self, x, z)
	local p = self.params
	local k = M.row(self, idiv(x + p.origin, p.tile), idiv(z + p.origin, p.tile)) - p.first_row
	if k < 0 or k > 5 then k = 0 end
	return p.colours[k + 1]
end

-- the stage's light 0, third column: the centre tile's colour (map byte 78, row 6 column 6) << 8, times 3 / 5 (0x801e1e50,
-- called from f_801e1f04 at 0x801e244c)
function M.stage_light(self)
	local k = M.row(self, 6, 6) - self.params.first_row
	if k < 0 or k > 5 then k = 0 end
	local c = self.params.colours[k + 1]
	return idiv((c[1] << 8) * 3, 5), idiv((c[2] << 8) * 3, 5), idiv((c[3] << 8) * 3, 5)
end

-- the floor's palettes (the grid row-major: the tile at column c of row r takes row(c, r)), the dancers' light (the
-- third column of each colour matrix is the tile's colour << 8) and the stage's
local function publish(self, ctx)
	local rows = self.rows   -- kept: no table a frame
	if not rows then rows = {} self.rows = rows end
	for r = 0, 11 do for c = 0, 11 do rows[r * 12 + c + 1] = M.row(self, c, r) end end
	bust.stage.floor_rows(rows)
	bust.light.column(0, 3, M.stage_light(self))
	if ctx.dancers then
		for i = 1, 2 do
			local d = ctx.dancers[i]
			local c = M.light(self, d[1], d[3])
			bust.light.column(i, 3, c[1] << 8, c[2] << 8, c[3] << 8)
		end
	end
end

function M.init(self, ctx)
	self.on = bust.stage.floor_grid() == self.params.grid
	self.map, self.t, self.mode, self.tier_prev = {}, 0, 1, 0   -- the setup calls f_801e1f04(1)
	build(self)
	if self.on then publish(self, ctx) end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	if ctx.tier ~= self.tier_prev then self.mode, self.t = ctx.tier == 1 and 2 or 3, 0 end
	self.tier_prev = ctx.tier
	build(self)
	self.t = self.t + dt
	publish(self, ctx)
end

return M
