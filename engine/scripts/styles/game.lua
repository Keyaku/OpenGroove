-- The GAME page's look with the disc's data, in the original option pages' art: one line a setting, its name on a plate at
-- the left, its choices as words at the right, the one in force on a plate of its own, arrows at their ends. Its numbers
-- are the layout's [look_original] and the page's [look] (data/menus/extend/game.bdat). (.claude/docs/engine/MENUS.md "Styles")
--
-- Every name and every value in font 2. Where the page's widest name and widest value fit one line (the name's column at
-- most 11/20 of the row), a setting is one line; else every setting of the page takes two (M.units): its name's plate
-- centred over the line of its value, as the original's own GAME page stacks them. Font 1 only where even that line is too
-- narrow for a value. Choices that do not fit their room in equal cells make a strip of cells as wide as their words that
-- slides to keep the one in force in the middle (its ends against the arrows), cut at the room's edges.
--
-- Sizes (ui.role's third argument, .claude/docs/engine/MENUS.md "The UI record"): the names' plates are the column (shared),
-- a choice's plate its cell of the row (fill) or, on a sliding strip, its words (content; fill when the words share the room), a button its
-- words, a track the room the value's words leave (fill), the arrows and the thumb the art's (fixed). A size says what decided
-- the box in that drawing.
local ui = bust.ui
local M = {}

M.gap = 6   -- lines between the rows, added to the look's pitch

local ARROW, ARROW_GAP = 10, 6   -- an arrow's room at the choices' ends, and past it
local TRACK_MIN = 48             -- the narrowest slider track before the values take font 1

-- the plate `key` w wide: its ends as they are, the middle repeated
local function plate(key, x, y, w, on)
	local tex, pal, u, v, pw, ph, cap, off_row, on_row = ui.look(key, 9)
	local row, mid = on and on_row or off_row, pw - 2 * cap
	if not ui.has(tex, pal) then
		ui.pill(x, y, w, ph, on and 0x606068 or nil)
		return
	end
	ui.sprite(tex, pal, row, x, y, u, v, math.min(cap, w // 2), ph)
	for at = cap, w - cap - 1, mid do
		ui.sprite(tex, pal, row, x + at, y, u + cap, v, math.min(w - cap - at, mid), ph)
	end
	ui.sprite(tex, pal, row, x + w - math.min(cap, w // 2), y, u + pw - math.min(cap, w // 2), v, math.min(cap, w // 2), ph)
end

local function palette(row, on)
	local _, _, off_pal, on_pal, dim = ui.look("text", 5)
	return not row.enabled and dim or on and on_pal or off_pal
end

-- The page's columns and fonts, the same on every row: the names' font and column, where the values start (from the row's
-- x0), their font and a slider's track width. `two`: the values on a line of their own.
local function columns(span, dx, label_w, label_w1, value_w, value_w1, slide_w, slide_w1, two)
	local most = two and span or span * 11 // 20
	local nfont = label_w + 2 * dx + 8 <= most and 2 or 1
	local col = math.max(span // 4, math.min(most, (nfont == 2 and label_w or label_w1) + 2 * dx + 8))
	local vx = two and 0 or col + 10
	local room = span - 4 - ARROW - ARROW_GAP - (vx + ARROW) - 16   -- a value alone between the arrows
	local srest = span - 8 - vx - 12                                 -- a slider's track and its words
	local vfont = value_w <= room and slide_w + 20 + TRACK_MIN <= srest and 2 or 1
	local sw = vfont == 2 and slide_w or slide_w1
	return nfont, col, vx, vfont, srest - sw - 20
end

-- the page's settings on one line (1) or two (2): two where one line would put a name or a value in font 1
function M.units(page)
	local nfont, _, _, vfont = columns(page.span, page.dx, page.label_w, page.label_w1, page.value_w, page.value_w, page.slide_w, page.slide_w, false)
	return nfont == 2 and vfont == 2 and 1 or 2
end

local function layout(row)
	local dx = ui.look("text", 1)
	local _, full = ui.look("slide", 2)
	local two = row.units == 2
	local nfont, col, vx, vfont, track = columns(row.x1 - row.x0, dx, row.label_w, row.label_w1, row.value_w, row.value_w1, row.slide_w,
		row.slide_w1, two)
	return { nfont = nfont, col = col, vx = row.x0 + vx, vfont = vfont, track = math.max(TRACK_MIN, math.min(full, track)), dx = dx,
		two = two }
end

-- A row is a tree of boxes (MENUS.md "The layout tree"): declared, laid out from the row's place, then drawn from the boxes
-- in the order the record keeps. Plates are 16 high, their words on the plate's middle line (rounded down the screen). The
-- boxes' shapes are tables made once, their sizes given beside them (ui.leaf(TEXT, w, h)).
local ROW = { dir = "row", gap = 10 }                       -- the name's plate, the room right of it 10 on
local MIDDLE = { align_x = "middle" }                       -- a row whose one plate is in its middle
local TEXT = { width = "fixed", height = "fixed" }          -- words, an arrow, a track: their own size
local PLATE = { width = "fixed", height = "fixed", h = 16, align_x = "centre_up", align_y = "centre_up" }   -- its words centred
local CELL = { width = "fixed", height = "fixed", h = 16, pad = { 2, 2, 0, 0 }, align_x = "centre_up", align_y = "centre_up" }
local CHOICES = { width = "fill", height = "fixed", h = 16, dir = "row", align_y = "centre" }   -- arrow, cells, gap, arrow
local CELLS = { width = "fill", height = "fixed", h = 16, dir = "row", align_x = "middle" }
local GAP = { width = "fixed", w = ARROW_GAP }
local VALUE = { width = "fill", height = "fixed", h = 16, pad = { 0, 8, 0, 0 }, align_x = "centre_up", align_y = "centre_up" }
local SLIDER = { width = "fill", height = "fixed", h = 16, dir = "row", gap = 12, pad = { 0, 8, 0, 0 } }   -- words, track
local WORDS = { width = "fill", height = "fixed", h = 16, align_x = "centre_up", align_y = "centre_up" }
local STACK = { dir = "column", align_x = "middle" }        -- two lines: the name's plate centred, then the value's line
local UNDER = { width = "fill", height = "fixed", h = 16, dir = "row" }   -- the value's line
local STRIP = { width = "fill", height = "fixed", h = 16, dir = "row" }   -- choices too many for equal cells, slid by `scroll`
local name_centred = {}   -- two lines: the name's plate by the look's margin, its words in its middle
local name_plates = {}   -- the name's plate by the look's margin: its words from the left after it

-- `s` in `font` cut only past the room (the fonts were chosen so it fits): its box and the words
local function words(s, room, font)
	s = ui.fit(s, room, font)
	return ui.leaf(TEXT, ui.width(s, font), ui.cell(font)), s
end

local function put(i, s, font, pal)
	local x, y = ui.box(i)
	ui.text(s, x, y, font, pal)
end

-- the row's root, the name's plate in it and `room` right of it (two lines: under it, 16 in), open: the plate's box, its
-- words' box and words, the room's box. close_row closes what it opened past the room.
local function name_box(row, L, room)
	local shapes = L.two and name_centred or name_plates
	local shape = shapes[L.dx]
	if not shape then
		shape = { width = "fixed", height = "fixed", h = 16, pad = { L.dx, L.two and L.dx or 0, 0, 0 }, align_y = "centre_up",
			align_x = L.two and "centre_up" or nil }
		shapes[L.dx] = shape
	end
	if L.two then
		STACK.gap = row.pitch - 16
		ui.open(STACK)
	else
		ui.open(ROW)
	end
	local p = ui.open(shape, L.col)
	local t, s = words(row.text or row.label, L.col - L.dx - 4, L.nfont)
	ui.close()
	if L.two then ui.open(UNDER) end
	return p, t, s, ui.open(room)
end

local function close_row(L)
	if L.two then ui.close() end
	ui.close()
end

-- the name's plate (not a target: the value is)
local function name(row, L, p, t, s, room)
	local x, y, w = ui.box(p)
	ui.role("name", false, "shared")
	plate("plate", x, y, w, row.selected)
	put(t, s, L.nfont, palette(row, row.selected))
	local rx, ry = ui.box(room)
	ui.tap_row(rx - 6, ry, row.x1 + 4, ry + row.pitch)
end

local function lay(row)
	ui.layout(row.x0, row.y, row.x1 - row.x0, row.pitch * (row.units or 1))
end

-- an arrowhead 4 wide, 7 high, pointing left or right; bright where it leads somewhere
local function arrow(i, left, lit)
	local x, y = ui.box(i)
	for k = 0, 3 do
		ui.fill(left and x + 3 - k or x + k, y + k, 1, 7 - 2 * k, lit and 0xffd040 or 0x605838)
	end
end

-- a plate in the middle of the row, w wide, its words centred
local function middle(row, w, s, font)
	ui.open(MIDDLE)
	local p = ui.open(PLATE, w)
	local t
	t, s = words(s, w, font)
	ui.close()
	ui.close()
	lay(row)
	return p, t, s
end

function M.heading(row)
	local p, t, s = middle(row, math.max(240, ui.width(row.label, 2) + 32), row.label, 2)
	local x, y, w = ui.box(p)
	ui.role("title", true, "content")
	ui.section(x, y, w, 0x50)
	put(t, s, 2, 0)
end

-- the choices as words in cells between two arrows, the one in force on a plate 2 in from its cell's ends; too many for
-- equal cells: a strip of cells as wide as their words, slid to hold the one in force in the middle and cut at the room's
-- edges (its ends stop at the arrows)
function M.choices(row)
	local L = layout(row)
	local n, k0, font = row.count, row.choice, L.vfont
	local span = row.x1 - 4 - ARROW_GAP - (L.vx + ARROW)
	local cell, need = span // n, 0
	local natural, total, before = {}, 0, 0
	for k = 1, n do
		natural[k] = ui.width(row.choices[k], font) + 16
		need = math.max(need, natural[k])
		if k < k0 then before = before + natural[k] end
		total = total + natural[k]
	end
	local slide = need > cell
	local shared = slide and total < span
	if shared then   -- the words fit the room, not in equal cells: each cell its words and a share of the rest (so it fills the room)
		local extra = span - total
		for k = 1, n do
			natural[k] = natural[k] + extra // n + (k <= extra % n and 1 or 0)
		end
		total = span
	end
	if slide then
		STRIP.scroll = math.max(0, math.min(total - span, before + natural[k0] // 2 - span // 2))
	end
	local np, nt, ns, room = name_box(row, L, CHOICES)
	local la = ui.leaf(TEXT, ARROW, 7)
	local strip = ui.open(slide and STRIP or CELLS)
	local cells, texts, strs, lit = {}, {}, {}
	for k = 1, n do
		local w = slide and natural[k] or cell
		cells[k] = ui.open(CELL, w)
		if k == k0 then
			lit = ui.open(PLATE, w - 4)
			texts[k], strs[k] = words(row.choices[k], w - 4, font)
			ui.close()
		else
			texts[k], strs[k] = words(row.choices[k], w, font)
		end
		ui.close()
	end
	ui.close()
	ui.leaf(GAP)
	local ra = ui.leaf(TEXT, 4, 7)
	ui.close()
	close_row(L)
	lay(row)
	name(row, L, np, nt, ns, room)
	ui.role("arrow", false, "fixed")
	arrow(la, true, row.selected and k0 > 1)
	arrow(ra, false, row.selected and k0 < n)
	local a0, a1 = ui.box(la), ui.box(ra)
	local _, ly = ui.box(room)   -- the choices' line
	if k0 > 1 then ui.tap_choice(k0 - 1, a0 - 6, ly, a0 + 10, ly + row.pitch) end
	if k0 < n then ui.tap_choice(k0 + 1, a1 - 6, ly, a1 + 10, ly + row.pitch) end
	local sx, _, sw = ui.box(strip)
	if slide then ui.clip(sx, sx + sw) end
	ui.role("choice", true, slide and not shared and "content" or "fill")
	for k = 1, n do
		local x, y, cw = ui.box(cells[k])
		local x0, x1 = math.max(x, sx), math.min(x + cw, sx + sw)
		if x1 > x0 then
			if k == k0 then
				local px, py, pw = ui.box(lit)
				plate("pick_plate", px, py, pw, row.selected)
			end
			put(texts[k], strs[k], font, palette(row, k == k0))
			ui.tap_choice(k, x0, y, x1, y + row.pitch)
		end
	end
	if slide then ui.clip() end
end

-- an action: a button in the middle, as wide as its words need
function M.button(row)
	local _, _, least = ui.look("plate_gap", 3)
	local p, t, s = middle(row, math.max(least, ui.width(row.label, 2) + 40), row.label, 2)
	local x, y, w = ui.box(p)
	ui.role("button", true, "content")
	plate("plate", x, y, w, row.selected)
	put(t, s, 2, palette(row, row.selected))
	ui.tap_row(x, y, x + w, y + row.pitch)
end

-- the value's words centred in the room right of the name, 8 short of the row's end
function M.value(row)
	local L = layout(row)
	local np, nt, ns, room = name_box(row, L, VALUE)
	local t, s
	if row.value then t, s = words(row.value, row.x1 - L.vx - 8, L.vfont) end
	ui.close()
	close_row(L)
	lay(row)
	name(row, L, np, nt, ns, room)
	if not row.value then return end
	ui.role("value")
	put(t, s, L.vfont, palette(row, row.selected))
end

-- a track at the right end (8 short of it), at most the original's width and less where the value needs the room (then
-- drawn, the disc's thumb on it), the value's words centred before it, 12 apart
function M.slider(row)
	local L = layout(row)
	local _, full, line_dy, line_h, thumb_dx, thumb_dy, _, reach = ui.look("slide", 8)
	local ttex, tpal, trow, u, v, tw, th = ui.look("thumb", 7)
	local w = L.track
	local at = w * row.permille // 1000
	local np, nt, ns, room = name_box(row, L, SLIDER)
	ui.open(WORDS)
	local t, s
	if row.value then t, s = words(row.value, row.x1 - w - 8 - L.vx - 12, L.vfont) end
	ui.close()
	local track = ui.open(TEXT, w, 16)
	local level = ui.leaf{ width = "fixed", height = "fixed", w = at, h = line_h, float = "parent", fy = line_dy }
	local thumb = ui.leaf{ width = "fixed", height = "fixed", w = tw, h = th, float = "parent", fx = at + thumb_dx, fy = thumb_dy }
	ui.close()
	ui.close()
	close_row(L)
	lay(row)
	name(row, L, np, nt, ns, room)
	local tx, y = ui.box(track)
	local tex, pal = ui.look("track", 2)
	ui.role("track", false, "fill")
	if w == full and ui.has(tex, pal) then
		ui.pieces("track", tx, y)
	else
		ui.fill(tx - 2, y + line_dy - 2, w + 4, line_h + 4, 0x282830)
	end
	ui.role("level", false, "fill")
	local lx, ly, lw, lh = ui.box(level)
	ui.fill(lx, ly, lw, lh, row.colour)
	ui.role("thumb", false, "fixed")
	local hx, hy = ui.box(thumb)
	if ui.has(ttex, tpal) then
		ui.sprite(ttex, tpal, trow, hx, hy, u, v, tw, th)
	else
		ui.fill(hx, hy, tw, th, 0xffffff)
	end
	if row.value then
		ui.role("value")
		put(t, s, L.vfont, palette(row, row.selected))
	end
	ui.tap_slider(tx, w, y, y + row.pitch, reach)
end

return M
