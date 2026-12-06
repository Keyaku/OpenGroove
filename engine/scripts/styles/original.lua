-- The original option pages' look (the SOUND and GAME pages' own packets): the rows on the disc's plates. A page has it through
-- data/menus/extend/<page>.bdat; its numbers are the layout's [look_original] (scripts/data/layout/intl.bdat), which a page's
-- [look] section may change. Without the disc's art the plates are plain pills. (.claude/docs/engine/MENUS.md "Styles")
--
-- Sizes (ui.role's third argument, MENUS.md "The UI record"): the badge, the pick's plate, its label, a button, the track and
-- the thumb are the art's or the look's (fixed); a name's plate and a choice's are the row's room or a share of it (fill); a
-- title's plate its words (content); the legend's two buttons the wider one's (shared).
local ui = bust.ui
local M = {}

-- the plate `key` w wide: its ends as they are, the middle repeated; its own width is one piece
local function plate(key, x, y, w, on)
	local tex, pal, u, v, pw, ph, cap, off_row, on_row = ui.look(key, 9)
	local row, mid = on and on_row or off_row, pw - 2 * cap
	if not ui.has(tex, pal) then
		ui.pill(x, y, w, ph, on and 0x606068 or nil)
	elseif w == pw or mid <= 0 or w < 2 * cap then
		ui.sprite(tex, pal, row, x, y, u, v, w < pw and w or pw, ph)
	else
		ui.sprite(tex, pal, row, x, y, u, v, cap, ph)
		for at = cap, w - cap - 1, mid do
			ui.sprite(tex, pal, row, x + at, y, u + cap, v, math.min(w - cap - at, mid), ph)
		end
		ui.sprite(tex, pal, row, x + w - cap, y, u + pw - cap, v, cap, ph)
	end
end

-- A row is a tree of boxes (MENUS.md "The layout tree"): declared, laid out from the row's place, then drawn from the boxes
-- in the order the record keeps. The boxes' shapes are tables made once, their sizes given beside them (ui.leaf(TEXT, w, h));
-- a shape with the look's numbers in it is made once for those numbers.
local ROW, COLUMN, FREE = { dir = "row" }, { dir = "column" }, {}
local TEXT = { width = "fixed", height = "fixed" }                                   -- words, art: their own size
local LINE = { width = "fill", height = "fixed", h = 16, align_x = "middle" }          -- a line, its plate in the middle
local HEADING = { width = "fixed", height = "fixed", h = 16, align_x = "centre_up", align_y = "centre_up" }
local plates, rows, rooms, badges = {}, {}, {}, {}

local function lay(row, h)
	ui.layout(row.x0, row.y, row.x1 - row.x0, h or row.pitch)
end

local function pal_of(row, on)
	local _, _, off_pal, on_pal, dim = ui.look("text", 5)
	return not row.enabled and dim or on and on_pal or off_pal
end

-- a plate's box w wide (0: the room left) holding `s` in font 2, `dy` down: centred (the odd unit to the right, cut 4
-- short), or from the left by the look's margin; open
local function labelled(s, w, room, centred)
	local dx, dy = ui.look("text", 2)
	local key = ((dy * 256 + dx) * 2 + (centred and 1 or 0)) * 2 + (w > 0 and 1 or 0)
	local shape = plates[key]
	if not shape then
		shape = { width = w > 0 and "fixed" or "fill", height = "fixed", h = 16, pad = { centred and 0 or dx, 0, dy, 0 }, align_x = centred and "centre_up" or "start" }
		plates[key] = shape
	end
	local p = ui.open(shape, w)
	s = ui.fit(s, centred and room - 4 or room - dx, 2)
	return p, ui.leaf(TEXT, ui.width(s, 2), ui.cell(2)), s
end

local function label(row, t, s, on)
	local x, y = ui.box(t)
	ui.text(s, x, y, 2, pal_of(row, on))
end

-- a value in font 1 fitted to the room, its box floating `dy` down from its parent's top and its right end `back` in from
-- the parent's left (back < 0) or right
local function value_box(row, room, back, from_right)
	local _, dy = ui.look("text", 2)
	local s = ui.fit(row.value, room, 1)
	local w = ui.width(s, 1)
	return ui.leaf({ width = "fixed", height = "fixed", float = "parent", ax = from_right and "right" or "left", fx = from_right and -back or -back - w, fy = dy },
		w, ui.cell(1)), s
end

local function value(row, t, s)
	local x, y = ui.box(t)
	ui.text(s, x, y, 1, pal_of(row, row.selected))
