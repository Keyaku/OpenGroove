-- The debug stage's camera (.claude/docs/engine/STAGES.md "The camera"): the camera hook a stage of its own may give, run each tick.
-- It returns the eye and the target (and a roll), or nothing to leave the camera to the director or the stage's path.
--   the intro (250 ticks): down from high in front, as the stage's path section 0;
--   then the duel: the neutral pose (0, 752, 4000) -> (0, 752, 0) slid toward the leader by the score difference, nearer
--   with each tier; in a player's turn the camera leans to that dancer; a slight sway on the beat.
local M = {}

local INTRO = 250

function M.init(self, ctx)
	self.eye, self.at, self.beat, self.kick = { 0, 3352, 5600 }, { 0, 752, 0 }, ctx.beat, 0
end

local function ease(cur, want, k) for i = 1, 3 do cur[i] = cur[i] + (want[i] - cur[i]) * k end end

function M.camera(self, ctx)
	local t = ctx.tick
	if t < INTRO then
		local u = t / INTRO
		local e = 1 - (1 - u) * (1 - u)
		local a = (1 - e) * 1.2
		self.eye = { math.sin(a) * 5200 * (1 - e), 752 + 2600 * (1 - e), 4000 + 1600 * (1 - e) * math.cos(a) }
		self.at = { 0, 752, 0 }
		return self.eye[1], self.eye[2], self.eye[3], 0, 752, 0
	end
	if ctx.beat ~= self.beat then self.beat, self.kick = ctx.beat, 1 end
	self.kick = self.kick * 0.85
	local lead = 0
	if ctx.scores then lead = math.max(-12288, math.min(12288, ctx.scores[2] - ctx.scores[1])) end
	local x = lead / 12288 * 900
	local eye = { x * 0.6, 760 - 40 * ctx.tier, 4000 - 350 * ctx.tier }
	local at = { x * 0.3, 752, 0 }
	if (ctx.turn == 1 or ctx.turn == 2) and ctx.dancers then
		local d = ctx.dancers[ctx.turn]
		eye = { d[1] * 0.9, 820, 3000 }
		at = { d[1] * 0.8, 760, d[3] }
	end
	ease(self.eye, eye, 0.05)
	ease(self.at, at, 0.07)
	return self.eye[1], self.eye[2] + 30 * self.kick, self.eye[3], self.at[1], self.at[2], self.at[3], 0
end

return M
