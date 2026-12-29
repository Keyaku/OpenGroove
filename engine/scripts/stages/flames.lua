-- Flames over emitters at a data node's points, which sway to the beat and throw rising sparks (HEAT's barrels: the
-- per-frame 0x801e18b4 runs f_801e1944(i) for the 12 flames, then f_801e26b0 for the 64 spark slots; .claude/docs/decomp/
-- overlay_stages.md "HEAT's barrel flames"). The flames and the sparks are retained billboard sets the engine draws
-- (.claude/docs/engine/CONTENT.md "Retained objects"): the flames' sizes and the sparks' places move between ticks.
-- params: node (the data node; flame i at its point first + i, * 0x600 >> 12), first, count, sparks = { from, to } (the
-- flames that throw sparks), tim (the texture), row (the flames' CLUT row), spark_uv (the two spark cells { u, v }).
local s16, idiv, imod, asr = bust.math.s16, bust.math.idiv, bust.math.imod, bust.math.asr

local M = {}

local sin12 = bust.math.sin   -- the EXE's table: the rounded sine of a 4096th of a turn, x 4096

local function rnd_mod(self, n) return n ~= 0 and imod(self.rng:next(), n) or 0 end   -- f_801e284c
local function rnd_sym(self, n)                                                          -- f_801e2804
	if n == 0 then return 0 end
	local v = self.rng:next()
	return v ~= 0 and imod(v, 2 * n) - n or 0
end

function M.init(self, ctx)
	self.on = false
	local p = self.params
	local d = bust.mesh.node_vertices(p.node)
	if not d or #d < p.first + p.count then return end
	self.rng = bust.math.shared_rng() or bust.math.rng(1)
	self.flame = {}
	for i = 0, p.count - 1 do
		local v = d[p.first + i + 1]
		-- state 0's setup: the point * 0x600 >> 12, width 300, height 0x28
		self.flame[i] = { state = 1, pos = { asr(v[1] * 0x600, 12), asr(v[2] * 0x600, 12), asr(v[3] * 0x600, 12) },
			w = 300, h = 0x28, flip = 0, frame = 0, phase = 0, timer = 0 }
	end
	self.spark = {}
	-- the sparks' records are made once; spark_on: the set's records in use (one is taken off once, as its spark ends)
	for k = 0, 63 do self.spark[k] = { alive = false, fresh = false, cell = 0, bright = 0, pos = { 0, 0, 0 } } end
	self.gate, self.spark_on = 0, {}
	-- an FT4 from the projected base: half width (w << 10) / 5 / otz, up 2 (h << 8) / otz; u (frame + 1) * 32 .. + 31, v 0xc0
	-- .. 0xff, additive (tpage | 0x20), the flames' row; the sparks: the EXE's billboard (0x80035b50), 16 x 16, scale 300,
	-- additive, grey = the brightness's low byte, half sizes ((16 * 300 >> 12) << 5) / 5 / otz by (16 * 300 >> 12) << 2 / otz
	-- (0 at any otz in the window: nothing is drawn)
	-- both linked at otz - 0x60 in the OT itself (0x801e2008; 0x80035b50 on the head, 0x801e27c4)
	self.flame_set = bust.scene.billboards(p.count, { bins = 0x60, otz = "int", extent = { 1024, 5, 256 }, anchor = "bottom", error = false })
	for i = 0, p.count - 1 do
		local f = self.flame[i]
		bust.scene.billboard(self.flame_set, i + 1, f.pos[1], f.pos[2], f.pos[3], (f.frame + 1) * 32, 0xc0, 32, 64, 0, p.row, p.tim, 0, "additive")
		bust.scene.billboard_extent(self.flame_set, i + 1, f.w, f.h)
		f.drawn_frame = f.frame
	end
	self.spark_set = bust.scene.billboards(64, { bins = 0x60, otz = "int", error = false })
	self.on = true
end

function M.tick(self, ctx) self.gate = self.gate | ctx.gate end

-- a flame's size eases to its target by 1 / div of the difference (truncated toward 0)
local function ease(f, tw, th, div)
	f.w = s16(f.w + idiv(tw - f.w, div))
	f.h = s16(f.h + idiv(th - f.h, div))
end

local function spawn(self, x, y, z)   -- f_801e265c: the first free slot, brightness 0xc0
	for k = 0, 63 do
		local s = self.spark[k]
		if not s.alive then
			local pos = s.pos
			s.alive, s.cell, s.bright, s.fresh, pos[1], pos[2], pos[3] = true, 0, 0xc0, true, x, y, z
			return
		end
	end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	local p = self.params
	local beat = (self.gate & bust.gate.beat) ~= 0
	local ended = (self.gate & bust.gate.stream_end) ~= 0
	self.gate = 0
	for i = 0, p.count - 1 do
		local f = self.flame[i]
		if f.state == 1 or f.state == 2 then
			if dt ~= 0 then
				if beat then f.flip = (f.flip + 1) & 1 end
				-- state 1: (200, 300) / (300, 0x28) by a tenth; state 2 (a tier reached): (200, 500) / (300, 0x28) by a fifth
				if f.flip == 0 then ease(f, 200, f.state == 1 and 300 or 500, f.state == 1 and 10 or 5)
				else ease(f, 300, 0x28, f.state == 1 and 10 or 5) end
			end
			if ended then f.state = 3
			elseif f.state == 1 and ctx.tier ~= 0 then f.state = 2 end
		elseif dt ~= 0 then
			-- state 3 (the song's end): a sway, each flame 0x300 behind the last
			f.phase = (f.phase + dt * 0x80) & 0x7ff
			local s = sin12((f.phase + i * 0x300) & 0x7ff)
			f.w = 200 + asr(s * 100, 12)
			f.h = 500 - asr(s * 0x1cc, 12)
		end
		if dt ~= 0 then
			f.frame = f.frame + dt
			if f.frame > 6 then f.frame = 0 end
			f.timer = f.timer - dt
			if f.timer < 1 then
				local rx, rz = rnd_sym(self, 0x96), rnd_sym(self, 0x96)
				if i >= p.sparks[1] and i <= p.sparks[2] then spawn(self, f.pos[1] + rx, f.pos[2], f.pos[3] + rz) end
				f.timer = rnd_mod(self, 0x14) + 5
			end
		end
	end
	for k = 0, 63 do
		local s = self.spark[k]
		if s.alive and dt ~= 0 then
			s.bright = s.bright - 4 * dt
			if s.bright < 0 then s.bright = 0 end
			s.pos[2] = s.pos[2] + 0x50 * dt
			s.cell = (s.cell + 1) & 1
		end
	end
	if dt ~= 0 then M.show(self) end
end

-- the flames' sizes and cells, the sparks' places, brightness and cells; a spark gone dark is freed
function M.show(self)
	local p, fs, ss, scene = self.params, self.flame_set, self.spark_set, bust.scene
	if not fs then return end
	for i = 0, p.count - 1 do
		local f = self.flame[i]
		local pos, frame = f.pos, f.frame
		scene.billboard_at(fs, i + 1, pos[1], pos[2], pos[3], nil, f.w, f.h)
		if frame ~= f.drawn_frame then scene.billboard_cell(fs, i + 1, (frame + 1) * 32, 0xc0, 32, 64) f.drawn_frame = frame end
	end
	local on, uv, row, tim = self.spark_on, p.spark_uv, p.row, p.tim
	for k = 0, 63 do
		local s, n = self.spark[k], k + 1
		if s.alive then
			local c, pos, bright = uv[s.cell + 1], s.pos, s.bright & 0xff
			if s.fresh then
				s.fresh = false
				scene.billboard(ss, n, pos[1], pos[2], pos[3], c[1], c[2], 16, 16, 0, row, tim, 0, "additive")
			else
				scene.billboard_at(ss, n, pos[1], pos[2], pos[3])
				scene.billboard_cell(ss, n, c[1], c[2], 16, 16)
			end
			scene.billboard_size(ss, n, 6, 4)
			scene.billboard_colour(ss, n, bright, bright, bright)
			if s.bright == 0 then s.alive = false end
			on[k] = true
		elseif on[k] then
			scene.billboard_off(ss, n)
			on[k] = false
		end
	end
end

return M
