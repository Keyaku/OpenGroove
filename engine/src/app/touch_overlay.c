/* touch_overlay.c — the port's on-screen touch buttons. */
#include "touch_overlay.h"

#include <math.h>
#include <string.h>

#include "../game/matcher.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "hud.h"
#include "translate.h"

enum { G_LABEL = 0, G_DPAD, G_SQUARE, G_CIRCLE, G_TRIANGLE, G_CROSS };

/* The controller (bust_touch_overlay_set_controller): the buttons' scale and START for PAUSE. */
static f32 g_scale = 1.0f;
static bool g_controller;

void bust_touch_overlay_set_controller(bool const on, f32 const scale)
{
	g_controller = on;
	g_scale = on && scale > 1.0f ? scale : 1.0f;
}

/* The screen's unsafe margins (a cutout, rounded corners) in drawing units: left, top, right, bottom. */
static int g_inset[4];

void bust_touch_overlay_set_insets(int const left, int const top, int const right, int const bottom)
{
	g_inset[0] = left > 0 ? left : 0;
	g_inset[1] = top > 0 ? top : 0;
	g_inset[2] = right > 0 ? right : 0;
	g_inset[3] = bottom > 0 ? bottom : 0;
}

/* The sizes, in drawing units (the drawing space is 256 tall: app/view.h; scripts/data/layout [touch]). */
#define SC(v) ((int)((f32)(v) * g_scale + 0.5f))
#define EDGE SC(bust_lay_i("touch.edge", 0))
#define FACE SC(bust_lay_i("touch.face", 0))       /* a face button's disc */
#define FACE_GAP SC(bust_lay_i("touch.face", 1))   /* its centre's distance from the diamond's */
#define DPAD SC(bust_lay_i("touch.dpad", 0))       /* the d-pad's square */
#define SLOP bust_lay_i("touch.slop", 0)           /* a finger this far outside a button still presses it */
#define PAUSE_W SC(bust_lay_i("touch.pause", 0))
#define PAUSE_H SC(bust_lay_i("touch.pause", 1))

/* The blocks in force and the controller's area (touch_overlay.h). */
static bust_touch_block g_block[BUST_TOUCH_ITEMS];
static bool g_blocks;
static int g_area_top;

void bust_touch_overlay_set_blocks(bust_touch_block const *const b)
{
	g_blocks = false;
	for (int k = 0; b && k < BUST_TOUCH_ITEMS; k++) {
		g_blocks |= b[k].size > 0.0f;
	}
	if (b) {
		memcpy(g_block, b, sizeof g_block);
	} else {
		memset(g_block, 0, sizeof g_block);
	}
}

void bust_touch_overlay_set_area(int const top) { g_area_top = top > 0 ? top : 0; }

static f32 g_unit_pt;
void bust_touch_overlay_set_density(f32 const units_per_point) { g_unit_pt = units_per_point > 0.0f ? units_per_point : 0.0f; }

/* A block's default square: the d-pad at the bottom left, the faces' diamond at the bottom right, EDGE off the safe
 * edges; with a controller's area, at the middle of its height. */
static void block_default(int which, int w, int h, int *const x, int *const y, int *side)
{
	int const il = g_inset[0], ir = g_inset[2], ib = g_inset[3];
	int s = which == BUST_TOUCH_BLOCK_DPAD ? DPAD : 2 * FACE_GAP + FACE;
	if (g_unit_pt > 0.0f) {   /* a size on the glass: the d-pad's points, the diamond in the layout's proportion to it */
		f32 const shortest = (f32)(w < h ? w : h);
		f32 d = BUST_TOUCH_DPAD_PT * g_unit_pt;
		if (d < 0.25f * shortest) {
			d = 0.25f * shortest;
		}
		if (d > 0.40f * shortest) {
			d = 0.40f * shortest;
		}
		s = (int)(d * (which == BUST_TOUCH_BLOCK_DPAD ? 1.0f : (f32)(2 * FACE_GAP + FACE) / (f32)DPAD) + 0.5f);
	}
	if (s > bust_touch_block_max(w, h)) {
		s = bust_touch_block_max(w, h);
	}
	*side = s;
	*x = which == BUST_TOUCH_BLOCK_DPAD ? il + EDGE : w - ir - EDGE - s;
	*y = g_area_top > 0 ? (g_area_top + h - ib - s) / 2 : h - ib - EDGE - s;
}

/* The items' room: the whole space, or under an upright picture the controller's area (they never cover the picture). */
static int room_top(void) { return g_area_top; }

int bust_touch_block_max(int w, int h)
{
	int const rh = h - room_top();
	int const shortest = w < rh ? w : rh;
	return w > h && w / 2 < shortest ? w / 2 : shortest;
}

/* A rectangle rw x rh at centre (cx, cy) brought inside the room. */
static void room_clamp_rect(int w, int h, f32 rw, f32 rh, f32 *cx, f32 *cy)
{
	f32 const top = (f32)room_top();
	if (*cx < rw * 0.5f) {
		*cx = rw * 0.5f;
	}
	if (*cx > (f32)w - rw * 0.5f) {
		*cx = (f32)w - rw * 0.5f;
	}
	if (*cy < top + rh * 0.5f) {
		*cy = top + rh * 0.5f;
	}
	if (*cy > (f32)h - rh * 0.5f) {
		*cy = (f32)h - rh * 0.5f;
	}
}

static void room_clamp(int w, int h, f32 s, f32 *cx, f32 *cy) { room_clamp_rect(w, h, s, s, cx, cy); }

void bust_touch_overlay_block_rect(int which, int w, int h, int *const x, int *const y, int *side)
{
	if (which < 0 || which >= BUST_TOUCH_BLOCKS) {
		which = BUST_TOUCH_BLOCK_DPAD;
	}
	bust_touch_block const *const b = &g_block[which];
	if (!(b->size > 0.0f)) {
		block_default(which, w, h, x, y, side); return;
	}
	int const shortest = w < h ? w : h;
	int s = (int)(b->size * (f32)shortest + 0.5f);
	int const lo = (int)(BUST_TOUCH_BLOCK_MIN * (f32)shortest + 0.5f);
	if (s > bust_touch_block_max(w, h)) {
		s = bust_touch_block_max(w, h);
	}
	if (s < lo) {
		s = lo;
	}
	f32 cx = b->cx * (f32)w, cy = b->cy * (f32)h;
	room_clamp(w, h, (f32)s, &cx, &cy);
	*side = s;
	*x = (int)(cx - (f32)s * 0.5f + 0.5f);
	*y = (int)(cy - (f32)s * 0.5f + 0.5f);
}

