#ifndef BUST_NTSC_U
/*
 * f_8003586c_stage_render.c - the per-frame stage draw and the language menu
 * (0x80037af8-0x800383a0).
 *
 *   0x80037af8 stage_draw           per-frame draw of the active stage render ctx (*0x80097a2c)
 *   0x80037e1c language_menu_update language-select screen, one mode update
 *   0x800383a0 language_menu_init   its mode init
 *
 * Check: cc -std=c11 -fsyntax-only -Wall -Idecomp decomp/f_8003586c_stage_render.c
 */
#else
/*
 * f_8003586c_stage_render.c - the per-frame stage draw and the language menu
 * (NTSC: two languages, ENGLISH and ESPAN{OL; PAL five)
 * (0x80037af8-0x800383a0).
 *
 *   0x80037af8 stage_draw           per-frame draw of the active stage render ctx (*0x80097a2c)
 *   0x80037e1c language_menu_update language-select screen, one mode update
 *   0x800383a0 language_menu_init   its mode init
 *
 * Check: cc -std=c11 -fsyntax-only -Wall -Idecomp decomp/f_8003586c_stage_render.c
 */
#endif
#include "types.h"

/* ---- globals --------------------------------------------------------------- */

/* Active stage render context (StageCtx in types.h). */
#define STAGE_CTX		MEM32(0x80097a2c)
#define STAGE_CTX_PTR		((StageCtx *)(uintptr_t)STAGE_CTX)
/* Score tier 0/1/2 of the leading player (.claude/docs/decomp/Functions.md); copied to `prev` after the stage frame hook ran. */
#define SCORE_TIER		MEM8(0x8006876c)
#define SCORE_TIER_PREV		MEM8(0x80097a28)
/* Pointer to the light matrix of the root being drawn (read by the node transform code); written here. */
#define LIGHT_MATRIX_PTR	MEM32(0x800693c0)
/* The libgte VIEW matrix (camera). */
#define VIEW_MATRIX		((MATRIX *)(uintptr_t)0x80061410u)
/* Ordering-table head pointer for the frame being built. */
#define OT_HEAD			MEM32(0x8007753c)

/* Per-stage tables (12 entries each, index = StageCtx.type); roles inferred. */
#define STAGE_FRAME_FN_TBL	0x80056dd0u	/* u32[12]: per-frame stage overlay function, jalr'd with no args */
#define STAGE_CULL_K_TBL	0x80056da0u	/* u32[12]: screen-cull constant, all = 0xc0000 */
#define STAGE_ROOT_PAIRS	0x80056e00u	/* u8[10][2]: (root a, root b) visibility pairs for stage 9 */

#define STAGE_TYPE_GAS		9	/* stage 9 (GAS) has dependent root visibility */
#define STAGE_TYPE_OT_SHIFT	0xb	/* stage 11 (ROBO) draws with the OT head shifted */
#define STAGE_TYPE_ONE_PASS	1	/* mode 1 uses the combined producer 0x8002dfa0 */
#define OT_SHIFT_BYTES		0x90	/* byte offset added to the OT head for stage 11 */
#define MAX_ROOTS		48	/* size of the on-stack visibility array (0x30 bytes) */
#define STAGE_PAIR_COUNT	10

#ifndef BUST_NTSC_U
/* Cull window: root is drawn when its projected point lies in (-k/otz, k/otz + 512) x (-k/otz, k/otz + 256). */
#else
/* Cull window: root is drawn when its projected point lies in (-k/otz, k/otz + 512) x (-k/otz, k/otz + 240). */
#endif
#define CULL_W			0x200
#ifndef BUST_NTSC_U
#define CULL_H			0x100
#else
#define CULL_H			0xf0	/* NTSC: PAL 0x100 */
#endif

