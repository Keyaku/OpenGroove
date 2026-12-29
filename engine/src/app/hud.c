/* hud.c — the heads-up display. */
#include "hud.h"

#include <stdio.h>
#include <string.h>

#include "../game/matcher.h"
#include "../game/region.h"
#include "../script/layout.h"
#include "../script/page.h"
#include "ascifont.h"
#include "battle.h"
#include "font_text.h"
#include "frontend_draw.h"
#include "hud_art.h"
#include "pad_icons.h"
#include "settings.h"
#include "template.h"
#include "translate.h"
#include "ui_font.h"

/* hud_plate_p0/p1 and hud_stock_icons: NTSC-U draws the plates 18 lines higher and the icons at y 22, here with its 240-line
 * layout centred (+8) (decomp/c_80022958_hud.c) */
#define PLATE_Y bust_lay_i("hud.plate", 1)   /* scripts/data/layout [hud] */
#define STOCK_Y bust_lay_i("hud.stock", 2)

/* A 5x7 font, one byte per column: the low 7 bits are the rows, top first. */
static u8 const font5x7[96][5] = {
	{ 0x00,0x00,0x00,0x00,0x00 }, /* space */
	{ 0x00,0x00,0x5f,0x00,0x00 }, /* ! */
	{ 0x00,0x07,0x00,0x07,0x00 }, /* " */
	{ 0x14,0x7f,0x14,0x7f,0x14 }, /* # */
	{ 0x24,0x2a,0x7f,0x2a,0x12 }, /* $ */
	{ 0x23,0x13,0x08,0x64,0x62 }, /* % */
	{ 0x36,0x49,0x55,0x22,0x50 }, /* & */
	{ 0x00,0x05,0x03,0x00,0x00 }, /* ' */
	{ 0x00,0x1c,0x22,0x41,0x00 }, /* ( */
	{ 0x00,0x41,0x22,0x1c,0x00 }, /* ) */
	{ 0x14,0x08,0x3e,0x08,0x14 }, /* * */
	{ 0x08,0x08,0x3e,0x08,0x08 }, /* + */
	{ 0x00,0x50,0x30,0x00,0x00 }, /* , */
	{ 0x08,0x08,0x08,0x08,0x08 }, /* - */
	{ 0x00,0x60,0x60,0x00,0x00 }, /* . */
	{ 0x20,0x10,0x08,0x04,0x02 }, /* / */
	{ 0x3e,0x51,0x49,0x45,0x3e }, /* 0 */
	{ 0x00,0x42,0x7f,0x40,0x00 }, /* 1 */
	{ 0x42,0x61,0x51,0x49,0x46 }, /* 2 */
	{ 0x21,0x41,0x45,0x4b,0x31 }, /* 3 */
	{ 0x18,0x14,0x12,0x7f,0x10 }, /* 4 */
	{ 0x27,0x45,0x45,0x45,0x39 }, /* 5 */
	{ 0x3c,0x4a,0x49,0x49,0x30 }, /* 6 */
	{ 0x01,0x71,0x09,0x05,0x03 }, /* 7 */
	{ 0x36,0x49,0x49,0x49,0x36 }, /* 8 */
	{ 0x06,0x49,0x49,0x29,0x1e }, /* 9 */
	{ 0x00,0x36,0x36,0x00,0x00 }, /* : */
	{ 0x00,0x56,0x36,0x00,0x00 }, /* ; */
	{ 0x00,0x08,0x14,0x22,0x41 }, /* < */
	{ 0x14,0x14,0x14,0x14,0x14 }, /* = */
	{ 0x41,0x22,0x14,0x08,0x00 }, /* > */
	{ 0x02,0x01,0x51,0x09,0x06 }, /* ? */
	{ 0x32,0x49,0x79,0x41,0x3e }, /* @ */
	{ 0x7e,0x11,0x11,0x11,0x7e }, /* A */
	{ 0x7f,0x49,0x49,0x49,0x36 }, /* B */
	{ 0x3e,0x41,0x41,0x41,0x22 }, /* C */
	{ 0x7f,0x41,0x41,0x22,0x1c }, /* D */
	{ 0x7f,0x49,0x49,0x49,0x41 }, /* E */
	{ 0x7f,0x09,0x09,0x01,0x01 }, /* F */
	{ 0x3e,0x41,0x41,0x51,0x32 }, /* G */
	{ 0x7f,0x08,0x08,0x08,0x7f }, /* H */
	{ 0x00,0x41,0x7f,0x41,0x00 }, /* I */
	{ 0x20,0x40,0x41,0x3f,0x01 }, /* J */
	{ 0x7f,0x08,0x14,0x22,0x41 }, /* K */
	{ 0x7f,0x40,0x40,0x40,0x40 }, /* L */
	{ 0x7f,0x02,0x04,0x02,0x7f }, /* M */
	{ 0x7f,0x04,0x08,0x10,0x7f }, /* N */
	{ 0x3e,0x41,0x41,0x41,0x3e }, /* O */
	{ 0x7f,0x09,0x09,0x09,0x06 }, /* P */
	{ 0x3e,0x41,0x51,0x21,0x5e }, /* Q */
	{ 0x7f,0x09,0x19,0x29,0x46 }, /* R */
	{ 0x46,0x49,0x49,0x49,0x31 }, /* S */
	{ 0x01,0x01,0x7f,0x01,0x01 }, /* T */
	{ 0x3f,0x40,0x40,0x40,0x3f }, /* U */
	{ 0x1f,0x20,0x40,0x20,0x1f }, /* V */
	{ 0x7f,0x20,0x18,0x20,0x7f }, /* W */
	{ 0x63,0x14,0x08,0x14,0x63 }, /* X */
	{ 0x03,0x04,0x78,0x04,0x03 }, /* Y */
	{ 0x61,0x51,0x49,0x45,0x43 }, /* Z */
	{ 0x00,0x00,0x7f,0x41,0x41 }, /* [ */
	{ 0x02,0x04,0x08,0x10,0x20 }, /* backslash */
	{ 0x41,0x41,0x7f,0x00,0x00 }, /* ] */
	{ 0x04,0x02,0x01,0x02,0x04 }, /* ^ */
	{ 0x40,0x40,0x40,0x40,0x40 }, /* _ */
	{ 0x00,0x01,0x02,0x04,0x00 }, /* ` */
	{ 0x20,0x54,0x54,0x54,0x78 }, /* a */
	{ 0x7f,0x48,0x44,0x44,0x38 }, /* b */
	{ 0x38,0x44,0x44,0x44,0x20 }, /* c */
	{ 0x38,0x44,0x44,0x48,0x7f }, /* d */
	{ 0x38,0x54,0x54,0x54,0x18 }, /* e */
	{ 0x08,0x7e,0x09,0x01,0x02 }, /* f */
	{ 0x08,0x14,0x54,0x54,0x3c }, /* g */
	{ 0x7f,0x08,0x04,0x04,0x78 }, /* h */
	{ 0x00,0x44,0x7d,0x40,0x00 }, /* i */
	{ 0x20,0x40,0x44,0x3d,0x00 }, /* j */
	{ 0x00,0x7f,0x10,0x28,0x44 }, /* k */
	{ 0x00,0x41,0x7f,0x40,0x00 }, /* l */
	{ 0x7c,0x04,0x18,0x04,0x78 }, /* m */
	{ 0x7c,0x08,0x04,0x04,0x78 }, /* n */
	{ 0x38,0x44,0x44,0x44,0x38 }, /* o */
	{ 0x7c,0x14,0x14,0x14,0x08 }, /* p */
	{ 0x08,0x14,0x14,0x18,0x7c }, /* q */
	{ 0x7c,0x08,0x04,0x04,0x08 }, /* r */
	{ 0x48,0x54,0x54,0x54,0x20 }, /* s */
	{ 0x04,0x3f,0x44,0x40,0x20 }, /* t */
	{ 0x3c,0x40,0x40,0x20,0x7c }, /* u */
	{ 0x1c,0x20,0x40,0x20,0x1c }, /* v */
	{ 0x3c,0x40,0x30,0x40,0x3c }, /* w */
	{ 0x44,0x28,0x10,0x28,0x44 }, /* x */
	{ 0x0c,0x50,0x50,0x50,0x3c }, /* y */
	{ 0x44,0x64,0x54,0x4c,0x44 }, /* z */
	{ 0x00,0x08,0x36,0x41,0x00 }, /* { */
	{ 0x00,0x00,0x7f,0x00,0x00 }, /* | */
	{ 0x00,0x41,0x36,0x08,0x00 }, /* } */
	{ 0x08,0x08,0x2a,0x1c,0x08 }, /* ~ */
};