static bool g_on_menu;
void bust_touch_overlay_set_on_menu(bool const on) { g_on_menu = on; }

static u32 g_confirm = BUST_PAD_CROSS;   /* the face a pick shows (bust_touch_overlay_set_confirm) */
void bust_touch_overlay_set_confirm(u32 const face) { g_confirm = face == BUST_PAD_CIRCLE ? BUST_PAD_CIRCLE : BUST_PAD_CROSS; }

/* Whether an item is in the layout: SELECT only on the controller. */
static bool item_active(int const which) { return which != BUST_TOUCH_BLOCK_SELECT || g_controller; }

void bust_touch_overlay_item_rect(int const which, int w, int h, int *const x, int *const y, int *rw, int *rh)
{
	if (which < BUST_TOUCH_BLOCKS) {
		int sd;
		bust_touch_overlay_block_rect(which, w, h, x, y, &sd);
		*rw = *rh = sd;
		return;
	}
	/* START at the top right, SELECT at the top left (of the controller's area when it has one), or where the player
	 * put them */
	*rw = PAUSE_W;
	*rh = PAUSE_H;
	bust_touch_block const *const b = &g_block[which];
	if (!(b->size > 0.0f)) {
		*x = which == BUST_TOUCH_BLOCK_START ? w - g_inset[2] - EDGE - PAUSE_W : g_inset[0] + EDGE;
		*y = (g_area_top > 0 ? g_area_top : g_inset[1]) + EDGE;
		return;
	}
	f32 cx = b->cx * (f32)w, cy = b->cy * (f32)h;
	room_clamp_rect(w, h, (f32)PAUSE_W, (f32)PAUSE_H, &cx, &cy);
	*x = (int)(cx - (f32)PAUSE_W * 0.5f + 0.5f);
	*y = (int)(cy - (f32)PAUSE_H * 0.5f + 0.5f);
}

void bust_touch_overlay_init(bust_touch_overlay *const ov, bool const has_touch)
{
	memset(ov, 0, sizeof *ov);
	ov->shown = has_touch;
}

int bust_touch_overlay_layout(int const ctx, bool const can_pause, int w, int h, bust_touch_button *const out)
{
	return bust_touch_overlay_layout_xs(ctx, can_pause, w, h, 1.0f, out);
}

int bust_touch_overlay_layout_xs(int ctx, bool can_pause, int w, int h, f32 xs, bust_touch_button *out)
{
	int n = 0;
	/* a pick: the battle's layout, kept to the d-pad's LEFT and RIGHT, the confirm face and PAUSE */
	bool const pick = ctx == BUST_TOUCH_CTX_PICK;
	if (pick) {
		ctx = BUST_TOUCH_CTX_BATTLE;
	}
#define X(v) ((int)((f32)(v) * xs + 0.5f))
	/* a menu has none: the bottom bar is its CONFIRM / BACK (frontend_draw.h bust_fe_draw_bar; main.c touch_bar) */
	if (ctx == BUST_TOUCH_CTX_BATTLE && (g_blocks || g_area_top > 0 || g_unit_pt > 0.0f)) {
		/* placed blocks, or a controller's area (square units: the screen layer's): each block from its square */
		int const it = g_inset[1], ir = g_inset[2];
		int x, y, s;
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_DPAD, w, h, &x, &y, &s);
		out[n++] = (bust_touch_button){ BUST_TOUCH_DPAD, x, y, s, s, G_DPAD, NULL, 0 };
		bust_touch_overlay_block_rect(BUST_TOUCH_BLOCK_FACE, w, h, &x, &y, &s);
		/* the diamond in its square: a disc's size and its centre's distance scaled from the default's (FACE, FACE_GAP) */
		f32 const k = (f32)s / (f32)(2 * FACE_GAP + FACE);
		int const face = (int)((f32)FACE * k + 0.5f), gap = (int)((f32)FACE_GAP * k + 0.5f), cx = x + s / 2, cy = y + s / 2, r = face / 2;
		out[n++] = (bust_touch_button){ BUST_PAD_TRIANGLE, cx - r, cy - gap - r, face, face, G_TRIANGLE, NULL, 0 };
		out[n++] = (bust_touch_button){ BUST_PAD_SQUARE, cx - gap - r, cy - r, face, face, G_SQUARE, NULL, 0 };
		out[n++] = (bust_touch_button){ BUST_PAD_CIRCLE, cx + gap - r, cy - r, face, face, G_CIRCLE, NULL, 0 };
		out[n++] = (bust_touch_button){ BUST_PAD_CROSS, cx - r, cy + gap - r, face, face, G_CROSS, NULL, 0 };
		if (can_pause || g_controller) {
			int px, py, pw, ph;
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_START, w, h, &px, &py, &pw, &ph);
			out[n++] = (bust_touch_button){ BUST_TOUCH_PAUSE, px, py, pw, ph, G_LABEL, g_controller ? "START" : bust_text("touch.pause"), 0 };
		}
		if (g_controller) {   /* the controller's SELECT: HELP on a menu */
			int px, py, pw, ph;
			bust_touch_overlay_item_rect(BUST_TOUCH_BLOCK_SELECT, w, h, &px, &py, &pw, &ph);
			out[n++] = (bust_touch_button){ BUST_PAD_SELECT, px, py, pw, ph, G_LABEL, g_on_menu ? bust_text("bar.help") : "SELECT", 0 };
		}
		(void)it; (void)ir;
	} else if (ctx == BUST_TOUCH_CTX_BATTLE) {
		/* the buttons kept off the screen's unsafe margins (bust_touch_overlay_set_insets): the frame's edges move in */
		int const il = g_inset[0], it = g_inset[1], ir = g_inset[2], ib = g_inset[3];
		out[n++] = (bust_touch_button){ BUST_TOUCH_DPAD, il + X(EDGE), h - ib - EDGE - DPAD, X(DPAD), DPAD, G_DPAD, NULL, 0 };
		int cx = w - ir - X(EDGE + FACE_GAP + FACE / 2), cy = h - ib - EDGE - FACE_GAP - FACE / 2, r = FACE / 2, rx = X(FACE / 2), fw = X(FACE), gx = X(FACE_GAP);
		out[n++] = (bust_touch_button){ BUST_PAD_TRIANGLE, cx - rx, cy - FACE_GAP - r, fw, FACE, G_TRIANGLE, NULL, 0 };
		out[n++] = (bust_touch_button){ BUST_PAD_SQUARE, cx - gx - rx, cy - r, fw, FACE, G_SQUARE, NULL, 0 };
		out[n++] = (bust_touch_button){ BUST_PAD_CIRCLE, cx + gx - rx, cy - r, fw, FACE, G_CIRCLE, NULL, 0 };
		out[n++] = (bust_touch_button){ BUST_PAD_CROSS, cx - rx, cy + FACE_GAP - r, fw, FACE, G_CROSS, NULL, 0 };
		if (can_pause || g_controller) {
			out[n++] = (bust_touch_button){ BUST_TOUCH_PAUSE, w - ir - X(EDGE + PAUSE_W), it + EDGE, X(PAUSE_W), PAUSE_H, G_LABEL,
				g_controller ? "START" : bust_text("touch.pause"), 0 };
		}
	}
