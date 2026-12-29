-- FRIE's sky (per-frame 0x801e3584; descriptor array 0x8005820c): both halves share the points and quads, the sky band
-- (0, 172)..(256, 256), five cloud tiles along y 160..172 and the band mirrored below the horizon down to y 340, records
-- (slot, u, v, w, h) and CLUT rows of their own; the A half first draws the palm (slot 1, 80 x 80) whose top edge swings
-- about (0x5c, 0xd2) by the sway angle. The sway, once a game frame: at tier 1 the target is -((sin(ticks & 0x7f, 128 a
-- turn) + 0x1000) >> 4), at tier 2 >> 5, otherwise unchanged; the angle moves an eighth of the way there (0x801e4b88 / 8c).
local Q = require("stages.horizon.quads")
local s16, u8, asr = bust.math.s16, bust.math.u8, bust.math.asr

local BAND, TREE = 0, 1

local M = {}

local rsin = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096

function M.init(self, ctx)
	self.sway, self.sway_tgt = 0, 0
	self.a = { Q.table("a_points", 28), Q.table("a_quad_rec", 30), Q.table("a_quad_idx", 24), Q.table("a_quad_row", 6) }
	self.b = { Q.table("b_points", 28), Q.table("b_quad_rec", 30), Q.table("b_quad_idx", 24), Q.table("b_quad_row", 6) }
	Q.publish(self, ctx, M.content, 1, 2)
end

-- only the palm moves: its half is written again when the sway changed
function M.frame(self, ctx, dt)
	local s = rsin((ctx.tick & 0x7f) * 0x20) + 0x1000
	if ctx.tier == 1 then self.sway_tgt = s16(-(s >> 4)) end
	if ctx.tier == 2 then self.sway_tgt = s16(-(s >> 5)) end
	local sway = s16(self.sway + asr(self.sway_tgt - self.sway, 3))
	if sway ~= self.sway then
		self.sway = sway
		bust.stage.pano(0, 0, M.content(self, ctx, 0, 0))
	end
end

-- a half's list: the palm in the A half, then the band's six quads
local function build(t, odd)
	local pts, rec, idx, row = t[1], t[2], t[3], t[4]
	local out = {}
	if odd == 0 then
		out[1] = { bx = { 0, 0, 0x20, 0x70 }, by = { 0, 0, 0xd2, 0xd2 }, tex = TREE, row = 0, u = { 0, 0x4f, 0, 0x4f }, v = { 0, 0, 0x4f, 0x4f } }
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

-- A half's list is made at its first call and kept (bust.stage.pano reads a list at once and keeps none of its tables);
-- after it only the palm's top corners are written, for the sway
function M.content(self, ctx, layer, odd)
	local t = odd ~= 0 and self.b or self.a
	if layer ~= 0 or not (t[1] and t[2] and t[3] and t[4]) then return {} end
	local lists = self.lists
	if not lists then lists = {} self.lists = lists end
	local out = lists[odd]
	if not out then
		out = build(t, odd)
		lists[odd] = out
	end
	if odd == 0 then
		local c, sn = rsin((self.sway & 0xfff) + 0x400), rsin(self.sway & 0xfff)
		local bx, by = out[1].bx, out[1].by
		bx[1], bx[2] = s16(asr(c * -0x3c + sn * 0x50, 12) + 0x5c), s16(asr(c * 0x14 + sn * 0x50, 12) + 0x5c)
		by[1], by[2] = s16(asr(sn * -0x3c + c * -0x50, 12) + 0xd2), s16(asr(sn * 0x14 + c * -0x50, 12) + 0xd2)
	end
	return out
end

return M
