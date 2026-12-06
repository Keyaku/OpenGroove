-- A prop held and spun in the hand, thrown up, dropped on the other dancer, which it flattens, wobbling; and billboards on
-- the hands by hand command (HAM's char_event_b 0x801dac8c (argument 1 the prop in the hand, 2 thrown); the per-frame
-- 0x801daef0: the state 0x801db370, the modes 0x801db78c: 0x801db848 / 0x801db924 / 0x801dbab8 / 0x801dbc14 / 0x801dbd74,
-- the prop 0x801dbe20; SHOP's 0x801dab5c / 0x801dadc0 the same with its own node and throw). params: cue (the landing's),
-- prop_node (0: the hand slot), hand_parent, hand_default, hand_nodes (fixed hand-billboard nodes, else the slots of
-- hand_parents with hand_defaults), art = { u, v, w, h, row } and scale = { num, den } (the hands' billboard), bounce =
-- { mul, shift, mul_small, shift_small } (the throw's height), hand_cmds = { first, last } (the billboards' commands).
local s16, idiv, asr, sin = bust.math.s16, bust.math.idiv, bust.math.asr, bust.math.sin

local M = {}

function M.init(self)
	self.on, self.mode, self.state = false, 0, 0
	self.pos, self.base, self.scale, self.vec = { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }
	self.yaw, self.lift, self.spin, self.rate, self.flip, self.wobbles, self.hits = 0, 0, 0, 0, false, 0, 0
	-- the target's and its companion's deform as the effect last wrote them (they stay until written again)
	self.odef, self.oz, self.osq, self.o2def, self.o2z, self.o2sq = false, 0, 0, false, 0, 0
	self.fx, self.fx_pos, self.fx_off, self.fx_scale = { false, false }, { { 0, 0, 0 }, { 0, 0, 0 } }, { 0, 0, 0 }, 0
	self.prop_on = false
	self.set = bust.draw.billboards(2)
end

local function push(self)
	bust.dancer.deform(1, self.odef, self.oz, self.osq)
	bust.dancer.deform(2, self.o2def, self.o2z, self.o2sq)
end

local function hand(self, ctx)
	if not ctx.body then return { 0, 0, 0 } end
	local p = self.params
	local node = p.prop_node ~= 0 and p.prop_node or bust.dancer.hand(ctx.body.which, p.hand_parent)
	local x, y, z = bust.dancer.point(ctx.body.which, node ~= 0 and node or p.hand_default, self.vec[1], self.vec[2], self.vec[3])
	if not x then return { 0, 0, 0 } end
	return { s16(x), s16(y), s16(z) }
end

function M.event(self, ctx, arg, timer)
	if arg ~= 1 and arg ~= 2 then return nil end
	if ctx.art then local v = ctx.art.vec[1]; self.vec = { v[1], v[2], v[3] } end
	if not self.odef and ctx.target then self.oz, self.osq = ctx.target.scale, 0x1000 end   -- the other as it rests
	self.on = true
	self.pos = hand(self, ctx)
	self.base = { self.pos[1], self.pos[2], self.pos[3] }
	if arg == 1 then
		self.scale = { 0x60, 0x40, 0x60 }
		self.spin, self.flip, self.yaw, self.lift, self.state, self.mode = 0xa0, false, 0, 0, -2, 1
	else
		local d = s16(timer - 0x10 ~= 0 and timer - 0x10 or 1)
		self.rate = idiv(0x400, d)
		self.state, self.wobbles, self.mode = -1, 0, 2
	end
	push(self)
end

-- the billboards' points: the offset through the hand nodes
local function hand_fx_frame(self, ctx)
	local b = ctx.body
	if b then self.fx_scale = b.scale end
	local p = self.params
	for g = 1, 2 do
		if self.fx[g] and b then
			local node
			if p.hand_nodes then node = p.hand_nodes[g]
			else node = bust.dancer.hand(b.which, p.hand_parents[g]); if node == 0 then node = p.hand_defaults[g] end end
			local x, y, z = bust.dancer.point(b.which, node, self.fx_off[1], self.fx_off[2], self.fx_off[3])
			if x then self.fx_pos[g] = { x, y, z } end
		end
	end
end

-- the billboards' commands: 0 clears both, first..last switch hand (cmd - first) >> 1 on (odd) or off
function M.hand(self, ctx, cmd)
	if ctx.art then local v = ctx.art.vec[2]; self.fx_off = { v[1], v[2], v[3] } end
	local c = self.params.hand_cmds
	if cmd == 0 then self.fx = { false, false }
	elseif cmd >= c[1] and cmd <= c[2] then self.fx[((cmd - c[1]) >> 1) + 1] = (cmd & 1) ~= 0 end
	hand_fx_frame(self, ctx)   -- a billboard just raised is at its hand from its first draw
end

local function regrow(self, tg, rest_z, pet, dt)
	self.oz = self.oz + dt
	if self.oz >= rest_z then self.oz = rest_z; self.on = false end
	self.odef = true
	if pet and self.o2def then self.o2z = math.min(self.o2z + dt, tg.companion_z) end
end

local function thin(self, pet)   -- the other stands up thin
	self.osq, self.oz, self.odef = 0x1000, 0x18, true
	if pet then self.o2sq, self.o2z, self.o2def = 0x1000, 6, true end
end

local function prop_frame(self, ctx, dt)
	self.prop_on = false
	bust.dancer.prop(false)
	if not self.on then return end
	local tg = ctx.target
	if self.state == -1 and ctx.gate & 2 ~= 0 then self.state = 0 end
	local rest_z = tg and tg.scale or 0x84
	local pet = tg and tg.squash_companion   -- the overlay also writes the companion
	local st = self.state
	if st == 0 then self.state = 1
	elseif st == 1 then
		bust.sound.cue(self.params.cue, -1)
		if tg and tg.flags & 0x80 ~= 0 then
			self.state, self.hits = 2, self.hits + 1
			self.osq, self.odef = 0, true   -- flattened to the floor
			if pet then self.o2sq, self.o2def = 0, true end
		else
			self.state = 3
		end
	elseif st == 2 then
		if not (tg and tg.countdown > 0) then
			self.state = 4
			if self.osq == 0 then
				self.osq, self.oz, self.odef = 0x1000, 0x18, true
				if pet then self.o2sq, self.o2z, self.o2def = 0x1000, 6, true end
			end
		end
	elseif st == 3 then
		regrow(self, tg, rest_z, pet, dt)
	elseif st == 4 then
		if self.hits < 2 then regrow(self, tg, rest_z, pet, dt)
		else
			self.oz = self.oz + dt
			if tg and tg.squash_floor ~= 0 then
				if self.oz >= tg.squash_floor then self.on = false; self.oz = tg.squash_floor end
			elseif self.oz > 0x17 then self.on = false; self.oz = 0x18 end
			self.odef = true
			if pet and self.o2def then self.o2z = math.min(self.o2z + dt, 6) end
		end
	end
	local draw = true
	local m = self.mode
	local function over_target()
		self.pos[1] = tg and tg.pos[1] or 0
		self.pos[3] = tg and tg.pos[3] or 0
		if tg then self.pos[1] = self.pos[1] + ((ctx.side ~ 1) == 0 and -tg.pair_shift or tg.pair_shift) end
	end
	if m == 1 then   -- in the hand, spinning
		self.pos = hand(self, ctx)
		self.yaw = self.yaw + self.spin * dt
		if self.yaw > 0xfff then self.yaw = self.yaw - 0x1000 end
	elseif m == 2 then   -- thrown up, the spin slowing
		self.lift = math.min(self.lift + self.rate * dt, 0x400)
		if self.lift > 0x3ff then self.lift = 0x400 end
		local bo = self.params.bounce
		local mul, sh = bo[1], bo[2]
		if ctx.small then mul, sh = bo[3], bo[4] end
		self.pos[2] = self.base[2] + asr(sin(self.lift & 0xfff) * mul, sh)
		self.yaw = self.yaw + self.spin * dt
		if self.yaw > 0xfff then self.yaw = self.yaw - 0x1000 end
		self.spin = math.max(self.spin - 10, 0)
		if self.lift == 0x400 then
			self.mode, self.yaw = 3, 0
			self.base[2] = self.pos[2]
			over_target()
		end
	elseif m == 3 then   -- dropped on the other, full size
		self.lift = self.lift + 0x40 * dt
		if self.lift > 0x7ff then self.lift = 0x800 end
		self.pos[2] = asr(sin(self.lift & 0xfff) * self.base[2], 12)
		over_target()
		if self.lift == 0x800 then self.mode = 4 end
		self.scale = { 0x180, 0x180, 0x180 }
	elseif m == 4 then   -- wobbling, four times
		self.yaw = self.yaw + 0x40 * dt
		if self.yaw > 0x7ff then
			self.yaw, self.flip = 0, not self.flip
			local w = self.wobbles
			self.wobbles = w + 1
			if w > 3 then self.mode = 5 end
		end
		local sn = sin(self.yaw & 0xfff)
		local lo, hi = asr(sn * -0x60 + 0x182000, 12), asr(sn * 0x60 + 0x182000, 12)
		if not self.flip then self.scale = { hi, lo, hi } else self.scale = { lo, hi, lo } end
	elseif m == 5 then
		thin(self, pet)
		self.mode = 6
		draw = false
	else
		draw = false
	end
	if not draw then return end
	-- RotMatrix(0x100, yaw, 0) while held or thrown, else none; the scale x 4
	self.prop_on = true
	local held = self.mode <= 2
	bust.dancer.prop(true, self.pos[1], self.pos[2], self.pos[3], self.scale[1] << 2, self.scale[2] << 2, self.scale[3] << 2,
		held and 0x100 or 0, held and s16(self.yaw) or 0, 0)
end

function M.frame(self, ctx, dt)
	hand_fx_frame(self, ctx)
	prop_frame(self, ctx, dt)
	push(self)
end

-- the hands' billboards: opaque, from the body atlas; a billboard set (.claude/docs/engine/CONTENT.md "Retained objects") written
-- after the hooks that change them
local ATLAS = { atlas = true, abr = -1 }
local function show(self)
	local p = self.params
	local sc = p.scale[2] ~= 0 and idiv(self.fx_scale * p.scale[1], p.scale[2]) or self.fx_scale
	for g = 1, 2 do
		if self.fx[g] then
			local q = self.fx_pos[g]
			bust.draw.billboard(self.set, g, q[1], q[2], q[3], p.art[1], p.art[2], p.art[3], p.art[4], sc, 0x80, p.art[5], ATLAS)
		else
			bust.draw.billboard_off(self.set, g)
		end
	end
end

local hand_hook, frame = M.hand, M.frame
function M.hand(self, ctx, cmd) hand_hook(self, ctx, cmd) show(self) end
function M.frame(self, ctx, dt) frame(self, ctx, dt) show(self) end

function M.active(self) return self.on or self.prop_on or self.fx[1] or self.fx[2] end

return M
