-- RAIL RIDE's set: three tracks along x on a dark bed, a cart under player 1 on the middle track, three balls for the back
-- track. Engine model units, Y up; the dancers stand at x -/+784, z 0. Everything that moves past the dancers (sleepers,
-- wall ribs, posts) is drawn by the show, so the set itself is what stays with the camera.
local S = {}

S.HALF = 4800                         -- the set runs x -HALF .. HALF
S.TRACKS = { -1500, 0, 1300 }         -- the tracks' z: back, middle, front
S.CART = { node = 1, x = -784, z = 0, height = 150 }   -- bust.mesh nodes are 0-based
S.BALLS = { 2, 3, 4 }
local GAUGE, RAIL = 260, 30           -- half the distance between a track's rails; half a rail's width
local PIECE = 600                     -- the length of a piece of bed or rail

local nodes = {
	{ name = "bed" },
	{ name = "cart", t = { S.CART.x, 0, S.CART.z } },
	{ name = "ball_1" }, { name = "ball_2" }, { name = "ball_3" },
}
local faces = {}

local function quad(node, a, b, c, d, rgb, normal, extra)
	local f = { node = node, a, b, c, d, rgb = rgb, normal = normal }
	for k, v in pairs(extra or {}) do f[k] = v end
	faces[#faces + 1] = f
end

-- a box from (x0, y0, z0) to (x1, y1, z1) in its node's space, without its underside
local function box(node, x0, y0, z0, x1, y1, z1, rgb)
	quad(node, { x0, y0, z1 }, { x1, y0, z1 }, { x1, y1, z1 }, { x0, y1, z1 }, rgb, { 0, 0, 1 })
	quad(node, { x1, y0, z0 }, { x0, y0, z0 }, { x0, y1, z0 }, { x1, y1, z0 }, rgb, { 0, 0, -1 })
	quad(node, { x1, y0, z1 }, { x1, y0, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, rgb, { 1, 0, 0 })
	quad(node, { x0, y0, z0 }, { x0, y0, z1 }, { x0, y1, z1 }, { x0, y1, z0 }, rgb, { -1, 0, 0 })
	quad(node, { x0, y1, z1 }, { x1, y1, z1 }, { x1, y1, z0 }, { x0, y1, z0 }, rgb, { 0, 1, 0 })
end

function S.geometry()
	if #faces > 0 then return { nodes = nodes, faces = faces } end
	-- the bed, at the floor's depth: tiles shading away from the camera. A face must stay small on screen: as on the
	-- console, a polygon wider than 1023 pixels or taller than 511 is not drawn, so long things are built in pieces
	for k = 0, 7 do
		local z0, z1 = -3000 + k * 750, -3000 + (k + 1) * 750
		local c = 26 + 5 * k
		for x0 = -S.HALF, S.HALF - PIECE, PIECE do
			quad(1, { x0, 0, z1 }, { x0 + PIECE, 0, z1 }, { x0 + PIECE, 0, z0 }, { x0, 0, z0 }, { c, c - 2, c + 8 }, { 0, 1, 0 }, { floor = true })
		end
	end
	-- the rails: two a track, a little above the bed
	for _, z in ipairs(S.TRACKS) do
		for _, side in ipairs({ -1, 1 }) do
			local zc = z + side * GAUGE
			for x0 = -S.HALF, S.HALF - PIECE, PIECE do
				quad(1, { x0, 24, zc + RAIL }, { x0 + PIECE, 24, zc + RAIL }, { x0 + PIECE, 24, zc - RAIL }, { x0, 24, zc - RAIL }, { 150, 150, 165 }, { 0, 1, 0 })
				quad(1, { x0, 0, zc + RAIL }, { x0 + PIECE, 0, zc + RAIL }, { x0 + PIECE, 24, zc + RAIL }, { x0, 24, zc + RAIL }, { 110, 110, 125 }, { 0, 0, 1 })
			end
		end
	end
	-- the cart: a deck on a frame, four wheels; its top is CART.height above the bed
	local h = S.CART.height
	box(2, -420, 70, -330, 420, h, 330, { 170, 96, 40 })
	box(2, -440, h, -350, 440, h + 14, 350, { 210, 130, 60 })
	for _, wx in ipairs({ -280, 280 }) do
		for _, wz in ipairs({ -GAUGE, GAUGE }) do box(2, wx - 70, 20, wz - 40, wx + 70, 110, wz + 40, { 60, 60, 70 }) end
	end
	-- the balls: an octahedron each, 220 in radius about its node
	local R = 220
	local tip = { { R, 0, 0 }, { 0, 0, R }, { -R, 0, 0 }, { 0, 0, -R } }
	for n = 3, 5 do
		for k = 1, 4 do
			local a, b = tip[k], tip[k % 4 + 1]
			local nx, nz = (a[1] + b[1]) / R, (a[3] + b[3]) / R
			faces[#faces + 1] = { node = n, b, a, { 0, R, 0 }, rgb = { 70, 150, 255 }, normal = { nx, 1, nz } }
			faces[#faces + 1] = { node = n, a, b, { 0, -R, 0 }, rgb = { 40, 90, 200 }, normal = { nx, -1, nz } }
		end
	end
	return { nodes = nodes, faces = faces }
end

-- the intro's camera path (section 0): along the tracks from the left, round to the neutral pose
function S.intro()
	local path = {}
	for k = 0, 24 do
		local t = k / 24
		local e = 1 - (1 - t) * (1 - t)
		path[#path + 1] = { math.floor(-4200 * (1 - e) + 0.5), math.floor(752 + 500 * (1 - e) + 0.5),
			math.floor(4000 - 1400 * (1 - e) + 0.5), math.floor(-784 * (1 - e) + 0.5), 752, 0 }
	end
	return path
end

return S
