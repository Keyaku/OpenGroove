-- Rows of upright tiles round the arena and four panels at its corners whose palette steps with the beat (ROBO: the frame's
-- f_801e1f5c with its rows f_801e22d0, and f_801e2510 with its panels f_801e2668; .claude/docs/decomp/overlay_stages.md "ROBO's
-- walls and panels"). Both are drawn every frame as opaque textured quads, grey 0x80, ordered at their mean otz less 0x60.
--   * the walls: on each of the four sides two rows of seven tiles, 0xc0 wide and 0x130 tall from the floor, the first
--     0x580 out and each next one 0x1e4 further, the page's cell `wall_uv` with palette row `wall_row`;
--   * the panels: four 0xc0 x 0x160 panels, the cell `front` when they turn clockwise on the screen, else `back`; their
--     palette is row `panel_row + table[step]` of the palette TIM (the step counts beats, mod 8; two panels half a turn
--     of the table on).
-- params: page (the TIM drawn from), wall_uv = u0 u1 v0 v1, wall_row, front = u0 u1, back = u0 u1, panel_v = v0 v1,
-- panel_palettes (the palette TIM), panel_row, table (8 bytes).
local M = {}

local OUT, STEP, TILES, NEAR, FAR, HIGH = 0x580, 0x1e4, 7, 0x240, 0x300, 0x130
local PANEL_H = 0x160

-- the walls' 56 tiles, each { p0, p1, p2, p3 }: the top edge's two corners, then the bottom edge's
function M.walls()
	local out = {}
	local function row(xa, xb, z, dz, along_x)
		for k = 0, TILES - 1 do
			local w = z + dz * k
			if along_x then out[#out + 1] = { { w, HIGH, xa }, { w, HIGH, xb }, { w, 0, xa }, { w, 0, xb } }
			else out[#out + 1] = { { xa, HIGH, w }, { xb, HIGH, w }, { xa, 0, w }, { xb, 0, w } } end
		end
	end
	row(NEAR, FAR, OUT, STEP, false)
	row(-NEAR, -FAR, OUT, STEP, false)
	row(-NEAR, -FAR, -OUT, -STEP, false)
	row(NEAR, FAR, -OUT, -STEP, false)
	row(NEAR, FAR, OUT, STEP, true)
	row(-NEAR, -FAR, OUT, STEP, true)
	row(-NEAR, -FAR, -OUT, -STEP, true)
	row(NEAR, FAR, -OUT, -STEP, true)
	return out
end

-- the four panels: { x, z, dx, dz, second half of the table }
local PANELS = { { -0x300, -0x340, 0xc0, 0, false }, { 0x300, 0x340, -0xc0, 0, false }, { -0x340, 0x300, 0, -0xc0, true },
	{ 0x340, -0x300, 0, 0xc0, true } }

function M.panel(p)
	local x, z, dx, dz = p[1], p[2], p[3], p[4]
	return { { x, PANEL_H, z }, { x + dx, PANEL_H, z + dz }, { x, 0, z }, { x + dx, 0, z + dz } }
end

-- the walls and the panels are the engine's (bust.scene.quads, drawn at this script's draw hook: RotTransPers4, the mean
-- otz less 0x60 in the ordering table, the mean depth 0x60 bins nearer); the walls first, then the panels
function M.init(self, ctx)
	self.step, self.gate = 0, 0
	self.wall = M.walls()
	local p = self.params
	self.panel_tex = bust.vram.composed_texture(p.page, p.panel_palettes) or 0
	local uv = p.wall_uv
	self.walls = bust.scene.quads(#self.wall, 0x60)
	if self.walls then
		for i, c in ipairs(self.wall) do
			bust.scene.quad(self.walls, i, c[1], c[2], c[3], c[4], uv[1], uv[2], uv[3], uv[4], p.page, 0, p.wall_row, "opaque")
		end
	end
	if self.panel_tex == 0 then return end
	self.panels = bust.scene.quads(#PANELS, 0x60)
	if not self.panels then return end
	for i, q in ipairs(PANELS) do   -- the front cell while it turns clockwise on the screen, else the back's
		local c = M.panel(q)
		bust.scene.quad(self.panels, i, c[1], c[2], c[3], c[4], p.front[1], p.front[2], p.panel_v[1], p.panel_v[2], -1, self.panel_tex,
			M.panel_row(self, q[5]), "opaque", p.back[1], p.back[2])
	end
end

-- the panels' step: one more on each beat, mod 8
function M.beat(self)
	self.step = (self.step + 1) & 7
	if not self.panels then return end
	for i, q in ipairs(PANELS) do bust.scene.quad_row(self.panels, i, M.panel_row(self, q[5])) end
end

-- the palette row of a panel (`second`: half a turn of the table on)
function M.panel_row(self, second)
	local t = self.params.table
	return self.params.panel_row + (t[((self.step + (second and 4 or 0)) & 7) + 1] or 0)
end

function M.tick(self, ctx) self.gate = self.gate | ctx.gate end

function M.frame(self, ctx, dt)
	if (self.gate & bust.gate.beat) ~= 0 then M.beat(self) end
	self.gate = 0
end

return M
