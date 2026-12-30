/* save_mark.c — see save_mark.h. */
#include "save_mark.h"

#include <stdatomic.h>
#include <string.h>

#include "../platform/sdl.h"
#include "../script/layout.h"
#include "icons.h"
#include "ui_record.h"

static struct {
	atomic_int uses;     /* reads and writes under way */
	atomic_uint last;    /* when the last one began or ended */
	atomic_bool used;    /* one has been */
	bust_assets *of;     /* whose icon the texture is */
	u32 tex;             /* 0: none (the drawn card) */
} g_mark;

void bust_save_mark_begin(void)
{
	atomic_fetch_add(&g_mark.uses, 1);
	atomic_store(&g_mark.last, bust_platform_ticks());
	atomic_store(&g_mark.used, true);
}

void bust_save_mark_end(void)
{
	atomic_store(&g_mark.last, bust_platform_ticks());
	atomic_fetch_sub(&g_mark.uses, 1);
}

bool bust_save_mark_shown(u32 const now)
{
	if (atomic_load(&g_mark.uses) > 0) {
		return true;
	}
	return atomic_load(&g_mark.used) && now - atomic_load(&g_mark.last) < BUST_SAVE_MARK_MS;
}

int bust_save_mark_shade(u32 const now)
{
	u32 const half = BUST_SAVE_MARK_PULSE_MS / 2, t = now % BUST_SAVE_MARK_PULSE_MS, up = t < half ? t : BUST_SAVE_MARK_PULSE_MS - t;
	return BUST_SAVE_MARK_DIM + (int)(up * (0x80 - BUST_SAVE_MARK_DIM) / half);
}

void bust_save_mark_box(bust_renderer *const r, int box[4])
{
	bust_lay_frame const f = bust_lay_frame_of(r);
	box[2] = bust_lay_x("notice.save", 0, &f);
	box[1] = bust_lay_y("notice.save", 1, &f);
	box[0] = box[2] - BUST_SAVE_MARK_W;
	box[3] = box[1] + BUST_SAVE_MARK_H;
}

/* The disc's icon as a texture of the renderer's, made at the first drawing with a disc; 0 without one. */
static u32 mark_texture(bust_renderer *const r, bust_assets *const a)
{
	if (a == g_mark.of) {
		return g_mark.tex;
	}
	if (g_mark.tex) {
		bust_gfx_free_texture(r, g_mark.tex);
	}
	g_mark.of = a;
	g_mark.tex = 0;
	bust_icon_image im = { 0 };
	if (!a || !bust_icon_save_image(a, &im)) {
		return 0;
	}
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = (u32)im.w;
	t.h = (u32)im.h;
	t.direct = true;
	t.rgba = im.rgba;   /* the renderer's from here */
	g_mark.tex = bust_gfx_upload_texture(r, &t);
	return g_mark.tex;
}

void bust_save_mark_ready(bust_renderer *const r, bust_assets *const a)
{
	if (r) {
		(void)mark_texture(r, a);
	}
}

/* A box of the drawn card, its colour at the shade. */
static void card_box(bust_renderer *const r, int const x0, int const y0, int const x1, int const y1, u32 const rgb, int const shade)
{
	bust_poly q;
	bust_poly_quad(&q, (f32)x0, (f32)y0, (f32)x1, (f32)y1);
	bust_poly_flat(&q, (u8)((rgb >> 16 & 0xffu) * (u32)shade / 0x80u), (u8)((rgb >> 8 & 0xffu) * (u32)shade / 0x80u),
		(u8)((rgb & 0xffu) * (u32)shade / 0x80u), 0);
	bust_gfx_submit(r, &q);
}

bool bust_save_mark_draw(bust_renderer *const r, bust_assets *const a, u32 const now)
{
	if (!r || !bust_save_mark_shown(now)) {
		return false;
	}
	int b[4];
	bust_save_mark_box(r, b);
	if (bust_ui_recording() && !bust_ui_add(BUST_UI_ICON, "notice.save", -1, b[0], b[1], b[2], b[3], 0, 0, NULL)) {
		return false;
	}
	int const shade = bust_save_mark_shade(now);
	u32 const tex = mark_texture(r, a);
	if (tex) {
		bust_poly q;
		bust_poly_quad(&q, (f32)b[0], (f32)b[1], (f32)b[2], (f32)b[3]);
		bust_poly_window(&q, tex, 0, 0, 0, 16.0f, 16.0f);
		bust_poly_flat(&q, (u8)shade, (u8)shade, (u8)shade, 0);
		bust_gfx_submit(r, &q);
		return true;
	}
	/* a card: its body, its label and its row of contacts */
	card_box(r, b[0] + 3, b[1], b[2] - 3, b[3], 0x687080u, shade);
	card_box(r, b[0] + 6, b[1] + 2, b[2] - 6, b[1] + 7, 0x7f7f7fu, shade);
	card_box(r, b[0] + 6, b[1] + 9, b[2] - 6, b[1] + 12, 0x202830u, shade);
	return true;
}