u8 const *bust_hud_glyph5x7(char const c)
{
	int i = (int)(u8)c;
	if (i < 32 || i > 127) {
		i = '?';
	}
	return font5x7[i - 32];
}

/* Draws one character. */
static void put_char(bust_renderer *const r, int x, int const y, char const c, u32 const color)
{
	int i = (int)(u8)c;
	if (i < 32 || i > 127) {
		i = '?';
	}
	u8 const *const g = font5x7[i - 32];
	for (int col = 0; col < 5; col++) {
		u8 const bits = g[col];
		for (int row = 0; row < 7; row++) {
			if (bits & (1 << row)) {
				bust_gfx_draw_rect(r, x + col, y + row, 1, 1, color);
			}
		}
	}
}

void bust_hud_text(bust_renderer *const r, int x, int const y, char const *text, u32 const color)
{
	if (bust_text_is_cjk(text)) {   /* Japanese: DotGothic16 at the 5 x 7 cell's height (LANGUAGES.md "Japanese") */
		bust_text_log_edge(text, x, x + bust_font_text_width(NULL, BUST_TF_JAPANESE, text, 8), bust_gfx_width(r));
		bust_font_text_draw(r, BUST_TF_JAPANESE, text, x, y - 1, 8, color, 0xff000000u);
		return;
	}
	bust_text_log_edge(text, x, x + 6 * (int)strlen(text) - 1, bust_gfx_width(r));
	for (; *text; text++) {
		put_char(r, x, y, *text, color);
		x += 6;
	}
}

