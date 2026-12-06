-- A pair of camera-facing sprites at every point of a data node (scaled by 0x600 / 4096; KITY's per-frame 0x801e303c,
-- before its bands, through billboard_draw 0x80036030, decomp/f_8003586c_sprites.c): an additive 64 x 64 glow (TIM
-- image_tim at (0, 0xc0), CLUT row rows[1] while the gate word's bit 0 is set, else rows[2], scale 0x60) and an opaque 64 x
-- 64 sprite (the same page at (0xc0, 0xc0) with TIM clut_tim's palette, row rows[3], scale 0x40), centred on the projected
-- point: half size w * scale * 32 / 5 / otz by h * scale * 4 / otz, kept for 0x60 <= otz < 0x1060 and a centre that does
-- not set the GTE FLAG's error bit, 0x160 OT slots nearer than its otz: billboard_draw links at otz - 0x60 in the table it
-- is given, and the overlay gives it the table 0x100 slots back (0x801e322c: the head *0x8007753c - 0x400 bytes).
-- params: node, image_tim, clut_tim, rows.
local idiv = bust.math.idiv

local M = {}

-- the set is the engine's (bust.scene.billboards, drawn at this script's draw hook): two billboards a point, the glow then
-- the sprite, the points' own order
function M.init(self, ctx)
	local p = self.params
	local points = bust.mesh.node_vertices(p.node)
	local tex = bust.vram.composed_texture(p.image_tim, p.clut_tim)
	if not points or tex == 0 then return end
	self.set, self.n = bust.scene.billboards(2 * #points, 0x160), #points
	if not self.set then return end
	for i, v in ipairs(points) do
		local x, y, z = idiv(v[1] * 0x600, 4096), idiv(v[2] * 0x600, 4096), idiv(v[3] * 0x600, 4096)
		bust.scene.billboard(self.set, 2 * i - 1, x, y, z, 0, 0xc0, 0x40, 0x40, 0x60, p.rows[2], p.image_tim, 0, "additive")
		bust.scene.billboard(self.set, 2 * i, x, y, z, 0xc0, 0xc0, 0x40, 0x40, 0x40, p.rows[3], -1, tex, "opaque")
	end
end

-- the glow's CLUT row: rows[1] while the gate word's bit 0 is set, else rows[2]
function M.tick(self, ctx)
	if not self.set then return end
	local row = (ctx.gate & 1) ~= 0 and self.params.rows[1] or self.params.rows[2]
	if row == self.glow then return end
	self.glow = row
	for i = 1, self.n do bust.scene.billboard_row(self.set, 2 * i - 1, row) end
end

return M