end

-- the badge's slot from the row's left (the look's plate_gap), its short plate at its left, the art (or the word) centred
-- on it; nothing without a badge. Its boxes: the plate, the art's or the word's, the word
local function badge_box(row)
	if not row.badge then return nil end
	local _, after = ui.look("plate_gap", 2)
	local _, _, _, _, w = ui.look("badge_plate", 5)
	local tex, pal, _, _, dy = ui.look("badge_art", 5)
	ui.open(TEXT, after, 16)
	local p, t, s
	if row.badge_w > 0 and ui.has(tex, pal) then
		local shape = badges[dy]
		if not shape then
			shape = { width = "fixed", height = "fixed", h = 16, pad = { 0, 0, dy, 0 }, align_x = "centre" }
			badges[dy] = shape
		end
		p = ui.open(shape, w)
		t = ui.leaf(TEXT, row.badge_w, row.badge_h)
	else
		p, t, s = labelled(row.badge, w, w, true)
	end
	ui.close()
	ui.close()
	return p, t, s
end

local function badge(row, p, t, s)
	if not p then return end
	local _, _, _, _, w = ui.look("badge_plate", 5)
	ui.role("badge", true, "fixed")
	local x, y = ui.box(p)
	plate("badge_plate", x, y, w, row.selected)
	if not s then
		local tex, pal, off_row, on_row = ui.look("badge_art", 4)
		local px, py = ui.box(t)
		ui.sprite(tex, pal, row.selected and on_row or off_row, px, py, row.badge_u, row.badge_v, row.badge_w, row.badge_h, row.enabled and 0x80 or 0x40)
	else
		label(row, t, s, row.selected)
	end
end

-- where the rest of the row starts: after the badge's slot, or the row's left
local function after_badge(row)
	if not row.badge then return row.x0 end
	local _, after = ui.look("plate_gap", 2)
	return row.x0 + after
end

-- a page whose look has titles = 1 names each setting on a section's plate, its choices on the line under it (the GAME
-- page): the title's line, a pitch tall; its plate, words' box and words (nothing without titles)
local function title_box(row)
	if ui.look("titles", 1) == 0 then return nil end
	ui.open(LINE, nil, row.pitch)
	local w = math.max(240, ui.width(row.label, 2) + 32)
	local p, t, s = labelled(row.label, w, w, true)
	ui.close()
	ui.close()
	return p, t, s
end

local function title(row, p, t, s)
	if not p then return end
	local x, y, w = ui.box(p)
	ui.role("name", true, "content")
	ui.section(x, y, w, 0x50)
	label(row, t, s, row.selected)
end

function M.heading(row)
	local w = math.max(240, ui.width(row.label, 2) + 32)
	ui.open(LINE)
	local p = ui.open(HEADING, w)
	local t = ui.leaf(TEXT, ui.width(row.label, 2), ui.cell(2))
	ui.close()
	ui.close()
	lay(row)
	local x, y = ui.box(p)
	local tx, ty = ui.box(t)
	ui.role("title", true, "content")
	ui.section(x, y, w, 0x50)
	ui.text(row.label, tx, ty, 2, 0)
end

-- a plate a choice, `gap` apart, the one in force lit under the cursor; more of them than the look allows have one plate
-- with the value
function M.choices(row)
	local gap, _, _, most = ui.look("plate_gap", 4)
	local n = row.count
	if n > most and ui.look("titles", 1) == 0 then return M.value(row) end
	ui.open(COLUMN)
	local tp, tt, ts = title_box(row)
	local w = (row.x1 - row.x0 - (n - 1) * gap) // n
	local ps, ts_, ss = {}, {}, {}
	if n > most then
		ps[1], ts_[1], ss[1] = labelled(row.value, 0, row.x1 - row.x0, true)
		ui.close()
	else
		local shape = rows[gap]
		if not shape then
			shape = { width = "fill", height = "fixed", h = 16, dir = "row", gap = gap }
			rows[gap] = shape
		end
		ui.open(shape)
		for k = 1, n do
			ps[k], ts_[k], ss[k] = labelled(row.choices[k], w, w, true)
			ui.close()
		end
		ui.close()
	end
	ui.close()
	lay(row, tp and 2 * row.pitch or row.pitch)
	title(row, tp, tt, ts)
	ui.role("choice", true, "fill")
	if n > most then
		local x, y, pw = ui.box(ps[1])
		plate("plate", x, y, pw, row.selected)
		label(row, ts_[1], ss[1], true)
		return
	end
	for k = 1, n do
		local x, y = ui.box(ps[k])
		plate("plate", x, y, w, row.selected and k == row.choice)
		label(row, ts_[k], ss[k], k == row.choice)
		ui.tap_choice(k, x, y, x + w, y + row.pitch)
	end
