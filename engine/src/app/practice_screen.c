/* practice_screen.c — practice's level select and result screen. */
#include "practice_screen.h"

#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../game/region.h"
#include "../script/layout.h"
#include "battle.h"
#include "hit.h"
#include "template.h"

static void read_string(bust_exe const *const e, u32 const table, char *const out, size_t const n)
{
	if (!bust_exe_has(e, table, 4)) {
		return;
	}
	bust_exe_string(e, bust_exe_ptr(e, table), out, n);
}

/* The label table's text for `id` over the built-in word, when the table has it. */
static void label_into(char *const out, size_t const n, char const *const id)
{
	char const *const t = bust_label(id);
	if (t != id) {
		snprintf(out, n, "%s", t);
	}
}

/* Without the EXE's strings: the label table's (translated like the port's own text). */
static void table_words(bust_practice_screen *const s)
{
	struct { char *out; size_t n; char const *id; } const w[] = {
		{ s->practice, sizeof s->practice, "practice.title" }, { s->select, sizeof s->select, "practice.select" },
		{ s->result, sizeof s->result, "practice.result" }, { s->dance_score, sizeof s->dance_score, "practice.dance_score" },
		{ s->dance_rate, sizeof s->dance_rate, "practice.dance_rate" }, { s->finish, sizeof s->finish, "practice.finish" },
		{ s->total, sizeof s->total, "practice.total" }, { s->retry, sizeof s->retry, "pause.retry" },
		{ s->quit, sizeof s->quit, "pause.quit" }, { s->level, sizeof s->level, "practice.level" },
		{ s->points, sizeof s->points, "practice.points" }, { s->rest, sizeof s->rest, "practice.rest" },
		{ s->level_up, sizeof s->level_up, "practice.level_up" }, { s->max_level, sizeof s->max_level, "practice.max_level" },
		{ s->great, sizeof s->great, "practice.great" }, { s->msg[0], sizeof s->msg[0], "hud.miss" },
		{ s->msg[1], sizeof s->msg[1], "practice.dancin" }, { s->msg[2], sizeof s->msg[2], "practice.input_miss" },
	};
	for (size_t i = 0; i < sizeof w / sizeof w[0]; i++) {
		label_into(w[i].out, w[i].n, w[i].id);
	}
}

