-- RAIL RIDE's show: what a stage script does with the chart's sections (.claude/docs/engine/CHARTS.md).
--
-- The ride never moves the set: the things beside the tracks are drawn sliding past, at a speed that follows the current
-- section's name (ctx.section_name, from stage.bdat's [sections]):
--   tunnel   slow; wall ribs and a ceiling behind the tracks
--   open     faster; a dusk sky and posts
--   rush     fastest; the balls bounce along the back track on the beat
-- params: cart = { node, x, z, height }, balls = { nodes }, tracks = { z, ... }, half.
--
-- It shows things in the three ways a behaviour has (.claude/docs/engine/CONTENT.md "Stage behaviours", "Retained objects"):
--   a retained set   the backdrop: 96 colour quads written when the phase or its fade changes, drawn by the engine in
--                    every draw with no script running. The way for whatever holds still between changes.
--   draw             the sleepers, ribs and posts that slide past: drawn in every draw at the distance ridden up to that
--                    draw (ctx.sub, its place between this tick and the next), so they move at the display's rate, not
--                    in 50 steps a second. The way for motion of the script's own, at the price of running it every draw.
--   late_draw        the rush's streaks: screen polygons over the scene and the dancers.
local M = {}

local SPEED = { tunnel = 14, open = 34, rush = 62 }   -- units a tick
local SLEEPER, RIB, POST = 320, 1600, 2400            -- the spacing of the things that pass

function M.init(self, ctx)
	self.scroll, self.speed = 0, SPEED.tunnel
	self.beat, self.kick = ctx.beat, 0
	self.phase, self.fade = "tunnel", 1
	-- the chart as data: the first beat of the rush, for the balls' entrance
	local chart = bust.stage.chart()
	self.rush_at = nil
	for _, s in ipairs(chart and chart.sections or {}) do
		if s.name == "rush" then self.rush_at = s.start; break end
	end
	-- the backdrop's set: a quad a cell, made once and all of them always shown
	self.set = bust.scene.quads(M.COLS * M.ROWS, { style = "colour" })
	M.backdrop(self)
end

local function phase_of(ctx)
	local name = ctx.section_name
	return SPEED[name] and name or "tunnel"
end

function M.tick(self, ctx)
	local phase = phase_of(ctx)
	local changed = phase ~= self.phase or self.fade < 1
	if phase ~= self.phase then self.phase, self.fade = phase, 0 end
	self.fade = math.min(1, self.fade + 0.02)
	-- the speed eases to the phase's; the distance ridden is its sum
	self.speed = self.speed + (SPEED[phase] - self.speed) * 0.03
	self.scroll = self.scroll + self.speed
	if ctx.beat ~= self.beat then self.beat, self.kick = ctx.beat, 1 end
	self.kick = self.kick * 0.9

	-- the cart rattles more the faster it goes; player 1 stands on its deck and moves with it
	local c = self.params.cart
	local rattle = self.speed / SPEED.rush
	local bob = math.sin(ctx.tick * 0.9) * 6 * rattle + self.kick * 10
	local sway = math.sin(ctx.tick * 0.23) * 14 * rattle
	bust.mesh.set(c.node, { t = { math.floor(c.x + sway), math.floor(bob), c.z }, rot = { 0, 0, 0 }, scale = { 4096, 4096, 4096 } })
	bust.dancer.offset(1, sway, c.height + 14 + bob, 0)

	-- the balls: hidden before the rush, then along the back track from the right, a bounce a beat
	local back = self.params.tracks[1]
	local chart_beat = ctx.beat + (1 - self.kick)   -- a rough place within the beat, for the bounce's phase
	for k, node in ipairs(self.params.balls) do
		if phase ~= "rush" then
			bust.mesh.hide(node)
		else
			local since = self.rush_at and (ctx.beat - self.rush_at) or 0
			local x = self.params.half - ((since * 260 + k * 1500 + self.scroll * 0.25) % (2 * self.params.half))
			local hop = math.abs(math.sin((chart_beat + k / 3) * math.pi))
			bust.mesh.set(node, { t = { math.floor(x), math.floor(240 + 700 * hop), back }, rot = { 0, (ctx.tick * 60 + k * 900) & 0xfff, 0 },
				scale = { 4096, 4096, 4096 } })
		end
	end
	if changed then M.backdrop(self) end
end

local function mix(a, b, t) return math.floor(a + (b - a) * t) end

local BACK, TOP = -3000, 3600

