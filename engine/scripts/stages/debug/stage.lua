-- The engine's debug stage (.claude/docs/engine/STAGES.md): always defined, the stage a round falls back to when its own is missing
-- or does not load, and the one a dancer without a stage dances on. Everything here is the engine's own: the geometry is
-- built below, the numbers are in stage.bdat, the effects and the camera are show.lua and camera.lua. It is also the
-- reference package for a stage of its own (no disc base).
--
-- Units are the engine's model units, Y up: the dancers stand at x -/+784 (0x310), the camera's neutral pose is
-- (0, 752, 4000) looking at (0, 752, 0).

local HALF, STEP, WALL = 3600, 600, 3000

local nodes = {
	{ name = "room" },                                     -- 1: the floor, the walls, the axes
	{ name = "pillar_left", t = { -3000, 0, -3000 } },     -- 2..5: the pillars (show.lua turns them on the beat)
	{ name = "pillar_right", t = { 3000, 0, -3000 } },
	{ name = "pillar_front_left", t = { -3000, 0, 1800 } },
	{ name = "pillar_front_right", t = { 3000, 0, 1800 } },
}

local faces = {}

-- a quad with its corners counter-clockwise from the front
local function quad(node, a, b, c, d, rgb, normal, extra)
	local f = { node = node, a, b, c, d, rgb = rgb, normal = normal }
	for k, v in pairs(extra or {}) do f[k] = v end
	faces[#faces + 1] = f
end

-- the floor: a checker of STEP tiles, its centre lines red (x) and blue (z), drawn at the floor's depth
for i = -HALF / STEP, HALF / STEP - 1 do
	for j = -HALF / STEP, HALF / STEP - 1 do
		local x0, z0 = i * STEP, j * STEP
		local x1, z1 = x0 + STEP, z0 + STEP
		local dark = (i + j) % 2 == 0
		local rgb = dark and { 52, 54, 66 } or { 86, 90, 108 }
		if j == -1 or j == 0 then rgb = dark and { 120, 46, 46 } or { 150, 62, 62 } end   -- along x
		if i == -1 or i == 0 then rgb = dark and { 46, 58, 130 } or { 62, 78, 160 } end   -- along z
		quad(1, { x0, 0, z1 }, { x1, 0, z1 }, { x1, 0, z0 }, { x0, 0, z0 }, rgb, { 0, 1, 0 }, { floor = true })
	end
end

-- the back and side walls: panels shading from deep blue to violet with height
local ROWS, COLS = 3, 6
for r = 0, ROWS - 1 do
	local y0, y1 = r * WALL / ROWS, (r + 1) * WALL / ROWS
	local rgb = { 40 + 30 * r, 44 + 10 * r, 110 + 20 * r }
	for c = 0, COLS - 1 do
		local a0, a1 = -HALF + c * 2 * HALF / COLS, -HALF + (c + 1) * 2 * HALF / COLS
		local shade = (r + c) % 2 == 0 and 1.0 or 0.85
		local col = { rgb[1] * shade, rgb[2] * shade, rgb[3] * shade }
		quad(1, { a0, y0, -HALF }, { a1, y0, -HALF }, { a1, y1, -HALF }, { a0, y1, -HALF }, col, { 0, 0, 1 })     -- back
		quad(1, { -HALF, y0, a1 }, { -HALF, y0, a0 }, { -HALF, y1, a0 }, { -HALF, y1, a1 }, col, { 1, 0, 0 })     -- left
		quad(1, { HALF, y0, a0 }, { HALF, y0, a1 }, { HALF, y1, a1 }, { HALF, y1, a0 }, col, { -1, 0, 0 })        -- right
	end
end

-- a box of half sizes (hx, h, hz) standing on y = 0 in its node's space
local function box(node, hx, h, hz, rgb)
	local p = function(x, y, z) return { x * hx, y * h, z * hz } end
	quad(node, p(-1, 0, 1), p(1, 0, 1), p(1, 1, 1), p(-1, 1, 1), rgb, { 0, 0, 1 })
	quad(node, p(1, 0, -1), p(-1, 0, -1), p(-1, 1, -1), p(1, 1, -1), rgb, { 0, 0, -1 })
	quad(node, p(1, 0, 1), p(1, 0, -1), p(1, 1, -1), p(1, 1, 1), rgb, { 1, 0, 0 })
	quad(node, p(-1, 0, -1), p(-1, 0, 1), p(-1, 1, 1), p(-1, 1, -1), rgb, { -1, 0, 0 })
	quad(node, p(-1, 1, 1), p(1, 1, 1), p(1, 1, -1), p(-1, 1, -1), rgb, { 0, 1, 0 })
end

for n = 2, 5 do box(n, 150, 2400, 150, { 150, 150, 160 }) end

-- the origin's axes, unlit: x red, y green, z blue (the debug look)
local function bar(a, b, c, d, rgb) quad(1, a, b, c, d, rgb, nil, { double = true }) end
bar({ 0, 2, -12 }, { 400, 2, -12 }, { 400, 2, 12 }, { 0, 2, 12 }, { 255, 40, 40 })
bar({ -12, 2, 0 }, { 12, 2, 0 }, { 12, 2, 400 }, { -12, 2, 400 }, { 40, 80, 255 })
bar({ -12, 0, 0 }, { 12, 0, 0 }, { 12, 400, 0 }, { -12, 400, 0 }, { 40, 255, 40 })

-- the intro path (section 0 of the camera): high in front, down to the neutral pose (0, 752, 4000) -> (0, 752, 0)
local intro = {}
for k = 0, 24 do
	local t = k / 24
	local e = 1 - (1 - t) * (1 - t)
	local ang = (1 - e) * 1.2
	intro[#intro + 1] = { math.floor(math.sin(ang) * 5200 * (1 - e) + 0.5), math.floor(752 + 2600 * (1 - e) + 0.5),
		math.floor(4000 + 1600 * (1 - e) * math.cos(ang) + 0.5), 0, 752, 0 }
end

return {
	name = "DEBUG STAGE",
	data = "stage.bdat",
	music = "@chart",   -- the engine's own drum-and-bass on the chart's beats (app/chart_song.h)
	geometry = function(bust) return { nodes = nodes, faces = faces } end,
	camera = { { records = intro } },
	behaviours = { { script = "stages.debug.show", pillars = { 1, 2, 3, 4 },   -- bust.mesh nodes are 0-based
		 wall_z = -HALF + 40, wall_top = WALL },
		{ script = "stages.debug.camera" } },
}