end

-- an action: a button in the middle
function M.button(row)
	local _, _, w = ui.look("plate_gap", 3)
	ui.open(COLUMN)
	ui.open(LINE)
	local p, t, s = labelled(row.label, w, w, true)
	ui.close()
	ui.close()
	ui.close()
	lay(row)
	local x, y = ui.box(p)
	ui.role("button", true, "fixed")
	plate("plate", x, y, w, row.selected)
	label(row, t, s, row.selected)
end

-- the badge, the name's plate to the row's end, the value's right end the look's margin in from it (half the plate's room)
function M.value(row)
	ui.open(ROW)
	local bp, bt, bs = badge_box(row)
	local w = row.x1 - after_badge(row)
	local np, nt, ns = labelled(row.text or row.label, 0, w, false)
	local vt, vs
	if row.value then vt, vs = value_box(row, w // 2, ui.look("text", 1), true) end
	ui.close()
	ui.close()
	lay(row)
	badge(row, bp, bt, bs)
	local x, y = ui.box(np)
	ui.role("name", false, "fill")
	plate("plate", x, y, w, row.selected)
	label(row, nt, ns, row.selected)
	ui.role("value")
	if vt then value(row, vt, vs) end
end

-- the badge, the name's plate to the row's end, the track its back from the end, the line and the thumb at the value, the
-- number its own width before the track
function M.slider(row)
	local back, w, line_dy, line_h, thumb_dx, thumb_dy, number, reach = ui.look("slide", 8)
	local _, _, _, u, v, tw, th = ui.look("thumb", 7)
	local at = w * row.permille // 1000
	ui.open(ROW)
	local bp, bt, bs = badge_box(row)
	local pw = row.x1 - after_badge(row)
	local np, nt, ns = labelled(row.text or row.label, 0, pw, false)
	local track = ui.open({ width = "fixed", height = "fixed", float = "parent", ax = "right", fx = w - back }, w, 16)
	local level = ui.leaf({ width = "fixed", height = "fixed", float = "parent", fy = line_dy }, at, line_h)
	local thumb = ui.leaf({ width = "fixed", height = "fixed", float = "parent", fx = at + thumb_dx, fy = thumb_dy }, tw, th)
	local vt, vs
	if row.value then vt, vs = value_box(row, w, number, false) end
	ui.close()
	ui.close()
	ui.close()
	lay(row)
	badge(row, bp, bt, bs)
	local x, y = ui.box(np)
	ui.role("name", false, "fill")
	plate("plate", x, y, pw, row.selected)
	label(row, nt, ns, row.selected)
	ui.role("track", false, "fixed")
	local tx = ui.box(track)
	local tex, pal = ui.look("track", 3)
	if ui.has(tex, pal) then
		ui.pieces("track", tx, y)
	else
		ui.fill(tx, y + line_dy - 1, w, line_h + 2, 0x303030)
	end
	ui.role("level", false, "fill")
	local lx, ly = ui.box(level)
	ui.fill(lx, ly, at, line_h, row.colour)
	ui.role("thumb", false, "fixed")
	local ttex, tpal, trow = ui.look("thumb", 3)
	local hx, hy = ui.box(thumb)
	if ui.has(ttex, tpal) then
		ui.sprite(ttex, tpal, trow, hx, hy, u, v, tw, th)
	else
		ui.fill(hx, hy, tw, th, 0xffffff)
	end
	ui.role("value")
	if vt then value(row, vt, vs) end
	ui.tap_slider(tx, w, y, y + row.pitch, reach)
end

-- the badge, the pick's plate, and in the room right of it the disc's own label (its origin at the room's middle), else its
-- text centred there (the odd unit to the left)
function M.pick(row)
	local _, _, _, _, w = ui.look("pick_plate", 5)
	local font, pal, dy, ax, ay, atex, apal = ui.look("pick", 7)
	ui.open(ROW)
	local bp, bt, bs = badge_box(row)
	local np, nt, ns = labelled(row.text or row.label, w, w, false)
	ui.close()
	local shape = rooms[dy]
	if not shape then
		shape = { width = "fill", height = "fixed", h = 16, pad = { 0, 0, dy, 0 }, align_x = "middle" }
		rooms[dy] = shape
	end
	local room = ui.open(shape)
	local s, t
	local picture = row.pictures > 0 and ui.has(atex, apal)
	if not picture and row.value then
		s = ui.fit(row.value, row.x1 - after_badge(row) - w - 8, font)
		local sw = ui.width(s, font)
		t = ui.leaf(TEXT, sw + sw % 2, ui.cell(font))   -- even: its left half rounded up
	end
	ui.close()
	ui.close()
	lay(row)
	badge(row, bp, bt, bs)
	local x, y = ui.box(np)
	ui.role("name", false, "fixed")
	plate("pick_plate", x, y, w, row.selected)
	label(row, nt, ns, row.selected)
	ui.role("picture", false, "fixed")
	local rx, _, rw = ui.box(room)
	if picture then
		ui.picture(atex, apal, rx + rw // 2 - ax, row.y - ay)
	elseif t then
		local tx, ty = ui.box(t)
		ui.text(s, tx, ty, font, pal)
	end
	ui.tap_swipe(rx, row.y, row.x1, row.y + row.pitch)   -- a drag sideways steps the list, a tap is the row's
end

-- PLAY and STOP as two buttons of one width where the original laid its legend, each one's icon (none on a touch screen) and
-- word in its middle, both words in font 2 where they fit side by side, else both in font 1; the one that tells the state
-- (PLAY while it plays, else STOP) lit, pulsing while it plays
function M.legend(row)
	local play_x, stop_x, text_dx, pal, lit_pal = ui.look("legend", 5)
	local part = {}
	local widest = 0
	for k = 1, 2 do
		local word = k == 1 and row.play or row.stop
		if word then
			local button = k == 1 and "confirm" or "stop"
			local iw = ui.icon(button, 0, 0, false)
			part[k] = { word = word, button = button, iw = iw, centre = row.x0 + (k == 1 and play_x or stop_x) + (text_dx + ui.width(word, 2)) // 2 }
		end
	end
	-- the room a button has: up to the middle between the two, less a gap, and inside the row
	local room = row.x1 - row.x0
	if part[1] and part[2] then
		room = part[2].centre - part[1].centre - 8
	end
	for k = 1, 2 do
		local p = part[k]
		if p then
			room = math.min(room, 2 * (p.centre - row.x0), 2 * (row.x1 - p.centre))
		end
	end
	local font = 2
	for f = 2, 1, -1 do
		font, widest = f, 0
		for k = 1, 2 do
			local p = part[k]
			if p then
				p.w = ui.width(p.word, f)
				p.content = p.iw > 0 and text_dx + p.w or p.w
				widest = math.max(widest, p.content)
			end
		end
		if widest + 28 <= room then break end
	end
	local pw = math.min(widest + 28, room)
	-- each button centred on its centre, its icon (text_dx its room) and word in its middle, the icon 3 down and the word
	-- on the plate's middle line
	local word_dy = (16 - ui.cell(font) + 1) // 2
	ui.open(FREE)
	for k = 1, 2 do
		local p = part[k]
		if p then
			p.box = ui.open({ width = "fixed", height = "fixed", float = "parent", fx = p.centre - row.x0 - pw // 2, dir = "row", align_x = "middle" }, pw, 16)
			if p.iw > 0 then
				p.icon = ui.leaf({ width = "fixed", height = "fixed", dy = 3 }, text_dx, 0)
			end
			p.text = ui.leaf({ width = "fixed", height = "fixed", dy = word_dy }, p.w, ui.cell(font))
			ui.close()
		end
	end
	ui.close()
	lay(row)
	for k = 1, 2 do
		local p = part[k]
		if p then
			local lit = (k == 1) == row.playing
			local phase = row.playing and ui.tick() & 63 or 0
			local x, y = ui.box(p.box)
			ui.role(k == 1 and "play" or "stop", true, "shared")
			ui.section(x, y, pw, lit and 0x50 + 3 * math.min(phase, 63 - phase) or 0x28)
			if p.icon then
				local ix, iy = ui.box(p.icon)
				ui.icon(p.button, ix, iy)
			end
			local tx, ty = ui.box(p.text)
			ui.text(ui.fit(p.word, pw - 16 - (p.iw > 0 and text_dx or 0), font), tx, ty, font, lit and lit_pal or pal)
			ui.tap_button(p.button, x, y, x + pw, y + 16)
		end
	end
end

return M
