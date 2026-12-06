-- KITY's two bands (per-frame 0x801e303c): the far band (bin 0x3ffc) A three blocks on slot 0, B four on slot 1; the near
-- band (3 x, bin 0x3ff8) quads over points whose band coordinates are also their texels (slot 2 for A, whose points sit 0x20
-- lower in the band and 0x50 lower on the screen; slot 3 for B, the far texels one short).
local Q = require("stages.horizon.quads")

local M = {}

local FAR_A = {
	{ x = { 0, 0x60, 0, 0x60 }, y = { 0x4a, 0x4a, 0x100, 0x100 }, u = { 0, 0x5f, 0, 0x5f }, v = { 0, 0, 0xeb, 0xeb }, row = 0 },
	{ x = { 0x60, 0xc0, 0x60, 0xc0 }, y = { 0x62, 0x62, 0x100, 0x100 }, u = { 0x60, 0xbf, 0x60, 0xbf }, v = { 0, 0, 0x5d, 0x5d }, row = 1 },
	{ x = { 0xc0, 0x100, 0xc0, 0x100 }, y = { 0x30, 0x30, 0x100, 0x100 }, u = { 0xc0, 0xff, 0xc0, 0xff }, v = { 0, 0, 0xeb, 0xeb }, row = 2 },
}
local FAR_B = {
	{ x = { 0, 0x40, 0, 0x40 }, y = { 0x20, 0x20, 0x100, 0x100 }, u = { 0, 0x3f, 0, 0x3f }, v = { 0, 0, 0xdf, 0xdf }, row = 0 },
	{ x = { 0x40, 0x80, 0x40, 0x80 }, y = { 0x20, 0x20, 0x100, 0x100 }, u = { 0x40, 0x7f, 0x40, 0x7f }, v = { 0, 0, 0xdf, 0xdf }, row = 1 },
	{ x = { 0x80, 0xc0, 0x80, 0xc0 }, y = { 0x49, 0x49, 0x100, 0x100 }, u = { 0x80, 0xbf, 0x80, 0xbf }, v = { 0, 0, 0xc0, 0xc0 }, row = 2 },
	{ x = { 0xc0, 0x100, 0xc0, 0x100 }, y = { 0x7c, 0x7c, 0x100, 0x100 }, u = { 0xc0, 0xff, 0xc0, 0xff }, v = { 0, 0, 0x83, 0x83 }, row = 3 },
}

function M.init(self, ctx)
	self.na = { Q.table("na_points", 12), Q.table("na_quad_idx", 8), Q.table("na_quad_row", 2) }
	self.nb = { Q.table("nb_points", 20), Q.table("nb_quad_idx", 16), Q.table("nb_quad_row", 4) }
	M.publish(self, ctx)
end

function M.content(self, ctx, layer, odd)
	if layer == 0 then return odd ~= 0 and Q.table_quads(FAR_B, 1, {}) or Q.table_quads(FAR_A, 0, {}) end
	local t = odd ~= 0 and self.nb or self.na
	if not (t[1] and t[2] and t[3]) then return {} end
	if odd ~= 0 then return Q.point_quads(t[1], t[2], t[3], 4, 3, 0, 0, 1, {}) end
	return Q.point_quads(t[1], t[2], t[3], 2, 2, 0x20, 0x50, 0, {})
end

function M.publish(self, ctx) Q.publish(self, ctx, M.content, 2, 2) end

return M