/* Language menu state (all in BSS 0x80097a38..0x80097a46); names inferred. */
#define LM_STATE		MEM8(0x80097a38)	/* 0 = choosing, >= 1 = fading out then applying */
#ifndef BUST_NTSC_U
#define LM_CURSOR		MEM8(0x80097a39)	/* selected row 0..4 (s8) */
#else
#define LM_CURSOR		MEM8(0x80097a39)	/* selected row 0..1 (s8; PAL 0..4) */
#endif
#define LM_CONFIRMED		MEM8(0x80097a3a)	/* set when the choice is accepted */
#define LM_UP_HOLD(p)		MEM8(0x80097a3cu + (p))	/* per-pad saturating d-pad-up hold counter */
#define LM_DOWN_HOLD(p)		MEM8(0x80097a3eu + (p))	/* per-pad d-pad-down hold counter */
#ifndef BUST_NTSC_U
#define LM_IDLE_TICKS		MEM32(0x80097a40)	/* ticks since any button; >= 0x5dc auto-confirms */
#else
#define LM_IDLE_TICKS		MEM32(0x80097a40)	/* ticks since any button; >= 0x708 auto-confirms */
#endif
#define LM_FADE_IN		MEM16(0x80097a44)	/* 0..0x1000 */
#define LM_FADE_OUT		MEM16(0x80097a46)	/* 0..0x1000+ once confirmed */
#ifndef BUST_NTSC_U
#define LM_NAME_TBL		0x80056e14u		/* u8[5]: menu row -> language code (0..4) */
#else
#define LM_NAME_TBL		0x80056e14u		/* u8[2]: menu row -> language code, {0, 4} = E, S (PAL u8[5] {0..4}) */
#endif
#define LM_JOCYUS_TBL		0x80056e1cu		/* char *[4]: "DFS1\JOCYUS_{F,G,I,S}.DFS" for language 1..4 */
#ifndef BUST_NTSC_U
#define LM_ROW_Y_TBL		0x80067bae		/* u16 text-row y, 0x100 stride per menu row (runtime-built row table) */
#else
#define LM_ROW_Y_TBL		0x80067c2e		/* u16 text-row y, 0x100 stride per menu row (runtime-built row table); NTSC: row 14's (NTSC-U address 0x80067bd6 = 0x800674d0 + 0x706), PAL row 13's */
#endif
#define LM_FADE_TARGET_SCALE	5			/* brightness = fade >> 5 (0..0x80) */

#define LANGUAGE		MEM8(0x80061498)	/* 0..4 = E/F/G/I/S (.claude/docs/mechanics/Options.md) */
#define FRAME_DT		MEM32(0x80077540)	/* ticks since the last frame */
#define FRAME_COUNTER		MEM32(0x800674f0)	/* free-running frame counter local to the menu modes */
#define TEXT_COLOR_WORD		MEM32(0x80067520)	/* 0x00bbggrr brightness word, 0x7f7f7f = neutral */
#define MODE			MEM32(0x800674ec)	/* current mode id (index of the 20+ entry mode table at 0x80051c48) */
#define FONT			MEM16(0x80068458)	/* text font face (text_font_setup) */
#define PALETTE			MEM16(0x8006845a)	/* text palette */
#define TEXT_ROW_Y0		MEM16(0x8006752e)	/* text row 0's pixel y */
#define LOAD_STATE_B		MEM32(0x800693c8)
#define LOAD_STATE_C		MEM8(0x800693cc)
#define DISPLAY_MODE		MEM32(0x80067400)

/* pad_state[p] at 0x800687e8, stride 8: held @+0, newly pressed @+2 (see d_80029fb0_pad.c). */
#define PAD_HELD(p)		MEM16(0x800687e8u + (p) * 8u)
#define PAD_RISE(p)		MEM16(0x800687ea + (p) * 8u)

enum {
	PAD_UP    = 0x1000,
	PAD_DOWN  = 0x4000,
	PAD_START = 0x0800,
	PAD_CROSS = 0x0040,
	LM_HOLD_REPEAT_AFTER = 0x14,	/* hold counter above this auto-repeats every 4th frame */
#ifndef BUST_NTSC_U
	LM_IDLE_LIMIT = 0x5dc,		/* 1500 ticks of no input */
	LM_ROWS = 5,
#else
	LM_IDLE_LIMIT = 0x708,		/* 1800 ticks of no input = 30 s (NTSC; PAL 0x5dc, 1500) */
	LM_ROWS = 2,			/* NTSC: PAL 5 */
#endif
	LM_FADE_ONE = 0x1000,
	SFX_MENU_MOVE = 0x1f,
	SFX_MENU_SELECT = 0x24
};

