-- Beams of light from three points each of a data node down to the floor, cast by a light that circles above the stage
-- (KAPO: the frame function's f_801e1994, the setup f_801e182c; .claude/docs/decomp/overlay_stages.md "KAPO's beams"):
--   * on from the first frame the score tier is not 0; the colour fades in from black towards `colour`, dt a tick, and
--     the light turns 8 a tick about y at radius 8000, height -6000;
--   * each beam's three points are cast onto the floor along the light; between the points and the floor four rows of
--     three additive Gouraud quads (the outer faces only), each row a fifth dimmer, and an additive flat triangle on the
--     floor at a third of the colour;
--   * a beam is lit by how directly it faces away from the light in x / z (none beyond about 29 degrees off).
-- params: node (the data node: 3 points a beam), beams, colour (the colour faded to). Each beam is two retained sets the
-- engine draws (.claude/docs/engine/CONTENT.md "Retained objects"): its 12 quads (RotAverageNclip4: culled when they turn away,
-- the average otz less 0x120 in the ordering table) and its floor triangle; written after each frame, the view's facing
-- test left to the draw. A beam lit on the frame before is moved (`quad_at`), so the engine draws it between ticks from
-- that frame's corners and colours to this one's.
local idiv = bust.math.idiv

local M = {}

local RADIUS, HEIGHT, TURN = 8000, -6000, 8

local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local function rsin(a) return lround(math.sin((a & 0xfff) * math.pi / 2048.0) * 4096.0) end
local function rcos(a) return rsin(a + 0x400) end

-- SquareRoot0 (0x8004a5e0), as an integer square root
local function isqrt(v)
	if v <= 0 then return 0 end
	local r = math.floor(math.sqrt(v))
	while r * r > v do r = r - 1 end
	while (r + 1) * (r + 1) <= v do r = r + 1 end
	return r
end

local function mid(a, b) return { idiv(a[1] + b[1], 2), idiv(a[2] + b[2], 2), idiv(a[3] + b[3], 2) } end

function M.init(self, ctx)
	local p = self.params
	self.on, self.angle, self.fade = false, 0, { 0, 0, 0 }
	self.beams = {}
	local pts = p.node and bust.mesh.node_vertices(p.node)
	if not pts then return end
	for b = 0, p.beams - 1 do   -- the setup: each point scaled by 0x600 / 0x1000, rounded towards 0
		local beam = {}
		for k = 1, 3 do
			local v = pts[b * 3 + k]
			if not v then return end
			beam[k] = { idiv(v[1] * 0x600, 0x1000), idiv(v[2] * 0x600, 0x1000), idiv(v[3] * 0x600, 0x1000) }
		end
		self.beams[b + 1] = beam
	end
	self.quads, self.floors, self.lit = {}, {}, {}
	for b = 1, #self.beams do
		self.quads[b] = bust.scene.quads(12, { near = 0x120, cull = true, bins = 0x120 })
		self.floors[b] = bust.scene.quads(1, { tri = true, near = 0x180, less = 0xa, bins = 0x18a })
	end
end

-- one frame: on for good once the tier is not 0; unless paused the light turns and the colour fades towards its target
function M.step(self, tier, dt)
	if tier ~= 0 then self.on = true end
	if not self.on or dt == 0 then return end
	self.angle = (self.angle + dt * TURN) % 0x1000
	local c = self.params.colour
	for i = 1, 3 do
		if self.fade[i] < c[i] then self.fade[i] = math.min(self.fade[i] + dt, c[i]) else self.fade[i] = c[i] end
	end
end

function M.frame(self, ctx, dt)
	M.step(self, ctx.tier, dt)
	M.show(self)
end

-- the light's place
function M.light(self)
	return { idiv(rcos(self.angle) * RADIUS, 0x1000), HEIGHT, idiv(rsin(self.angle) * RADIUS, 0x1000) }
end

-- a beam's light level (0..0x1000): the cosine in x / z between its centre and the direction away from the light, from
-- 0xe00 up, times 8
function M.level(c, L)
	local s1 = c[1] * -L[1] + c[3] * -L[3]
	if s1 <= 0 then return 0 end
	local s0, lv = isqrt(c[1] * c[1] + c[3] * c[3]), isqrt(L[1] * L[1] + L[3] * L[3])
	if s0 == 0 or lv == 0 then return 0 end
	local cs = idiv(idiv(s1, s0) << 12, lv)
	if cs > 0x1000 then cs = 0x1000 end
	cs = (cs - 0xe00) * 8
	return cs > 0 and cs or 0
end

-- a beam's five rows of three points: the points, a quarter, a half and three quarters of the way, and the floor
function M.rows(beam, L)
	local floor = {}
	for k = 1, 3 do
		local p = beam[k]
		floor[k] = { p[1] + idiv(L[1] * p[2], -L[2]), 0, p[3] + idiv(L[3] * p[2], -L[2]) }
	end
	local r = { beam, {}, {}, {}, floor }
	for k = 1, 3 do
		r[3][k] = mid(beam[k], floor[k])
		r[2][k] = mid(beam[k], r[3][k])
		r[4][k] = mid(r[3][k], floor[k])
	end
	return r
end

local function scaled(c, lvl) return c < 0 and 0 or idiv(c * lvl, 0x1000) end

-- a row's colour: the fade less s fifths of it, times the beam's level
local function row_colour(f, s, lvl)
	return { scaled(f[1] - idiv(s * f[1], 5), lvl), scaled(f[2] - idiv(s * f[2], 5), lvl), scaled(f[3] - idiv(s * f[3], 5), lvl) }
end

-- each beam lit (its level over 0) by rows of three additive gouraud quads from the points to the floor, a fifth dimmer a
-- row, and the floor's triangle (RotTransPers3's otz, the third point's, less 0xa, then less 0x180 inside the table) at a
-- third of the colour; the view's facing test (its forward axis . the beam's centre >= 0) in the draw
function M.show(self)
	if not self.quads then return end
	local L = M.light(self)
	for b, beam in ipairs(self.beams) do
		local q, fl = self.quads[b], self.floors[b]
		local c = { idiv(beam[1][1] + beam[2][1] + beam[3][1], 3), idiv(beam[1][2] + beam[2][2] + beam[3][2], 3), idiv(beam[1][3] + beam[2][3] + beam[3][3], 3) }
		local lvl = self.on and M.level(c, L) or 0
		if lvl > 0 then
			local r = M.rows(beam, L)
			local n = 0
			for s = 0, 3 do
				local ca, cb = row_colour(self.fade, s, lvl), row_colour(self.fade, s + 1, lvl)
				for k = 1, 3 do
					local k2 = k % 3 + 1
					n = n + 1
					if self.lit[b] then bust.scene.quad_at(q, n, r[s + 1][k], r[s + 1][k2], r[s + 2][k], r[s + 2][k2])
					else bust.scene.quad(q, n, r[s + 1][k], r[s + 1][k2], r[s + 2][k], r[s + 2][k2], 0, 0, 0, 0, -1, 0, 0, "additive") end
					bust.scene.quad_colours(q, n, ca[1], ca[2], ca[3], cb[1], cb[2], cb[3])
					bust.scene.quad_face(q, n, c[1], c[2], c[3])
				end
			end
			local f = { scaled(idiv(self.fade[1], 3), lvl), scaled(idiv(self.fade[2], 3), lvl), scaled(idiv(self.fade[3], 3), lvl) }
			if self.lit[b] then bust.scene.quad_at(fl, 1, r[5][1], r[5][2], r[5][3], r[5][3])
			else bust.scene.quad(fl, 1, r[5][1], r[5][2], r[5][3], r[5][3], 0, 0, 0, 0, -1, 0, 0, "additive") end
			bust.scene.quad_colours(fl, 1, f[1], f[2], f[3], f[1], f[2], f[3])
			bust.scene.quad_face(fl, 1, c[1], c[2], c[3])
			self.lit[b] = true
		else
			self.lit[b] = false
			for n = 1, 12 do bust.scene.quad_off(q, n) end
			bust.scene.quad_off(fl, 1)
		end
	end
end

return M
