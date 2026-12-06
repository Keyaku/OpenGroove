-- HAM's skyline (per-frame 0x801e21dc; descriptor array 0x800582fc): ten quads in the A half, nine in the B, each record
-- (texture slot, u, v, w, h) and its CLUT row (the second byte of each pair).
local Q = require("stages.horizon.quads")
local s16, u8 = bust.math.s16, bust.math.u8

local M = {}

local NAMES = { a_points = 2, a_quad_idx = 40, a_quad_row = 20, a_quad_rec = 50, b_points = 2, b_quad_idx = 36, b_quad_row = 18, b_quad_rec = 45 }

function M.init(self, ctx)
	self.t = {}
	for name, n in pairs(NAMES) do
		self.t[name] = Q.table(name, n)
		if not self.t[name] then self.t = nil break end
	end
	M.publish(self, ctx)
end

local function rec_quads(pts, idx, row, rec, n)
	local out = {}
	for k = 0, n - 1 do
		local q = { bx = {}, by = {}, tex = rec[5 * k + 1], row = row[2 * k + 2] }
		for j = 1, 4 do
			local i = idx[4 * k + j]
			q.bx[j], q.by[j] = s16(pts[2 * i + 1]), s16(pts[2 * i + 2])
		end
		local u0, v0, w, h = rec[5 * k + 2], rec[5 * k + 3], rec[5 * k + 4], rec[5 * k + 5]
		q.u = { u8(u0), u8(u0 + w - 1), u8(u0), u8(u0 + w - 1) }
		q.v = { u8(v0), u8(v0), u8(v0 + h - 1), u8(v0 + h - 1) }
		out[k + 1] = q
	end
	return out
end

function M.content(self, ctx, layer, odd)
	local T = self.t
	if not T or layer ~= 0 then return {} end
	if odd ~= 0 then return rec_quads(T.b_points, T.b_quad_idx, T.b_quad_row, T.b_quad_rec, 9) end
	return rec_quads(T.a_points, T.a_quad_idx, T.a_quad_row, T.a_quad_rec, 10)
end

function M.publish(self, ctx) Q.publish(self, ctx, M.content, 1, 2) end

return M
