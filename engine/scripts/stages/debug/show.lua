-- The debug stage's effects (scripts/stages/debug/stage.lua): what a stage of its own can do from Lua with the score tier,
-- the beat, the turn and the scores (.claude/docs/engine/STAGES.md "States"). params: pillars (their nodes), wall_z, wall_top.
--   the pillars turn about y, faster with each tier;
--   a row of lamps along the back wall flashes on every beat in the tier's colour;
--   the turn player's half of the floor glows, and a pad lights under the leading dancer.
local M = {}

local TIER_RGB = { [0] = { 60, 160, 255 }, [1] = { 255, 170, 40 }, [2] = { 255, 50, 200 } }
local LAMPS, LAMP_W = 8, 520

function M.init(self, ctx)
	self.flash, self.beat, self.angle = 0, ctx.beat, 0
	self.on = bust.mesh.node_count() > 4
	self.set = bust.scene.quads(LAMPS + 2, { style = "colour" })   -- the lamps, the turn's half, the leader's pad
end

function M.frame(self, ctx, dt)
	if ctx.beat ~= self.beat then self.flash, self.beat = 255, ctx.beat end
	self.flash = math.max(0, self.flash - 14 * dt)
	M.show(self, ctx)
	if not self.on then return end
	self.angle = (self.angle + (6 + 10 * ctx.tier) * dt) & 0xfff
	for k, n in ipairs(self.params.pillars) do bust.mesh.turn_y(n, k % 2 == 0 and self.angle or -self.angle) end
end

local function scaled(rgb, k) return math.floor(rgb[1] * k), math.floor(rgb[2] * k), math.floor(rgb[3] * k) end

local function quad(self, n, a, b, c, d, r, g, bl)
	bust.scene.quad(self.set, n, a, b, c, d, 0, 0, 0, 0, -1, 0, 0, "additive")
	bust.scene.quad_colours(self.set, n, r, g, bl, r, g, bl)
end

-- the quads as the tick leaves them (the tier, the beat, the turn, the scores, the dancers, the frame's flash), drawn by the
-- engine: written every tick and after the frame
function M.show(self, ctx)
	local rgb = TIER_RGB[ctx.tier] or TIER_RGB[0]
	local k = 0.35 + 0.65 * self.flash / 255
	local z, top = self.params.wall_z, self.params.wall_top
	for i = 0, LAMPS - 1 do   -- the lamps, additive over the wall
		local x = (i - (LAMPS - 1) / 2) * 800
		local r, g, b = scaled(rgb, (i + ctx.beat) % 2 == 0 and k or k * 0.5)
		quad(self, i + 1, { x - LAMP_W / 2, top - 420, z }, { x + LAMP_W / 2, top - 420, z }, { x + LAMP_W / 2, top - 120, z },
			{ x - LAMP_W / 2, top - 120, z }, r, g, b)
	end
	if ctx.turn == 1 or ctx.turn == 2 then   -- the turn player's half of the floor
		local s = ctx.turn == 1 and -1 or 1
		local r, g, b = scaled(rgb, 0.18 + 0.12 * self.flash / 255)
		quad(self, LAMPS + 1, { 0, 3, 1800 }, { s * 3600, 3, 1800 }, { s * 3600, 3, -1800 }, { 0, 3, -1800 }, r, g, b)
	else bust.scene.quad_off(self.set, LAMPS + 1) end
	if ctx.dancers and ctx.scores and ctx.scores[1] ~= ctx.scores[2] then   -- the leader's pad
		local lead = ctx.scores[1] > ctx.scores[2] and 1 or 2
		local d = ctx.dancers[lead]
		local r, g, b = scaled(lead == 1 and { 255, 60, 60 } or { 60, 120, 255 }, 0.5 + 0.5 * self.flash / 255)
		quad(self, LAMPS + 2, { d[1] - 420, 5, d[3] + 420 }, { d[1] + 420, 5, d[3] + 420 }, { d[1] + 420, 5, d[3] - 420 },
			{ d[1] - 420, 5, d[3] - 420 }, r, g, b)
	else bust.scene.quad_off(self.set, LAMPS + 2) end
end

function M.tick(self, ctx) M.show(self, ctx) end

return M