/* ---- externs --------------------------------------------------------------- */
extern void set_rot_matrix(const MATRIX *m);		/* 0x8004b150 */
extern void set_trans_matrix(const MATRIX *m);		/* 0x8004b1e0 */
extern s32  rot_trans_pers(const SVECTOR *v, void *sxy, s32 *p, s32 *flag);	/* 0x8004b5d0; returns OT depth */
extern void fn_8004b350(u32 r, u32 g, u32 b);		/* SetBackColor: ctc2 (c << 4) into RBK/GBK/BBK */
extern void fn_8004b1b0(const MATRIX *m);		/* SetColorMatrix */
extern void fn_8002dfa0(u32 root, u32 xform, u32 scale);	/* combined producer (.claude/docs/formats/Meshes.md "Producer: `pose_draw_walk`") */
extern void fn_800169a8(u32 root, u32 xform, u32 scale);	/* producer, split form (stage != 1) */
extern void fn_8002dce8(u32 root);			/* draw walk (stage != 1) */
extern void set_geom_screen_rt(void);			/* 0x800348a8 */
extern void text_clear_all(void);			/* 0x8001e9dc */
extern void text_put_string(s32 col, s32 row, const char *str);	/* 0x8001ea68 */
extern void fn_80034fc8(void);				/* per-frame sound/sequence service */
extern void fn_80034a18(void);				/* mode-init helper, role unknown */
extern void fn_80035204(s32 id, s32 a, s32 b, s32 c);	/* sound-effect trigger (id, -1, -1, -1) */
extern void fn_80034e9c(s32 a);				/* sequence/bank close */
extern void fn_80034e08(const u8 *data, s32 idx);	/* sequence/bank open */
extern s32  cd_load_file_sync(const char *name, void *dest);	/* 0x8001e5f0 */
extern s32  is_dfs(const u32 *header);			/* 0x8001e7f4 */
extern u32  archive_subentry(const u8 *base, s32 index, const u8 **data);	/* 0x8001e83c */
extern void fn_8001de18(s32 w, s32 h);			/* set display/draw size */

/* ---- 0x80037af8 stage_draw -------------------------------------------------- */

/*
 * Draw the active stage ctx.  Sequence (disasm 0x80037af8):
 *   1. SetBackColor(ctx->back_rgb), SetColorMatrix(&ctx->color).
 *   2. Call the stage's per-frame hook (STAGE_FRAME_FN_TBL[type]) - it draws the
 *      floor/sky/props and may read SCORE_TIER / SCORE_TIER_PREV.
 *   3. SCORE_TIER_PREV := SCORE_TIER (the previous-frame value the hooks compare).
 *   4. Load VIEW as the GTE rotation/translation.
 *   5. For every root k (chain node+0xec): project root_xform[k].T (the low
 *      halves of the translation words) and mark it visible when its OT depth
 *      is in range, in front of the camera, and the screen point lies in the
 *      cull window cull_k / otz around the 512x256 screen.
 *   6. Stage 9: for each of 10 table pairs (a, b): if a is invisible, hide b.
 *   7. Stage 11: shift the OT head by 0x90 bytes while drawing.
 *   8. Draw each visible root: publish &ctx->light, then either the combined
 *      producer (type 1) or producer + draw walk.
 */
