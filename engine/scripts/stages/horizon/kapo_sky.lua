-- KAPO's sky behind the opened doors (the frame function 0x801e2f34; .claude/docs/decomp/overlay_stages.md "KAPO's sky behind the doors"): held
-- until the top tier opens the doors, then one of two skies by how early that came (the beat count under params.early_beat,
-- the slti's 0xa1 at 0x801e2f88: the early sky, else the late one). The late sky: seven strips of slot 0 (rows 0..6) scrolling with the frame counter
-- (strip k by frame / (k + 1)), the upper part of four of them half transparent, over a gradient from (0x10, 0x20, 0x80)
-- at the top to grey; the band is the standard one. The early sky: per half index & 3 the Earth (slots 1, 2) or a patch of
-- stars (slot 3), on a band scrolling a quarter of the yaw (kind 3).
-- Texture slots (data/stages panorama tex): 0 the strips (descriptor 0x80058d90), 1 / 2 the Earth (0x80058dc0 /
-- 0x80058df0), 3 the stars (0x80058d60).
local M = {}

local V = { 0, 71, 0, 71, 72, 127, 72, 127, 128, 159, 128, 159, 160, 179 }   -- 0x801e4698: each strip's v top, bottom
local LOW = { 72, 72, 56, 56, 32, 32, 20 }                                     -- 0x801e46a8: each strip's height
local SEMI = { 0, 0, 8, 8, 10, 10, 3 }                                         -- 0x801e46b0: the half-transparent part's rows
local EARLY = {                                                                -- 0x801e46b8, 0x801e46dc, 0x801e4700, 0x801e4724
	[0] = { x = { 0, 256, 0, 256 }, y = { 111, 111, 256, 256 }, u = { 0, 0xff, 0, 0xff }, v = { 0, 0, 0x90, 0x90 }, tex = 1 },
	[1] = { x = { 0, 256, 0, 256 }, y = { 111, 111, 256, 256 }, u = { 0, 0xff, 0, 0xff }, v = { 0, 0, 0x90, 0x90 }, tex = 2 },
	[2] = { x = { 192, 256, 192, 256 }, y = { 64, 64, 192, 192 }, u = { 0, 0x3f, 0, 0x3f }, v = { 0, 0, 0x7f, 0x7f }, tex = 3 },   -- u 0 (the record's +0x1a; key 3's 0x40 would draw the moon's right part in both patches)
	[3] = { x = { 0, 64, 0, 64 }, y = { 64, 64, 192, 192 }, u = { 0x40, 0x7f, 0x40, 0x7f }, v = { 0, 0, 0x7f, 0x7f }, tex = 3 },
}
local BLEND_AVG = 5   -- gfx.h BUST_BLEND_AVG: the tpage's ABR 0

function M.init(self, ctx)
	self.tier_prev, self.sky = 0, nil
	bust.stage.hold_panorama()
	bust.stage.pano_form()
	M.publish(self, ctx)
end

local function show_sky(sky)
	if sky == "early" then bust.stage.pano_form(0, 4, 0x3ff)   -- the frame function: the yaw scrolls it a quarter, 0x3ff
	else bust.stage.pano_form() end
	if sky == "early" then bust.stage.hold_clear()   -- 0x801e4340..0x801e43d4: the grey clear only when 0x801e474a == 0
	else bust.stage.release_clear() end
	bust.stage.release_panorama()
end

function M.frame(self, ctx, dt)
	local dbg = M.debug
	if ctx.tier ~= self.tier_prev and ctx.tier == 2 then   -- each change to tier 2 picks again (0x801e2f6c..0x801e2f98)
		self.sky = dbg.sky or (ctx.beat < self.params.early_beat and "early" or "late")   -- as the light set (model/light.c)
		show_sky(self.sky)
	elseif dbg.sky_now and self.sky and dbg.sky and dbg.sky ~= self.sky then   -- the console's `sky early|late` with the doors open
		self.sky = dbg.sky
		show_sky(self.sky)
	end
	dbg.sky_now = false
	self.tier_prev = ctx.tier
end

-- The debug console's `sky` (app/console.c): the late sky's parts shown or hidden and the strips' draw order, to compare
-- against the real game. `top` is a strip's half-transparent part, `body` its opaque part; `order` lists the strips
-- first drawn to last (the original's: 6 5 4 3 2 1 0, the lowest strip over the others); `sky` early or late forces that
-- sky (at once if the doors are open, else when they open), auto gives the choice back to the beat count.
local DEFAULT_ORDER = { 6, 5, 4, 3, 2, 1, 0 }
M.debug = { top = {}, body = {}, gradient = true, order = nil }

local function order_text(o)
	local t = {}
	for i = 1, #o do t[i] = tostring(o[i]) end
	return table.concat(t, " ")
end

local changes = 0   -- the console's words so far: a list is written again after one

function M.console(args)
	changes = changes + 1
	M.kept = true   -- the choices made here last past the round (host.c round_modules_out)
	local d = M.debug
	local w = {}
	for x in args:gmatch("%S+") do w[#w + 1] = x end
	local function flip(v, word) if word == "on" then return true elseif word == "off" then return false end return not v end
	local k = tonumber(w[1])
	if w[1] == "reset" then
		M.debug = { top = {}, body = {}, gradient = true, order = nil, sky = d.sky }   -- the sky's choice stays (sky auto)
		d = M.debug
	elseif w[1] == "early" or w[1] == "late" then
		d.sky, d.sky_now = w[1], true
	elseif w[1] == "auto" then
		d.sky = nil
	elseif w[1] == "gradient" then
		d.gradient = flip(d.gradient, w[2])
	elseif w[1] == "order" then
		if w[2] == "flip" then d.order = { 0, 1, 2, 3, 4, 5, 6 }
		elseif w[2] == nil or w[2] == "orig" then d.order = nil
		else
			local o, seen = {}, {}
			for i = 2, #w do
				local n = tonumber(w[i])
				if not n or n < 0 or n > 6 or seen[n] then return "order: seven strips 0..6, each once (or orig, flip)" end
				seen[n] = true
				o[#o + 1] = n
			end
			if #o ~= 7 then return "order: seven strips 0..6, each once (or orig, flip)" end
			d.order = o
		end
	elseif w[1] == "only" and tonumber(w[2]) then
		local n = tonumber(w[2])
		for i = 0, 6 do d.top[i], d.body[i] = i ~= n, i ~= n end
	elseif w[1] == "all" then
		d.top, d.body = {}, {}
	elseif k and k >= 0 and k <= 6 then
		if w[2] == "top" or w[2] == "body" then
			local t = d[w[2]]
			t[k] = not flip(not t[k], w[3])
		else
			local shown = not (d.top[k] and d.body[k])
			local on = flip(shown, w[2])
			d.top[k], d.body[k] = not on, not on
		end
	elseif w[1] ~= nil then
		return "sky early|late|auto | [N [top|body] [on|off]] | only N | all | gradient [on|off] | order orig|flip|N N N N N N N | halves orig|flip | interleave [on|off] | reset"
	end
	local t = {}
	for i = 0, 6 do
		local a, b = not d.top[i], not d.body[i]
		t[#t + 1] = i .. ":" .. (a and b and "on" or not a and not b and "off" or a and "top" or "body")
	end
	return "sky " .. (d.sky or "auto (early before beat 161 at tier 2, else late)") .. "  strips " .. table.concat(t, " ") .. "  gradient " .. (d.gradient and "on" or "off") ..
		"  order " .. order_text(d.order or DEFAULT_ORDER)
end

local function quad(x0, x1, y0, y1, u0, u1, v0, v1, tex, row, blend, scroll)
	return { bx = { x0, x1, x0, x1 }, by = { y0, y0, y1, y1 }, u = { u0, u1, u0, u1 }, v = { v0, v0, v1, v1 }, tex = tex, row = row,
		blend = blend, scroll = scroll }
end

function M.content(self, ctx, layer, key)
	if layer ~= 0 or not self.sky then return {} end
	if self.sky == "early" then
		local e = EARLY[key & 3]
		return { { bx = e.x, by = e.y, u = e.u, v = e.v, tex = e.tex, row = 0 } }
	end
	local dbg = M.debug
	-- the scroll counts vsyncs (0x80077534), as the tick does (the real frame 6200: counter 6163, every strip at
	-- (6163 / (k + 1)) & 0xff; >> 1 scrolled at half speed)
	local strips = {}
	local ybot = 0
	for k = 0, 6 do
		local d = k + 1
		local x = 0   -- the strip scrolls by (tick // d) & 0xff, between ticks by ((tick + sub) / d) % 0x100 (its quads' scroll, drawn)
		local ytop = 0x48 // d + 0x70
		local ysemi = SEMI[k + 1] ~= 0 and SEMI[k + 1] + 0x48 // d + 0x6f or ytop
		ybot = ytop + LOW[k + 1] - 1   -- 0x801e46a8 is the strip's height (the real frame: each strip as tall as its rows)
		local v0, v1 = V[2 * k + 1], V[2 * k + 2]
		local s = {}
		if SEMI[k + 1] ~= 0 and not dbg.top[k] then s[#s + 1] = quad(x, x + 0x100, ytop, ysemi, 0, 0xff, v0, v0 + SEMI[k + 1] - 1, 0, k, BLEND_AVG, d) end
		if not dbg.body[k] then s[#s + 1] = quad(x, x + 0x100, ysemi, ybot, 0, 0xff, v0 + SEMI[k + 1], v1, 0, k, 0, d) end
		strips[k] = s
	end
	-- the strips listed in the original's order, strip 0 first: the list is drawn backwards (app/scene.c emit_panorama),
	-- so a debug order (first drawn to last) is listed reversed
	local out = {}
	local order = dbg.order or DEFAULT_ORDER
	for i = #order, 1, -1 do
		for _, q in ipairs(strips[order[i]]) do out[#out + 1] = q end
	end
	-- the gradient (linked first into the farthest bin): the half's top to the last strip's bottom; scene.c draws a
	-- colour quad listed first before the rest
	if dbg.gradient then
		table.insert(out, 1, { bx = { 0, 0x100, 0, 0x100 }, by = { 0, 0, ybot, ybot }, tex = -1,
			rgb = { { 0x10, 0x20, 0x80 }, { 0x10, 0x20, 0x80 }, { 0x80, 0x80, 0x80 }, { 0x80, 0x80, 0x80 } } })
	end
	return out
end

-- the sky's lists for the four keys (the panorama is asked by half index & 3), written again at the tick after the sky's
-- choice or a console's debug word changed them; the strips' scroll is drawn
local Q = require("stages.horizon.quads")
function M.publish(self, ctx)
	Q.publish(self, ctx, M.content, 1, 4)
	self.listed_sky, self.listed_changes = self.sky or false, changes
end
function M.tick(self, ctx)
	if (self.sky or false) ~= self.listed_sky or changes ~= self.listed_changes then M.publish(self, ctx) end
end

return M
