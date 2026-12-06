/*
 * c_80022958_hud.c - the battle HUD (0x800230e0-0x80027adc): per-player
 * panels, the move prompt rows, the beat markers and the language-dependent
 * banner sprites.  Everything here is drawn as 2D sprites straight into the
 * ordering table (hud_sprite in c_80022958.h); nothing reads input.
 *
 * Screen is 512 wide: player 0 panels sit at x ~ 0x19+, player 1 at +0x19e
 * (0x19e = distance between the two HUD halves).
 *
 * Per-language tables (index language, 5 entries each: E, F, G, I, S) hold
 * the sprite rectangle (u, v, width, height) of each banner inside the HUD
 * texture; only their addresses/shapes are listed, not their contents.
 */
#include "c_80022958.h"

/* ---- callees in other ranges -------------------------------------------- */
extern s32  rand_(void);								/* 0x80050250 */
extern s32  move_row_index(s32 move);							/* c_80022958_moves.c */
extern s32  move_level_info(s32 move);							/* c_80022958_moves.c */
void combo_popup(s32 x, s32 y, s32 combo);
extern void fn_80035678(s32 r, s32 g, s32 b, s32 x, s32 y, s32 u, s32 v, s32 clut,
			s32 w, s32 h, s32 tpage, s32 scale, s32 rot, u32 *ot);	/* scaled sprite emitter (inferred from the call sites) */

/* ---- globals ----------------------------------------------------------- */
#define hud_debug_flags     MEM8(0x80068778)	/* bit 0 = debug overlay of last_move/score; cleared by hud_text_reset and by the init, never set in the EXE (dead in retail, inferred) */
#define hud_prompts_on      MEM8(0x80068768)	/* nonzero: show the move prompt rows (set to 1 by mode0_boot) */
#define chart_cursor        MEM8(0x80068763)
#define miss_text_ptr(p)    MEM32(0x80068490u + (u32)(p) * 4u)	/* u32[2] string shown for 30 frames after a reset (0 = none) */
#define miss_text_timer(p)  MEM16(0x800684a4u + (u32)(p) * 2u)	/* u16[2] frames left */
#define chain_prompt_dummy  0x80055a98u		/* prompt string used when the last move is unknown (idx < 0) */

#define MOVESET_TABLE       0x80056d64u	/* u32[14]: per-dancer MoveSet* (0x60 bytes each) */
#define MOVE_PROMPT_TABLE   0x80056760u	/* global move table +8: u32 prompt ptr per 8-byte record (.claude/docs/mechanics/Prompts.md) */

/* MoveEntry / MoveSet: see types.h (range 0x80022958 section). */
#define MOVESET(p)          ((const MoveSet *)(uintptr_t)MEM32(MOVESET_TABLE + (u32)moveset_index[p] * 4u))

#define PLAYER(p)           ((volatile PlayerState *)(uintptr_t)PLAYER_STATE(p))

/* ---- table addresses (shape only) ------------------------------------------ */
#define TAB8(base, i)       MEM8((base) + (u32)(i))
#define STOCK_FRAMES        0x80054d94u	/* s8[4]: icon frame per beat of the bar */
#define DANCER_NAMES        0x80054d98u	/* u32[14]: pointer to the dancer's name string, indexed by move-set */
#define NAME_X_P1           0x80054dd0u	/* s8[14]: x offset of player 1's name per dancer */
#define MISS_TEXT_X         0x80054d88u	/* u16[5]: x of the reset message per language */
#define MISS_TEXT_PTRS      0x80054fe8u	/* u32[5][3]: reset message strings, 3 per language */
#define COMBO_GLYPHS        0x80054e04u	/* {u,v,w,h}[7]: combo number / suffix / big-combo sprites */

/* ------------------------------------------------------------------------ */
/* 0x800230e0 / 0x80023110 / 0x8002313c                                      */
/* ------------------------------------------------------------------------ */

/* 0x80023110 - clear the text layer, then clear the debug-overlay bit. */
void hud_text_reset(void)
{
	text_clear_all();
	hud_debug_flags = hud_debug_flags & 0xfe;
}

/* 0x80023744 - one row of pad prompt icons.  prompt = [count][symbol...][0xff]; see below. */
void hud_prompt_row(const u8 *prompt, s16 x, u16 y, s32 p);
/* 0x80023c28 - the six beat markers under a prompt row. */
void hud_beat_markers(s16 x, u16 y);
/* 0x80023e88 - the attack-stock icons. */
void hud_stock_icons(s32 x, u16 y, s32 count, s32 highlight);
/* 0x800240c0 - the name plate of player p. */
void hud_portrait(s32 p);

