-- A counter display drawn into a TIM's image: two rows of four digits that show one of the fixed patterns for the first 64
-- ticks of each 256 and random digits for the rest; a changed digit copies its glyph cell to its place (HAM's f_801e21dc /
-- f_801e1f30; the setup leaves every digit wanted and shown 0, so a first 0 is not copied; .claude/docs/decomp/overlay_stages.md
-- "HAM's counter"). params: tim, patterns (four rows of four digits, 0x801e3f90), glyph = { x, y } and cell = { x, y, row
-- step }, size = { w, h } (VRAM halfwords from the TIM image's origin, as the overlay's rects), seed.
local M = {}

function M.init(self, ctx)
	self.rng = bust.math.shared_rng() or bust.math.rng(self.params.seed)   -- the game's one rand()
	self.want, self.shown = { { 0, 0, 0, 0 }, { 0, 0, 0, 0 } }, { { 0, 0, 0, 0 }, { 0, 0, 0, 0 } }
	self.fixed_done = false
	self.copies = {}
end

function M.frame(self, ctx, dt)
	local p = self.params
	-- the overlay loads the frame counter as a byte (lbu, srl 6, bnez)
	if ((ctx.tick & 0xff) >> 6) == 0 then
		if not self.fixed_done then
			for r = 1, 2 do
				local pat = p.patterns[(self.rng:next() & 3) + 1]
				for c = 1, 4 do self.want[r][c] = pat[c] end
			end
		end
		self.fixed_done = true
	else
		for r = 1, 2 do for c = 1, 4 do self.want[r][c] = bust.math.imod(self.rng:next(), 10) end end
		self.fixed_done = false
	end
	self.copies = {}
	for r = 1, 2 do
		for c = 1, 4 do
			local d = self.want[r][c]
			if self.shown[r][c] ~= d then
				self.shown[r][c] = d
				if d <= 9 then
					local cp = { p.glyph[1] + 2 * d, p.glyph[2], p.cell[1] + 2 * (c - 1) + p.cell[3] * (r - 1), p.cell[2], p.size[1], p.size[2] }
					self.copies[#self.copies + 1] = cp
					bust.vram.move_image(p.tim, cp[1], cp[2], cp[5], cp[6], cp[3], cp[4])
				end
			end
		end
	end
end

return M
