-- SYOW's sign (per-frame 0x801e3ad0): a backdrop black at the top and (0, 0, 0x40) at the horizon; the A half eight sprites
-- circling (radius 0x30) round (0x92, 0xa6) an eighth of a turn apart, two sheet sprites in the palette ping-pong (rows 0 1 2
-- 3 2 1 by ticks >> 5) and five quads; the B half four tiles stepping through three 16-texel frames every 4 ticks, two sheet
-- sprites and four quads. Texture slots (data/stages panorama tex): 0 the sprite, 1 the sheet, 2 A's, 3 the tile, 4 B's.
local Q = require("stages.horizon.quads")
local idiv, sin, cos = bust.math.idiv, bust.math.sin, bust.math.cos

local SPRITE, SHEET, A, TILE, B = 0, 1, 2, 3, 4

local M = {}

local function pingpong(t) local r = (t >> 5) % 6 return r == 4 and 2 or r == 5 and 1 or r end

local NAMES = { a_sprite_pos = 4, a_sprite_uv = 8, a_points = 2, a_quad_idx = 20, a_quad_row = 5, a_quad_uv = 20, b_tile_pos = 8,
	b_sprite_pos = 4, b_sprite_uv = 8, b_points = 2, b_quad_idx = 16, b_quad_row = 4, b_quad_uv = 16 }

function M.init(self, ctx)
	self.t = {}
	for name, n in pairs(NAMES) do
		self.t[name] = Q.table(name, n)
		if not self.t[name] then self.t = nil break end
	end
	M.publish(self, ctx)
end

local function sheet(out, pos, uv, k, t)
	local x, y, u, v, w, h = pos[2 * k + 1], pos[2 * k + 2], uv[4 * k + 1], uv[4 * k + 2], uv[4 * k + 3], uv[4 * k + 4]
	out[#out + 1] = Q.rect(x, y, x + w, y + h, SHEET, pingpong(t), u, v, u + w - 1, v + h - 1)
end

-- a half's list as it stands at tick t
local function build(T, t, odd)
	local back = { bx = { 0, 256, 0, 256 }, by = { 0, 0, 256, 256 }, tex = -1, rgb = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0x40 }, { 0, 0, 0x40 } } }
	local out = { back }
	if odd == 0 then
		for k = 0, 7 do
			local a = (t + k * 0x200) & 0xfff
			local dx = idiv(cos(a) * 0x30, 4096)
			local dy = idiv(sin(a) * 0x30, 4096)
			-- the sprite TIM's own window (its descriptor's u, v, w, h at +0xe / +0xf / +0x10 / +0x12, 0x801e4014..0x801e4074):
			-- 32 x 32 texels (TIM 11 is 8 VRAM words wide); u 0..47 took 16 columns of the next TIM: a second house
			out[#out + 1] = Q.rect(0x86 + dx, 0x9a + dy, 0x9e + dx, 0xb2 + dy, SPRITE, 0, 0, 0, 31, 31)
		end
		for k = 0, 1 do sheet(out, T.a_sprite_pos, T.a_sprite_uv, k, t) end
		for k = 0, 4 do
			local uv = { T.a_quad_uv[4 * k + 1], T.a_quad_uv[4 * k + 2], T.a_quad_uv[4 * k + 3], T.a_quad_uv[4 * k + 4] }
			out[#out + 1] = Q.indexed(T.a_points, T.a_quad_idx, k, uv, A, T.a_quad_row[k + 1])
		end
	else
		for k = 0, 3 do
			local x, y = T.b_tile_pos[2 * k + 1], T.b_tile_pos[2 * k + 2]
			local v0 = (((t >> 2) + k) % 3) * 16
			out[#out + 1] = Q.rect(x, y, x + 0x20, y + 0x10, TILE, 0, 0, v0, 31, v0 + 15)
		end
		for k = 0, 1 do sheet(out, T.b_sprite_pos, T.b_sprite_uv, k, t) end
		for k = 0, 3 do
			local uv = { T.b_quad_uv[4 * k + 1], T.b_quad_uv[4 * k + 2], T.b_quad_uv[4 * k + 3], T.b_quad_uv[4 * k + 4] }
			out[#out + 1] = Q.indexed(T.b_points, T.b_quad_idx, k, uv, B, T.b_quad_row[k + 1])
		end
	end
	return out
end

-- A half's list is made at its first tick; after it only what moves is written into its tables: the circling sprites'
-- corners and the sheet sprites' row in the A half, the tiles' texel rows and the sheet sprites' row in the B half
-- (bust.stage.pano reads a list at once and keeps none of its tables). A sprite's place is whole band units and moves
-- by one every dozen ticks or so, and a tile steps every fourth tick: nil on a tick that moved nothing, which
-- bust.stage.pano takes as the same list written again.
function M.content(self, ctx, layer, odd)
	local T = self.t
	if not T or layer ~= 0 then return {} end
	local t = ctx.tick
	local lists = self.lists
	if not lists then lists = {} self.lists = lists self.held = { [0] = {}, {} } end
	local out, held = lists[odd], self.held[odd]
	local row = pingpong(t)
	if not out then
		out = build(T, t, odd)
		lists[odd] = out
		held.row = row
		if odd ~= 0 then held.step = t >> 2 end
		return out
	end
	local moved = row ~= held.row
	if odd == 0 then
		for k = 0, 7 do
			local a = (t + k * 0x200) & 0xfff
			local dx = idiv(cos(a) * 0x30, 4096)
			local dy = idiv(sin(a) * 0x30, 4096)
			if dx ~= held[2 * k + 1] or dy ~= held[2 * k + 2] then
				held[2 * k + 1], held[2 * k + 2] = dx, dy
				Q.place(out[k + 2], 0x86 + dx, 0x9a + dy, 0x9e + dx, 0xb2 + dy)
				moved = true
			end
		end
		if row ~= held.row then out[10].row, out[11].row = row, row end
	else
		local step = t >> 2
		if step ~= held.step then
			held.step = step
			for k = 0, 3 do
				local v0 = ((step + k) % 3) * 16
				Q.rows(out[k + 2], v0, v0 + 15)
			end
			moved = true
		end
		if row ~= held.row then out[6].row, out[7].row = row, row end
	end
	held.row = row
	return moved and out or nil
end

-- the circling sprites, the sheet's row and the tiles follow the tick
function M.publish(self, ctx) Q.publish(self, ctx, M.content, 1, 2) end
function M.tick(self, ctx) M.publish(self, ctx) end

return M