/* A number, right-aligned at `right`. */
static void put_num(bust_renderer *const r, int right, int const y, s32 v, u32 const color)
{
	char buf[16];
	int n = 0;
	if (v < 0) {
		buf[n++] = '-'; v = -v;
	}
	do {
		buf[n++] = (char)('0' + v % 10); v /= 10;
	} while (v);
	for (int i = n - 1; i >= 0; i--) {
		right -= 6;
		put_char(r, right, y, buf[i], color);
	}
}

/* The prompt's arrows, drawn as triangles. */
static void put_arrow(bust_renderer *const r, int x, int const y, int const dir, u32 const color)
{
	/* A 7x7 triangle pointing in `dir` (0 up, 1 down, 2 left, 3 right). */
	static u8 const rows[4][7] = {
		{ 0x00,0x10,0x18,0x1c,0x18,0x10,0x00 }, /* up */
		{ 0x00,0x10,0x18,0x1c,0x18,0x10,0x00 }, /* down (flipped below) */
		{ 0x00,0x04,0x0c,0x1c,0x0c,0x04,0x00 }, /* left */
		{ 0x00,0x20,0x30,0x38,0x30,0x20,0x00 }, /* right */
	};
	u8 const *const g = rows[dir];
	for (int row = 0; row < 7; row++) {
		int const ry = (dir == 1) ? 6 - row : row;
		for (int col = 0; col < 7; col++) {
			if (g[row] & (1 << (6 - col))) {
				bust_gfx_draw_rect(r, x + col, y + ry, 1, 1, color);
			}
		}
	}
}

/* The original's shapes for the prompts without the disc's sheet (ORIGINAL): a 7x7 bitmap each, square, circle, triangle. */
static u8 const icon_classic[3][7] = {
	{ 0x00,0x3c,0x3c,0x3c,0x3c,0x3c,0x00 },   /* the square: a filled block, inset */
	{ 0x00,0x1c,0x3e,0x3e,0x3e,0x1c,0x00 },   /* the circle */
	{ 0x08,0x08,0x1c,0x1c,0x3e,0x3e,0x7e },   /* the triangle */
};

static void classic_icon(bust_renderer *const r, int x, int const y, int const button, u32 const ink)
{
	if (button < 0 || button >= 3) {
		return;
	}
	u8 const *const g = icon_classic[button];
	for (int row = 0; row < 7; row++) {
		for (int col = 0; col < 7; col++) {
			if (g[row] & (1 << (6 - col))) {
				bust_gfx_draw_rect(r, x + col, y + row, 1, 1, ink);
			}
		}
	}
}

/* ── The prompts' face buttons in the set in force (app/pad_icons.h) ── */

/* Per side of the battle: the icon set, and by the step's face nibble (1 triangle, 2 circle, 4 cross, 8 square) the
 * position the side's player presses it at and the key */
static struct {
	bust_icons_scheme sc;
	bool set;
	int btn[4];
	char key[4][16];
} g_side[2] = {
	{ .btn = { BUST_BTN_TOP, BUST_BTN_RIGHT, BUST_BTN_BOTTOM, BUST_BTN_LEFT } },
	{ .btn = { BUST_BTN_TOP, BUST_BTN_RIGHT, BUST_BTN_BOTTOM, BUST_BTN_LEFT } },
};

void bust_hud_set_faces(int side, bust_icons_scheme const *const sc, int const btn[4], char const *const key[4])
{
	if (side < 0 || side > 1 || !sc) {
		return;
	}
	g_side[side].sc = *sc;
	g_side[side].set = true;
	for (int k = 0; k < 4; k++) {
		g_side[side].btn[k] = btn[k];
		snprintf(g_side[side].key[k], sizeof g_side[side].key[k], "%s", key[k] ? key[k] : "");
	}
}

enum {
	DIM_CAP = 0x90,       /* a keycap shown as not to press: this much taken off its texels (it has no unlit look) */
	ATTACK_SIZE = 13,     /* ATTACK BUTTON: the face's box, a prompt glyph's height */
	ATTACK_GAP = 3        /* its distance from the stock icons */
};

static int nibble_index(int const nib) { return nib & 1 ? 0 : nib & 2 ? 1 : nib & 4 ? 2 : 3; }