/*
 * 0x8002313c - draw the HUD of player p: gauge clamp, name plate, stock icons,
 * the prompt rows for the current turn, the combo burst, the "miss" text and
 * (dead) debug overlay.
 */
void hud_player(s32 p)
{
	volatile PlayerState *ps = PLAYER(p);
	volatile s32 *gauge = &score_word2[p];
	s32 level = BG_TURN(beat_gate);
	s32 row = p * 10;

	/* gauge is 8.8 fixed point, 0..100.0 */
	if (*gauge > 0x6400)
		*gauge = 0x6400;
	if (*gauge < 0)
		*gauge = 0;
	hud_portrait(p);
#ifndef BUST_NTSC_U
	hud_stock_icons(p * 0x19e + 0x19, 10, ps->energy, level != 0);
#else
	hud_stock_icons(p * 0x19e + 0x19, 22, ps->energy, level != 0);	/* NTSC: PAL 10 */
#endif

	if (hud_prompts_on != 0) {
		if (level == 0) {
			/* free section: show the prompt(s) for the move the player is on */
			s32 idx = move_row_index(ps->last_move);
			s32 x, y;

			if (idx < 0) {
#ifndef BUST_NTSC_U
				hud_prompt_row((const u8 *)(uintptr_t)chain_prompt_dummy, p << 8 | 0x32, 0x6e, p);
#else
				hud_prompt_row((const u8 *)(uintptr_t)chain_prompt_dummy, p << 8 | 0x32, 0x66, p);	/* NTSC: PAL 0x6e */
#endif
				x = p << 8 | 0x2f;
#ifndef BUST_NTSC_U
				y = 0x6c;
#else
				y = 0x64;	/* NTSC: PAL 0x6c */
#endif
				hud_beat_markers(x, y);
			} else {
				s32 px = p * 0x100 + 0x32;
				s32 info;

				if (ps->last_move > 0x15)
					idx = idx - 1;
#ifndef BUST_NTSC_U
				hud_prompt_row((const u8 *)(uintptr_t)MEM32(MOVE_PROMPT_TABLE + (u32)idx * 8u), px, 0x6e, p);
#else
				hud_prompt_row((const u8 *)(uintptr_t)MEM32(MOVE_PROMPT_TABLE + (u32)idx * 8u), px, 0x66, p);	/* NTSC: PAL 0x6e */
#endif
				x = p * 0x100 + 0x2f;
#ifndef BUST_NTSC_U
				hud_beat_markers(x, 0x6c);
#else
				hud_beat_markers(x, 0x64);	/* NTSC: PAL 0x6c */
#endif
				info = move_level_info(idx);
				/* second row only if the player's level reaches the move's requirement (low byte) */
				if (!(ps->level < info % 256 || ps->last_move > 0x15)) {
#ifndef BUST_NTSC_U
					hud_prompt_row((const u8 *)(uintptr_t)MEM32(MOVE_PROMPT_TABLE + (u32)(idx - 1) * 8u), px, 0x83, p);
					hud_beat_markers(x, 0x81);
#else
					hud_prompt_row((const u8 *)(uintptr_t)MEM32(MOVE_PROMPT_TABLE + (u32)(idx - 1) * 8u), px, 0x7b, p);	/* NTSC: PAL 0x83 */
					hud_beat_markers(x, 0x79);	/* NTSC: PAL 0x81 */
#endif
				}
			}
		}
		if (level == p + 1) {
			/* own turn */
			const MoveSet *ms = MOVESET(p);

			if (!(ps->flags & PF_CHAIN_ACTIVE)) {
				/* chain start: show the prompts of the t=7 and t=6 chains (entries 8 and 4) */
				s32 px = p * 0x100 + 0x32;
				s32 x = p * 0x100 + 0x2f;

#ifndef BUST_NTSC_U
				hud_prompt_row((const u8 *)(uintptr_t)ms->entry[8].prompt, px, 0x6e, p);
				hud_beat_markers(x, 0x6c);
				hud_prompt_row((const u8 *)(uintptr_t)ms->entry[4].prompt, px, 0x83, p);
				hud_beat_markers(x, 0x81);
#else
				hud_prompt_row((const u8 *)(uintptr_t)ms->entry[8].prompt, px, 0x66, p);	/* NTSC: PAL 0x6e */
				hud_beat_markers(x, 0x64);	/* NTSC: PAL 0x6c */
				hud_prompt_row((const u8 *)(uintptr_t)ms->entry[4].prompt, px, 0x7b, p);	/* NTSC: PAL 0x83 */
				hud_beat_markers(x, 0x79);	/* NTSC: PAL 0x81 */
#endif
			} else {
				/* chain step: the prompt of the next move of the chain (the entry after (t,k)) */
				s32 k = (s32)(s16)ps->chain_state % 10;

				if (k <= 2) {
					s32 t = (s32)(s16)ps->chain_state / 10;
#ifndef BUST_NTSC_U
					hud_prompt_row((const u8 *)(uintptr_t)ms->entry[(t - 5) * 4 + k + 1].prompt, p << 8 | 0x32, 0x6e, p);
					hud_beat_markers(p << 8 | 0x2f, 0x6c);
#else
					hud_prompt_row((const u8 *)(uintptr_t)ms->entry[(t - 5) * 4 + k + 1].prompt, p << 8 | 0x32, 0x66, p);	/* NTSC: PAL 0x6e */
					hud_beat_markers(p << 8 | 0x2f, 0x64);	/* NTSC: PAL 0x6c */
#endif
				}
			}
		}
	}

#ifndef BUST_NTSC_U
	combo_popup((s16)(p * 0x100 + 0x80), 0xb2, ps->combo);
#else
	combo_popup((s16)(p * 0x100 + 0x80), 0xaa, ps->combo);	/* NTSC: PAL 0xb2 */
#endif
	if (ps->flags & PF_RESET) {
		/* a combo reset: show the (language dependent) message for 30 frames */
		miss_text_ptr(p) = MEM32(MISS_TEXT_PTRS + (u32)language * 12u);
		miss_text_timer(p) = 0x1e;
	}
	text_row_clear(row + 0x13);
	if (miss_text_ptr(p) != 0) {
		text_font = 1;
#ifndef BUST_NTSC_U
		TEXT_ROW_Y(row + 0x13) = 0xc2;
#else
		TEXT_ROW_Y(row + 0x13) = 0xba;	/* NTSC: PAL 0xc2 */
#endif
		TEXT_ROW_X(row + 0x13) = MEM16(MISS_TEXT_X + (u32)language * 2u) + (s16)(p * 0x100);
		text_palette = 0;
		text_put_string(0, row + 0x13, (const char *)(uintptr_t)miss_text_ptr(p));
		miss_text_timer(p) = miss_text_timer(p) - 1;
		if ((s16)miss_text_timer(p) < 0)
			miss_text_ptr(p) = 0;
	}

	if (hud_debug_flags & 1) {
		/* debug overlay: last move code and score at the screen bottom */
		text_font = 0;
		text_palette = 0;
		text_row_clear(row + 0xf);
		TEXT_ROW_X(row + 0xf) = (s16)p * 0x1c0 + 0x1e;
		TEXT_ROW_Y(row + 0xf) = 0xba;
		text_put_number(0, row + 0xf, ps->last_move);
		text_font = 0;
		text_palette = 0;
		text_row_clear(row + 0x10);
		TEXT_ROW_X(row + 0x10) = (s16)p * 0x1a4 + 0x1e;
		TEXT_ROW_Y(row + 0x10) = 0xaa;
		text_put_number(0, row + 0x10, score_word[p]);
	}
}

