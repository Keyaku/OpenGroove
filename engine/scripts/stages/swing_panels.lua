-- Panels that swing open about x when the score tier reaches a level (KAPO's frame function 0x801e2f34 with
-- f_801e2d68: twelve panels, nodes 35, 32, ..., 2, from 0 to 800 at 8 a tick of dt), and the palette row that shows
-- whether they are open (f_801e2cc4 after the swing: the shut row while the angle is 0, else the open row, copied only
-- when it changes; .claude/docs/decomp/overlay_stages.md "KAPO's palette row").
-- params: nodes, tier, speed, open (the final angle), cue; palette = tim dst_row and palette_rows = open_row shut_row
-- (optional)
local M = {}

function M.init(self, ctx)
	self.tier_prev, self.angle, self.speed = 0, 0, 0
	self.palette_shown = -1   -- the setup's 0xff: the first frame copies
	local top = 0
	for _, n in ipairs(self.params.nodes) do if n > top then top = n end end
	self.on = bust.mesh.node_count() > top
end

function M.frame(self, ctx, dt)
	local p = self.params
	if ctx.tier ~= self.tier_prev and ctx.tier == p.tier then
		self.speed = p.speed
		bust.sound.play(-1, p.cue)
	end
	self.tier_prev = ctx.tier
	if self.speed ~= 0 then
		self.angle = self.angle + self.speed * dt
		if self.angle >= p.open then self.angle, self.speed = p.open, 0 end
	end
	if p.palette then
		local s = self.angle == 0 and 1 or 0
		if s ~= self.palette_shown then
			self.palette_shown = s
			bust.vram.clut_copy(p.palette[1], p.palette_rows[s + 1], p.palette[1], p.palette[2])
		end
	end
	if self.on and self.angle ~= 0 then   -- each panel turns about its hinge (its own origin)
		for _, n in ipairs(p.nodes) do bust.mesh.hinge(n, self.angle, 0, 0) end
	end
end

return M
