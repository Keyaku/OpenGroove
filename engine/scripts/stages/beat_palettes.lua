-- CLUT rows toggled on timers until the first beat and in free play, and once a beat from the first beat on (SYOW's neon:
-- the frame function 0x801e20d0 with its copies f_801e1844, f_801e18d0, f_801e1960; .claude/docs/decomp/overlay_stages.md
-- "SYOW's neon"; decomp/overlay_stage_anim.c). These are the stage's only copies of these rows.
-- params:
--   toggles[] = src_tim { row_state0, row_state1 } dst_tim dst_row first_state period   (a row flipped between two sources)
--   pattern = src_tim dst_tim dst_first rows period   (row i: source row i when the bit is on, i + (1 << off) when off)
--   off; mask (the step's mask); bits = the pattern's steps, one bit a row
local M = {}

local function apply_toggle(self, k)
	local t, st = self.params.toggles[k], self.tstate[k]
	if self.tlast[k] == st then return end
	bust.vram.clut_copy(t[1], t[2][st + 1], t[3], t[4])
	self.tlast[k] = st
end

local function apply_pattern(self)
	local p = self.params.pattern
	local bits = self.params.bits[self.step + 1]
	for i = 0, p[4] - 1 do
		local on = (bits >> i) & 1
		if self.plast[i] ~= on then
			bust.vram.clut_copy(p[1], on == 1 and i or i + (1 << self.params.off), p[2], p[3] + i)
			self.plast[i] = on
		end
	end
end

local function flip_all(self)
	for k = 1, #self.params.toggles do
		self.tstate[k] = self.tstate[k] ~ 1
		apply_toggle(self, k)
	end
end

local function next_step(self)
	self.step = (self.step + 1) & self.params.mask
	apply_pattern(self)
end

function M.init(self, ctx)
	self.tstate, self.tlast, self.ttimer = {}, {}, {}
	for k, t in ipairs(self.params.toggles) do self.tstate[k], self.tlast[k], self.ttimer[k] = t[5], -1, 0 end
	self.step, self.ptimer, self.plast = 0, 0, {}
	self.beats, self.gate = 0, 0
end

-- one game frame: dt the frame's ticks (the original's frame_dt), beat and free play its gate's
function M.step(self, dt, beat, free_play)
	if beat then self.beats = self.beats + 1 end
	if dt == 0 then return end
	if free_play or self.beats == 0 then
		for k, t in ipairs(self.params.toggles) do
			self.ttimer[k] = self.ttimer[k] - dt
			if self.ttimer[k] <= 0 then
				self.tstate[k] = self.tstate[k] ~ 1
				apply_toggle(self, k)
				self.ttimer[k] = t[6]
			end
		end
		self.ptimer = self.ptimer - dt
		if self.ptimer <= 0 then
			next_step(self)
			self.ptimer = self.params.pattern[5]
		end
	elseif beat then
		flip_all(self)
		next_step(self)
	end
end

function M.tick(self, ctx)
	self.gate = self.gate | ctx.gate
end

function M.frame(self, ctx, dt)
	M.step(self, dt, (self.gate & bust.gate.beat) ~= 0, (self.gate & bust.gate.stream_end) ~= 0)
	self.gate = 0
end

return M