/* 0x800230e0 - HUD of both players, called by the mode updates each frame. */
void hud_frame(void)
{
	hud_text_reset();
	hud_player(0);
	hud_player(1);
}

/* ------------------------------------------------------------------------ */
/* 0x80023744 hud_prompt_row                                                 */
/* ------------------------------------------------------------------------ */

/*
 * 0x80023744 - draw one row of pad-prompt icons for player p at (x, y).
 * prompt = [n][sym ...][0xff] with n <= 6 symbols, right aligned to 6 slots of
 * 0x1f pixels.  A symbol byte is the pad mask of .claude/docs/mechanics/Prompts.md: 0 = empty
 * slot; low nibble = face button (only bit 2 circle and bit 4 triangle have an
 * icon; bits 1 and 8 draw nothing and do NOT advance the cursor); high nibble =
 * direction (0x10 up, 0x20 down, 0x40 left, 0x80 right).  Icons pulse on the
 * beat phase (clut row 0/1: face buttons on beat 0, arrows on the other beats).  Nothing is drawn while the countdown is <= 1
 * or while the player is in windup (PF_WINDUP) or has PF_SPECIAL_DONE set.
 * The icon identities follow .claude/docs/mechanics/Prompts.md.
 */
void hud_prompt_row(const u8 *prompt, s16 x, u16 y, s32 p)
{
	volatile PlayerState *ps = PLAYER(p);
	const u8 *sym;
	s16 clut_btn = 1, clut_dir = 1;	/* clut rows: face-button icons / arrow icons */
	u8 u = 0;	/* NB: kept across symbols; an unknown direction nibble reuses the previous u */

	if (beat_countdown <= 1 || (ps->flags & PF_WINDUP) || (ps->flags & PF_SPECIAL_DONE))
		return;
	sym = prompt + 1;
	x = x + (6 - prompt[0]) * 0x1f;
	if (beat_subtick < 9) {
		/* pulse: within 9 ticks of the beat onset highlight one of the two groups */
		if (beat_counter % 4 == 0)
			clut_btn = 0;
		else
			clut_dir = 0;
	}
	for (; *sym != 0xff; sym++) {
		u8 b = *sym;

		if (b == 0) {
			x = x + 0x1f;
		} else if (b < 0x10) {
			if (b & 2) {
				u = 0xd8;
				hud_sprite(x, y, 0xd8, 0x40, 0x16, 0xd, clut_btn * 0x40, 0, 0, 0x7f);
				x = x + 0x1f;
			}
			if (*sym & 4) {
				u = 0x80;
				hud_sprite(x, y, 0x80, 0x4d, 0x16, 0xd, clut_btn * 0x40, 0, 0, 0x7f);
				x = x + 0x1f;
			}
		} else {
			u8 dir = b >> 4;

			if (dir == 2)
				u = 0x80;
			else if (dir == 1)
				u = 0xac;
			else if (dir == 4)
				u = 0xc2;
			else if (dir == 8)
				u = 0x96;
			hud_sprite(x, y, u, 0x40, 0x16, 0xd, clut_dir * 0x40, 0, 0, 0x7f);
			x = x + 0x1f;
		}
	}
}