#undef X
	if (pick) {
		int k = 0;
		for (int i = 0; i < n; i++) {
			if (out[i].bits == BUST_TOUCH_DPAD) {
				out[i].arms = BUST_PAD_LEFT | BUST_PAD_RIGHT;
			} else if (out[i].bits != BUST_TOUCH_PAUSE && out[i].bits != g_confirm) {
				continue;
			}
			out[k++] = out[i];
		}
		n = k;
	}
	return n;
}

u32 bust_touch_button_bits(bust_touch_button const *const b, int const x, int const y)
{
	if (x < b->x - SLOP || y < b->y - SLOP || x >= b->x + b->w + SLOP || y >= b->y + b->h + SLOP) {
		return 0;
	}
	if (b->bits != BUST_TOUCH_DPAD) {
		return b->bits ? b->bits : 0x80000000u;   /* PAUSE: a bit of its own */
	}
	/* eight sectors of 45 degrees around the centre, a dead disc of a sixth of the pad in the middle */
	/* in the pad's own square: on a stretched picture the pad is b->w x b->h drawing units for a square on the screen */
	f32 const dx = ((f32)x - ((f32)b->x + (f32)b->w * 0.5f)) / (f32)(b->w > 0 ? b->w : 1);
	f32 const dy = ((f32)y - ((f32)b->y + (f32)b->h * 0.5f)) / (f32)(b->h > 0 ? b->h : 1);
	if (dx * dx + dy * dy < 1.0f / 36.0f) {
		return 0;
	}
	if (b->arms == (BUST_PAD_LEFT | BUST_PAD_RIGHT)) {
		return dx < 0.0f ? BUST_PAD_LEFT : BUST_PAD_RIGHT;
	}
	f32 const a = atan2f(dy, dx);   /* 0 right, +pi/2 down */
	int const s = (int)floorf((a + 3.14159265f / 8.0f) / (3.14159265f / 4.0f)) & 7;
	static u32 const sector[8] = {
		BUST_PAD_RIGHT, BUST_PAD_RIGHT | BUST_PAD_DOWN, BUST_PAD_DOWN, BUST_PAD_DOWN | BUST_PAD_LEFT,
		BUST_PAD_LEFT, BUST_PAD_LEFT | BUST_PAD_UP, BUST_PAD_UP, BUST_PAD_UP | BUST_PAD_RIGHT,
	};
	return sector[s];
}

bool bust_touch_overlay_visible(bust_touch_overlay const *const ov, int const mode)
{
	if (ov->ctx == BUST_TOUCH_CTX_NONE || mode == BUST_TOUCH_HIDE) {
		return false;
	}
	return mode == BUST_TOUCH_SHOW || ov->shown;
}

static bool ignored(bust_touch_overlay const *const ov, s64 const id)
{
	for (int i = 0; i < ov->ignored_count; i++) {
		if (ov->ignored[i] == id) {
			return true;
		}
	}
	return false;
}

void bust_touch_overlay_update(bust_touch_overlay *const ov, int const mode, bust_touch_finger const *f, int const n, bool const touched, bool const other_input,
	int const ctx, bool const can_pause, int w, int h)
{
	ov->prev_held = ov->held;
	ov->pause_prev = ov->pause_held;
	ov->held = 0;
	ov->pause_held = false;
	ov->ctx = ctx;
	ov->can_pause = can_pause;
	ov->w = w;
	ov->h = h;
	bool const was = bust_touch_overlay_visible(ov, mode);
	if (other_input && !touched) {
		ov->shown = false;
	}
	if (touched) {
		ov->shown = true;
	}
	/* the fingers still down that were ignored stay so; the gone ones are forgotten */
	int k = 0;
	for (int i = 0; i < ov->ignored_count; i++) {
		for (int j = 0; j < n; j++) {
			if (f[j].id == ov->ignored[i]) {
				ov->ignored[k++] = ov->ignored[i]; break;
			}
		}
	}
	ov->ignored_count = k;
	if (!bust_touch_overlay_visible(ov, mode)) {
		return;
	}
	bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
	int const nb = bust_touch_overlay_layout_xs(ctx, can_pause, w, h, ov->xs > 0 ? ov->xs : 1.0f, b);   /* the drawn layout */
	for (int j = 0; j < n; j++) {
		if (!was && f[j].began) {   /* the touch that showed the buttons presses none */
			if (ov->ignored_count < BUST_ARRAY_LEN(ov->ignored)) {
				ov->ignored[ov->ignored_count++] = f[j].id;
			}
			continue;
		}
		if (ignored(ov, f[j].id)) {
			continue;
		}
		for (int i = 0; i < nb; i++) {
			u32 const bits = bust_touch_button_bits(&b[i], f[j].x, f[j].y);
			if (bits == 0x80000000u) {
				ov->pause_held = true;
			} else {
				ov->held |= bits;
			}
		}
	}
}

bool bust_touch_overlay_covers(bust_touch_overlay const *const ov, int const mode, int const x, int const y)
{
	if (!bust_touch_overlay_visible(ov, mode)) {
		return false;
	}
	bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
	int const nb = bust_touch_overlay_layout_xs(ov->ctx, ov->can_pause, ov->w, ov->h, ov->xs > 0 ? ov->xs : 1.0f, b);
	for (int i = 0; i < nb; i++) {
		if (x >= b[i].x - SLOP && y >= b[i].y - SLOP && x < b[i].x + b[i].w + SLOP && y < b[i].y + b[i].h + SLOP) {
			return true;
		}
	}
	return false;
}

/* ---- Drawing: flat polygons over everything (depth 0), the bodies averaged with the picture under them ---- */

