-- The lights and a ring of nodes turning about y together from a tier (KERY's 0x801e2298: from tier 2 the rate climbs one a
-- frame to 0x800, whatever the tier does after; while light 1's euler blend is idle, every light's eulers turn by
-- rate x dt / 16, and the root slots 1..6, the ring of six round the centre, take the same accumulated turn, 0x801e3aa2),
-- and the TIM swap the rate drives (f_801e182c: once the rate reaches `at`, TIM swap.src + 1 instead of swap.src copied
-- over TIM swap.tim, its image's first w x h halfwords, the w2 x w halfwords below them and `rows` CLUT rows; each source
-- copied only when it changes, the setup leaving none; .claude/docs/decomp/overlay_stages.md "KERY's swap").
-- params: slots, tier, max, min_nodes; swap_tim, swap_src, swap_at, swap_w, swap_h, swap_w2, swap_rows (optional)
local M = {}

function M.init(self, ctx)
	self.rate, self.angle, self.swap_shown = 0, 0, -1
	self.nodes = {}
	if bust.mesh.node_count() <= self.params.min_nodes then return end
	for _, slot in ipairs(self.params.slots) do
		local n = bust.mesh.root_node(slot)
		if n >= 0 then self.nodes[#self.nodes + 1] = n end
	end
end

local function swap(self)
	local p = self.params
	if not p.swap_tim then return end
	local n = self.rate >= p.swap_at and 1 or 0
	if n == self.swap_shown then return end
	self.swap_shown = n
	local src = p.swap_src + n
	bust.vram.move_image(p.swap_tim, 0, 0, p.swap_w, p.swap_h, 0, 0, src)
	bust.vram.move_image(p.swap_tim, 0, p.swap_h, p.swap_w2, p.swap_w, 0, p.swap_h, src)
	for row = 0, p.swap_rows - 1 do bust.vram.clut_copy(src, row, p.swap_tim, row) end
end

function M.before_lights(self, ctx)
	local p = self.params
	if ctx.tier >= p.tier and self.rate < p.max then self.rate = self.rate + 1 end
	swap(self)
	local d = bust.math.idiv(self.rate * (ctx.dt or 2), 16)
	self.angle = (self.angle + d) & 0xffff
	if bust.light.on() then bust.light.turn_y(d) end
	for _, n in ipairs(self.nodes) do bust.mesh.turn_y(n, self.angle) end
end

return M