void stage_draw(void)
{
	StageCtx *ctx = STAGE_CTX_PTR;
	u8 visible[MAX_ROOTS];
	u32 cull_k;
	u32 k;
	u32 root;
	u32 xform_off = 0;	/* 0x20 per root */
	u32 scale_off = 0;	/* 0x10 per root */
	void (*frame_hook)(void);

	fn_8004b350(ctx->back_rgb[0], ctx->back_rgb[1], ctx->back_rgb[2]);
	fn_8004b1b0(&ctx->color);

	frame_hook = (void (*)(void))(uintptr_t)MEM32(STAGE_FRAME_FN_TBL + (u32)STAGE_CTX_PTR->type * 4u);
	frame_hook();
	SCORE_TIER_PREV = SCORE_TIER;

	set_rot_matrix(VIEW_MATRIX);
	set_trans_matrix(VIEW_MATRIX);

	ctx = STAGE_CTX_PTR;	/* the hook may not change it, but the original reloads */
	cull_k = MEM32(STAGE_CULL_K_TBL + (u32)ctx->type * 4u);

	for (k = 0; k < ctx->root_count; k++) {
		/* the SVECTOR is the low halves of T[0..2] in the k-th root matrix (+0x14, +0x18, +0x1c) */
		const u8 *m = (const u8 *)(uintptr_t)(STAGE_CTX_PTR->root_xform + k * 0x20u);
		SVECTOR v;
		struct { s16 x, y; } sxy;
		s32 gte_p, gte_flag, otz;

		visible[k] = 0;
		v.vx = *(const s16 *)(m + 0x14);
		v.vy = *(const s16 *)(m + 0x18);
		v.vz = *(const s16 *)(m + 0x1c);
		otz = rot_trans_pers(&v, &sxy, &gte_p, &gte_flag);
		if ((u32)(otz - 0x60) < 0x1000 && gte_flag >= 0) {
			s32 ext = (s32)(cull_k / (u32)otz);

			if (-ext < sxy.x && sxy.x < ext + CULL_W && -ext < sxy.y && sxy.y < ext + CULL_H)
				visible[k] = 1;
		}
		ctx = STAGE_CTX_PTR;
	}

	if (STAGE_CTX_PTR->type == STAGE_TYPE_GAS) {
		const u8 *pairs = (const u8 *)(uintptr_t)STAGE_ROOT_PAIRS;

		for (k = 0; k < STAGE_PAIR_COUNT; k++, pairs += 2)
			if (visible[pairs[0]] == 0)
				visible[pairs[1]] = 0;
	}
	if (STAGE_CTX_PTR->type == STAGE_TYPE_OT_SHIFT)
		OT_HEAD = OT_HEAD + OT_SHIFT_BYTES;

	root = STAGE_CTX_PTR->node_base;
	for (k = 0; root != 0; k++) {
		if (visible[k] != 0) {
			ctx = STAGE_CTX_PTR;
			LIGHT_MATRIX_PTR = (u32)(uintptr_t)&ctx->light;
			if (ctx->type == STAGE_TYPE_ONE_PASS) {
				fn_8002dfa0(root, ctx->root_xform + xform_off, ctx->root_scale + scale_off);
			} else {
				fn_800169a8(root, ctx->root_xform + xform_off, ctx->root_scale + scale_off);
				fn_8002dce8(root);
			}
		}
		scale_off += 0x10;
		xform_off += 0x20;
		root = MEM32(root + 0xec);	/* node.root_link */
	}
	if (STAGE_CTX_PTR->type == STAGE_TYPE_OT_SHIFT)
		OT_HEAD = OT_HEAD - OT_SHIFT_BYTES;
}

/* ---- 0x80037e1c language_menu_update --------------------------------------- */

#ifndef BUST_NTSC_U
/*
 * One frame of the language-select mode.  Layout: "LANGUAGE" at column 20 row 9,
 * the five language names at columns 22 rows 13,15,17,19,21, and a ">" cursor
 * at column 18 whose pixel y is copied from the selected name's row (row
 * struct y at 0x80067bae + 0x100 * choice).  Up/Down move the cursor (wrapping,
 * with auto-repeat once a direction has been held > 0x14 ticks), Start or Cross
 * (0x840) - or 1500 ticks of no input - confirms.  After confirming the screen
 * fades; when the fade is complete the state advances, and two frames later the
 * language byte is set, the language's JOCYUS_x.DFS is read (sub-entry 0 is a
 * sound bank), and the next mode (0x1f) is selected.
 */