static void tri(bust_renderer *const r, f32 const x0, f32 const y0, f32 const x1, f32 const y1, f32 const x2, f32 const y2, u32 const rgb, bust_blend const blend)
{
	bust_poly q;
	memset(&q, 0, sizeof q);
	q.nverts = 3;
	q.double_sided = true;
	q.blend = blend;
	q.x[0] = x0; q.y[0] = y0; q.x[1] = x1; q.y[1] = y1; q.x[2] = x2; q.y[2] = y2;
	for (int k = 0; k < 3; k++) {
		q.r[k] = (u8)(rgb >> 16); q.g[k] = (u8)(rgb >> 8); q.b[k] = (u8)rgb;
	}
	bust_gfx_submit(r, &q);
}

static void quad(bust_renderer *const r, f32 const x0, f32 const y0, f32 x1, f32 y1, f32 const x2, f32 const y2, f32 const x3, f32 const y3, u32 const rgb, bust_blend const blend)
{
	tri(r, x0, y0, x1, y1, x2, y2, rgb, blend);
	tri(r, x0, y0, x2, y2, x3, y3, rgb, blend);
}

static void rect(bust_renderer *const r, int const x, int const y, int w, int h, u32 const rgb, bust_blend const blend)
{
	quad(r, (f32)x, (f32)y, (f32)(x + w), (f32)y, (f32)(x + w), (f32)(y + h), (f32)x, (f32)(y + h), rgb, blend);
}

/* A text in the built-in 5 x 7 font (6 units a character), as polygons: each run of set rows in a column is one quad.
 * bust_hud_text draws rectangles, which go into the picture and not onto the screen layer (gfx.h bust_gfx_screen_begin),
 * so on the layer its text lies under whatever the layer draws there. */
static void text5x7(bust_renderer *const r, int x, int const y, char const *t, u32 const rgb)
{
	for (; *t; t++, x += 6) {
		u8 const *const g = bust_hud_glyph5x7(*t);
		for (int col = 0; col < 5; col++) {
			for (int row = 0; row < 7; row++) {
				int n = 0;
				while (row + n < 7 && (g[col] >> (row + n) & 1)) {
					n++;
				}
				if (n) {
					rect(r, x + col, y + row, 1, n, rgb, BUST_BLEND_OPAQUE);
					row += n;
				}
			}
		}
	}
}

/* A stroke from (x0, y0) to (x1, y1), t wide. */
static void line(bust_renderer *const r, f32 x0, f32 y0, f32 x1, f32 y1, f32 const t, u32 const rgb)
{
	f32 const dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
	if (l <= 0.0f) {
		return;
	}
	f32 const nx = -dy / l * t * 0.5f, ny = dx / l * t * 0.5f;
	quad(r, x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, rgb, BUST_BLEND_OPAQUE);
}

/* An ellipse rx x ry: a disc on the screen when rx / ry is the picture's xs. */
static void disc(bust_renderer *const r, f32 cx, f32 cy, f32 const rx, f32 const ry, u32 const rgb, bust_blend const blend)
{
	enum { N = 16 };
	for (int i = 0; i < N; i++) {
		f32 a0 = (f32)i * 6.2831853f / N, a1 = (f32)(i + 1) * 6.2831853f / N;
		tri(r, cx, cy, cx + rx * cosf(a0), cy + ry * sinf(a0), cx + rx * cosf(a1), cy + ry * sinf(a1), rgb, blend);
	}
}

/* The four symbols in the console's colours, drawn as strokes (the port's own: no button art), sx x sy half-extents. */
static void glyph(bust_renderer *const r, int const g, f32 cx, f32 cy, f32 sx, f32 sy)
{
	f32 const t = 2.0f;
	switch (g) {
	case G_SQUARE:
		line(r, cx - sx, cy - sy, cx + sx, cy - sy, t, 0xe080c0u); line(r, cx + sx, cy - sy, cx + sx, cy + sy, t, 0xe080c0u);
		line(r, cx + sx, cy + sy, cx - sx, cy + sy, t, 0xe080c0u); line(r, cx - sx, cy + sy, cx - sx, cy - sy, t, 0xe080c0u);
		break;
	case G_CIRCLE:
		for (int i = 0; i < 12; i++) {
			f32 const a0 = (f32)i * 6.2831853f / 12, a1 = (f32)(i + 1) * 6.2831853f / 12;
			line(r, cx + sx * cosf(a0), cy + sy * sinf(a0), cx + sx * cosf(a1), cy + sy * sinf(a1), t, 0xff6060u);
		}
		break;
	case G_TRIANGLE:
		line(r, cx, cy - sy, cx + sx, cy + sy * 0.8f, t, 0x40e0a0u); line(r, cx + sx, cy + sy * 0.8f, cx - sx, cy + sy * 0.8f, t, 0x40e0a0u);
		line(r, cx - sx, cy + sy * 0.8f, cx, cy - sy, t, 0x40e0a0u);
		break;
	case G_CROSS:
		line(r, cx - sx, cy - sy, cx + sx, cy + sy, t, 0x80a0ffu); line(r, cx + sx, cy - sy, cx - sx, cy + sy, t, 0x80a0ffu);
		break;
	default:
		break;
	}
}

/* ---- The layout editor ---- */

void bust_touch_edit_open(bust_touch_edit *const e, bust_touch_block const *const cur)
{
	memset(e, 0, sizeof *e);
	e->open = true;
	e->sel = -1;
	e->snap = true;
	e->snap_x = e->snap_y = -1;
	e->armed = -1;
	if (cur) {
		memcpy(e->b, cur, sizeof e->b);
	}
	memcpy(e->saved, e->b, sizeof e->saved);
}

void bust_touch_edit_buttons(int w, int h, int q[BUST_TOUCH_EDIT_BUTTONS][4])
{
	(void)h;
	/* RESET UNDO / SNAP DONE, two by two at the top middle, each wide enough for its word: upright over the picture (the
	 * items' room is below it), wide between the top corners (the items are kept off them: edit_place) */
	static int const order[BUST_TOUCH_EDIT_BUTTONS] = { BUST_TOUCH_EDIT_RESET, BUST_TOUCH_EDIT_UNDO, BUST_TOUCH_EDIT_SNAP, BUST_TOUCH_EDIT_DONE };
	int const gap = EDGE, bh = PAUSE_H, top = g_inset[1] + EDGE / 2;
	int bw = 92;
	if (2 * bw + gap > w - 2 * EDGE) {
		bw = (w - 2 * EDGE - gap) / 2;
	}
	int const x0 = (w - (2 * bw + gap)) / 2;
	for (int k = 0; k < BUST_TOUCH_EDIT_BUTTONS; k++) {
		int *const r = q[order[k]];
		r[0] = x0 + (k % 2) * (bw + gap);
		r[1] = top + (k / 2) * (bh + gap / 2);
		r[2] = bw;
		r[3] = bh;
	}
}