void bust_practice_screen_init(bust_practice_screen *const s, bust_exe const *const exe)
{
	/* the defaults: the words' and the play texts' x (scripts/data/layout [practice]; the Japanese EXE's immediates in its
	 * ja.bdat), the words from the label table; the EXE's per-language tables replace both where it has them. The Japanese
	 * EXE has the same words, referenced from its code, not tables (.claude/docs/decomp/japan.md "Practice") */
	*s = (bust_practice_screen){ 0 };
	s16 const *const wx = bust_layv("practice.words_x"), *const px = bust_layv("practice.play_x");
	s->practice_x = wx[0]; s->select_x = wx[1]; s->result_x = wx[2]; s->retry_x = wx[3]; s->quit_x = wx[4]; s->sel_w = wx[5];
	s->lu_x[0] = px[0]; s->lu_x[1] = px[1]; s->maxlv_x = px[2]; s->great_x[0] = px[3]; s->great_x[1] = px[4];
	for (int i = 0; i < 3; i++) {
		s->msg_x[i] = px[5 + i];
	}
	table_words(s);
	if (exe && bust_art_ja()) {
		return;
	}
	if (!exe || !bust_exe_has(exe, 0x80055a8c, 2)) {
		return;
	}
	s->practice_x = bust_exe_u16(exe, 0x80055a50 + 2u * (u32)bust_lang());
	s->select_x = bust_exe_u16(exe, 0x80055a5c + 2u * (u32)bust_lang());
	s->result_x = bust_exe_u16(exe, 0x80055a68 + 2u * (u32)bust_lang());
	s->retry_x = bust_exe_u16(exe, 0x80055a74 + 2u * (u32)bust_lang());
	s->quit_x = bust_exe_u16(exe, 0x80055a80 + 2u * (u32)bust_lang());
	s->sel_w = bust_exe_u16(exe, 0x80055a8c + 2u * (u32)bust_lang());
	read_string(exe, 0x8005567c + 4u * (u32)bust_lang(), s->practice, sizeof(s->practice));
	read_string(exe, 0x80055690 + 4u * (u32)bust_lang(), s->select, sizeof(s->select));
	read_string(exe, 0x800556a8 + 4u * (u32)bust_lang(), s->result, sizeof(s->result));
	read_string(exe, 0x800556bc + 4u * (u32)bust_lang(), s->dance_score, sizeof(s->dance_score));
	read_string(exe, 0x800556d0 + 4u * (u32)bust_lang(), s->dance_rate, sizeof(s->dance_rate));
	read_string(exe, 0x800556e4 + 4u * (u32)bust_lang(), s->finish, sizeof(s->finish));
	read_string(exe, 0x800556f8 + 4u * (u32)bust_lang(), s->total, sizeof(s->total));
	read_string(exe, 0x800555d4 + 4u * (u32)bust_lang(), s->retry, sizeof(s->retry));
	read_string(exe, 0x800555ac + 4u * (u32)bust_lang(), s->quit, sizeof(s->quit));
	s->lu_x[0] = bust_exe_u16(exe, 0x80055a0c + 2u * (u32)bust_lang());
	s->lu_x[1] = bust_exe_u16(exe, 0x80055a0c + 0x10 + 2u * (u32)bust_lang());
	s->maxlv_x = bust_exe_u16(exe, 0x80055a2c + 2u * (u32)bust_lang());
	s->great_x[0] = bust_exe_u16(exe, 0x80055a3c + 2u * (u32)bust_lang());
	s->great_x[1] = bust_exe_u16(exe, 0x80055a3c + 10 + 2u * (u32)bust_lang());
	/* in the message's order: MISS (the reset), DANCIN! (scored), INPUT MISS (the reset of an armed move) */
	s->msg_x[0] = bust_exe_u16(exe, 0x800559e8 + 2u * (u32)bust_lang());
	s->msg_x[1] = bust_exe_u16(exe, 0x80055a00 + 2u * (u32)bust_lang());
	s->msg_x[2] = bust_exe_u16(exe, 0x800559f4 + 2u * (u32)bust_lang());
	read_string(exe, 0x800555e8 + 4u * (u32)bust_lang(), s->level, sizeof(s->level));
	read_string(exe, 0x800555fc + 4u * (u32)bust_lang(), s->points, sizeof(s->points));
	read_string(exe, 0x80055610 + 4u * (u32)bust_lang(), s->rest, sizeof(s->rest));
	read_string(exe, 0x80055628 + 4u * (u32)bust_lang(), s->level_up, sizeof(s->level_up));
	read_string(exe, 0x80055648 + 4u * (u32)bust_lang(), s->max_level, sizeof(s->max_level));
	read_string(exe, 0x80055668 + 4u * (u32)bust_lang(), s->great, sizeof(s->great));
	for (int i = 0; i < 3; i++) {
		read_string(exe, 0x80054fe8 + 12u * (u32)bust_lang() + 4u * (u32)i, s->msg[i], sizeof(s->msg[i]));
	}
}

/* tile_rect (0x800377f8): an untextured TILE; an alpha byte other than 0xff makes it semi-transparent with that byte as the
 * blend rate (0 the average, 2 the subtraction). In front of the scene, in the order submitted. */
static void fill_rect(bust_renderer *const r, int const x, int const y, int const w, int const h, u32 const rgb, bust_blend const blend) { bust_gfx_tile(r, x, y, w, h, rgb, 0, blend); }

static void origin(bust_renderer *const r, int *const ox, int *const oy)
{
	*ox = bust_gfx_origin_x(r);
	*oy = bust_gfx_origin_y(r);
}

static void number(bust_ascifont const *const font, bust_renderer *const r, int const ox, int const oy, int const x, int const y, int const v)
{
	char buf[16];
	snprintf(buf, sizeof(buf), "%d", v);   /* text_put_number: the digits from x, a '-' in front */
	bust_ascifont_draw(font, r, ox, oy, x, y, buf, 2, 0);
}

