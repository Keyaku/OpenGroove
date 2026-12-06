-- A row of lamps lit one at a time by the clock (HAM's lamps: the frame function 0x801e21dc lights row i of n while
-- (game_ticks & 0xff) >> shift == i, and f_801e2058 copies, for each row whose state changed, lit_tim's row i (lit) or
-- the TIM's own row dim_first + i (dim) over its row dst_first + i; the setup leaves every row dim and shown dim;
-- .claude/docs/decomp/overlay_stages.md "HAM's lamps").
-- params: tim; lit_tim; dim_first; dst_first; n; shift
local M = {}

function M.init(self, ctx)
	self.shown = {}
	for i = 0, self.params.n - 1 do self.shown[i] = false end
end

function M.frame(self, ctx, dt)
	local p = self.params
	local q = (ctx.tick & 0xff) >> p.shift
	for i = 0, p.n - 1 do
		local lit = q == i
		if lit ~= self.shown[i] then
			self.shown[i] = lit
			if lit then bust.vram.clut_copy(p.lit_tim, i, p.tim, p.dst_first + i)
			else bust.vram.clut_copy(p.tim, p.dim_first + i, p.tim, p.dst_first + i) end
		end
	end
end

return M