-- The backdrop, a retained set: a wall across the set at depth BACK, from one colour at the ground to another at the top,
-- in pieces small enough to be drawn (a polygon wider than 1023 pixels or taller than 511 is dropped, as on the console).
-- The tunnel's wall, or the open's dusk sky, redder in the rush. Written when it changes; the engine draws it.
M.COLS, M.ROWS = 16, 6
function M.backdrop(self)
	local half, low, high = self.params.half, { 34, 40, 36 }, { 14, 16, 18 }
	if self.phase ~= "tunnel" then
		local t = self.phase == "rush" and self.fade or 0
		low, high = { mix(230, 255, t), mix(120, 70, t), mix(90, 60, t) }, { mix(40, 70, t), mix(30, 20, t), mix(90, 60, t) }
	end
	local n = 0
	for r = 0, M.ROWS - 1 do
		local y0, y1 = TOP * r / M.ROWS, TOP * (r + 1) / M.ROWS
		local c0 = { mix(low[1], high[1], r / M.ROWS), mix(low[2], high[2], r / M.ROWS), mix(low[3], high[3], r / M.ROWS) }
		local c1 = { mix(low[1], high[1], (r + 1) / M.ROWS), mix(low[2], high[2], (r + 1) / M.ROWS), mix(low[3], high[3], (r + 1) / M.ROWS) }
		for c = 0, M.COLS - 1 do
			local x0, x1 = -half + 2 * half * c / M.COLS, -half + 2 * half * (c + 1) / M.COLS
			n = n + 1
			-- record n: its corners in ring order, the first two in colour c0, the last two in c1
			bust.scene.quad(self.set, n, { x0, y0, BACK }, { x1, y0, BACK }, { x1, y1, BACK }, { x0, y1, BACK }, 0, 0, 0, 0, -1, 0, 0, "opaque")
			bust.scene.quad_colours(self.set, n, c0[1], c0[2], c0[3], c1[1], c1[2], c1[3])
		end
	end
end

-- A hook that runs in every draw should make no garbage: the four corners are tables kept here and written in place.
local P1, P2, P3, P4 = { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }
local function corners(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3)
	P1[1], P1[2], P1[3], P2[1], P2[2], P2[3] = x0, y0, z0, x1, y1, z1
	P3[1], P3[2], P3[3], P4[1], P4[2], P4[3] = x2, y2, z2, x3, y3, z3
end

-- an upright bar from the ground to `top`, in pieces
local function column(x0, x1, z, top, r, g, b)
	for k = 0, M.ROWS - 1 do
		local y0, y1 = top * k / M.ROWS, top * (k + 1) / M.ROWS
		corners(x0, y0, z, x1, y0, z, x1, y1, z, x0, y1, z)
		bust.immediate.colour_quad(P1, P2, P3, P4, r, g, b)
	end
end

-- The things that slide past, drawn in every draw: on a tick where the ride stands (ctx.sub 0), between two ticks the
-- part of the tick's distance the draw is past it. Nothing is kept: each draw works its places out again. Things spaced
-- `step` apart that pass at a factor of the ride's speed start at -half - (ridden * factor) % step.
function M.draw(self, ctx)
	local half, tracks = self.params.half, self.params.tracks
	local ridden = self.scroll + self.speed * ctx.sub
	-- the sleepers under every track
	for _, z in ipairs(tracks) do
		for x = -half - ridden % SLEEPER, half + SLEEPER, SLEEPER do
			local x0, x1 = math.max(-half, x), math.min(half, x + 90)
			if x1 > x0 then
				corners(x0, 6, z + 330, x1, 6, z + 330, x1, 6, z - 330, x0, 6, z - 330)
				bust.immediate.colour_quad(P1, P2, P3, P4, 96, 70, 48)
			end
		end
	end
	if self.phase == "tunnel" then
		-- lit ribs on the tunnel's wall
		for x = -half - ridden % RIB, half + RIB, RIB do
			local x0, x1 = math.max(-half, x), math.min(half, x + 220)
			if x1 > x0 then column(x0, x1, BACK + 20, TOP, 70, 78, 66) end
		end
	else
		-- posts, at half the speed (they are further away)
		for x = -half - (ridden * 0.5) % POST, half + POST, POST do
			local x0, x1 = math.max(-half, x), math.min(half, x + 80)
			if x1 > x0 then column(x0, x1, BACK + 20, 1900, 30, 26, 40) end
		end
	end
end

-- The rush's streaks, over the scene and the dancers: thin additive screen polygons flying right to left, more of them
-- as the rush sets in. Screen coordinates are the drawing space's (bust.view.screen_size). The polygon's table is kept
-- and written in place, as the corners above.
local STREAKS = 10
local STREAK = { x = { 0, 0, 0, 0 }, y = { 0, 0, 0, 0 }, colour = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } }, depth = 1, blend = "additive" }
function M.late_draw(self, ctx)
	if self.phase ~= "rush" then return end
	local w, h = bust.view.screen_size()
	local ridden = self.scroll + self.speed * ctx.sub
	local sx, sy, col = STREAK.x, STREAK.y, STREAK.colour
	for k = 1, math.floor(STREAKS * self.fade) do
		local len = 50 + (k * 37) % 70
		local x = w - (ridden * (2 + k % 3) + k * 173) % (w + len)
		local y = 20 + (k * 97) % (h - 40)
		local c = 40 + (k * 29) % 50
		sx[1], sx[2], sx[3], sx[4] = x, x + len, x + len, x
		sy[1], sy[2], sy[3], sy[4] = y, y, y + 1, y + 1
		col[2][1], col[2][2], col[2][3], col[3][1], col[3][2], col[3][3] = c, c, c, c, c, c   -- bright at the leading end
		bust.immediate.screen_poly(STREAK)
	end
end

return M
