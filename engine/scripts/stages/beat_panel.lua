-- A panel whose picture follows the song's beat count (GAS: the frame function 0x801e2340 with its copy f_801e1880;
-- .claude/docs/decomp/overlay_stages.md "GAS's panel"). Each game frame, by the beats passed modulo 16 (C's truncated remainder):
-- 0..6 show picture 0, 7 and 15 step the picture on (wrapping from 5 to 2), the others picture 1. A picture is a block of
-- src_tim's image copied onto dst_tim's and a CLUT row of src_tim's over dst_tim's, both only when the picture changes;
-- the setup leaves the picture 0 and none shown.
-- params (VRAM halfwords from each image's origin, as the overlay's rects): src_tim, dst_tim, pictures = x y a picture,
-- rows (src_tim's CLUT row a picture), size = w h, at = dx dy, dst_row
local M = {}

function M.init(self, ctx)
	self.count = 0    -- 0x801e55d4, 0 from the setup (0x801e4634)
	self.shown = -1   -- 0x801e55d6, 0xff from the setup
end

-- the picture for the beats passed
function M.pick(self, beats)
	local b = math.fmod(beats, 16)
	local mode = (b >= 0 and b < 7) and 0 or (b == 7 or b == 15) and 2 or 1
	if mode == 2 then
		self.count = (self.count + 1) & 0xff
		if self.count >= 5 then self.count = 2 end
	else
		self.count = mode
	end
	return self.count
end

function M.show(self, k)
	if k == self.shown then return end
	local p = self.params
	local pic = p.pictures[k + 1]
	if pic then
		bust.vram.move_image(p.dst_tim, pic[1], pic[2], p.size[1], p.size[2], p.at[1], p.at[2], p.src_tim)
		bust.vram.clut_copy(p.src_tim, p.rows[k + 1], p.dst_tim, p.dst_row)
	end
	self.shown = k
end

function M.frame(self, ctx, dt)
	M.show(self, M.pick(self, ctx.beat))
end

return M