/* bust_hud_face's body; `dim_cap`: a keycap (which has no unlit look) darkened, for a step or button shown as not to press. */
static bool face(bust_renderer *const r, int side, int const x, int const y, int const w, int const h, int const nib, int const shade, bool const dim_cap)
{
	side = side == 1 ? 1 : 0;
	bust_icons_scheme const *const sc = g_side[side].set ? &g_side[side].sc : bust_padicons_scheme();
	if (sc->kind == BUST_ICONS_ORIGINAL) {
		return false;
	}
	int const k = nibble_index(nib), btn = g_side[side].btn[k];
	char const *text = sc->kind == BUST_ICONS_KEYBOARD ? g_side[side].key[k] : bust_padicons_short(sc->layout, btn);
	if (sc->kind == BUST_ICONS_PAD && !sc->text) {
		int const iw = bust_padicons_draw(r, sc->layout, btn, true, 0, 0, h, 0, shade, false);
		if (iw > 0) {
			bust_padicons_draw(r, sc->layout, btn, true, x + (w - iw) / 2, y, h, 0, shade, true);
			return true;
		}
	}
	if (!text[0]) {
		text = "?";
	}
	int const kw = bust_fe_keycap_width(text), kx = x + (w - kw) / 2, ky = y + (h - BUST_FE_ICON_H) / 2;
	bust_fe_keycap_at(r, kx, ky, text, 0);
	if (dim_cap) {
		bust_poly p;
		bust_poly_quad(&p, (f32)kx, (f32)ky, (f32)(kx + kw), (f32)(ky + BUST_FE_ICON_H));
		bust_poly_flat(&p, DIM_CAP, DIM_CAP, DIM_CAP, 0);
		p.blend = BUST_BLEND_SUBTRACTIVE;
		bust_gfx_submit(r, &p);
	}
	return true;
}

bool bust_hud_face(bust_renderer *const r, int const side, int const x, int const y, int const w, int const h, int const nib, bool const lit)
{
	return face(r, side, x, y, w, h, nib, lit ? 0x80 : 0x50, false);
}

bool bust_hud_face_dimmed(bust_renderer *const r, int const side, int const x, int const y, int const w, int const h, int const nib, bool const flash)
{
	return face(r, side, x, y, w, h, nib, flash ? BUST_HUD_DIM_FLASH : BUST_HUD_DIM_SHADE, true);
}

void bust_hud_warm_faces(bust_renderer *const r)
{
	int const glyph_h = bust_lay_i("hud_art.glyph", 1);   /* a prompt's step (hud_art.c bust_hud_art_prompt_row) */
	for (int side = 0; side < 2; side++) {
		bust_icons_scheme const *const sc = g_side[side].set ? &g_side[side].sc : bust_padicons_scheme();
		if (sc->kind != BUST_ICONS_PAD || sc->text) {
			continue;   /* the disc's own symbols, or caps drawn as text: no picture */
		}
		for (int k = 0; k < 4; k++) {
			bust_padicons_warm(r, sc->layout, g_side[side].btn[k], true, glyph_h);
			bust_padicons_warm(r, sc->layout, g_side[side].btn[k], true, ATTACK_SIZE);
		}
	}
}

void bust_hud_attack_button(bust_renderer *const r, bust_battle_state const *const b, int const p, int const edge, int const y, int const h)
{
	int const nib = bust_battle_code_face(b, p, BUST_CODE_ATTACK);
	if (!nib) {
		return;
	}
	bool const lit = bust_battle_attack_ready(b, p);
	int const x = p == 0 ? edge - ATTACK_GAP - ATTACK_SIZE : edge + ATTACK_GAP, top = y + (h - ATTACK_SIZE) / 2;
	if (lit ? bust_hud_face(r, p, x, top, ATTACK_SIZE, ATTACK_SIZE, nib, true) : bust_hud_face_dimmed(r, p, x, top, ATTACK_SIZE, ATTACK_SIZE, nib, false)) {
		return;
	}
	/* the original's icon set: the disc's own picture of the button (the manual's and the Tutorial's), dimmed when the attack
	 * cannot be made */
	int const btn = nib == 1 ? BUST_BTN_TOP : nib == 2 ? BUST_BTN_RIGHT : nib == 4 ? BUST_BTN_BOTTOM : BUST_BTN_LEFT;
	int const w = bust_fe_named_button_shaded(r, 0, 0, btn, 0x80, false);
	bust_fe_named_button_shaded(r, x + (ATTACK_SIZE - w) / 2, top + 1, btn, lit ? 0x80 : BUST_HUD_DIM_SHADE, true);
}

void bust_hud_fps(bust_renderer *const r, int const frames_per_second)
{
	char buf[16];
	snprintf(buf, sizeof(buf), "%d FPS", frames_per_second);
	bust_lay_frame const f = bust_lay_frame_of(r);
	bust_hud_text(r, bust_lay_x("notice.fps", 0, &f) - 6 * (int)strlen(buf), bust_lay_y("notice.fps", 1, &f), buf,
		0x00808080u);
}

