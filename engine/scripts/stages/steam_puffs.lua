-- Puffs of steam from points of a data node, in two kinds (GAS: the frame function 0x801e2340 with f_801e4884 / f_801e4abc
-- and f_801e4e28 / f_801e5054, the directions made by the setup 0x801e4258; .claude/docs/decomp/overlay_stages.md "GAS's steam"):
--   * a jet: 12 puffs at one of four points, each flying along a direction turned by three random angles, revealed one a
--     frame; once all have faded the next point (of four, in turn) waits for the next start;
--   * two vents at once: 8 puffs each at two points picked by the jet's point, each vent with a direction of its own;
--   * either starts on a 1-in-128 draw a frame while it is not running; a puff moves, slows, takes the sheet's cell
--     age / 4, fades 2 a tick and is drawn additive with the EXE's billboard, its sort moved nearer as it grows.
-- params: node (the data node), cells (16 x { u8 u, pad, u8 v, pad, s16 w, s16 h }), sheet, row, jet_dir (the jet's
-- vector), bases (the vents' three vectors), jet_points = first count. The puffs are a retained billboard set the engine
-- draws (.claude/docs/engine/CONTENT.md "Retained objects"): the jet's 12, then the two vents' 8 each.
local idiv, s16, u8, asr = bust.math.idiv, bust.math.s16, bust.math.u8, bust.math.asr

local M = {}


local JET, VENT = 12, 8
-- the setup's vent directions for points 20..33 (0x801e5700, 16 bytes each): { base vector, k }, the base turned about y
-- by 0x1000 - 0x100 k
local VENT_FIRST = 20
local VENT_DIRS = { { 2, 4 }, { 3, 6 }, { 2, 2 }, { 1, 0 }, { 3, 7 }, { 2, 4 }, { 1, 8 }, { 1, 12 }, { 2, 10 }, { 3, 9 },
	{ 2, 14 }, { 3, 15 }, { 2, 10 }, { 1, 5 } }

local function u8at(t, i) return t[i + 1] or 0 end
local function s16at(t, i) return s16((t[i + 1] or 0) | ((t[i + 2] or 0) << 8)) end
local function rand(self) return self.rng:next() end

-- a point of the node scaled by 0x600 / 0x1000 (the stage's scale), rounded towards 0
local function point(self, i)
	local v = self.points and self.points[i + 1]
	if not v then return nil end
	return idiv(v[1] * 0x600, 0x1000), idiv(v[2] * 0x600, 0x1000), idiv(v[3] * 0x600, 0x1000)
end

-- a puff's record, made once with every field and started in place (.claude/docs/engine/RESOURCES.md item 7)
local function puffs(n)
	local list = {}
	for i = 1, n do list[i] = { pos = { 0, 0, 0 }, vel = { 0, 0, 0 }, bright = 0, age = 0, scale = 0, frame = 0, size = 0, marks = 0 } end
	return list
end

local function start_puff(p, x, y, z, dx, dy, dz, k, size)
	local pos, vel = p.pos, p.vel
	pos[1], pos[2], pos[3] = x, y, z
	vel[1], vel[2], vel[3] = dx * k, dy * k, dz * k
	p.bright, p.age, p.scale, p.frame, p.size, p.marks = 0x80, 0, 0, 0, size, 0
end

-- three random angles, each 0x4000 less a draw over 2^shift
local function angles(self, shift)
	local a = s16(asr(0x4000 - rand(self), shift))
	local b = s16(asr(0x4000 - rand(self), shift))
	return a, b, s16(asr(0x4000 - rand(self), shift))
end

-- f_801e4884: the jet's 12 puffs at point `self.jet_point`, y - 0x96 and z + 0x28
local function start_jet(self)
	local x, y, z = point(self, self.jet_point)
	if not x then return end
	local d = self.params.jet_dir
	for i = 1, JET do
		local k = (rand(self) >> 10) + 0x80
		local ax, ay, az = angles(self, 6)
		local dx, dy, dz = bust.math.rotate_xyz(ax, ay, az, d[1], d[2], d[3])
		start_puff(self.jet[i], x, y - 0x96, z + 0x28, dx, dy, dz, k, 0x1cc)
	end
	self.jet_first, self.jet_count, self.jet_on, self.jet_done = 0, 1, true, false
end

-- f_801e4e28: a vent's 8 puffs at point `pt` along its direction
local function start_vent(self, v, pt)
	local x, y, z = point(self, pt)
	local dir = self.dirs[pt]
	if not x or not dir then return end
	for i = 1, VENT do
		local k = (rand(self) >> 10) + 0x20
		local ax, ay, az = angles(self, 7)
		local dx, dy, dz = bust.math.rotate_xyz(ax, ay, az, dir[1], dir[2], dir[3])
		start_puff(v.puff[i], x, y, z, dx, dy, dz, k, 0x82)
	end
	v.first, v.count, v.point = 0, 1, pt
	self.vents_on, self.vents_done = true, 0
end

-- one puff's tick: `vent` moves by the previous velocity / 3000 and slows by 30 / 32, the jet by >> 12 and 59 / 64
local function step_puff(p, dt, vent, tick)
	p.marks = p.marks + 1
	p.age = p.age + dt
	for c = 1, 3 do
		local v = p.vel[c]
		if vent then
			p.vel[c] = asr(v * 30, 5)
			p.pos[c] = p.pos[c] + idiv(v, 3000)
		else
			p.pos[c] = p.pos[c] + asr(v, 12)
			p.vel[c] = asr(v * 59, 6)
		end
	end
	p.frame = math.min(idiv(p.age, 4), 15)
	p.scale = math.min(p.scale + dt * 10, 300)
	p.bright = u8(p.bright - dt * 2)
	if vent then p.size = p.size + dt * 4 end
	return p.bright >= 0x80   -- spent: below 0 as a signed byte
end

-- a group's live puffs; the first moves past each spent one, and one more puff shows a frame
local function step_group(list, first, count, n, dt, vent, tick)
	for i = first, count - 1 do
		local p = list[i + 1]
		if step_puff(p, dt, vent, tick) then p.bright = 0; first = i + 1 end
	end
	return first, math.min(count + 1, n)
end

function M.init(self, ctx)
	local p = self.params
	self.rng = bust.math.shared_rng() or bust.math.rng(1)
	self.points = p.node and bust.mesh.node_vertices(p.node)
	local sh = p.sheet
	self.sheet = type(sh) == "table" and bust.vram.texture(sh[1], sh[2]) or sh and bust.vram.texture(sh) or 0
	self.dirs = {}
	for i, e in ipairs(VENT_DIRS) do
		local b = p.bases[e[1]]
		local x, y, z = bust.math.rotate_xyz(0, 0x1000 - 0x100 * e[2], 0, b[1], b[2], b[3])
		self.dirs[VENT_FIRST + i - 1] = { x, y, z }
	end
	self.jet, self.jet_point = puffs(JET), p.jet_points[1]
	self.jet_first, self.jet_count, self.jet_on, self.jet_done = 0, 0, false, true
	self.vent = { { puff = puffs(VENT), first = 0, count = 0, point = 0 }, { puff = puffs(VENT), first = 0, count = 0, point = 0 } }
	self.shown = {}   -- the set's records that are on: one that stops is taken off once
	for k = 1, JET + 2 * VENT do self.shown[k] = false end
	self.vents_on, self.vents_done = false, 1
	-- the EXE's billboard: half sizes w x size x 32 / 5 and h x size x 4 over otz (through f32), kept for 0x60 <= otz < 0x1060
	-- and a centre without the error flag, at 0x80035b50's bin of the otz less the puff's scale; additive, the sheet's row
	if self.sheet ~= 0 and p.cells then self.set = bust.scene.billboards(JET + 2 * VENT, { depth = "ot", otz = "floor", whole = true }) end
end

-- a group's puffs from `first` to `count` on, the others off: a puff is placed anew until its second step (shown before it
-- is stepped, and at its first step, it is not blended), then moved
local function show_group(self, base, list, n, first, count, on)
	local set, cells, row, shown = self.set, self.params.cells, self.params.row or 0, self.shown
	for i = 0, n - 1 do
		local p, k = list[i + 1], base + i + 1
		if on and i >= first and i < count then
			local o = (p.frame & 15) * 8
			local u, v, w, h = u8at(cells, o), u8at(cells, o + 2), s16at(cells, o + 4), s16at(cells, o + 6)
			if p.marks <= 1 then
				bust.scene.billboard(set, k, p.pos[1], p.pos[2], p.pos[3], u, v, w, h, p.size, row, -1, self.sheet, "additive")
			else
				bust.scene.billboard_at(set, k, p.pos[1], p.pos[2], p.pos[3])
				bust.scene.billboard_cell(set, k, u, v, w, h)
				bust.scene.billboard_scale(set, k, p.size)
			end
			local b = p.bright & 0xff
			bust.scene.billboard_colour(set, k, b, b, b)
			bust.scene.billboard_depth(set, k, p.scale)
			shown[k] = true
		elseif shown[k] then
			bust.scene.billboard_off(set, k)
			shown[k] = false
		end
	end
end

local function show(self)
	if not self.set then return end
	show_group(self, 0, self.jet, JET, self.jet_first, self.jet_count, not self.jet_done)
	for g, v in ipairs(self.vent) do show_group(self, JET + (g - 1) * VENT, v.puff, VENT, v.first, v.count, self.vents_done == 0) end
end

function M.frame(self, ctx, dt)
	if dt == 0 or not self.points then return end   -- paused: nothing starts or moves
	local first, n = self.params.jet_points[1], self.params.jet_points[2]
	if (rand(self) & 0x7f) == 0 and not self.jet_on then start_jet(self) end
	if not self.jet_done then
		self.jet_first, self.jet_count = step_group(self.jet, self.jet_first, self.jet_count, JET, dt, false, ctx.tick)
		if self.jet_first == JET then
			self.jet_done, self.jet_on = true, false
			self.jet_point = self.jet_point + 1
			if self.jet_point == first + n then self.jet_point = first end
		end
	end
	if (rand(self) & 0x7f) == 0 and not self.vents_on then
		local j = self.jet_point - first
		if j >= 0 and j < n then
			if j < n // 2 then
				start_vent(self, self.vent[1], rand(self) % 3 + 24)
				start_vent(self, self.vent[2], rand(self) % 4 + 30)
			else
				start_vent(self, self.vent[1], rand(self) % 4 + 20)
				start_vent(self, self.vent[2], rand(self) % 3 + 27)
			end
		end
	end
	if self.vents_done == 0 then
		for _, v in ipairs(self.vent) do
			v.first, v.count = step_group(v.puff, v.first, v.count, VENT, dt, true, ctx.tick)
			if v.first == VENT then self.vents_done = self.vents_done + 1 end
		end
		if self.vents_done == 2 then self.vents_on = false end
	end
	show(self)
end

return M
