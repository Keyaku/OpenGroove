-- Consecutive live CLUT rows showing consecutive entries of a row table, stepped by the clock (HIRO's band: the frame
-- function 0x801e3bcc takes k = (game_ticks >> shift) % count and copies src_tim's row rows[k + j] over dst_tim's row
-- dst_row + j, for j = 0 .. n - 1, each only when its index k + j differs from the last it copied, which the setup sets
-- to none; .claude/docs/decomp/overlay_stages.md "HIRO's palettes").
-- params: src_tim; rows; dst_tim; dst_row; n; shift; count
local M = {}

function M.init(self, ctx)
	self.cur = {}
end

function M.frame(self, ctx, dt)
	local p = self.params
	local k = (ctx.tick >> p.shift) % p.count
	for j = 0, p.n - 1 do
		if self.cur[j] ~= k + j then
			self.cur[j] = k + j
			bust.vram.clut_copy(p.src_tim, p.rows[k + j + 1], p.dst_tim, p.dst_row + j)
		end
	end
end

return M
