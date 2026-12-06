-- A live CLUT row stepped through source rows by the clock (KITY's palette: the frame function 0x801e303c calls
-- f_801e182c(i) every frame with m = game_ticks % period, i = m // phase + 1 while m % phase < on, else 0; it copies the
-- 16-entry row rows[i] over dst_row of the same TIM only when i differs from the last, which the setup sets to none;
-- .claude/docs/decomp/overlay_stages.md "KITY's palette").
-- params: tim; rows (the source row of each step, step 0 first); dst_row; period; phase; on
local M = {}

function M.init(self, ctx)
	self.cur = -1
end

function M.frame(self, ctx, dt)
	local p = self.params
	local m = ctx.tick % p.period
	local i = m % p.phase < p.on and m // p.phase + 1 or 0
	if i == self.cur then return end
	self.cur = i
	bust.vram.clut_copy(p.tim, p.rows[i + 1], p.tim, p.dst_row)
end

return M