static bool in_rect(int const q[4], int const x, int const y) { return x >= q[0] && y >= q[1] && x < q[0] + q[2] && y < q[1] + q[3]; }

/* An edited item's rectangle in the space (through the layout's own clamps). */
typedef struct { f32 x, y, w, h; } frect;
static frect edit_item(bust_touch_edit const *const e, int const which, int w, int h)
{
	bust_touch_block keep[BUST_TOUCH_ITEMS];
	bool const kb = g_blocks;
	memcpy(keep, g_block, sizeof keep);
	memcpy(g_block, e->b, sizeof g_block);
	int x, y, rw, rh;
	bust_touch_overlay_item_rect(which, w, h, &x, &y, &rw, &rh);
	memcpy(g_block, keep, sizeof keep);
	g_blocks = kb;
	return (frect){ (f32)x, (f32)y, (f32)rw, (f32)rh };
}

static bool overlaps(frect a, frect b)
{
	return fminf(a.x + a.w, b.x + b.w) - fmaxf(a.x, b.x) > 0.0f && fminf(a.y + a.h, b.y + b.h) - fmaxf(a.y, b.y) > 0.0f;
}

/* The item `which` placed at centre (cx, cy) (a block with side `side`; START keeps its size), inside the room; with SNAP
 * on it is moved off any item it would overlap, to the nearest place beside it that stays in the room and clear of
 * the others, so no two overlap. */
static void edit_place(bust_touch_edit *const e, int const which, int w, int h, f32 cx, f32 cy, f32 side)
{
	f32 const shortest = (f32)(w < h ? w : h);
	f32 rw, rh;
	if (which >= BUST_TOUCH_BLOCKS) {
		rw = (f32)PAUSE_W; rh = (f32)PAUSE_H;
	} else {
		if (side > (f32)bust_touch_block_max(w, h)) {
			side = (f32)bust_touch_block_max(w, h);
		}
		if (side < BUST_TOUCH_BLOCK_MIN * shortest) {
			side = BUST_TOUCH_BLOCK_MIN * shortest;
		}
		rw = rh = side;
	}
	room_clamp_rect(w, h, rw, rh, &cx, &cy);
	/* what it may not overlap: the editor's buttons where they lie in the items' room (always), and with SNAP on the
	 * other items */
	frect o[BUST_TOUCH_ITEMS + 1];
	bool use[BUST_TOUCH_ITEMS + 1] = { false };
	for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
		o[k] = edit_item(e, k, w, h); use[k] = e->snap && k != which && item_active(k);
	}
	{
		int q[BUST_TOUCH_EDIT_BUTTONS][4];
		bust_touch_edit_buttons(w, h, q);
		int x0 = q[0][0], y0 = q[0][1], x1 = q[0][0] + q[0][2], y1 = q[0][1] + q[0][3];
		for (int k = 1; k < BUST_TOUCH_EDIT_BUTTONS; k++) {
			if (q[k][0] < x0) {
				x0 = q[k][0];
			}
			if (q[k][1] < y0) {
				y0 = q[k][1];
			}
			if (q[k][0] + q[k][2] > x1) {
				x1 = q[k][0] + q[k][2];
			}
			if (q[k][1] + q[k][3] > y1) {
				y1 = q[k][1] + q[k][3];
			}
		}
		o[BUST_TOUCH_ITEMS] = (frect){ (f32)x0, (f32)y0, (f32)(x1 - x0), (f32)(y1 - y0) };
		use[BUST_TOUCH_ITEMS] = y1 > room_top();
	}
	{
		for (int pass = 0; pass < 4; pass++) {
			frect const m = { cx - rw * 0.5f, cy - rh * 0.5f, rw, rh };
			int hit = -1;
			for (int k = 0; k <= BUST_TOUCH_ITEMS; k++) {
				if (hit >= 0) {
					break;
				}
				if (use[k] && overlaps(m, o[k])) {
					hit = k;
				}
			}
			if (hit < 0) {
				break;
			}
			/* beside it: left, right, above, below; the nearest that is in the room and clear of every other item */
			frect const b = o[hit];
			f32 const cand[4][2] = { { b.x - rw * 0.5f, cy }, { b.x + b.w + rw * 0.5f, cy }, { cx, b.y - rh * 0.5f }, { cx, b.y + b.h + rh * 0.5f } };
			f32 best = 1e9f, bx = cx, by = cy;
			for (int c = 0; c < 4; c++) {
				f32 tx = cand[c][0], ty = cand[c][1];
				room_clamp_rect(w, h, rw, rh, &tx, &ty);
				frect const t = { tx - rw * 0.5f, ty - rh * 0.5f, rw, rh };
				bool clear = true;
				for (int k = 0; k <= BUST_TOUCH_ITEMS; k++) {
					if (!clear) {
						break;
					}
					if (use[k] && overlaps(t, o[k])) {
						clear = false;
					}
				}
				f32 const d = (tx - cx) * (tx - cx) + (ty - cy) * (ty - cy);
				if (clear && d < best) {
					best = d; bx = tx; by = ty;
				}
			}
			if (best >= 1e9f) {
				break;   /* no room beside it: left where it is */
			}
			cx = bx; cy = by;
		}
	}
	e->b[which] = (bust_touch_block){ cx / (f32)w, cy / (f32)h, which >= BUST_TOUCH_BLOCKS ? 1.0f : side / shortest };
}