void bust_hud_net_meter(bust_renderer *const r, u32 const rtt_ms)
{
	char buf[16];
	snprintf(buf, sizeof(buf), "%u MS", (unsigned)(rtt_ms > 9999u ? 9999u : rtt_ms));
	bust_lay_frame const f = bust_lay_frame_of(r);
	u32 const colour = rtt_ms < 80u ? 0x0040e040u : rtt_ms < 200u ? 0x00e0c040u : 0x00e04040u;   /* good, fair, poor */
	bust_hud_text(r, bust_lay_x("notice.net_meter", 0, &f) - 6 * (int)strlen(buf), bust_lay_y("notice.net_meter", 1, &f), buf, colour);
}

static bust_ascifont const *hud_font;

/* A battle HUD word (a dancer's name, SCORE, the combo count; hud.h): without the disc's font, the open pixel font (Press Start 2P,
 * monospaced, at the built-in font's 6-unit cell, outlined for the stage under it) when it was fetched, else the built-in
 * 5 x 7 font. */
void bust_hud_word(bust_renderer *const r, int x, int const y, char const *const text, u32 const color)
{
	if (!hud_font && bust_font_text_available(BUST_TF_PIXEL)) {
		bust_text_log_edge(text, x, x + 6 * (int)strlen(text) - 1, bust_gfx_width(r));
		if (bust_font_text_draw(r, BUST_TF_PIXEL, text, x, y, 6, color & 0xffffffu, 0x000000u)) {
			return;
		}
	}
	bust_hud_text(r, x, y, text, color);
}
void bust_hud_set_font(bust_ascifont const *const font) { hud_font = font && font->tex ? font : NULL; }

void bust_hud_draw_text(bust_renderer *const r, bust_battle_state const *battle, bust_settings const *const settings)
{
	if (!hud_font || !battle->rules || battle->practice || !bust_battle_hud_on(battle)) {
		return;
	}
	if (settings && !bust_settings_show_hud(settings)) {
		return;
	}
	int const ox = bust_gfx_origin_x(r), oy = bust_gfx_origin_y(r);
	int const m0 = battle->ctx.moveset[0], m1 = battle->ctx.moveset[1];
	s16 const *const pl = bust_layv("hud.plate"), *const ms = bust_layv("hud.miss");
	if (m0 >= 0 && m0 < BUST_ROSTER_MAX && bust_battle_hud_part(battle, BUST_TUT_HUD_GAUGE, 0)) {
		bust_ascifont_shade = (u8)bust_battle_hud_shade(battle, 0, false);
		bust_ascifont_draw(hud_font, r, ox, oy, pl[0], PLATE_Y, battle->data.name[m0], 2, 2);
	}
	if (m1 >= 0 && m1 < BUST_ROSTER_MAX && bust_battle_hud_part(battle, BUST_TUT_HUD_GAUGE, 1)) {
		bust_ascifont_shade = (u8)bust_battle_hud_shade(battle, 1, false);
		bust_ascifont_draw(hud_font, r, ox, oy, battle->data.name_x_p1[m1] + pl[2], PLATE_Y, battle->data.name[m1], 2, 4);
	}
	bust_ascifont_shade = 0x80;
	for (int p = 0; p < 2; p++) {
		if (battle->miss_show[p] && bust_battle_hud_part(battle, 0, p)) {
			bust_ascifont_draw(hud_font, r, ox, oy, battle->data.miss_x + p * ms[0], ms[1], battle->data.miss, 1, 0);
		}
	}
}

static bust_hud_art const *art;
static bool banner_art, prompt_art;
void bust_hud_set_art(bust_hud_art const *a)
{
	art = a;
	banner_art = bust_hud_art_ready(a);
	prompt_art = banner_art && a->tex_btn != 0;
}

/* The banners without the sheet, in the built-in font at scale 2, their words from the label table. They do not follow
 * hud_frame's gate (bust_battle_hud_on): the result's come after the stream's end. */
