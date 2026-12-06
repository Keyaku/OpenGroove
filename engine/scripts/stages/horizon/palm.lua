-- FRIE's sky (per-frame 0x801e3584; descriptor array 0x8005820c): both halves share the points and quads, the sky band
-- (0, 172)..(256, 256), five cloud tiles along y 160..172 and the band mirrored below the horizon down to y 340, records
-- (slot, u, v, w, h) and CLUT rows of their own; the A half first draws the palm (slot 1, 80 x 80) whose top edge swings
-- about (0x5c, 0xd2) by the sway angle. The sway, once a game frame: at tier 1 the target is -((sin(ticks & 0x7f, 128 a
-- turn) + 0x1000) >> 4), at tier 2 >> 5, otherwise unchanged; the angle moves an eighth of the way there (0x801e4b88 / 8c).
local Q = require("stages.horizon.quads")
local s16, u8, asr = bust.math.s16, bust.math.u8, bust.math.asr

local BAND, TREE = 0, 1

local M = {}

local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local function rsin(a) return lround(math.sin((a & 0xfff) * math.pi / 2048.0) * 4096.0) end

function M.init(self, ctx)
	self.sway, self.sway_tgt = 0, 0
	self.a = { Q.table("a_points", 28), Q.table("a_quad_rec", 30), Q.table("a_quad_idx", 24), Q.table("a_quad_row", 6) }
	self.b = { Q.table("b_points", 28), Q.table("b_quad_rec", 30), Q.table("b_quad_idx", 24), Q.table("b_quad_row", 6) }
	M.publish(self, ctx)
end

function M.frame(self, ctx, dt)
	local s = rsin((ctx.tick & 0x7f) * 0x20) + 0x1000
	if ctx.tier == 1 then self.sway_tgt = s16(-(s >> 4)) end
	if ctx.tier == 2 then self.sway_tgt = s16(-(s >> 5)) end
	self.sway = s16(self.sway + asr(self.sway_tgt - self.sway, 3))
	M.publish(self, ctx)
end

function M.content(self, ctx, layer, odd)
	local t = odd ~= 0 and self.b or self.a
	local pts, rec, idx, row = t[1], t[2], t[3], t[4]
	if layer ~= 0 or not (pts and rec and idx and row) then return {} end
	local out = {}
	if odd == 0 then
		local c, sn = rsin((self.sway & 0xfff) + 0x400), rsin(self.sway & 0xfff)
		out[1] = { bx = { s16(asr(c * -0x3c + sn * 0x50, 12) + 0x5c), s16(asr(c * 0x14 + sn * 0x50, 12) + 0x5c), 0x20, 0x70 },
			by = { s16(asr(sn * -0x3c + c * -0x50, 12) + 0xd2), s16(asr(sn * 0x14 + c * -0x50, 12) + 0xd2), 0xd2, 0xd2 },
			tex = TREE, row = 0, u = { 0, 0x4f, 0, 0x4f }, v = { 0, 0, 0x4f, 0x4f } }
	end
	for k = 0, 5 do
		local q = { bx = {}, by = {}, tex = BAND, row = row[k + 1] }
		for j = 1, 4 do
			local i = idx[4 * k + j]
			q.bx[j], q.by[j] = s16(pts[2 * i + 1]), s16(pts[2 * i + 2])
		end
		local u0, v0, w, h = rec[5 * k + 2], rec[5 * k + 3], rec[5 * k + 4], rec[5 * k + 5]
		q.u = { u8(u0), u8(u0 + w - 1), u8(u0), u8(u0 + w - 1) }
		q.v = { u8(v0), u8(v0), u8(v0 + h - 1), u8(v0 + h - 1) }
		out[#out + 1] = q
	end
	return out
end

function M.publish(self, ctx) Q.publish(self, ctx, M.content, 1, 2) end

return M
