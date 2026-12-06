-- ROBO's tall band (per-frame 0x801e4cfc): ten quads a half over points whose band coordinates are also their texels (the
-- far texels one short), A on slot 0, B on slot 1.
local Q = require("stages.horizon.quads")

local M = {}

function M.init(self, ctx)
	self.a = { Q.table("a_points", 2), Q.table("a_quad_idx", 40), Q.table("a_quad_row", 10) }
	self.b = { Q.table("b_points", 2), Q.table("b_quad_idx", 40), Q.table("b_quad_row", 10) }
	M.publish(self, ctx)
end

function M.content(self, ctx, layer, odd)
	local t = odd ~= 0 and self.b or self.a
	if layer ~= 0 or not (t[1] and t[2] and t[3]) then return {} end
	return Q.point_quads(t[1], t[2], t[3], 10, odd ~= 0 and 1 or 0, 0, 0, 1, {})
end

function M.publish(self, ctx) Q.publish(self, ctx, M.content, 1, 2) end

return M