static void text_banners(bust_renderer *const r, bust_battle_state const *battle)
{
	u32 const white = 0x00ffffffu, yellow = 0x00ffff00u;
	int const scr_w = bust_gfx_width(r);
	s16 const *const by = bust_layv("hud.banner_y");   /* banners, the WINS / CONTINUE label, the countdown digit; the text's cell */
	int const y_ban = by[0] - by[3], y_lab = by[1] - by[3], y_dig = by[2] - by[3];
	/* The intro's banners (hud_round_banner 0x80027adc and the READY / GO! of dancer_intro_machine) without the sheet: the
	 * label table's words, centred at y 0x80. */
	if (!banner_art && battle->rules && !battle->tut_banner_off) {
		char txt[48] = "";
		switch (bust_battle_intro_banner(battle, true)) {
		case BUST_INTRO_BANNER_STAGE: snprintf(txt, sizeof txt, "%s %d", bust_label("hud.stage"), battle->ladder.cursor + 1); break;
		case BUST_INTRO_BANNER_SINGLE: snprintf(txt, sizeof txt, "%s", bust_label("hud.single_stage")); break;
		case BUST_INTRO_BANNER_READY: snprintf(txt, sizeof txt, "%s", bust_label("hud.ready")); break;
		case BUST_INTRO_BANNER_GO: snprintf(txt, sizeof txt, "%s", bust_label("hud.go")); break;
		default: break;
		}
		if (txt[0]) {
			bust_tpl_text_centred(r, scr_w / 2, y_ban, txt, 2, yellow, scr_w - 16);
		}
	}
	/* The name banner (hud_name_banner 0x80027794): the leader's name and the word "WINS!" at y 0x6c through
	 * the result reaction. The name sprite is cut from the dancer's own texture page and is not
	 * reconstructed: the built-in font writes it, the word comes from the sheet (hud_art) when it loaded. */
	if (battle->rules && !battle->practice && battle->phase == BUST_PHASE_RESULT && battle->cd_state == 0 && !battle->result_hidden) {
		bool const tie = battle->ctx.score[0] == battle->ctx.score[1];
		int const who = battle->versus ? (battle->ctx.score[0] >= battle->ctx.score[1] ? 0 : 1) : battle->human;
		bool const ahead = battle->versus ? !tie : (battle->ctx.ps[battle->human].flags & BUST_PF_AHEAD) != 0;
		int const m = battle->ctx.moveset[who];
		if (ahead && m >= 0 && m < BUST_ROSTER_MAX) {
			char txt[48];
			int const ox = (scr_w - 512) / 2;
			if (banner_art) {
				int nx, wx;
				int const nw = bust_hud_art_name_width(art, m);
				bust_hud_art_wins_layout(art, nw ? nw : (int)strlen(battle->data.name[m]) * 6, &nx, &wx);
				if (!nw) {
					bust_hud_word(r, ox + nx, by[1] + 5, battle->data.name[m], white);
				}
			} else {
				snprintf(txt, sizeof txt, "%s %s", battle->data.name[m], bust_label("hud.wins"));
				bust_tpl_text_centred(r, scr_w / 2, y_lab, txt, 2, white, scr_w - 16);
			}
		} else if (!banner_art && !ahead && !tie) {
			bust_tpl_text_centred(r, scr_w / 2, y_ban, bust_label("hud.you_lose"), 2, white, 0);
		} else if (!banner_art && battle->versus && tie) {
			bust_tpl_text_centred(r, scr_w / 2, y_ban, bust_label("hud.draw"), 2, white, 0);
		}
	}
	/* GAME OVER once the countdown ran out (cd_state 2), at the countdown label's y. */
	if (!banner_art && battle->rules && !battle->practice && battle->phase == BUST_PHASE_RESULT && battle->cd_state == 2 && !battle->result_hidden) {
		bust_tpl_text_centred(r, scr_w / 2, y_lab, bust_label("hud.game_over"), 2, white, 0);
	}

	/* The continue countdown (hud_countdown 0x80027474): the label at y 0x6c and the seconds
	 * left (step / 50) at y 0x8a, centred. The original's label art is not reconstructed. */
	if (!banner_art && battle->cd_state == 1) {
		char const digit[2] = { (char)('0' + (battle->cd_step / 50) % 10), 0 };
		bust_tpl_text_centred(r, scr_w / 2, y_lab, bust_label("hud.continue"), 2, yellow, 0);
		bust_tpl_text_centred(r, scr_w / 2, y_dig, digit, 2, white, 0);
	}
}

