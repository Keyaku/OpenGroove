-- A small skeleton of stage nodes animated by clips of the stage archive, one clip per score tier: the clip plays until its
-- length has elapsed, then the clip of the tier then current takes over (HAM's f_801e21dc / f_801e1e58; the clock 0x801e41c4,
-- the clip 0x801e41c6). A dancer whose data/dancers hides_figure names its costume hides it, and a hidden figure's
-- clock stands still. params: entry (the archive entry, -1 the last), map (node n takes the euler of group map[n + 1],
-- f_801e1e00), root_shift (node 0's root translation >> it), clips.
local M = {}

local traits = require("character_modules")

local function pose(self)
	-- the clock runs in ticks: frame t >> 1, and the channels hold one key per `rate` frames (HAM's figure against the
	-- real game: key = clock >> 2; the frame used as the key ran the figure twice as fast)
	local frames, len = bust.mesh.clip_length(self.h, self.clip)
	local rate = frames > 0 and len // frames or 1
	local k = (self.t >> 1) // math.max(rate, 1)
	local last = (frames - 1) // math.max(rate, 1)
	if k > last then k = last end
	-- the port's sub-key (SMOOTH STAGE MOTION): the way to the next key, the clock's ticks within the key (bust.stage.smooth)
	local frac = 0
	if bust.stage.smooth() and k < last then
		local per = 2 * math.max(rate, 1)
		frac = ((self.t % per) * 4096) // per
	end
	bust.mesh.clip_pose(self.h, self.clip, k, self.params.map, self.params.root_shift, frac)
end

-- the clock runs in ticks; at the clip's end the clip of the tier then current takes over (the overlay subtracts the old
-- clip's length, then the new one's while the time is still past it); self.len holds the clips' lengths in ticks
function M.advance(self, tier, dt)
	self.t = self.t + dt
	for _ = 1, 4 do
		local len = self.len[self.clip] or 0
		if len == 0 or self.t < len then break end
		self.t = self.t - len
		self.clip = math.max(0, math.min(tier, self.params.clips - 1))
	end
end

function M.init(self, ctx)
	self.on = false
	if bust.mesh.node_count() < #self.params.map then return end
	self.h = bust.mesh.clips_load(self.params.entry)
	if not self.h or bust.mesh.clip_count(self.h) < self.params.clips then return end
	self.clip, self.t, self.on = 0, 0, true
	self.len = {}
	for c = 0, self.params.clips - 1 do
		local _, len = bust.mesh.clip_length(self.h, c)
		self.len[c] = len
	end
	-- the setup zeroes the figure's visible words for a dancer whose hides_figure names its costume; the frame then neither
	-- samples nor advances it (0x801e21dc tests node 0's visible word)
	self.hidden = false
	if ctx.codes then
		for i = 1, 2 do
			local t = traits[ctx.codes[i]]
			if t and t.hides_figure and t.hides_figure == ctx.costumes[i] then self.hidden = true end
		end
	end
	if not self.hidden then pose(self) end
end

function M.frame(self, ctx, dt)
	if not self.on then return end
	if self.hidden then
		for n = 0, #self.params.map - 1 do bust.mesh.hide(n) end
		return
	end
	pose(self)
	M.advance(self, ctx.tier, dt)
end

return M