#else
/*
 * One frame of the language-select mode.  Layout: "LANGUAGE" at column 20 row 10,
 * the two language names at column 22 rows 14 and 16, and a ">" cursor
 * at column 18 whose pixel y is copied from the selected name's row (row
 * struct y at 0x80067bae + 0x100 * choice).  Up/Down move the cursor (wrapping,
 * with auto-repeat once a direction has been held > 0x14 ticks), Start or Cross
 * (0x840) - or 1800 ticks of no input - confirms.  After confirming the screen
 * fades; when the fade is complete the state advances, and two frames later the
 * language byte is set, the language's JOCYUS_x.DFS is read (sub-entry 0 is a
 * sound bank), and the next mode (0x1f) is selected.
 * NTSC: rows 10 / 14 / 16 (PAL 9 / 13..21), ENGLISH and ESPAN{OL only (FRANC|AIS, DEUTSCH,
 * ITALIANO are not in the EXE), two rows, the 30 s idle limit in 60 Hz ticks.
 */
#endif
void language_menu_update(void)
{
	u8 state;
	u32 pressed;
	u32 p;
	s32 old_cursor;
	u32 brightness, fade_in_term, fade_out_term;

	FONT = 2;
	FRAME_COUNTER = FRAME_COUNTER + 1;
	text_clear_all();
	set_geom_screen_rt();
	fn_80034fc8();

	state = LM_STATE;
	if (state != 0) {
		/* Choice accepted and faded out: count two frames, then apply and leave. */
		LM_STATE = state + 1;
		if (state < 2)
			return;
		TEXT_COLOR_WORD = 0x7f7f7f;
		LANGUAGE = MEM8(LM_NAME_TBL + (u32)(s32)(s8)LM_CURSOR);
		if (LANGUAGE != 0) {
			const u8 *bank;
			char *name = (char *)(uintptr_t)MEM32(LM_JOCYUS_TBL + (u32)(LANGUAGE - 1) * 4u);

			do {
				cd_load_file_sync(name, (void *)(uintptr_t)0x800b0288u);
				name = (char *)(uintptr_t)MEM32(LM_JOCYUS_TBL + (u32)(LANGUAGE - 1) * 4u);
			} while (is_dfs((const u32 *)(uintptr_t)0x800b0288u) == 0);
			archive_subentry((const u8 *)(uintptr_t)0x800b0288u, 0, &bank);
			fn_80034e9c(0);
			fn_80034e08(bank, 0);
		}
		MODE = 0x1f;
		LOAD_STATE_C = 5;
		LOAD_STATE_B = 1;
		return;
	}

	/* choosing */
	pressed = PAD_RISE(0) | PAD_RISE(1);
	if (PAD_HELD(0) != 0 || PAD_HELD(1) != 0)
		LM_IDLE_TICKS = 0;
	LM_IDLE_TICKS = LM_IDLE_TICKS + FRAME_DT;
	if ((pressed & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN))
		pressed &= ~(u32)(PAD_UP | PAD_DOWN);

	for (p = 0; p < 2; p++) {
		/* saturating hold counters: stop adding when the byte would reach bit 7 */
		if (PAD_HELD(p) & PAD_UP) {
			u32 sum = LM_UP_HOLD(p) + (FRAME_DT & 0xff);

			if ((sum & 0x80) == 0)
				LM_UP_HOLD(p) = (u8)sum;
		} else {
			LM_UP_HOLD(p) = 0;
		}
		if (PAD_HELD(p) & PAD_DOWN) {
			u32 sum = LM_DOWN_HOLD(p) + (FRAME_DT & 0xff);

			if ((sum & 0x80) == 0)
				LM_DOWN_HOLD(p) = (u8)sum;
		} else {
			LM_DOWN_HOLD(p) = 0;
		}
	}

	PALETTE = 2;
#ifndef BUST_NTSC_U
	text_put_string(0x14, 9, "LANGUAGE");
#else
	text_put_string(0x14, 0xa, "LANGUAGE");
#endif
	PALETTE = 0;
#ifndef BUST_NTSC_U
	text_put_string(0x16, 0xd, "ENGLISH");
	text_put_string(0x16, 0xf, "FRANC|AIS");	/* '|' is the font's slot for the cedilla/accent glyph */
	text_put_string(0x16, 0x11, "DEUTSCH");
	text_put_string(0x16, 0x13, "ITALIANO");
	text_put_string(0x16, 0x15, "ESPAN{OL");	/* '{' is the font's n-tilde */
#else
	text_put_string(0x16, 0xe, "ENGLISH");
	text_put_string(0x16, 0x10, "ESPAN{OL");	/* '{' is the font's n-tilde */
#endif
	TEXT_ROW_Y0 = MEM16(LM_ROW_Y_TBL + (u32)(s32)(s8)LM_CURSOR * 0x100u);
	PALETTE = 4;
	text_put_string(0x12, 0, ">");

	old_cursor = (s8)LM_CURSOR;
	if (LM_CONFIRMED == 0) {
		int repeat = (FRAME_COUNTER & 3) == 0;

		if ((pressed & PAD_DOWN) ||
		    (((s8)LM_DOWN_HOLD(0) > LM_HOLD_REPEAT_AFTER || (s8)LM_DOWN_HOLD(1) > LM_HOLD_REPEAT_AFTER) && repeat)) {
			LM_CURSOR = LM_CURSOR + 1;
			if ((s8)LM_CURSOR >= LM_ROWS)
				LM_CURSOR = 0;
		}
		if ((pressed & PAD_UP) ||
		    (((s8)LM_UP_HOLD(0) > LM_HOLD_REPEAT_AFTER || (s8)LM_UP_HOLD(1) > LM_HOLD_REPEAT_AFTER) && repeat)) {
			LM_CURSOR = LM_CURSOR - 1;
			if ((s8)LM_CURSOR < 0)
				LM_CURSOR = LM_ROWS - 1;
		}
		if (old_cursor != (s8)LM_CURSOR)
			fn_80035204(SFX_MENU_MOVE, -1, -1, -1);
		if ((pressed & (PAD_START | PAD_CROSS)) != 0 || LM_IDLE_TICKS >= LM_IDLE_LIMIT) {
			fn_80035204(SFX_MENU_SELECT, -1, -1, -1);
			LM_CONFIRMED = 1;
		}
	}

	if (LM_CONFIRMED != 0) {
		LM_FADE_OUT = LM_FADE_OUT + (u16)(FRAME_DT << 8);
	} else if (LM_FADE_IN < LM_FADE_ONE) {
		LM_FADE_IN = (u16)(LM_FADE_IN + (FRAME_DT << 8));
		if (LM_FADE_IN > LM_FADE_ONE)
			LM_FADE_IN = LM_FADE_ONE;
	}

	/* screen brightness = min(fade_in, 0x1000 - fade_out) >> 5, replicated into r,g,b */
	fade_in_term = LM_FADE_IN >> LM_FADE_TARGET_SCALE;
	fade_out_term = (LM_FADE_OUT < LM_FADE_ONE) ? (u32)((LM_FADE_ONE - LM_FADE_OUT) >> LM_FADE_TARGET_SCALE) : 0;
	brightness = fade_out_term;
	if (fade_in_term < brightness)
		brightness = fade_in_term;
	TEXT_COLOR_WORD = brightness << 16 | brightness << 8 | brightness;
	if (LM_FADE_OUT >= LM_FADE_ONE)
		LM_STATE = 1;
}

/* ---- 0x800383a0 language_menu_init ------------------------------------------ */

#ifndef BUST_NTSC_U
/* Mode init: clear text, set the 512x256 display, zero the menu state, next mode 0x1e. */
#else
/* Mode init: clear text, set the 512x240 display (NTSC; PAL 512x256), zero the menu state, next mode 0x1e. */
#endif
void language_menu_init(void)
{
	DISPLAY_MODE = 0;
	text_clear_all();
	fn_80034a18();
#ifndef BUST_NTSC_U
	fn_8001de18(0x200, 0x100);
#else
	fn_8001de18(0x200, 0xf0);	/* NTSC: PAL 0x100 */
#endif
	LM_STATE = 0;
	LM_CURSOR = 0;
	LM_CONFIRMED = 0;
	LM_DOWN_HOLD(0) = 0;
	LM_UP_HOLD(0) = 0;
	LM_DOWN_HOLD(1) = 0;
	LM_UP_HOLD(1) = 0;
	LM_IDLE_TICKS = 0;
	LM_FADE_IN = 0;
	LM_FADE_OUT = 0;
	FRAME_COUNTER = 0;
	MODE = 0x1e;
}