void bust_hud_draw(bust_renderer *const r, bust_battle_state const *const battle, bust_settings const *const settings)
{
	u32 const white = 0x00ffffffu;
	u32 const yellow = 0x00ffff00u;
	u32 const dim = 0x00808080u, entered = (u32)BUST_HUD_DIM_SHADE * 2 * 0x010101u;   /* ENTERED STEPS' ink: the shade of white */
	if (battle) {
		text_banners(r, battle);
	}
	if (settings && !bust_settings_show_hud(settings)) {
		return;
	}
	if (!bust_battle_hud_on(battle)) {
		return;
	}

	/* The port's score display (the original has none): the score, top left. */
	bool const score = settings && bust_settings_show_score(settings);
	bust_lay_frame const lf = bust_lay_frame_of(r);
	if (score) {
		put_num(r, bust_lay_x("hud.score", 0, &lf), bust_lay_y("hud.score", 1, &lf), battle->ctx.score[battle->human], white);
		bust_hud_word(r, bust_lay_x("hud.score_word", 0, &lf), bust_lay_y("hud.score_word", 1, &lf), bust_tr_text("hud.score"), dim);
	}

	/* The name plates (hud_plate_p0 / hud_plate_p1): the dancer's name at y 0xdf, player 0 at
	 * x 0x4c, player 1 at x = name_x + 0x122, in the console's 512-wide frame. */
	if (!hud_font) {
		int const ox = bust_gfx_origin_x(r);
		int const m0 = battle->ctx.moveset[0], m1 = battle->ctx.moveset[1];
		if (battle->rules && m0 >= 0 && m0 < BUST_ROSTER_MAX && bust_battle_hud_part(battle, BUST_TUT_HUD_GAUGE, 0)) {
			bust_hud_word(r, ox + bust_lay_i("hud.plate", 0), PLATE_Y - 12, battle->data.name[m0], white);
		}
		if (battle->rules && m1 >= 0 && m1 < BUST_ROSTER_MAX && !battle->practice && bust_battle_hud_part(battle, BUST_TUT_HUD_GAUGE, 1)) {
			bust_hud_word(r, ox + battle->data.name_x_p1[m1] + bust_lay_i("hud.plate", 2), PLATE_Y - 12, battle->data.name[m1], white);
		}
	}

	/* The port's who's-winning bar for the text HUD (the disc's HUD art shows it otherwise): a frame
	 * centred at the top, filled from its middle toward the leader's side in the leader's colour (player 1 gold, 2 red), by
	 * the lead over the higher score */
	if (!prompt_art && battle->rules && !battle->practice && bust_battle_hud_part(battle, BUST_TUT_HUD_GAUGE, 1)) {
		s16 const *const lb = bust_layv("hud.lead_bar");   /* y, half width, height */
		int const cx = bust_gfx_origin_x(r) + 256, y = lb[0], hw = lb[1], h = lb[2];
		s32 const s0 = battle->ctx.score[0], s1 = battle->ctx.score[1], hi = s0 > s1 ? s0 : s1;
		int const fill = hi > 0 ? (int)((s64)(s0 > s1 ? s0 - s1 : s1 - s0) * hw / hi) : 0;
		bust_gfx_draw_rect(r, cx - hw - 1, y - 1, 2 * hw + 2, 1, dim);
		bust_gfx_draw_rect(r, cx - hw - 1, y + h, 2 * hw + 2, 1, dim);
		bust_gfx_draw_rect(r, cx - hw - 1, y, 1, h, dim);
		bust_gfx_draw_rect(r, cx + hw, y, 1, h, dim);
		bust_gfx_draw_rect(r, cx, y - 2, 1, h + 4, white);   /* the middle */
		if (fill > 0) {
			bust_gfx_draw_rect(r, s0 > s1 ? cx - fill : cx + 1, y, fill, h, s0 > s1 ? 0x00ffd040u : 0x00ff4040u);
		}
	}

	/* The attack-stock icons (hud_stock_icons, 0x80023e88): hud_art draws them from the sheet; without it,
	 * `energy` cells of 0x16 x 0xd at y 10 from x = p * 0x19e + 0x19, a filled square each. */
	s16 const *sk = bust_layv("hud.stock");   /* x, player 1's offset, y, w h, the leftward threshold */
	for (int p = 0; p < 2 && !prompt_art; p++) {
		bool const kept = battle->tutorial && battle->tut_attack_off[p] && battle->tut_attack_kept[p] >= 0;   /* held with its stock: shown as it is */
		int count = kept ? battle->tut_attack_kept[p] : battle->tutorial && battle->tut_attack_off[p] ? 2 : battle->ctx.ps[p].energy;
		if (count < 0 || count > 8 || !bust_battle_hud_part(battle, BUST_TUT_HUD_STOCK, p)) {
			continue;
		}
		int x = bust_gfx_origin_x(r) + p * sk[1] + sk[0];
		if (p * sk[1] + sk[0] > sk[5] && count > 2) {
			x -= (count - 2) * sk[3];
		}
		bool const turn_on = BUST_BG_TURN(battle->ctx.gate) != 0;
		for (int i = 0; i < count; i++, x += sk[3]) {   /* a filled square in its cell, a 2-unit margin round it */
			u32 const col = battle->tutorial && battle->tut_attack_off[p] && !kept ? 0x00605000u : turn_on ? yellow : 0x00c0a000u;
			int const side = sk[4] - 4;
			bust_gfx_draw_rect(r, x + (sk[3] - side) / 2, STOCK_Y + 2, side, side, col);
		}
		if (settings && bust_settings_attack_button(settings) && bust_battle_attack_button_side(battle, p)) {   /* ATTACK BUTTON */
			int const x0 = bust_gfx_origin_x(r) + p * sk[1] + sk[0];
			bust_hud_attack_button(r, battle, p, p == 0 ? x0 : x0 + 2 * sk[3], STOCK_Y, sk[4]);
		}
	}

	/* The combo burst (combo_popup): a combo of 2..7 shows at (p * 0x100 + 0x80, 0xb2). */
	for (int p = 0; p < 2; p++) {
		int const combo = battle->ctx.ps[p].combo;
		if (combo < 2 || combo > 7 || prompt_art || !bust_battle_hud_part(battle, 0, p)) {
			continue;
		}
		char cb[16];
		snprintf(cb, sizeof(cb), "%d COMBO", combo);
		s16 const *const cm = bust_layv("hud.combo");
		bust_hud_word(r, bust_gfx_origin_x(r) + p * cm[2] + cm[0] + cm[3], cm[1] + cm[4], cb, combo >= 5 ? yellow : white);
	}

	/* The opponent's score, top right (the port's score display). */
	int const scr_w = bust_gfx_width(r);
	if (score) {
		put_num(r, bust_lay_x("hud.score_p2", 0, &lf), bust_lay_y("hud.score_p2", 1, &lf), battle->ctx.score[1 - battle->human], white);
	}

	/* The enthusiasm gauge: a bar along the bottom (the port's score display). */
	if (score) {
		int gauge_w = (int)(((s64)battle->ctx.gauge[battle->human] * scr_w) / 25600);
		if (gauge_w < 0) {
			gauge_w = 0;
		}
		if (gauge_w > scr_w) {
			gauge_w = scr_w;
		}
		int const gy = bust_lay_y("hud.gauge", 0, &lf), gh = bust_lay_i("hud.gauge", 1);
		bust_gfx_draw_rect(r, 0, gy, scr_w, gh, 0x00202020u);
		bust_gfx_draw_rect(r, 0, gy, gauge_w, gh, yellow);
	}

	/* The prompts (hud_prompt_row / hud_beat_markers, 0x80023744 / 0x80023c28): per player a row at
	 * y 0x6e and a second at 0x83, six slots of 0x1f from x = p * 0x100 + 0x32 (right-aligned),
	 * each row with six beat markers under it (x p * 0x100 + 0x2f, y - 2). Nothing is drawn while
	 * the countdown is <= 1 or the player is in wind-up or has finished a special. A step byte is
	 * a d-pad nibble (0x10 up, 0x20 right, 0x40 down, 0x80 left) or a face nibble (1 triangle,
	 * 2 circle, 4 cross, 8 square). */
	if (settings && !bust_settings_show_prompt(settings)) {
		return;
	}
	if (prompt_art) {
		return;   /* hud_art draws the rows and the markers from the sheet */
	}
	int const ox = (scr_w - 512) / 2;
	s16 const *const pr = bust_layv("hud.prompt");   /* rows' y, slots' x and pitch, markers' x dy w h, players' pitch, glyph dx dy */
	int const players = 2;   /* hud_frame draws both players */
	for (int p = 0; p < players; p++) {
		bust_player_state const *const ps = &battle->ctx.ps[p];
		if (!bust_battle_hud_part(battle, 0, p)) {
			continue;
		}
		if (!battle->practice && !battle->tut_prompts_show && (battle->ctx.beat_countdown <= 1 || (ps->flags & (BUST_PF_WINDUP | BUST_PF_SPECIAL_DONE)))) {
			continue;   /* practice: hud_status, always */
		}
		for (int row = 0; row < battle->hud_count[p] && row < 2; row++) {
			bust_steps const *const st = &battle->hud[p][row].steps;
			int const y = pr[row];
			int const x0 = ox + p * pr[8] + pr[2] + (6 - st->len) * pr[3];
			/* The six beat markers: they light for 5 ticks after a beat's onset (marker 5 on the
			 * bar's fourth beat, markers 0..4 otherwise). */
			int const phase = battle->ctx.beat_counter % 4, prev = phase == 0 ? 3 : phase - 1;
			bool const lit = bust_beat_sub_tick(&battle->clock) < 5;
			for (int k = 0; k < 6; k++) {
				bool const hi = lit && (prev == 3 ? k == 5 : k < 5);
				int const mx = ox + p * pr[8] + pr[4] + k * pr[3], my = y + pr[5];
				u32 const col = hi ? yellow : 0x00404040u;
				bust_gfx_draw_rect(r, mx, my, pr[6], 1, col);
				bust_gfx_draw_rect(r, mx, my + pr[7] - 1, pr[6], 1, col);
				bust_gfx_draw_rect(r, mx, my, 1, pr[7], col);
				bust_gfx_draw_rect(r, mx + pr[6] - 1, my, 1, pr[7], col);
			}
			int const done = settings && bust_settings_entered_steps(settings) ? bust_battle_steps_entered(battle, p, row) : 0;
			for (int i = 0; i < st->len; i++) {
				u8 const b = st->step[i];
				int const x = x0 + i * pr[3] + pr[9];
				u32 const ink = i < done ? entered : white;   /* ENTERED STEPS: a step already entered dimmed */
				if (b & 0xf0) {
					int const dir = (b & 0x10) ? 0 : (b & 0x20) ? 3 : (b & 0x40) ? 1 : 2;
					put_arrow(r, x, y + pr[10], dir, ink);
				} else if (i < done ? bust_hud_face_dimmed(r, p, x - pr[9], y + pr[10] - 3, pr[3], 13, b & 0x0f, false) : bust_hud_face(r, p, x - pr[9], y + pr[10] - 3, pr[3], 13, b & 0x0f, true)) {
					/* the face is drawn */
				} else if (b & 4) {
					bust_hud_text(r, x, y + pr[10], "X", ink);
				} else {
					classic_icon(r, x, y + pr[10], (b & 8) ? 0 : (b & 2) ? 1 : 2, ink);
				}
			}
		}
	}
}
