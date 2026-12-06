-- A live CLUT row showing one row of a table, stepped by the clock (GAS's TIM 1 rows 4 and 5: the frame function 0x801e2340
-- takes t = game_ticks >> shift and the index t % count, and f_801e1f90 / f_801e2034 copy rows[index] over dst_row of the
-- same TIM only when the index differs from the last, which the setup sets to none; .claude/docs/decomp/overlay_stages.md "GAS's
-- palettes").
-- params: tim; rows; dst_row; shift; count
local M = {}

function M.init(self, ctx)
	self.cur = -1
end

function M.frame(self, ctx, dt)
	local p = self.params
	local i = (ctx.tick >> p.shift) % p.count
	if i == self.cur then return end
	self.cur = i
	bust.vram.clut_copy(p.tim, p.rows[i + 1], p.tim, p.dst_row)
end

return M