void bust_touch_edit_update(bust_touch_edit *const e, bust_touch_finger const *const f, int const n, int const w, int const h)
{
	if (!e->open || w <= 0 || h <= 0) {
		return;
	}
	int q[BUST_TOUCH_EDIT_BUTTONS][4];
	bust_touch_edit_buttons(w, h, q);
	/* a button acts when the finger that went down on it lifts there: a finger that slides off it lets it be (second
	 * thoughts, a wipe of the glass), and nothing under the editor sees a press that closed it */
	if (e->armed >= 0) {
		int k = -1;
		for (int i = 0; i < n; i++) {
			if (f[i].id == e->armed_id) {
				k = i;
			}
		}
		if (k >= 0 && !in_rect(q[e->armed], f[k].x, f[k].y)) {
			e->armed = -1;   /* slid off */
		} else if (k < 0) {   /* lifted on it */
			int const b = e->armed;
			e->armed = -1;
			if (b == BUST_TOUCH_EDIT_DONE) {
				e->done = true;
			} else if (b == BUST_TOUCH_EDIT_RESET) {
				memset(e->b, 0, sizeof e->b); e->sel = -1; e->drag_id = 0;
			} else if (b == BUST_TOUCH_EDIT_UNDO) {
				memcpy(e->b, e->saved, sizeof e->b); e->sel = -1; e->drag_id = 0;
			} else if (b == BUST_TOUCH_EDIT_SNAP) {
				e->snap = !e->snap;
			}
		}
		if (n <= 1) {
			return;
		}
	}
	if (n == 0) {
		e->drag_id = 0; e->pinching = false; e->snap_x = e->snap_y = -1; e->snap_size = false; return;
	}
	for (int i = 0; i < n; i++) {
		if (!f[i].began) {
			continue;
		}
		bool on_button = false;
		for (int b = 0; b < BUST_TOUCH_EDIT_BUTTONS; b++) {
			if (on_button) {
				break;
			}
			if (n == 1 && in_rect(q[b], f[i].x, f[i].y)) {
				e->armed = b; e->armed_id = f[i].id; on_button = true;
			}
		}
		if (on_button) {
			return;
		}
		/* a finger going down on an item picks it and takes hold of it there (START first: it is the smallest) */
		static int const order[BUST_TOUCH_ITEMS] = { BUST_TOUCH_BLOCK_START, BUST_TOUCH_BLOCK_SELECT, BUST_TOUCH_BLOCK_DPAD, BUST_TOUCH_BLOCK_FACE };
		for (int o = 0; o < BUST_TOUCH_ITEMS; o++) {
			int const k = order[o];
			if (!item_active(k)) {
				continue;
			}
			frect const r = edit_item(e, k, w, h);
			if ((f32)f[i].x < r.x - (f32)SLOP || (f32)f[i].y < r.y - (f32)SLOP || (f32)f[i].x >= r.x + r.w + (f32)SLOP || (f32)f[i].y >= r.y + r.h + (f32)SLOP) {
				continue;
			}
			if (n == 1 || e->sel < 0) {
				e->sel = k;
				e->drag_id = f[i].id;
				e->grab_x = (f32)f[i].x - (r.x + r.w * 0.5f);
				e->grab_y = (f32)f[i].y - (r.y + r.h * 0.5f);
			}
			break;
		}
	}
	e->snap_x = e->snap_y = -1;
	if (n >= 2) {
		/* two fingers: the picked block's size follows their distance (the nearer block when none, or START, is picked),
		 * about the centre it had when the pinch began; smoothed and in whole steps, so a hand's tremor does not shake it */
		f32 const dx = (f32)(f[1].x - f[0].x), dy = (f32)(f[1].y - f[0].y), d = sqrtf(dx * dx + dy * dy);
		if (e->sel < 0 || e->sel >= BUST_TOUCH_BLOCKS) {
			f32 const mx = (f32)(f[0].x + f[1].x) * 0.5f, my = (f32)(f[0].y + f[1].y) * 0.5f;
			f32 best = 0.0f;
			for (int k = 0; k < BUST_TOUCH_BLOCKS; k++) {
				frect const r = edit_item(e, k, w, h);
				f32 const ex = mx - (r.x + r.w * 0.5f), ey = my - (r.y + r.h * 0.5f), qd = ex * ex + ey * ey;
				if (k == 0 || qd < best) {
					best = qd; e->sel = k;
				}
			}
			e->pinching = false;
		}
		frect const r = edit_item(e, e->sel, w, h);
		if (!e->pinching) {
			e->pinching = true;
			e->pinch0 = d > 1.0f ? d : 1.0f;
			e->side0 = e->side_f = r.w;
			e->pc_x = r.x + r.w * 0.5f;
			e->pc_y = r.y + r.h * 0.5f;
		} else {
			f32 const target = e->side0 * d / e->pinch0;
			e->side_f += (target - e->side_f) * 0.35f;   /* eased towards the fingers */
			f32 side = floorf(e->side_f * 0.5f + 0.5f) * 2.0f;   /* in steps of two units */
			e->snap_size = false;
			if (e->snap) {   /* the other block's size catches it */
				frect const o = edit_item(e, 1 - e->sel, w, h);
				if (fabsf(side - o.w) <= BUST_TOUCH_SNAP) {
					side = o.w; e->snap_size = true;
				}
			}
			if (fabsf(side - r.w) >= 1.0f) {
				edit_place(e, e->sel, w, h, e->pc_x, e->pc_y, side);
			}
		}
		e->drag_id = 0;   /* the drag starts over when one finger is left */
		return;
	}
	e->pinching = false;
	e->snap_size = false;
	if (e->sel >= 0 && e->drag_id && f[0].id == e->drag_id) {
		frect const r = edit_item(e, e->sel, w, h);
		f32 cx = (f32)f[0].x - e->grab_x, cy = (f32)f[0].y - e->grab_y;
		if (e->snap) {
			/* the other items' lines: a centre (to the dragged one's centre), sides (to the same side) and sides from
			 * outside (the two lying edge to edge); the nearest within BUST_TOUCH_SNAP, so it lets go as soon as the
			 * finger goes on past it */
			f32 const hw = r.w * 0.5f, hh = r.h * 0.5f;
			f32 bx = BUST_TOUCH_SNAP + 1, by = BUST_TOUCH_SNAP + 1, sx = cx, sy = cy;
			for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
				if (k == e->sel || !item_active(k)) {
					continue;
				}
				frect const o = edit_item(e, k, w, h);
				f32 const tx[5] = { o.x + o.w * 0.5f, o.x + hw, o.x + o.w - hw, o.x - hw, o.x + o.w + hw };
				f32 const ty[5] = { o.y + o.h * 0.5f, o.y + hh, o.y + o.h - hh, o.y - hh, o.y + o.h + hh };
				f32 const lx[5] = { o.x + o.w * 0.5f, o.x, o.x + o.w, o.x, o.x + o.w }, ly[5] = { o.y + o.h * 0.5f, o.y, o.y + o.h, o.y, o.y + o.h };
				for (int c = 0; c < 5; c++) {
					f32 const ddx = fabsf(cx - tx[c]), ddy = fabsf(cy - ty[c]);
					if (ddx <= BUST_TOUCH_SNAP && ddx < bx) {
						bx = ddx; sx = tx[c]; e->snap_x = (int)lx[c];
					}
					if (ddy <= BUST_TOUCH_SNAP && ddy < by) {
						by = ddy; sy = ty[c]; e->snap_y = (int)ly[c];
					}
				}
			}
			cx = sx; cy = sy;
		}
		edit_place(e, e->sel, w, h, cx, cy, r.w);
	}
}

static void frame(bust_renderer *const r, int const x, int const y, int const w, int const h, int const t, u32 const rgb, bust_blend const blend)
{
	rect(r, x, y, w, t, rgb, blend);
	rect(r, x, y + h - t, w, t, rgb, blend);
	rect(r, x, y + t, t, h - 2 * t, rgb, blend);
	rect(r, x + w - t, y + t, t, h - 2 * t, rgb, blend);
}

