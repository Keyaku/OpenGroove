-- A block of a stage TIM's image replaced by one of its cells as the clock passes (STRI's sign: the frame function
-- 0x801e2654 calls f_801e182c with (game_ticks >> shift) % count every frame; it copies the cell with MoveImage only
-- when the cell differs from the last one, which the setup sets to none; .claude/docs/decomp/overlay_stages.md "STRI's sign").
-- params (VRAM halfwords from the TIM image's origin, as the overlay's rects):
--   tim; cells = x y a cell; size = w h; at = x y (where the cell goes); shift; count
local M = {}

function M.init(self, ctx)
	self.cur = -1
end

function M.frame(self, ctx, dt)
	local p = self.params
	local c = (ctx.tick >> p.shift) % p.count
	if c == self.cur then return end
	self.cur = c
	bust.vram.move_image(p.tim, p.cells[2 * c + 1], p.cells[2 * c + 2], p.size[1], p.size[2], p.at[1], p.at[2])
end

return M
