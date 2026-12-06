-- A shimmer over the opponent: a column of the finished frame rippling sideways, with faint lines over it (KAPO's
-- char_event_b 0x801db0a8 -> 0x801da838 starts a record of three at 0x801db254; the per-frame 0x801db0c8 -> 0x801da890
-- moves and draws them). params: cue (played once the column shows). The waves are a retained ripple set the engine draws
-- (.claude/docs/engine/CONTENT.md "Retained objects"): 112 strips of 2 rows down the screen, as wide as 2 (tri(row) amp >> 12) + 16
-- round the other's screen x, each moved sideways by sin >> 8 (a copy of the frame), and over each a faint line (grey
-- 255 - row, ABR 3), all at OT otz - 0xa0.
local idiv = bust.math.idiv

local M = {}

function M.init(self)
	self.waves = {}
	for i = 1, 3 do self.waves[i] = { on = false, drew = false } end
	self.set = bust.draw.ripples(3, { near = 0xa0, rows = { 0, 0xdf, 2 }, width = { 0x10, 0x78 }, shift = { 0x100, 0xa0 },
		lines = { 0x30, 400, 2, 3 }, right = 0x1ff })
end

function M.event(self, ctx, arg, timer)
	for _, w in ipairs(self.waves) do
		if not w.on then
			w.on, w.drew, w.cued = true, false, false
			w.state, w.t, w.age, w.phase, w.amp = 0, timer, 0, 0, 0x1000
			w.pos = { 0, 0, 0 }
			return nil
		end
	end
end

function M.frame(self, ctx, dt)
	-- the state reads the opponent's flags (player 1's copy 0x800687ca, player 2's 0x800687b6)
	local opp = ctx.target
	for _, w in ipairs(self.waves) do
		w.drew = false
		if w.on then
			if ctx.target then for c = 1, 3 do w.pos[c] = bust.math.s16(ctx.target.pos[c]) end end
			w.age = w.age + dt
			if idiv(w.t * 3, 2) < w.age then w.on = false end
			w.phase = (w.phase + dt * 0x80) & 0xfff
			if w.state == 0 then
				if ctx.gate & 2 ~= 0 then w.state = 1 end
			elseif w.state == 1 then
				w.state = (opp and opp.flags & 0x80 ~= 0) and 2 or 3
			elseif w.state == 3 then
				w.amp = w.amp - dt * 0x88
				if w.amp < 1 then w.amp = 1 end
			end
			if w.on and idiv(w.t * 0xb, 0xc) < w.age then
				if not w.cued then bust.sound.cue(self.params.cue, -1); w.cued = true end
				w.drew = true
			end
		end
	end
	for i, w in ipairs(self.waves) do
		if w.drew then bust.draw.ripple(self.set, i, w.pos[1], w.pos[2], w.pos[3], w.phase, w.amp)
		else bust.draw.ripple_off(self.set, i) end
	end
end

function M.active(self)
	for _, w in ipairs(self.waves) do if w.on or w.drew then return true end end
	return false
end

return M