void bust_touch_edit_draw_under(bust_touch_edit const *const e, bust_renderer *const r, int const w, int const h, int const gx, int const gy, int const gw, int const gh)
{
	if (!e->open || !bust_gfx_screen_begin(r, w, h)) {
		return;
	}
	rect(r, 0, 0, w, h, 0x000000u, BUST_BLEND_AVG);                   /* the screen behind, dimmed */
	if (gw > 0 && gh > 0) {
		frame(r, gx, gy, gw, gh, 1, 0xffffffu, BUST_BLEND_AVG);   /* the guide: where the picture's 4:3 middle is */
	}
	bust_gfx_screen_end(r);
}

void bust_touch_edit_draw_over(bust_touch_edit const *const e, bust_renderer *const r, bust_ascifont const *const font, int const w, int const h, f32 const text_xs)
{
	if (!e->open || !bust_gfx_screen_begin(r, w, h)) {
		return;
	}
	for (int k = 0; k < BUST_TOUCH_ITEMS; k++) {
		if (!item_active(k)) {
			continue;
		}
		frect const it = edit_item(e, k, w, h);
		int const x = (int)it.x, y = (int)it.y, s = (int)it.w, sh = (int)it.h;
		frame(r, x, y, s, sh, k == e->sel ? 2 : 1, k == e->sel ? (e->snap_size ? 0x40c0ffu : 0xffd040u) : 0xffffffu, k == e->sel ? BUST_BLEND_OPAQUE : BUST_BLEND_AVG);
	}
	/* the lines a dragged block is held on, across the screen */
	if (e->snap_x >= 0) {
		rect(r, e->snap_x, 0, 1, h, 0x40c0ffu, BUST_BLEND_OPAQUE);
	}
	if (e->snap_y >= 0) {
		rect(r, 0, e->snap_y, w, 1, 0x40c0ffu, BUST_BLEND_OPAQUE);
	}
	int q[BUST_TOUCH_EDIT_BUTTONS][4];
	bust_touch_edit_buttons(w, h, q);
	static char const *const key[BUST_TOUCH_EDIT_BUTTONS] = { "touch.done", "touch.reset", NULL, "touch.undo" };
	for (int i = 0; i < BUST_TOUCH_EDIT_BUTTONS; i++) {
		rect(r, q[i][0], q[i][1], q[i][2], q[i][3], i == e->armed ? 0x707070u : i == BUST_TOUCH_EDIT_SNAP && e->snap ? 0x205070u : 0x303030u, BUST_BLEND_OPAQUE);
		char const *const t = bust_tr(bust_text(key[i] ? key[i] : e->snap ? "touch.snap_on" : "touch.snap_off"));
		f32 const tsx = text_xs > 0 ? 1.0f / text_xs : 1.0f;
		int const tw = (int)((f32)bust_ascifont_width(t, 2) * tsx + 0.5f), cx = q[i][0] + q[i][2] / 2, cy = q[i][1] + q[i][3] / 2;
		if (font && bust_ascifont_ready(font)) {
			bust_ascifont_draw_sx(font, r, 0, 0, cx - tw / 2, cy - 6, t, 2, 0, tsx);
		} else {
			text5x7(r, cx - (int)strlen(t) * 3, cy - 4, t, 0xffffffu);
		}
	}
	bust_gfx_screen_end(r);
}

static char const *const g_debug_label[BUST_TOUCH_DEBUG_BUTTONS] = { "CONSOLE", "FREEZE", "A/B", "METHOD" };
static u32 g_debug_shown = ~0u;
void bust_touch_debug_show(u32 const buttons) { g_debug_shown = buttons; }
static f32 const DEBUG_TEXT_SX = 0.75f;   /* the labels: font 0 (the smallest face), squeezed */

void bust_touch_debug_rects(int const w, int const h, int q[BUST_TOUCH_DEBUG_BUTTONS][4])
{
	(void)w;
	(void)h;
	int const gap = EDGE / 2, bh = PAUSE_H;
	int x = g_inset[0] + EDGE;
	for (int k = 0; k < BUST_TOUCH_DEBUG_BUTTONS; k++) {
		int const tw = (int)((f32)bust_ascifont_width(g_debug_label[k], 0) * DEBUG_TEXT_SX + 0.5f) + 12;
		q[k][0] = x;
		q[k][1] = g_inset[1] + EDGE / 2;
		q[k][2] = tw > bh ? tw : bh;
		q[k][3] = bh;
		if (!(g_debug_shown >> k & 1u)) {
			q[k][2] = 0;
			continue;
		}
		x += q[k][2] + gap;
	}
}

int bust_touch_debug_hit(int const w, int const h, int const x, int const y)
{
	int q[BUST_TOUCH_DEBUG_BUTTONS][4];
	bust_touch_debug_rects(w, h, q);
	for (int k = 0; k < BUST_TOUCH_DEBUG_BUTTONS; k++) {
		if (x >= q[k][0] && y >= q[k][1] && x < q[k][0] + q[k][2] && y < q[k][1] + q[k][3]) {
			return k;
		}
	}
	return -1;
}

void bust_touch_debug_line_rect(char const *const line, int q[4])
{
	q[0] = g_inset[0] + EDGE;
	q[1] = g_inset[1] + EDGE / 2 + PAUSE_H + EDGE / 2;
	q[2] = (int)strlen(line) * 6 + 8;   /* the built-in font's cells (text5x7) */
	q[3] = 12;
}

