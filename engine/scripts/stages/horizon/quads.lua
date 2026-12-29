-- The horizon panorama's quads (a stage script writes them with bust.stage.pano(layer, key, list), Q.publish below; app/
-- scene.c draws them along the band): corners bx, by in band units (0x100 a half, in the overlay's order top-left, top-right, bottom-left,
-- bottom-right), tex (the panorama's texture slot, 0-based; -1 the gouraud backdrop with rgb per corner), row (the CLUT row),
-- u, v per corner, dy (added to the screen y). Overlay tables come from bust.stage.table("pano_<name>").
local s16, u8 = bust.math.s16, bust.math.u8

local Q = {}

-- the stage's table pano_<name> with at least n values, or nil
function Q.table(name, n)
	local t = bust.stage.table("pano_" .. name)
	return t and #t >= n and t or nil
end

-- an axis-aligned rectangle (x0, y0)..(x1, y1) with texels (u0, v0)..(u1, v1)
function Q.rect(x0, y0, x1, y1, tex, row, u0, v0, u1, v1)
	return { bx = { s16(x0), s16(x1), s16(x0), s16(x1) }, by = { s16(y0), s16(y0), s16(y1), s16(y1) }, tex = tex, row = row,
		u = { u8(u0), u8(u1), u8(u0), u8(u1) }, v = { u8(v0), u8(v0), u8(v1), u8(v1) } }
end

-- a rectangle made by Q.rect moved to (x0, y0)..(x1, y1), written into its own tables
function Q.place(q, x0, y0, x1, y1)
	local bx, by = q.bx, q.by
	x0, y0, x1, y1 = s16(x0), s16(y0), s16(x1), s16(y1)
	bx[1], bx[2], bx[3], bx[4] = x0, x1, x0, x1
	by[1], by[2], by[3], by[4] = y0, y0, y1, y1
end

-- its texel rows v0..v1, written into its own table
function Q.rows(q, v0, v1)
	local v = q.v
	v0, v1 = u8(v0), u8(v1)
	v[1], v[2], v[3], v[4] = v0, v0, v1, v1
end

-- quad k (0-based) over points pts (x, y pairs) by the index table idx (4 a quad), texels from the (u, v, w, h) table uv
function Q.indexed(pts, idx, k, uv, tex, row)
	local q = { bx = {}, by = {}, tex = tex, row = row }
	for j = 1, 4 do
		local i = idx[4 * k + j]
		q.bx[j], q.by[j] = s16(pts[2 * i + 1]), s16(pts[2 * i + 2])
	end
	local u0, v0, w, h = uv[1], uv[2], uv[3], uv[4]
	q.u = { u8(u0), u8(u0 + w - 1), u8(u0), u8(u0 + w - 1) }
	q.v = { u8(v0), u8(v0), u8(v0 + h - 1), u8(v0 + h - 1) }
	return q
end

-- quads 0..n-1 over points whose band coordinates are also their texels (the far corner's texel `far_less` short), the
-- band y shifted by dy_band, the screen y by dy_screen
function Q.point_quads(pts, idx, row, n, tex, dy_band, dy_screen, far_less, out)
	for k = 0, n - 1 do
		local i = { idx[4 * k + 1], idx[4 * k + 2], idx[4 * k + 3], idx[4 * k + 4] }
		local q = { bx = {}, by = {}, tex = tex, row = row[k + 1], dy = dy_screen }
		for j = 1, 4 do q.bx[j], q.by[j] = s16(pts[2 * i[j] + 1]), s16(pts[2 * i[j] + 2] + dy_band) end
		local u0, u1 = u8(pts[2 * i[1] + 1]), u8(pts[2 * i[2] + 1] - far_less)
		local v0, v1 = u8(pts[2 * i[1] + 2]), u8(pts[2 * i[3] + 2] - far_less)
		q.u, q.v = { u0, u1, u0, u1 }, { v0, v0, v1, v1 }
		out[#out + 1] = q
	end
	return out
end

-- quads from a constant table { { x = { 4 }, y = { 4 }, u = { 4 }, v = { 4 }, row } }
function Q.table_quads(t, tex, out)
	for _, e in ipairs(t) do out[#out + 1] = { bx = e.x, by = e.y, u = e.u, v = e.v, tex = tex, row = e.row } end
	return out
end

-- this instance's panorama lists (bust.stage.pano, kept until written again): content(self, ctx, layer, key) for each band
-- layer and half key (the half's parity, or for a by-index panorama its index & 3); nil from it is the list it gave
-- before, standing for one more write
function Q.publish(self, ctx, content, layers, keys)
	for layer = 0, layers - 1 do for key = 0, keys - 1 do bust.stage.pano(layer, key, content(self, ctx, layer, key)) end end
end

return Q