/* ------------------------------------------------------------------------ */
/* 0x80023c28 hud_beat_markers                                               */
/* ------------------------------------------------------------------------ */

/*
 * 0x80023c28 - six 0x1f-wide markers at (x, y) showing where in the bar the
 * beat is.  For the first 5 ticks after a beat onset the marker group lights
 * (clut row change): marker 5 on the 4th beat, markers 0-4 otherwise.
 * Marker artwork: 0 and 5 u/v 0x96/0x4d, 1-3 0x88/0x70, 4 0xa8/0x70 (the roles are
 * inferred).
 */
void hud_beat_markers(s16 x, u16 y)
{
	s32 phase = beat_counter % 4;
	s32 prev = phase == 0 ? 3 : phase - 1;	/* the beat that just passed */
	s32 hi5 = 0;
	s32 hi = 0;
	s32 i;

	if (beat_subtick < 5) {
		if (prev == 3)
			hi5 = -1;
		else
			hi = -1;
	}
	for (i = 0; i < 6; i++) {
		u16 clut;
		u8 u = 0x96, v = 0x4d;

		if (i == 5)
			clut = (s16)(hi5 * 64 + 0x140);
		else
			clut = (s16)(hi * 64 + 0xc0);
		if ((u32)(i - 1) < 3) {
			u = 0x88;
			v = 0x70;
		}
		if (i == 4) {
			u = 0xa8;
			v = 0x70;
		}
		hud_sprite(x, y, u, v, 0x1f, 0x11, clut, 0, 1, 0x7f);
		x = x + 0x1f;
	}
}

/* ------------------------------------------------------------------------ */
/* 0x80023e88 hud_stock_icons                                                */
/* ------------------------------------------------------------------------ */

/*
 * 0x80023e88 - row of `count` attack-stock icons (player_state.energy) at (x, y).
 * A right-hand panel (x > 0xff) with more than 2 icons shifts left so the row
 * grows leftwards.  The icon frame follows the beat of the bar (table of 4);
 * `highlight` (a turn is on) pins the frame to beat 0 and selects clut row 13.
 */
void hud_stock_icons(s32 x, u16 y, s32 count, s32 highlight)
{
	s32 phase = beat_counter % 4;
	s32 i;

	if (x > 0xff && count > 2)
		x = x + (count - 2) * -0x16;
	if (highlight == 1)
		phase = 0;
	for (i = 0; i < count; i++) {
		s8 frame = (s8)TAB8(STOCK_FRAMES, phase);
		u16 h = frame == 1 ? 0x10 : 0xd;

		hud_sprite((s16)x, y, (u8)(frame * 0x18), 0xf0, 0x16, h, (highlight + 0xc) * 0x40, 0, 0, 0x7f);
		x = x + 0x16;
	}
}

