-- Twelve robots (stage nodes, hidden until spawned) sent in from the four sides by score tier: at tier 0 wanderers that cross
-- the stage and stop near its centre while the special dancer stands, from tier 1 a march that stops and spins near the
-- centre, from tier 2 (once more than seven of those stand) wobbling robots that burst near the special dancer or each other.
-- A burst throws four smoke particles, flashes the dancers' light and hops the robot away or blinks it out (ROBO: the spawner
-- and the frame f_801e1f2c, the spawn f_801e2de8, the robots f_801e3078, the smoke f_801e445c / f_801e4554, the palette
-- f_801e18ec, the flash 0x801e4cfc; .claude/docs/decomp/overlay_stages.md "ROBO's robots"). params: seed, page (the robots' TIM),
-- palettes (the palette TIM of state s is palettes - s), smoke = { archive, entry } (the fresh smoke's sheet; the fading
-- smoke takes the shared effects sheet's row fade_row), scale (the robots' 0.375 x 4096). The stage's overlay tables:
-- walker_node, walker_row, walker_smoke_cell, walker_cue, walker_flash_bk, walker_flash_col.
local s16, u8, idiv, asr, sin, cos = bust.math.s16, bust.math.u8, bust.math.idiv, bust.math.asr, bust.math.sin, bust.math.cos

local M = {}

local BOTS, SMOKE = 12, 128

local function f32(x) return (string.unpack("f", string.pack("f", x))) end
local function trunc(x) return x >= 0 and math.floor(x) or -math.floor(-x) end
local function lround(x) return x >= 0 and math.floor(x + 0.5) or -math.floor(-x + 0.5) end

-- SquareRoot0 of the 32-bit sum of squares
local function dist2(dx, dz) return bust.math.sqrt0(bust.math.s32((dx * dx + dz * dz) & 0xffffffff)) end
local function mul12(a, s) return idiv(a * s, 4096) end

-- f_801e4884 / f_801e483c: rand() % n, rand() % 2n - n; 0 when rand() returns 0
local function rnd(self, n)
	local v = self.rng:next()
	return v ~= 0 and v % n or 0
end
local function rnd_pm(self, n)
	local v = self.rng:next()
	return v ~= 0 and v % (n * 2) - n or 0
end

local function cue(self, slot, k, vol)
	if self.ncue >= 16 or k < 0 or k > 4 then return end
	self.ncue = self.ncue + 1
	bust.sound.play(slot, self.t.cue[k + 1], vol)
end

-- robot k's palette row takes state st's (the palette TIM's row over the page's), unless the row holds st already
-- (f_801e18ec keeps the state by palette row, 0x801e5f04: robots 0 and 1 share row 0, so one's copy is the other's)
local function palette(self, k, st)
	local row = self.bot[k].row
	if self.palette[row] == st then return end
	bust.vram.clut_copy(self.params.palettes - st, row, self.params.page)
	self.palette[row] = st
end

-- f_801e2848: in front, x + 0x20 in 0..0x240, y in -0x20..0x110 under the stage camera
function M.onscreen(self, p)
	local sx, sy, _, behind = bust.view.project_camera(p[1], p[2], p[3])
	if not sx or behind then return false end
	local x, y = lround(sx), lround(sy)
	return x + 0x20 >= 0 and x + 0x20 <= 0x240 and y >= -0x20 and y <= 0x110
end

function M.setup(self, t)
	self.t = t
	self.rng = bust.math.shared_rng() or bust.math.rng(self.params.seed)   -- the game's one rand()
	self.bot, self.smoke, self.palette = {}, {}, {}
	for k = 0, BOTS - 1 do
		self.bot[k] = { alive = false, visible = false, kind = 0, sub = 0, side = 0, node = t.node[k + 1], row = t.row[k + 1], timer = 0, h0 = 0, h = 0,
			turn = 0, hs = 0, speed = 0, roll = 0, xrot = 0, pos = { 0, 0, 0 }, target = { 0, 0, 0 }, saved = { 0, 0, 0 } }
		self.palette[t.row[k + 1]] = 0xff
	end
	-- the smoke's records are made once and reused
	for i = 0, SMOKE - 1 do
		self.smoke[i] = { alive = false, visible = false, frame = 0, abr = 2, bright = 0, size = 0, delay = 0, life = 0, marks = 0, pos = { 0, 0, 0 }, vel = { 0, 0, 0 } }
	end
	self.smoke_shown, self.sp, self.mat = {}, { 0, 0, 0 }, {}
	self.timer, self.spawn_state, self.spawn_side, self.burst = 0, 0, 0, false
	self.vol_state, self.vol, self.vol_dir, self.vol2, self.vol2_dir = 0, 0x32, 0, 0x50, 0
	self.flash, self.flash_w, self.ncue = 0, 0, 0
end

-- f_801e445c: a smoke particle appearing after 3 frames per index
local function smoke_spawn(self, px, py, pz, vx, vy, vz, idx)
	local smoke = self.smoke
	for i = 0, SMOKE - 1 do
		local p = smoke[i]
		if not p.alive then
			p.size = s16(rnd(self, 0x40) + 0xc0)
			p.alive, p.visible, p.frame, p.abr, p.bright, p.delay, p.life, p.marks = true, false, 0, 2, 0x80, idx * 3, 0x20, 0
			local pos, vel = p.pos, p.vel
			pos[1], pos[2], pos[3], vel[1], vel[2], vel[3] = px, py, pz, vx, vy, vz
			return
		end
	end
end

-- f_801e2904: the ticks to reach `to` at `speed` (x 0xb80 / 4096)
local function eta(to, from, speed)
	if speed == 0 then return 0 end
	return s16(mul12(idiv(dist2(to[1] - from[1], to[3] - from[3]), speed), 0xb80))
end

-- f_801e2de8: a robot of `kind` from `side` in the first free record
local function spawn(self, kind, side)
	local k = 0
	while k < BOTS and self.bot[k].alive do k = k + 1 end
	if k >= BOTS then return end
	local b = self.bot[k]
	b.alive, b.visible, b.kind, b.side, b.sub = true, true, kind, side, 0
	local off, back = rnd_pm(self, 0x40), 0
	if kind == 2 then
		b.timer = (self.rng:next() & 0x80) == 0 and 0x800 or 0
		back = rnd(self, 0xa00)
	else b.timer = 0 end
	local p, t = b.pos, b.target
	if side == 0 then p[1], t[1], p[3], t[3] = off + 0x200, off + 0x200, -0x1400 - back, 0x1400
	elseif side == 1 then p[1], t[1], p[3], t[3] = off - 0x200, off - 0x200, back + 0x1400, -0x1400
	elseif side == 2 then p[1], p[3], t[3], t[1] = -0x1400 - back, off - 0x200, off - 0x200, 0x1400
	else p[1], p[3], t[3], t[1] = back + 0x1400, off + 0x200, off + 0x200, -0x1400 end
	p[2], t[2] = 0, 0
	if kind == 2 then
		if side == 0 or side == 1 then p[1], t[1] = 0, 0 else p[3], t[3] = 0, 0 end
	end
	b.saved[1], b.saved[2], b.saved[3] = t[1], t[2], t[3]
	local dx, dz = t[1] - p[1], t[3] - p[3]
	local a = s16(bust.math.ratan2(dz, dx))
	if side == 3 then a = s16(a + 0x1000) end
	b.h, b.h0, b.roll, b.xrot, b.hs = a, a, 0, 0, a
	b.speed = s16(idiv(dist2(dx, dz), 0xf0))
	palette(self, k, 0)
end

-- along the smoothed heading at its speed, on the floor
local function move(b, dt)
	b.pos[1] = b.pos[1] + mul12(b.speed, cos(b.hs)) * dt
	b.pos[2] = 0
	b.pos[3] = b.pos[3] + mul12(b.speed, sin(b.hs)) * dt
end

local function hs_follow(b, dt, div)
	for _ = 1, dt do b.hs = s16(b.hs + idiv(b.h - b.hs, div)) end
end

-- LAB_801e34d4: turn toward the target at 0x20 a tick, rolling into the turn
local function steer(b, dt)
	local a = bust.math.ratan2(b.target[3] - b.pos[3], b.target[1] - b.pos[1])
	if b.side == 3 then a = a + 0x1000 end
	local h = b.h
	if h < a and a - h > 0x7ff then a = a - 0x1000 end
	if a < h and h - a > 0x7ff then a = a + 0x1000 end
	local rate = dt * 0x20
	if h ~= a then
		if a < h then
			if h - a > rate then b.h, b.roll = s16(h - rate), s16(math.min(b.roll + dt * 0x48, 0x180)) else b.h = s16(a) end
		else
			if a - h <= rate then b.h = s16(a) else b.h, b.roll = s16(h + rate), s16(math.max(b.roll - dt * 0x48, -0x180)) end
		end
	end
	if b.roll > 0 then b.roll = s16(b.roll - dt * 0x18) end
	if b.roll < 0 then b.roll = s16(b.roll + dt * 0x18) end
	hs_follow(b, dt, 4)
end

local function kill(b) b.alive, b.visible = false, false end

local function burst_smoke(self, b)
	local px, py, pz = s16(b.pos[1]), s16(b.pos[2]), s16(b.pos[3])
	for i = 0, 3 do
		local vx = s16(rnd_pm(self, 0x70))
		local vy = s16(rnd(self, 0x90))
		local vz = s16(rnd_pm(self, 0x70))
		smoke_spawn(self, px, py, pz, vx, vy, vz, i)
	end
	self.flash = 0x2000
end

local function toward0(v, d) if v < 0 then return math.min(v + d, 0) elseif v > 0 then return math.max(v - d, 0) end return 0 end

local function bot_frame(self, k, dt, sp)
	local b = self.bot[k]
	local dsp, hsp = 0x7fffffff, 0x7fffffff
	if sp then dsp, hsp = dist2(sp[1] - b.pos[1], sp[2] - b.pos[3]), sp[3] end
	if dt == 0 then return end
	local kind = b.kind
	if kind == 0 then
		if b.sub == 1 then
			b.timer = s16(b.timer - dt)
			if b.timer <= 0 then
				b.target[1], b.target[2], b.target[3] = mul12(cos(b.h0), 0x600), 0, mul12(sin(b.h0), 0x600)
				b.timer = eta(b.target, b.pos, b.speed)
				if M.onscreen(self, b.pos) then cue(self, -1, rnd(self, 3) + 2, self.vol) end
				b.sub = b.sub + 1
			end
		elseif b.sub == 0 then
			if dist2(b.pos[1], b.pos[3]) < 0x600 then
				if hsp < 0x20 then
					b.target[1], b.target[2], b.target[3] = mul12(cos(b.h0 - 0x400), 0x600), 0, mul12(sin(b.h0 - 0x400), 0x600)
					b.timer = eta(b.target, b.pos, b.speed)
					b.sub = b.sub + 1
				else b.sub = 3 end
			end
		elseif b.sub == 2 then
			b.timer = s16(b.timer - dt)
			if b.timer <= 0 then b.target[1], b.target[2], b.target[3] = b.saved[1], b.saved[2], b.saved[3] b.sub = b.sub + 1 end
		elseif b.sub == 3 then
			if dist2(b.pos[1], b.pos[3]) >= 0x1400 then kill(b) return end
		else kill(b) return end
		steer(b, dt)
	elseif kind == 1 then
		if b.sub == 1 then
			b.speed = s16(b.speed - dt)
			b.h = s16(b.h + b.turn * dt)
			if b.turn < 0 then
				b.turn = s16(math.min(b.turn - idiv(b.turn, 10), -8))
				b.roll = s16(math.min(b.roll + dt * 0x20, 0x80))
			elseif b.turn > 0 then
				b.turn = s16(math.max(b.turn - idiv(b.turn, 10), 8))
				b.roll = s16(math.max(b.roll - dt * 0x20, -0x80))
			end
			for j = 0, k - 1 do   -- a robot it runs into takes 7/4 of its speed
				local o = self.bot[j]
				if o.alive and o.visible and dist2(o.pos[1] - b.pos[1], o.pos[3] - b.pos[3]) < 0x100 then
					o.speed = s16(idiv(b.speed * 7, 4))
					b.speed = 0
				end
			end
			if b.speed < 1 then b.speed, b.turn, b.sub = 0, 0, b.sub + 1 end
		elseif b.sub == 0 then
			local d = dist2(b.pos[1], b.pos[3])
			if dsp < d then d = dsp end
			if d < 0x800 then
				b.turn = k % 3 > 1 and -0x20 or 0x20
				palette(self, k, 1)
				if M.onscreen(self, b.pos) then cue(self, -1, rnd(self, 3) + 2, 0x32) end
				b.sub = b.sub + 1
			end
		elseif b.sub == 2 then
			if b.roll == 0 then b.sub = 3 else b.roll = s16(toward0(b.roll, dt * 0x20)) end
			if b.speed ~= 0 then b.speed = s16(math.max(b.speed - dt, 0)) end
		elseif b.sub == 3 then
			if b.speed ~= 0 then b.speed = s16(math.max(b.speed - dt, 0)) end
			if self.burst and dsp < 0x300 then b.kind, b.sub = rnd(self, 2) + 3, 0 end
		else kill(b) return end
		hs_follow(b, dt, 4)
	elseif kind == 2 then
		if b.sub ~= 0 then kill(b) return end
		for _ = 1, dt do
			local s0 = mul12(sin(b.timer), 0x1c0)
			b.timer = s16((b.timer + 0x33) & 0xfff)
			local s1 = mul12(sin(b.timer), 0x1c0)
			if s1 ~= 0 then
				b.h = s16(b.h0 + s1)
				if s1 < 0 then b.roll = s16(math.max(b.roll - 8, -0x80)) else b.roll = s16(math.min(b.roll + 8, 0x80)) end
			end
			if (s0 < 0) ~= (s1 < 0) and M.onscreen(self, b.pos) then cue(self, -1, rnd(self, 3) + 2, self.vol) end
		end
		if dsp < 0x300 then
			b.kind, b.sub = rnd(self, 2) + 3, 0
			if M.onscreen(self, b.pos) then cue(self, 0x14, rnd(self, 2), self.vol2) end
		else
			for j = 0, BOTS - 1 do
				local o = self.bot[j]
				if j ~= k and o.alive and o.visible and o.kind ~= 3 and o.kind ~= 4 and dist2(o.pos[1] - b.pos[1], o.pos[3] - b.pos[3]) < 0x180 then
					o.kind, o.sub = rnd(self, 2) + 3, 0
					b.kind, b.sub = rnd(self, 2) + 3, 0
					if M.onscreen(self, b.pos) then cue(self, 0x14, rnd(self, 2), self.vol2) end
				end
			end
			local d = dist2(b.pos[1], b.pos[3])
			local d2 = dist2(b.target[1] - b.pos[1], b.target[3] - b.pos[3])
			if d2 < d and d > 0x13ff then kill(b) return end
		end
		for _ = 1, dt do
			if b.roll > 0 then b.roll = s16(b.roll - 2) end
			if b.roll < 0 then b.roll = s16(b.roll + 2) end
			b.hs = s16(b.hs + idiv(b.h - b.hs, 0xe))
		end
	elseif kind == 3 then   -- hops away: up at 0x2800 / 256, down 0x200 a tick, spinning; one bounce at half, blinking, then gone
		if b.sub >= 3 then kill(b) return end
		if b.sub == 0 then b.turn = 0x2800 burst_smoke(self, b) b.sub = b.sub + 1 end
		for _ = 1, dt do
			b.pos[2] = b.pos[2] + asr(b.turn, 8)
			b.turn = s16(b.turn - 0x200)
			b.h = s16(b.h + 0xd0)
		end
		if b.pos[2] < 0 then b.turn, b.sub = s16(-idiv(b.turn, 2)), b.sub + 1 end
		if b.sub == 2 then b.visible = not b.visible end
		return
	elseif kind == 4 then   -- blinks out where it stands for 0x14 ticks
		if b.sub == 0 then b.timer = 0x14 burst_smoke(self, b) b.sub = b.sub + 1
		elseif b.sub ~= 1 then kill(b) return end
		b.visible = not b.visible
		b.timer = s16(b.timer - dt)
		if b.timer < 0 then b.sub = b.sub + 1 end
		return
	else kill(b) return end
	move(b, dt)
end

-- f_801e4554
local function smoke_frame(p, dt)
	local pos, vel = p.pos, p.vel
	for _ = 1, dt do
		if p.delay >= 1 then
			p.delay = p.delay - 1
			if p.delay < 1 then p.visible, p.delay = true, 0 end
		else
			local vx, vy, vz = vel[1], vel[2], vel[3]
			pos[1], pos[2], pos[3] = s16(pos[1] + vx), s16(pos[2] + vy), s16(pos[3] + vz)
			vel[1], vel[2], vel[3] = s16(vx - idiv(vx, 5)), s16(vy - idiv(vy, 16)), s16(vz - idiv(vz, 5))
			p.size = s16(p.size + 1)
			if p.life < 1 then
				if p.frame < 0xf then p.frame = p.frame + 1 end
				p.bright = s16(p.bright - 8)
				if p.bright <= 0 then p.bright, p.alive = 0, false return end
			else
				if p.frame < 0xb then p.frame = p.frame + 1 end
				p.life = s16(p.life - 1)
			end
			if p.life < 0x10 then p.abr = 3 end
		end
	end
end

-- one game frame: the gate bits since the last (the beat and the stream's end move the step volumes), the special dancer
-- { x, z, height } or nil
function M.step(self, tier, dt, gate, sp)
	self.ncue = 0
	if dt > 0 then
		if self.vol_state == 1 and (gate & bust.gate.stream_end) ~= 0 then self.vol_state, self.vol_dir, self.vol2_dir = 2, 1, 1
		elseif self.vol_state == 0 and (gate & bust.gate.beat) ~= 0 then self.vol_state, self.vol_dir, self.vol2_dir = 1, -1, -1 end
		if self.vol_dir ~= 0 then
			self.vol = s16(self.vol + self.vol_dir)
			if self.vol_dir < 0 and self.vol < 0x1f then self.vol, self.vol_dir = 0x1e, 0 end
			if self.vol_dir > 0 and self.vol > 0x31 then self.vol, self.vol_dir = 0x32, 0 end
		end
		if self.vol2_dir ~= 0 then
			self.vol2 = s16(self.vol2 + self.vol2_dir)
			if self.vol2_dir < 0 and self.vol2 < 0x33 then self.vol2, self.vol2_dir = 0x32, 0 end
			if self.vol2_dir > 0 and self.vol2 > 0x4f then self.vol2, self.vol2_dir = 0x50, 0 end
		end
		local kind = -1
		if self.spawn_state == 0 then
			self.timer = self.timer - dt
			if self.timer < 1 then spawn(self, 0, rnd(self, 4)) self.timer = rnd(self, 0x14) + 0x28 end
			if tier > 0 then self.timer, self.spawn_state = 0, 1 end
		elseif self.spawn_state == 1 then
			local free = 0
			for k = 0, BOTS - 1 do if not self.bot[k].alive then free = free + 1 end end
			if free == BOTS then self.spawn_side, self.spawn_state = 0, 2 end
		elseif self.spawn_state == 2 then
			local standing = 0
			for k = 0, BOTS - 1 do
				local b = self.bot[k]
				if b.alive and b.visible and b.kind == 1 and b.sub > 2 then standing = standing + 1 end
			end
			if standing > 7 then
				if tier > 1 then self.burst, self.timer, self.spawn_side, self.spawn_state = true, 0, 0, 3 end
			else
				self.timer = self.timer - dt
				if self.timer < 1 then kind = 1 end
			end
		else
			self.timer = self.timer - dt
			if self.timer < 1 then kind = 2 end
		end
		if kind >= 0 then
			spawn(self, kind, self.spawn_side)
			self.spawn_side = (self.spawn_side + 1) & 3
			self.timer = rnd(self, 0x1e) + 0x14
		end
		for k = 0, BOTS - 1 do if self.bot[k].alive then bot_frame(self, k, dt, sp) end end
		for i = 0, SMOKE - 1 do
			local sm = self.smoke[i]
			if sm.alive then
				sm.marks = sm.marks + 1
				smoke_frame(sm, dt)
			end
		end
	end
	-- 0x801e4cfc: the flash's weight is read, then the counter drops 0x80 a tick
	self.flash_w = math.min(self.flash, 0x1000)
	self.flash = math.max(self.flash - dt * 0x80, 0)
end

-- each robot's node: RotMatrix(xrot + 0x800, h + 0x400, roll + 0x800) x 0.375 at its position, hidden unless alive and visible
local function pose(self)
	local m, scale = self.mat, self.params.scale
	for k = 0, BOTS - 1 do
		local b = self.bot[k]
		bust.math.rot_xyz(s16(b.xrot + 0x800), s16(b.h + 0x400), s16(b.roll + 0x800), scale, m)
		m[4], m[8], m[12] = b.pos[1], b.pos[2], b.pos[3]
		bust.mesh.world(b.node, m)
		if not b.alive or not b.visible then bust.mesh.hide(b.node) end
	end
end

function M.init(self, ctx)
	self.on, self.gate = false, 0
	local t = {}
	for _, n in ipairs { "node", "row", "smoke_cell", "cue", "flash_bk", "flash_col" } do t[n] = bust.stage.table("walker_" .. n) end
	if not (t.node and t.row and t.smoke_cell and t.cue and t.flash_bk and t.flash_col) or #t.node < BOTS or #t.row < BOTS or
		#t.smoke_cell < 64 or #t.cue < 5 or #t.flash_bk < 3 or #t.flash_col < 16 then
		return
	end
	M.setup(self, t)
	self.on = true
	self.smoke_set = bust.scene.billboards(SMOKE, { camera = true, extent = "scale", late = true })
	self.lights = { { 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0 } }   -- the flash's two lights, read into
	-- the two sheets, made with the round: a sheet's first request reads and decodes it
	self.tex_fade, self.tex_fresh = bust.vram.texture("common"), bust.vram.texture(self.params.smoke[1], self.params.smoke[2])
	pose(self)
end

function M.tick(self, ctx) self.gate = self.gate | ctx.gate end

-- the flash blends the special dancer's (player 1's when its flag 5 is set, else player 2's) back colour and colour matrix,
-- and the other's column 2, toward the targets: (cur * (0x1000 - w) + target * w) >> 12
local function flash(self)
	local w = self.flash_w
	if w <= 0 then return end
	local sl = bust.dancer.flag5(1) and 1 or 2
	local ot = 3 - sl
	local kept = self.lights
	local bk, lcm = bust.light.get(sl, kept[1], kept[2])
	local obk, olcm = bust.light.get(ot, kept[3], kept[4])
	if not bk or not obk then return end
	local tb, tc = self.t.flash_bk, self.t.flash_col
	for k = 0, 2 do
		bk[k + 1] = asr(bk[k + 1] * (0x1000 - w) + tb[k + 1] * w, 12)
		olcm[k * 3 + 3] = s16(asr(olcm[k * 3 + 3] * (0x1000 - w) + s16(tc[k + 1]) * w, 12))
		for c = 0, 2 do lcm[k * 3 + c + 1] = s16(asr(lcm[k * 3 + c + 1] * (0x1000 - w) + s16(tc[4 + 4 * c + k + 1]) * w, 12)) end
	end
	bust.light.set(sl, bk, lcm)
	bust.light.set(ot, obk, olcm)
end

function M.after_lights(self, ctx)
	if not self.on then return end
	local sx, sz, sh = bust.dancer.special()
	local sp = self.sp
	if sx then sp[1], sp[2], sp[3] = sx, sz, sh end
	M.step(self, ctx.tier, ctx.dt, self.gate, sx and sp or nil)
	self.gate = 0
	flash(self)
	pose(self)
	M.show_smoke(self)
end

-- the smoke (0x80035b50's billboards): fresh smoke additive with its sheet's palette row = its frame, fading smoke
-- subtractive with the shared sheet's fade row; the half size cell w * size * 32 / 5 by cell h * size * 4 over otz, through
-- the mesh projection, drawn late (after the scene and the attacks): a retained set (.claude/docs/engine/CONTENT.md "Retained
-- objects") written after each frame, the size smoothed with the place
function M.show_smoke(self)
	local set, p = self.smoke_set, self.params
	if not set then return end
	local smoke, shown, cell, scene = self.smoke, self.smoke_shown, self.t.smoke_cell, bust.scene
	local tex_fresh, tex_fade = self.tex_fresh, self.tex_fade
	for i = 0, SMOKE - 1 do
		local s, n = smoke[i], i + 1
		if s.alive then
			local fading = s.abr ~= 2
			local tex = fading and tex_fade or tex_fresh
			local c, pos = (s.frame & 0xf) * 4, s.pos
			local cu, cv, cw, ch = cell[c + 1], cell[c + 2], s16(cell[c + 3]), s16(cell[c + 4])
			local row, blend = fading and p.fade_row or s.frame, fading and "subtractive" or "additive"
			if s.marks <= 1 then   -- placed anew until its second move (not blended before it)
				scene.billboard(set, n, pos[1], pos[2], pos[3], cu, cv, cw, ch, 0, row, -1, tex, blend)
				scene.billboard_extent(set, n, s.size, 0)
			else
				scene.billboard_at(set, n, pos[1], pos[2], pos[3], nil, s.size, 0)
				scene.billboard_cell(set, n, cu, cv, cw, ch)
				scene.billboard_texture(set, n, -1, tex, blend)
				scene.billboard_row(set, n, row)
			end
			scene.billboard_colour(set, n, s.bright, s.bright, s.bright)
			scene.billboard_show(set, n, s.visible and tex ~= 0)
			shown[i] = true
		elseif shown[i] then
			scene.billboard_off(set, n)
			shown[i] = false
		end
	end
end

return M