void bust_touch_debug_draw(bust_renderer *const r, bust_ascifont const *const font, int const w, int const h, f32 const text_xs,
	bool const lit[BUST_TOUCH_DEBUG_BUTTONS], char const *const line)
{
	if (!bust_gfx_screen_begin(r, w, h)) {
		return;
	}
	int q[BUST_TOUCH_DEBUG_BUTTONS][4];
	bust_touch_debug_rects(w, h, q);
	for (int k = 0; k < BUST_TOUCH_DEBUG_BUTTONS; k++) {
		if (q[k][2] == 0) {
			continue;
		}
		rect(r, q[k][0], q[k][1], q[k][2], q[k][3], lit[k] ? 0x205070u : 0x303030u, BUST_BLEND_AVG);
		frame(r, q[k][0], q[k][1], q[k][2], q[k][3], 1, lit[k] ? 0x40c0ffu : 0xa0a0a0u, BUST_BLEND_OPAQUE);
		char const *const t = g_debug_label[k];
		int const cx = q[k][0] + q[k][2] / 2, cy = q[k][1] + q[k][3] / 2;
		if (font && bust_ascifont_ready(font)) {   /* on the screen layer, squeezed as the picture's pixels are (text_xs) */
			f32 const sx = DEBUG_TEXT_SX / (text_xs > 0 ? text_xs : 1.0f);
			int const tw = (int)((f32)bust_ascifont_width(t, 0) * sx + 0.5f);
			bust_ascifont_draw_sx(font, r, 0, 0, cx - tw / 2, cy - bust_ascifont_cell(0) / 2, t, 0, 0, sx);
		} else {
			text5x7(r, cx - (int)strlen(t) * 3, cy - 4, t, 0xffffffu);
		}
	}
	if (line && *line) {
		int b[4];
		bust_touch_debug_line_rect(line, b);
		rect(r, b[0], b[1], b[2], b[3], 0x101010u, BUST_BLEND_OPAQUE);
		text5x7(r, b[0] + 4, b[1] + 2, line, 0xffff60u);
	}
	bust_gfx_screen_end(r);
}

/* The step nibble of a face glyph (hud.h bust_hud_face: 1 triangle, 2 circle, 4 cross, 8 square). */
static int glyph_nibble(int const g) { return g == G_TRIANGLE ? 1 : g == G_CIRCLE ? 2 : g == G_CROSS ? 4 : 8; }

void bust_touch_overlay_draw(bust_touch_overlay const *const ov, int const mode, bust_renderer *const r, bust_ascifont const *const font)
{
	if (!bust_touch_overlay_visible(ov, mode)) {
		return;
	}
	bust_touch_button b[BUST_TOUCH_BUTTONS_MAX];
	/* on the screen layer the buttons keep the screen's own edges and size; else they are the drawing space's */
	bool const scr = ov->screen && bust_gfx_screen_begin(r, ov->w, ov->h);
	int const nb = scr ? bust_touch_overlay_layout_xs(ov->ctx, ov->can_pause, ov->w, ov->h, 1.0f, b)
		: bust_touch_overlay_layout_xs(ov->ctx, ov->can_pause, bust_gfx_width(r), bust_gfx_height(r), ov->xs > 0 ? ov->xs : 1.0f, b);
	if (!scr) {
		for (int i = 0; i < nb; i++) {
			b[i].y += bust_gfx_view_top(r);   /* the layout is the frame's (0 at its top); a view taller than 256 starts above 0 */
		}
	}
	if (scr && g_area_top > 0) {
		rect(r, 0, g_area_top, ov->w, ov->h - g_area_top, 0x181818u, BUST_BLEND_OPAQUE);   /* the controller's own ground, not the picture */
	}
	for (int i = 0; i < nb; i++) {
		bust_touch_button const *const k = &b[i];
		f32 const cx = (f32)k->x + (f32)k->w * 0.5f, cy = (f32)k->y + (f32)k->h * 0.5f;
		bool const on = k->bits == BUST_TOUCH_PAUSE ? ov->pause_held : k->bits != BUST_TOUCH_DPAD && (ov->held & k->bits) == k->bits;
		u32 const body = on ? 0xa0a0a0u : 0x303030u;
		if (k->glyph == G_DPAD) {
			/* a plus of three cells a side, each arm lit while its direction is held; a cell is cw x ch drawing units,
			 * square on the screen */
			int const cw = k->w / 3, ch = k->h / 3;
			static struct { u32 bit; int col, row; } const arm[4] = {
				{ BUST_PAD_UP, 1, 0 }, { BUST_PAD_LEFT, 0, 1 }, { BUST_PAD_RIGHT, 2, 1 }, { BUST_PAD_DOWN, 1, 2 },
			};
			rect(r, k->x + cw, k->y + ch, cw, ch, 0x303030u, BUST_BLEND_AVG);
			for (int a = 0; a < 4; a++) {
				if (k->arms && !(k->arms & arm[a].bit)) {
					continue;   /* an arm the screen does not read */
				}
				int const ax = k->x + arm[a].col * cw, ay = k->y + arm[a].row * ch;
				rect(r, ax, ay, cw, ch, (ov->held & arm[a].bit) ? 0xa0a0a0u : 0x303030u, BUST_BLEND_AVG);
				f32 const mx = (f32)ax + (f32)cw * 0.5f, my = (f32)ay + (f32)ch * 0.5f, sx = (f32)cw * 0.28f, sy = (f32)ch * 0.28f;
				f32 const dx = (f32)(arm[a].col - 1), dy = (f32)(arm[a].row - 1);
				/* the arrow points outward: its tip along (dx, dy), its base across it */
				tri(r, mx + dx * sx, my + dy * sy, mx - dx * sx - dy * sx, my - dy * sy + dx * sy, mx - dx * sx + dy * sx,
					my - dy * sy - dx * sy, 0xe0e0e0u, BUST_BLEND_OPAQUE);
			}
		} else if (k->glyph == G_LABEL) {
			rect(r, k->x, k->y, k->w, k->h, body, BUST_BLEND_AVG);
			char const *const t = bust_tr(k->label);
			/* the font's glyphs are made for the game's drawing units, narrower than tall on the screen: on the screen layer's
			 * square units the text is squeezed to the same shape (unsqueezed it read half again as wide as the HUD's) */
			f32 const tsx = scr && ov->text_xs > 0 ? 1.0f / ov->text_xs : 1.0f;
			int const tw = (int)((f32)bust_ascifont_width(t, 2) * tsx + 0.5f);
			if (font && bust_ascifont_ready(font)) {
				bust_ascifont_draw_sx(font, r, 0, 0, (int)cx - tw / 2, (int)cy - 6, t, 2, 0, tsx);
			} else {
				text5x7(r, (int)cx - (int)strlen(t) * 3, (int)cy - 4, t, 0xffffffu);
			}
		} else {
			disc(r, cx, cy, (f32)k->w * 0.5f, (f32)k->h * 0.5f, body, BUST_BLEND_AVG);
			/* the face in the icon set in force, as the prompts show it (hud.h bust_hud_face: the player's own set and
			 * rebind); ORIGINAL keeps the drawn PlayStation symbols */
			int const ih = k->h * 9 / 16;
			if (!bust_hud_face(r, ov->side, k->x, (int)cy - ih / 2, k->w, ih, glyph_nibble(k->glyph), true)) {
				glyph(r, k->glyph, cx, cy, (f32)k->w * 0.27f, (f32)k->h * 0.27f);
			}
		}
	}
	if (scr) {
		bust_gfx_screen_end(r);
	}
}
