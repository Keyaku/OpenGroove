-- Spotlights turning about y that light a dancer standing in one of their pools (GAS's per-frame 0x801e2428..0x801e2608,
-- f_801e2204 / f_801e20d8; .claude/docs/decomp/overlay_stages.md "GAS's spotlight"). The speed climbs one a frame to slow at tier 1
-- and fast from tier 2; the angle gains speed x dt / 16. params: nodes (the beam props), root_slot (the root slot the turn
-- is built in, which takes it too: GAS's slot 0, 0x801e24cc..0x801e2508), pool_node (a data node: four pools of four
-- corners, x 3 / 8), slow, fast, lit, unlit (the dancers' first colour column inside a pool, outside).
local asr, idiv = bust.math.asr, bust.math.idiv

local M = {}

local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end
local function rsin(a) return lround(math.sin((a & 0xfff) * math.pi / 2048.0) * 4096.0) end

-- the pools' sixteen corners (self.pools, the data node's points) x 3 / 8, then turned by the angle; kept for those pools and
-- that angle
local function turn(self)
	if self.pool_of ~= self.pools then
		self.pool_of, self.turned, self.pool, self.qx, self.qy, self.qz = self.pools, nil, {}, {}, {}, {}
		for j = 1, 16 do
			local v = self.pools[j]
			self.pool[3 * j - 2], self.pool[3 * j - 1], self.pool[3 * j] = asr(v[1] * 3, 3), asr(v[2] * 3, 3), asr(v[3] * 3, 3)
		end
	end
	if self.turned == self.angle then return end
	self.turned = self.angle
	local c, sn = rsin(self.angle + 0x400), rsin(self.angle)
	local v, qx, qy, qz = self.pool, self.qx, self.qy, self.qz
	for j = 1, 16 do
		local x, z = v[3 * j - 2], v[3 * j]
		qx[j], qy[j], qz[j] = asr(c * x + sn * z, 12), v[3 * j - 1], asr(-sn * x + c * z, 12)
	end
end

-- the cross product of each edge with the vector to the point must lean the way edge 0's does (the original shifts both
-- vectors down first; only the direction survives, so the sign of the exact dot product decides)
local function in_quad(self, k, px, py, pz)
	local qx, qy, qz = self.qx, self.qy, self.qz
	local f1, f2, f3
	for i = 1, 4 do
		local a, b = 4 * k + i, 4 * k + i % 4 + 1
		local e1, e2, e3 = qx[b] - qx[a], qy[b] - qy[a], qz[b] - qz[a]
		local r1, r2, r3 = px - qx[a], py - qy[a], pz - qz[a]
		local c1, c2, c3 = e2 * r3 - e3 * r2, e3 * r1 - e1 * r3, e1 * r2 - e2 * r1
		if i == 1 then f1, f2, f3 = c1, c2, c3
		elseif (f1 * 1.0) * c1 + (f2 * 1.0) * c2 + (f3 * 1.0) * c3 < 0 then return false end
	end
	return true
end

-- whether a world point stands in one of the four turned pools
function M.lit(self, pos)
	turn(self)
	for k = 0, 3 do if in_quad(self, k, pos[1], pos[2], pos[3]) then return true end end
	return false
end

function M.init(self, ctx)
	self.speed, self.angle = 0, 0
	local d = bust.mesh.node_vertices(self.params.pool_node)
	self.on = d ~= nil and #d >= 16
	if self.on then self.pools = d end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	local p = self.params
	if ctx.tier == 1 and self.speed < p.slow then self.speed = self.speed + 1 end
	if ctx.tier >= 2 and self.speed < p.fast then self.speed = self.speed + 1 end
	self.angle = (self.angle + idiv(self.speed * dt, 16)) & 0xffff
	for _, n in ipairs(p.nodes) do bust.mesh.turn_y(n, self.angle) end
	local root = p.root_slot and bust.mesh.root_node(p.root_slot) or -1
	if root >= 0 then bust.mesh.turn_y(root, self.angle) end
	if ctx.dancers then
		for i = 1, 2 do
			local v = M.lit(self, ctx.dancers[i]) and p.lit or p.unlit
			bust.light.column(i, 1, v, v, v)
		end
	end
end

return M
