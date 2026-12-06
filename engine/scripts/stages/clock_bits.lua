-- A live CLUT row chosen by two bits of the clock (ROBO's row 0: the frame function 0x801e4cfc takes a = game_ticks >>
-- shift and step a & 1, plus 2 while a & high is set, and f_801e1860 copies TIM tim's row rows[step] over its row
-- dst_row only when the step differs from the last, which the setup sets to none; .claude/docs/decomp/overlay_stages.md
-- "ROBO's palette rows").
-- params: tim; rows (four: by step); dst_row; shift; high (the mask of the second bit, after the shift)
local M = {}

function M.init(self, ctx)
	self.cur = -1
end

function M.frame(self, ctx, dt)
	local p = self.params
	local a = ctx.tick >> p.shift
	local i = a & 1
	if a & p.high ~= 0 then i = i | 2 end
	if i == self.cur then return end
	self.cur = i
	bust.vram.clut_copy(p.tim, p.rows[i + 1], p.tim, p.dst_row)
end

return M