void bust_practice_screen_draw_level(bust_practice_screen const *const s, bust_renderer *const r, bust_ascifont const *const font,
	bust_hud_art const *const hud, int level)
{
	int ox, oy;
	origin(r, &ox, &oy);
	s16 const *const lr = bust_layv("practice.level_rows"), *const la = bust_layv("practice.level_arrows"), *const lh = bust_layv("practice.level_hits");
	bust_ascifont_draw(font, r, ox, oy, s->practice_x, lr[0], s->practice, 2, 0);
	bust_ascifont_draw(font, r, ox, oy, s->select_x, lr[1], s->select, 2, 0);
	number(font, r, ox, oy, lr[2], lr[3], level + 1);
	/* level_arrow: the direction icons of the HUD's page (palette row 1) */
	if (level + 1 < 7) {
		bust_hud_art_icon(hud, r, ox + la[0], oy + la[2], la[3], la[5], 1);
	}
	if (level + 1 > 1) {
		bust_hud_art_icon(hud, r, ox + la[1], oy + la[2], la[4], la[5], 1);
	}
	/* the port's mouse: the arrows step the level, the number starts */
	bust_hit_add(BUST_HIT_PAD, BUST_PAD_RIGHT, ox + lh[0], oy + lh[6], ox + lh[1], oy + lh[7]);
	bust_hit_add(BUST_HIT_PAD, BUST_PAD_LEFT, ox + lh[2], oy + lh[6], ox + lh[3], oy + lh[7]);
	bust_hit_add(BUST_HIT_PAD, BUST_PAD_CROSS, ox + lh[4], oy + lh[6], ox + lh[5], oy + lh[7]);
}

void bust_practice_screen_draw_result(bust_practice_screen const *const s, bust_renderer *const r, bust_ascifont const *const font,
	int const score, int const rate, int const finish, int const total, int const choice)
{
	int ox, oy;
	origin(r, &ox, &oy);
	s16 const *const rr = bust_layv("practice.result_rows"), *const rc = bust_layv("practice.result_choice");
	bust_ascifont_draw(font, r, ox, oy, s->result_x, rr[0], s->result, 2, 0);
	char const *const rows[4] = { s->dance_score, s->dance_rate, s->finish, s->total };
	int const vals[4] = { score, rate, finish, total };
	for (int i = 0; i < 4; i++) {
		bust_ascifont_draw(font, r, ox, oy, rr[5], rr[1 + i], rows[i], 2, 0);
		number(font, r, ox, oy, rr[6], rr[1 + i], vals[i]);
	}
	/* the choice's tile: blue, at RETRY's x (PAL one left of it, the Japanese edition on it) or centred in the right half */
	int const tx = choice == 0 ? s->retry_x + bust_lay_i("practice.result_choice", 8) : ((rc[3] - s->sel_w) >> 1) + rc[2];
	fill_rect(r, ox + tx, oy + rc[0], s->sel_w + 0x10, rc[1], 0x0000ffu, BUST_BLEND_AVG);
	bust_ascifont_draw(font, r, ox, oy, s->retry_x + rc[5], rc[4], s->retry, 2, 0);
	bust_ascifont_draw(font, r, ox, oy, s->quit_x + rc[2], rc[4], s->quit, 2, 0);
	bust_hit_add(BUST_HIT_CHOICE, BUST_PAD_LEFT, ox + s->retry_x - 1, oy + rc[6], ox + s->retry_x + s->sel_w + 0x10, oy + rc[7]);
	bust_hit_add(BUST_HIT_CHOICE, BUST_PAD_RIGHT, ox + rc[2], oy + rc[6], ox + 0x200, oy + rc[7]);
}