/* ------------------------------------------------------------------------ */
/* 0x800240c0 / 0x800240f4 / 0x800242a4 name plates                           */
/* ------------------------------------------------------------------------ */

/* 0x800240f4 - player 0's name plate: dancer name text plus a bar sprite coloured by the level. */
static void hud_plate_p0(void)
{
	text_font = 2;
	MEMS16(0x80067f2cu) = 0x4c;	/* text row 0x14: x */
#ifndef BUST_NTSC_U
	MEMS16(0x80067f2eu) = 0xdf;	/* y */
#else
	MEMS16(0x80067f2eu) = 0xcd;	/* NTSC: PAL 0xdf; y */
#endif
	text_palette = 2;
	text_put_string(0, 0x14, (const char *)(uintptr_t)MEM32(DANCER_NAMES + (u32)moveset_index[0] * 4u));
#ifndef BUST_NTSC_U
	hud_sprite(0xc, 0xd7, 0, 0x90, 0xb0, 0x1b, (u16)(PLAYER(0)->level * 0x40), 0x40, 1, 0x7f);
#else
	hud_sprite(0xc, 0xc5 /* NTSC: PAL 0xd7 */, 0, 0x90, 0xb0, 0x1b, (u16)(PLAYER(0)->level * 0x40), 0x40, 1, 0x7f);
#endif
}

/* 0x800242a4 - player 1's name plate (name x is per-dancer, bar sprite at the right edge). */
static void hud_plate_p1(void)
{
	s32 ms = moveset_index[1];

	text_font = 2;
	text_palette = 4;
#ifndef BUST_NTSC_U
	MEMS16(0x80067faeu) = 0xdf;	/* text row 0x15: y */
#else
	MEMS16(0x80067faeu) = 0xcd;	/* NTSC: PAL 0xdf; text row 0x15: y */
#endif
	MEMS16(0x80067facu) = (s8)TAB8(NAME_X_P1, ms) + 0x122;	/* x */
	text_put_string(0, 0x15, (const char *)(uintptr_t)MEM32(DANCER_NAMES + (u32)ms * 4u));
#ifndef BUST_NTSC_U
	hud_sprite(0x144, 0xd7, 0, 0xb0, 0xb0, 0x1b, (u16)(PLAYER(1)->level * 0x40), 0x40, 1, 0x7f);
#else
	hud_sprite(0x144, 0xc5 /* NTSC: PAL 0xd7 */, 0, 0xb0, 0xb0, 0x1b, (u16)(PLAYER(1)->level * 0x40), 0x40, 1, 0x7f);
#endif
}

/* 0x800240c0 - dispatch on the player. */
void hud_portrait(s32 p)
{
	if (p == 0)
		hud_plate_p0();
	else
		hud_plate_p1();
}

/* ------------------------------------------------------------------------ */
/* 0x800261d0 combo burst, 0x80026660 banner flash                           */
/* ------------------------------------------------------------------------ */

/*
 * 0x800261d0 - the combo counter popup at (x, y) for combos 2..7.  It jitters
 * by a random offset (+-1 pixel for 2..4, +-3 for 5..7).  Combos 2..4 draw a
 * digit glyph plus a fixed suffix sprite (glyph table entry 3); combos 5..7
 * draw one large word sprite through the scaled-sprite emitter, with a random
 * scale 0.75..1.4 and a clut row that counts down 2,1,0.
 */
void combo_popup(s32 x, s32 y, s32 combo)
{
	s32 jx, jy;

	if ((u32)(combo - 2) >= 6)
		return;
	if (combo < 5) {
		jx = (s16)x - 1 + rand_() % 3;
		jy = y - 1 + rand_() % 3;
	} else {
		jx = (s16)x - 3 + rand_() % 7;
		jy = y - 3 + rand_() % 7;
	}
	if (combo < 5) {
		u32 g = COMBO_GLYPHS + (u32)(combo - 2) * 4u;
		u8 gu = TAB8(g, 0), gv = TAB8(g, 1), gw = TAB8(g, 2), gh = TAB8(g, 3);
		s16 y2 = (s16)jy - 0xc;
		s16 x2 = (s16)jx - ((gw + 0x40) >> 1);

		hud_sprite(x2, y2, gu, gv, gw, gh, 0x100, 0, 0, 0x7f);
		/* suffix sprite (glyph entry 3 geometry: u 0xb8 v 0x28 w 0x40 h 0x18) */
		hud_sprite(x2 + gw, y2, 0xb8, 0x28, 0x40, 0x18, 0x100, 0, 0, 0x7f);
	} else {
		u32 g = COMBO_GLYPHS + (u32)(combo - 1) * 4u;
		s32 clut_row = combo - 7 < 0 ? 7 - combo : combo - 7;

		fn_80035678(0x7f, 0x7f, 0x7f, (s16)jx, (s16)jy, TAB8(g, 0), TAB8(g, 1), (clut_row * 0x40) & 0xffff,
			    TAB8(g, 2), TAB8(g, 3), 0, rand_() % 16 * 0x80 + 0xc00, 0, (u32 *)(uintptr_t)ot_head);
	}
}