void bust_practice_screen_draw_bar(bust_renderer *const r, bust_battle_state const *const b, int const dy)
{
	int ox, oy;
	origin(r, &ox, &oy);
	oy += dy;
	int const p = b->human;
	/* The beat bar. The OT is built front to back (each tile goes in at the list's head), so the engine submits the
	 * EXE's calls in reverse: the backing, the confirm window, the press, the playhead, the frame. */
	s16 const *const br = bust_layv("practice.bar"), *const bm = bust_layv("practice.bar_marks");   /* x, pitch, y, w h; window x h, frame w, bottom */
	int const by = br[2], bw = br[3], bh = br[4];
	int const x0 = p * br[1] + br[0], c = b->practice_cursor;
	s32 const t0 = (s32)bust_beat_time(&b->clock, (u32)(c - 4));
	s32 const span = (s32)bust_beat_time(&b->clock, (u32)c) - t0;
	s32 const last = (s32)bust_beat_time(&b->clock, (u32)(c - 1));
	fill_rect(r, ox + x0, oy + by, bw, bh, 0x808080u, BUST_BLEND_SUBTRACTIVE);
	if (span > 0) {
		s32 ws = (((last + 5) - b->ctx.pad_scan_frames - b->ctx.pad_scan_skip - t0) * 0x1000) / span * bw;   /* PRESS TIMING moves it */
		if (ws < 0) {
			ws += 0xfff;
		}
		s32 we = ((last - b->ctx.pad_scan_skip - (t0 - 5)) * 0x1000) / span * bw;
		if (we < 0) {
			we += 0xfff;
		}
		int const start = (s16)(ws >> 12) + 4;
		int const width = ((s16)(we >> 12) - start) + 5;
		if (width > 0) {
			fill_rect(r, ox + x0 + start, oy + by, width, bh, 0x00a825u, BUST_BLEND_OPAQUE);
		}
	}
	fill_rect(r, ox + x0 + b->practice_mark, oy + by, 2, bh, 0xffffffu, BUST_BLEND_OPAQUE);
	{   /* the playhead held inside the bar: the clock runs on past the window while the beat handler is held */
		s32 ph = bust_practice_playhead_at(b, b->render_sub);
		if (ph < 0) {
			ph = 0;
		}
		if (ph > bw - 2) {
			ph = bw - 2;
		}
		fill_rect(r, ox + x0 + ph, oy + by, 2, bh, 0x808080u, BUST_BLEND_OPAQUE);
	}
	fill_rect(r, ox + p * br[1] + bm[0], oy + by, 2, bm[1], 0xffff00u, BUST_BLEND_OPAQUE);
	fill_rect(r, ox + x0, oy + bm[3], bm[2], 2, 0xffff00u, BUST_BLEND_OPAQUE);
	fill_rect(r, ox + x0, oy + by, 2, bm[1], 0xffff00u, BUST_BLEND_OPAQUE);
	fill_rect(r, ox + x0, oy + by, bm[2], 2, 0xffff00u, BUST_BLEND_OPAQUE);
}

void bust_practice_screen_draw_play(bust_practice_screen const *const s, bust_renderer *const r, bust_ascifont const *const font,
	bust_battle_state const *const b)
{
	if (!b->practice || b->phase != BUST_PHASE_PLAY) {
		return;
	}
	bust_practice_screen_draw_bar(r, b, 0);
	int ox, oy;
	origin(r, &ox, &oy);
	int const p = b->human;
	bust_player_state const *const ps = &b->ctx.ps[p];
	s16 const *const br = bust_layv("practice.bar");

	/* LEVEL, POINTS, REST BEATS on the other side ((p + 1) % 2 * 0xfa): labels at + 0x14, values at + 0x3c */
	s16 const *const sv = bust_layv("practice.stats");   /* the side's pitch, the labels' dx, the values' dx; rows' y */
	int lx = ((p + 1) % 2) * sv[0], tx = lx + sv[2];
	lx += sv[1];
	int level = ps->level + 1;
	if (level > 7) {
		level = 7;
	}
	bust_ascifont_draw(font, r, ox, oy, lx, sv[3], s->level, 2, 0);
	number(font, r, ox, oy, tx, sv[4], level);
	bust_ascifont_draw(font, r, ox, oy, lx, sv[5], s->points, 2, 0);
	number(font, r, ox, oy, tx, sv[6], b->ctx.score[p]);
	bust_ascifont_draw(font, r, ox, oy, lx, sv[7], s->rest, 2, 0);
	number(font, r, ox, oy, tx, sv[8], (s32)b->clock.beats - b->ctx.beat_counter);

	/* hud_status's message: font 1, y 0xc2, x from the language's table + p * 0x100 */
	if (b->practice_msg_show >= 0 && b->practice_msg_show < 3) {
		bust_ascifont_draw(font, r, ox, oy, s->msg_x[b->practice_msg_show] + p * br[1], bust_lay_i("practice.msg_y", 0), s->msg[b->practice_msg_show], 1, 0);
	}

	/* level_up_banner: LEVEL UP! blinking (timer % 10 < 5) below level 7; MAX LEVEL! and GREAT!!! from it */
	if (b->levelup_shown) {
		if (ps->level < 7) {
			if (b->levelup_timer % 10 < 5) {
				bust_ascifont_draw(font, r, ox, oy, s->lu_x[p], bust_lay_i("practice.banners", 0), s->level_up, 2, 4);
			}
		} else {
			bust_ascifont_draw(font, r, ox, oy, s->maxlv_x + p * br[1], bust_lay_i("practice.banners", 1), s->max_level, 2, 4);
			bust_ascifont_draw(font, r, ox, oy, s->great_x[p], bust_lay_i("practice.banners", 2), s->great, 2, 4);
		}
	}
}