/* 0x80026660 - flash the centre banner sprite (u 0, v 0x48, 0xc0 x 0x22 at screen centre) with a random scale 0.75..1.4. */
void hud_banner_flash(void)
{
#ifndef BUST_NTSC_U
	fn_80035678(0x7f, 0x7f, 0x7f, 0x100, 0x80, 0, 0x48, 0xc0, 0xc0, 0x22, 0, rand_() % 16 * 0x80 + 0xc00, 0,
#else
	fn_80035678(0x7f, 0x7f, 0x7f, 0x100, 0x78 /* NTSC: PAL 0x80 */, 0, 0x48, 0xc0, 0xc0, 0x22, 0, rand_() % 16 * 0x80 + 0xc00, 0,
#endif
		    (u32 *)(uintptr_t)ot_head);
}

/* ------------------------------------------------------------------------ */
/* Language-dependent banners (all centred: x = (512 - w) / 2, clut 0x180)  */
/* ------------------------------------------------------------------------ */

#define BANNER_X(w) ((s16)((0x200 - (s32)(w)) >> 1))

/* 0x80026c5c - result banner at y 0x80; rect from the tables at 0x80054e30/38/40/48 (u, v, w, h). Called in end state 0x15. */
void hud_banner_result(void)
{
	u8 lang = language;
	u8 w = TAB8(0x80054e40u, lang);

#ifndef BUST_NTSC_U
	hud_sprite(BANNER_X(w), 0x80, TAB8(0x80054e30u, lang), TAB8(0x80054e38u, lang), w, TAB8(0x80054e48u, lang), 0x180, 0, 0, 0x7f);
#else
	hud_sprite(BANNER_X(w), 0x78, TAB8(0x80054e30u, lang), TAB8(0x80054e38u, lang), w, TAB8(0x80054e48u, lang), 0x180, 0, 0, 0x7f);	/* NTSC: PAL 0x80 */
#endif
}

/* 0x80026e08 - banner at y 0x6c: u 0, v 0x92, w from 0x80054e50, h 0x11. */
void hud_banner_a(void)
{
	u8 w = TAB8(0x80054e50u, language);

#ifndef BUST_NTSC_U
	hud_sprite(BANNER_X(w), 0x6c, 0, 0x92, w, 0x11, 0x180, 0, 0, 0x7f);
#else
	hud_sprite(BANNER_X(w), 0x64, 0, 0x92, w, 0x11, 0x180, 0, 0, 0x7f);	/* NTSC: PAL 0x6c */
#endif
}

/* 0x80026f78 - banner at y 0x80: u/v/w from 0x80054e58/60/68, h 0x11. */
void hud_banner_b(void)
{
	u8 lang = language;
	u8 w = TAB8(0x80054e68u, lang);

#ifndef BUST_NTSC_U
	hud_sprite(BANNER_X(w), 0x80, TAB8(0x80054e58u, lang), TAB8(0x80054e60u, lang), w, 0x11, 0x180, 0, 0, 0x7f);
#else
	hud_sprite(BANNER_X(w), 0x78, TAB8(0x80054e58u, lang), TAB8(0x80054e60u, lang), w, 0x11, 0x180, 0, 0, 0x7f);	/* NTSC: PAL 0x80 */
#endif
}

/* 0x8002710c - banner at y 0x80 (0x84 for language 2): u 0, v 0x80054e70[lang], w 0x80054e78, h 0x80054e80. */
void hud_banner_c(void)
{
	u8 lang = language;
	u8 w = TAB8(0x80054e78u, lang);

#ifndef BUST_NTSC_U
	hud_sprite(BANNER_X(w), lang == 2 ? 0x84 : 0x80, 0, TAB8(0x80054e70u, lang), w, TAB8(0x80054e80u, lang), 0x180, 0, 0, 0x7f);
#else
	hud_sprite(BANNER_X(w), lang == 2 ? 0x7c : 0x78, 0, TAB8(0x80054e70u, lang), w, TAB8(0x80054e80u, lang), 0x180, 0, 0, 0x7f);	/* NTSC: PAL 0x84 / 0x80 */
#endif
}

/* 0x800272bc - banner: u/v from 0x80054e88/90, w = 0x80054e98[lang], h 0x11, y 0x86 (lang 1) / 0x84 (lang 2) / 0x80. */
void hud_banner_d(void)
{
	u8 lang = language;
	u8 w = TAB8(0x80054e98u, lang);
#ifndef BUST_NTSC_U
	u16 y = 0x86;
#else
	u16 y = 0x7e;	/* NTSC: PAL 0x86 */
#endif

	if (lang != 1) {
#ifndef BUST_NTSC_U
		y = 0x80;
#else
		y = 0x78;	/* NTSC: PAL 0x80 */
#endif
		if (lang == 2)
#ifndef BUST_NTSC_U
			y = 0x84;
#else
			y = 0x7c;	/* NTSC: PAL 0x84 */
#endif
	}
	hud_sprite(BANNER_X(w), y, TAB8(0x80054e88u, lang), TAB8(0x80054e90u, lang), w, 0x11, 0x180, 0, 0, 0x7f);
}

/*
 * 0x80027474 - two-line countdown: a label sprite (y 0x6c, rect from
 * 0x80054ea0/a8/b0) and the ones digit of n (y 0x8a; u from 0x80054ec0[n%10], v from
 * 0x80054eb8[lang], w from 0x80054ecc[n%10]).  The caller passes the seconds left.
 */
void hud_countdown(s32 n)
{
	u8 lang = language;
	u8 wl = TAB8(0x80054eb0u, lang);
	u8 wd = TAB8(0x80054eccu, n % 10);

#ifndef BUST_NTSC_U
	hud_sprite(BANNER_X(wl), 0x6c, TAB8(0x80054ea0u, lang), TAB8(0x80054ea8u, lang), wl, 0x11, 0x180, 0, 0, 0x7f);
	hud_sprite(BANNER_X(wd), 0x8a, TAB8(0x80054ec0u, n % 10), TAB8(0x80054eb8u, lang), wd, 0x11, 0x180, 0, 0, 0x7f);
#else
	hud_sprite(BANNER_X(wl), 0x64, TAB8(0x80054ea0u, lang), TAB8(0x80054ea8u, lang), wl, 0x11, 0x180, 0, 0, 0x7f);	/* NTSC: PAL 0x6c */
	hud_sprite(BANNER_X(wd), 0x82, TAB8(0x80054ec0u, n % 10), TAB8(0x80054eb8u, lang), wd, 0x11, 0x180, 0, 0, 0x7f);	/* NTSC: PAL 0x8a */
#endif
}

/* ------------------------------------------------------------------------ */
/* 0x80027794 name banner, 0x80027adc round banner                           */
/* ------------------------------------------------------------------------ */

#define NAMEBAN(ms, o)      TAB8(0x80054ed8u, (ms) * 5 + (o))	/* 5-byte entry per dancer: u_off, v_off, material (1-based), clut row, width */
#define DANCER_TEXDESC_TBL(p, ms) MEM32(0x80057eacu + ((u32)(p) * 14u + (u32)(ms)) * 4u)	/* u32[2][14] material tables of the loaded dancers */

/*
 * 0x80027794 - "<dancer name> <word>" banner at y 0x6c: the dancer's name is a
 * sprite cut from the dancer's own texture page (rect = dancer material entry
 * + the per-dancer offsets), followed by a per-language word sprite.  The pair
 * is centred on x = 0x100.  Used by the end-state machine to announce the result.
 * The roles are inferred.
 */
void hud_name_banner(s32 p)
{
	s32 ms = moveset_index[p];
	u8 lang = language;
	const u8 *mats = (const u8 *)(uintptr_t)DANCER_TEXDESC_TBL(p, ms);
	const u8 *mat = mats + (NAMEBAN(ms, 2) - 1) * 0x30;
	u8 width = NAMEBAN(ms, 4);
#ifndef BUST_NTSC_U
	s16 left = -(s16)((TAB8(0x80054f30u, lang) + width) >> 1);
#else
	s16 left = -(s16)((TAB8(0x80054f30u, lang) + width + 8) >> 1);	/* NTSC: PAL (a + b) >> 1 */
#endif
	s16 x = left + 0x100;
	u16 tpage = *(const u16 *)(mat + 0x16);
	s16 clut_base = *(const s16 *)(mat + 0x14);

#ifndef BUST_NTSC_U
	hud_sprite(x, 0x6c, mat[0x0e] + NAMEBAN(ms, 0), mat[0x0f] + NAMEBAN(ms, 1), width, 0x11,
#else
	hud_sprite(x, 0x64 /* NTSC: PAL 0x6c */, mat[0x0e] + NAMEBAN(ms, 0), mat[0x0f] + NAMEBAN(ms, 1), width, 0x11,
#endif
		   (u16)(clut_base + NAMEBAN(ms, 3) * 0x40), tpage, 0, 0x7f);
	if (lang == 4)
		x = x + TAB8(0x80054edcu, ms * 5);
	else
#ifndef BUST_NTSC_U
		x = left + 0x10c + width;
	hud_sprite(x, 0x6c, TAB8(0x80054f20u, lang), TAB8(0x80054f28u, lang), TAB8(0x80054f30u, lang),
#else
		x = left + 0x108 + width;	/* NTSC: PAL 0x10c (8-pixel gap, PAL 12) */
	hud_sprite(x, 0x64 /* NTSC: PAL 0x6c */, TAB8(0x80054f20u, lang), TAB8(0x80054f28u, lang), TAB8(0x80054f30u, lang),
#endif
		   TAB8(0x80054f38u, lang), 0x180, 0, 0, 0x7f);
}

/*
 * 0x80027adc - "<label> N" banner for N = chart_cursor + 1 (1 or 2 digits),
 * centred.  Drawn by the intro machine in mode 14 (inferred: the round/section number).
 * Digit tables: u at 0x80054f68[digit], width at 0x80054f74[digit], v at 0x80054f60[lang].
 * (0x80054f69/0x80054f75 + cursor are the same tables entered at digit cursor+1.)
 */
void hud_round_banner(void)
{
	s32 cursor = chart_cursor;
	s32 n = cursor + 1;
	u8 lang = language;
	u8 label_w = TAB8(0x80054f50u, lang);
#ifndef BUST_NTSC_U
	u16 label_y = lang == 1 ? 0x81 : 0x80;
#else
	u16 label_y = lang == 1 ? 0x79 : 0x78;	/* NTSC: PAL 0x81 / 0x80 */
#endif
	u8 label_h = TAB8(0x80054f58u, lang);
	s32 total;
	s16 x;
	s16 digit_y;

	if (n < 10)
#ifndef BUST_NTSC_U
		total = label_w + 0xc + TAB8(0x80054f75u, cursor);
#else
		total = label_w + 8 + TAB8(0x80054f75u, cursor);
#endif
	else
#ifndef BUST_NTSC_U
		total = label_w + 0xc + TAB8(0x80054f74u, n / 10) + TAB8(0x80054f6bu, cursor);
	x = (s16)((0x200 - total) >> 1);
#else
		total = label_w + 8 + TAB8(0x80054f74u, n / 10) + TAB8(0x80054f6bu, cursor);
	x = (s16)((0x200 - total) >> 1);	/* NTSC: the label-digit gap is 8 in total and x (PAL 0xc) */
#endif
	hud_sprite(x, label_y, TAB8(0x80054f40u, lang), TAB8(0x80054f48u, lang), label_w, label_h, 0x180, 0, 0, 0x7f);

#ifndef BUST_NTSC_U
	x = x + 0xc + label_w;
	digit_y = lang == 1 ? 0x86 : label_h + 0x6f;
#else
	x = x + 8 + label_w;	/* NTSC: PAL 0xc */
	digit_y = label_h + (lang == 1 ? 0x68 : 0x67);	/* NTSC: PAL +0x70 / +0x6f (0x80027d34: the label-height byte plus 0x70 when lang == 1; the PAL file folds that case into 0x86) */
#endif
	if (n < 10) {
		hud_sprite(x, digit_y, TAB8(0x80054f69u, cursor), TAB8(0x80054f60u, lang), TAB8(0x80054f75u, cursor), 0x11, 0x180, 0, 0, 0x7f);
	} else {
		hud_sprite(x, digit_y, TAB8(0x80054f68u, n / 10), TAB8(0x80054f60u, lang), TAB8(0x80054f74u, n / 10), 0x11, 0x180, 0, 0, 0x7f);
		x = x + TAB8(0x80054f74u, n / 10);
		hud_sprite(x, digit_y, TAB8(0x80054f68u, n % 10), TAB8(0x80054f60u, lang), TAB8(0x80054f74u, n % 10), 0x11, 0x180, 0, 0, 0x7f);
	}
}
