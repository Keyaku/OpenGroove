/*
 * e_8002f628_practice_mode.c - mode 0x16 (practice / turn mode) and its HUD
 * (0x80032388-0x800348a8, excluding the frame/gfx helpers).
 *
 * Range 0x8002f628-0x80035678, slice "mode 0x16".  Mode 0x16 is set up by 0x80032388 (it picks
 * the stage from the active player's moveset and sets mode_index = 0x16), updated every
 * frame by 0x80032460 through the 3-stage machine mode_stage (0 setup, 1 run, 2 teardown), and
 * during the run stage mode_substate (0x800674f0) selects:
 *	0, 1  practice start screen ("PRACTICE", "SELECT START LEVEL", level arrows)
 *	2     the dance turn: beat bar, HUD, per-beat input matching (80032fdc)
 *	3, 4  result screen (RESULT / DANCE SCORE / DANCE RATE / FINISH COMBO / TOTAL SCORE)
 *	100   special end (0x80025af4, other range)
 * "Practice" is the label of the on-screen text in phases 0/1 (inferred: mode 0x16 is the solo
 * practice mode; the same machine is entered from the mode table, .claude/docs/mechanics/Options.md).
 * Text strings are localised (language byte 0x80061498: 0..4 = E F G I S); every string and
 * layout table is addressed, never copied.  Verified against the disassembly.
 */
#include "types.h"

/* ---- globals ---------------------------------------------------------------- */
#define language        MEM8(0x80061498)
#define active_player     (*(volatile s8 *)(uintptr_t)0x80068782)
#define mode_substate      MEMS32(0x800674f0)
#define mode_stage        MEMS32(0x800674f4)
#define mode_step         MEMS32(0x800674f8)
#define mode_index        MEMS32(0x800674ec)
#define vsync_mode        MEMS32(0x80067400)
#define beat_gate         MEM32(0x8006875c)
#define stage_id          MEMS16(0x80068752)
#define moveset_index(p)  MEMS32(0x80068770u + 4u * (u32)(p))
#define alt_costume(p)    MEM8(0x80068754u + (u32)(p))
#define cd_volume        MEM8(0x80097a9a)
#define tempo_byte_saved  MEM8(0x8006876e)
#define music_clock       MEMS32(0x80097ac0)
#define music_clock_snap  MEMS32(0x8006878c)
#define music_pump_on     MEMS32(0x8006849c)
#define beat_counter      MEMS16(0x80068498)
#define beat_total        MEMS16(0x800687da)
#define beat_times(i)     MEMS16(0x800684b0u + 2u * (u32)(i))	/* groups of 4 entries per beat window */
#define score_word(p)     MEMS32(0x80068798u + 4u * (u32)(p))
#define clear_bg          MEMS32(0x800615c8)
#define scene_arg_a       MEMS32(0x800693c8)
#define scene_arg_b       MEMS32(0x800693cc)
#define pad_edge(p)       MEM16(0x800687eau + 8u * (u32)(p))	/* pad edge array 0x800687e8, stride 8, halfword +2 */
#define pad_scan_frames   (*(volatile s8 *)(uintptr_t)0x800687a1)
#define pad_match_param   MEMS32(0x800687a4)
#define pad_history_head  MEMS32(0x800691a0)
#define pad_dir_nibble  MEM16(0x800691a4)
#define hud_prompts_on    MEM8(0x80068768)
#define menu_choice        (*(volatile s8 *)(uintptr_t)0x800687a8)	/* result screen: 0 retry, 1 quit */
#define miss_text_ptr(p)  MEM32(0x80068490u + 4u * (u32)(p))
#define miss_text_timer(p) MEM16(0x800684a4u + 2u * (u32)(p))
#define text_font         MEM16(0x80068458)
#define text_palette          MEM16(0x8006845a)
#define ot_head            MEM32(0x8007753c)
#define prim_pool         MEM32(0x80056d9c)

/* practice/turn counters (all s16 except total_score) */
#define hud_msg_x         MEM16(0x80069510)	/* x of the miss/dancin' message, per language */
#define practice_done     MEM16(0x80069512)	/* 1 once the start level was confirmed */
#define beat_cursor       MEM16(0x80069514)	/* index into beat_times of the current beat window end (steps of 4, starts at 4) */
#define levelup_timer     MEMS16(0x80069516)	/* level-up banner frames left; < 0 = none (init 0xffff) */
#define hits_scored       MEMS16(0x80069518)	/* turns whose move was scored */
#define total_score       MEMS32(0x8006951c)	/* sum of score_word over the turns */
#define bar_mark_x        MEMS16(0x80069520)	/* beat-bar x (0..0xaa) where the player last pressed a direction */
#define finish_combos     MEMS16(0x80069522)	/* completed combo chains (finish) */
#define turns_played      MEMS16(0x80069524)	/* confirm beats seen */

/* language-indexed layout tables (u16 per language unless noted) and string pointer tables */
#define LANG_U16(base, l)	MEM16((base) + 2u * (u32)(l))
#define STR(base, i)		((const char *)(uintptr_t)MEM32((base) + 4u * (u32)(i)))
enum {
	TAB_STR_QUIT       = 0x800555acu, TAB_STR_RETRY      = 0x800555d4u,
	TAB_STR_LEVEL      = 0x800555e8u, TAB_STR_POINTS     = 0x800555fcu,
	TAB_STR_REST_BEATS = 0x80055610u, TAB_STR_LEVEL_UP   = 0x80055628u, /* 8 entries: [l] and [l+3] second line for l = 2..4 */
	TAB_STR_MAX_LEVEL  = 0x80055648u, /* 8 entries, same pairing */
	TAB_STR_GREAT      = 0x80055668u, TAB_STR_PRACTICE   = 0x8005567cu,
	TAB_STR_SELECT     = 0x80055690u, TAB_STR_RESULT     = 0x800556a8u,
	TAB_STR_DANCE_SCORE= 0x800556bcu, TAB_STR_DANCE_RATE = 0x800556d0u,
	TAB_STR_FINISH     = 0x800556e4u, TAB_STR_TOTAL      = 0x800556f8u,
	TAB_MISS_TEXT      = 0x80054fe8u, /* u32[5][3]: 0 reset, 1 "dancin'" (scored), 2 input-miss */
	TAB_LU_X           = 0x80055a0cu, TAB_MAXLV_X = 0x80055a2cu, TAB_GREAT_X = 0x80055a3cu,
	TAB_PRACTICE_X     = 0x80055a50u, TAB_SELECT_X = 0x80055a5cu, TAB_RESULT_X = 0x80055a68u,
	TAB_RETRY_X        = 0x80055a74u, TAB_QUIT_X   = 0x80055a80u, TAB_SEL_W    = 0x80055a8cu,
	TAB_MISS_X0        = 0x800559e8u, TAB_MISS_X1  = 0x800559f4u, TAB_MISS_X2  = 0x80055a00u,
	TAB_EFFECT_ID      = 0x80054facu, /* u16: reaction/voice cue by level */
	TAB_MOVE_REC       = 0x80056760u, /* 8-byte records {u8 *prompt, u32}: record[i+1] */
	TAB_PAD_RECORDS    = 0x80056cf4u  /* u8 *[14] pad records per moveset */
};
#define STR_PRACTICE_START_FR2	((const char *)(uintptr_t)0x80011c84u)	/* second line of "select start level" (French only) */
#define STR_REST_BEATS_IT2	((const char *)(uintptr_t)0x80011b38u)	/* second word of "rest beats" (Italian only) */
#define EMPTY_PROMPT		((u8 *)(uintptr_t)0x80055a98u)	/* prompt record used when there is no move */

enum { LANG_E = 0, LANG_F = 1, LANG_G = 2, LANG_I = 3, LANG_S = 4 };

/* pad edge word bits (inferred: raw pad bits 0x8000 left, 0x2000 right, 0x40 cross, 0x800 start) */
enum { PAD_LEFT = 0x8000, PAD_RIGHT = 0x2000, PAD_CROSS = 0x0040, PAD_START = 0x0800, PAD_DIRS = 0x00f0 };

/* ---- callees in other ranges --------------------------------------------------- */
extern void  text_row_clear(s32 row);					/* 0x8001ea14 */
extern void  text_clear_all(void);					/* 0x8001e9dc */
extern void  text_put_string(s32 col, s32 row, const char *s);		/* 0x8001ea68 */
extern void  text_put_number(s32 col, s32 row, s32 v);			/* 0x8001eb3c */
extern void  xa_music_tick(s32 on);					/* 0x8003cc30 */
extern void  xa_music_set_volume(s32 v);				/* 0x8003cb14 */
extern void  fn_8001d110(u32 a, u32 b);
extern s32   fn_8003af7c(s32 step);					/* archive/overlay loader step; non-zero while busy */
extern void  fn_80025394(void);
extern void  fn_8001980c(void);
extern void  fn_800253d0(void);						/* builds the beat table for stage_id */
extern void  fn_80021954(void); extern void fn_800219f0(void); extern void fn_80021a28(void); extern void fn_80021d04(void);
extern void  fn_80018634(void);
extern void  fn_80037af8(void);
extern void  fn_80024530(s32 player);
extern void  fn_800259b4(void);
extern void  fn_80025af4(void);
extern s32   fn_80024468(u32 code);
extern s32   fn_800244c8(s32 code);
extern void  fn_80023744(const u8 *rec, s32 xy, s32 y, s32 player);	/* draws the prompt row */
extern void  fn_80023c28(s32 x, s32 y);
extern void  fn_800261d0(s32 x, s32 y, s32 value);			/* draws the combo digits */
extern void  fn_800261c4(s32 id);
extern void  player_reset(s32 player);					/* 0x800221c8 */
extern void  score_move_result(s32 player, s32 code);			/* result of the beat's match */
extern s32   pad_matcher(const void *history, const u8 *record, s32 param);
extern void  fn_8003a07c(void);
extern void  sfx_play(u32 cue, s32 a, s32 b, s32 c);
extern s32   sfx_play_slot(s16 slot, u16 cue, u16 vol_l, u16 vol_r, u16 pitch);
extern void  sfx_clear_voices(void);
extern void  sfx_banks_free_from(s32 first);
extern void  master_volume(s16 l, s16 r);
extern s32   seq_start(s16 id, s16 vol_l, s16 vol_r);
extern void  set_geom_screen_rt(void);
extern void  gfx_state_init(void);
extern void  sfx_tick(void);
extern void  tile_rect(const s16 *rect, const u8 *color, u32 *ot);	/* 0x800377f8: TILE + optional draw-mode packet */
extern void  set_sprt(void *p);						/* 0x8004fcc0 */
extern void  set_draw_mode(void *p, s32 dfe, s32 dtd, s32 tpage);	/* 0x8004fd40 */
extern void  dancer_ctrl_setup(void *ctrl, void *anim);			/* 0x800308a4 */

#define PLAYER(p)  PLAYER_STATE(p)

/* ---- 0x80032388 mode22_init -------------------------------------------------------- */
/* Pick the stage from the active player's moveset (chars 0xc/0xd borrow stages 5/3), clear the
 * other player's moveset, start the 2-stage machine and the music sequence 3, enter mode 0x16.
 */
void mode22_init(void)
{
	stage_id = (s16)moveset_index(active_player);
	moveset_index((active_player + 1) % 2) = 0;
	if (stage_id == 0xc)
		stage_id = 5;
	if (stage_id == 0xd)
		stage_id = 3;
	vsync_mode = 2;
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	seq_start(3, 0x7f, 0x7f);
	mode_index = 0x16;
	tempo_byte_saved = cd_volume;
}

/* ---- 0x80032510 mode22_setup (stage 0) --------------------------------------------- */
void mode22_setup(void)
{
	if (mode_step == 1) {
		gfx_state_init();
		fn_8001d110(0x800d7f90u, 0x800e2f90u);
		MEM8(0x80097a84) = (u8)moveset_index(0);
		if (alt_costume(0) == 1)
			MEM8(0x80097a84) += 0x10;
		MEM8(0x80097a85) = MEM8(0x80068774);	/* low byte of moveset_index[1] */
		if (alt_costume(1) == 1)
			MEM8(0x80097a85) += 0x10;
		if (active_player == 0)
			MEM8(0x80097a85) = 0xff;
		else
			MEM8(0x80097a84) = 0xff;
		MEM32(0x80097a7c) = 0x800e2f90u;
		MEM32(0x80097a80) = 0x8015d0c0u;
		MEM32(0x80097a74) = 0x8009ccb0u;
		MEM32(0x80097a78) = (u32)stage_id;
		fn_8003af7c(0);
		mode_step++;
		return;
	}
	if (mode_step < 2) {
		if (mode_step != 0)
			return;
		fn_80025394();
		if (beat_gate & 0x800) {		/* quit requested while waiting */
			mode_step += 3;
			beat_gate &= 0xfffff7ffu;
			return;
		}
	} else {
		if (mode_step != 2) {
			if (mode_step != 3)
				return;
			fn_8001980c();
			dancer_ctrl_setup((void *)0x80069400u, (void *)(uintptr_t)MEM32(0x800693e8));
			dancer_ctrl_setup((void *)0x80069488u, (void *)(uintptr_t)MEM32(0x800693f0));
			dancer_ctrl_setup((void *)0x80069444u, (void *)(uintptr_t)MEM32(0x800693ec));
			dancer_ctrl_setup((void *)0x800694ccu, (void *)(uintptr_t)MEM32(0x800693f4));
			fn_800253d0();
			master_volume(0x40, 0x40);
			mode_stage = 1;
			mode_step = 0;
			menu_choice = 0;
			practice_done = 0;
			beat_cursor = 4;
			levelup_timer = -1;
			hits_scored = 0;
			total_score = 0;
			bar_mark_x = 0;
			finish_combos = 0;
			turns_played = 0;
			return;
		}
		if (fn_8003af7c(1) != 0)
			return;
	}
	mode_step++;
}

/* ---- 0x800328d8 mode22_teardown (stage 2) ------------------------------------------- */
void mode22_teardown(void)
{
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	sfx_clear_voices();
	master_volume(0, 0);
	cd_volume = tempo_byte_saved;
	xa_music_set_volume(tempo_byte_saved);
	sfx_banks_free_from(1);
	clear_bg = 1;
	mode_index = 0x1f;
	scene_arg_b = 5;
	scene_arg_a = 5;
}

/* ---- 0x8003277c mode22_run (stage 1) ------------------------------------------------ */
extern void turn_beat_handler(s32 player);
extern void level_up_banner(s32 player);
extern void hud_status(s32 player);
extern void beat_bar_hud(s32 player);
extern void practice_level_select(s32 player);
extern void result_screen(s32 player);

void mode22_run(void)
{
	switch (mode_substate) {
	case 0: fn_80021954(); break;
	case 1: fn_800219f0(); break;
	case 2: fn_80021a28(); break;
	case 3: fn_80021d04(); break;
	}
	fn_80018634();
	fn_80037af8();
	if (mode_substate == 2) {
		turn_beat_handler(active_player);
		level_up_banner(active_player);
		hud_status(active_player);
		beat_bar_hud(active_player);
		fn_800259b4();
	} else if (mode_substate < 3) {
		if (mode_substate >= 0) {		/* phases 0 and 1 */
			fn_80024530(active_player);
			practice_level_select(active_player);
			fn_800259b4();
		}
	} else if (mode_substate < 5) {
		result_screen(active_player);
	} else if (mode_substate == 100) {
		fn_80025af4();
	}
}

/* ---- 0x80032460 mode22_update ------------------------------------------------------- */
void mode22_update(void)
{
	xa_music_tick(music_pump_on);
	sfx_tick();
	set_geom_screen_rt();
	music_clock_snap = music_clock;
	if (mode_stage == 1)
		mode22_run();
	else if (mode_stage < 2) {
		if (mode_stage == 0)
			mode22_setup();
	} else if (mode_stage == 2) {
		mode22_teardown();
	}
}

/* ---- HUD helpers -------------------------------------------------------------------- */
#define TEXT_X(slot)  MEM16(0x8006752cu + 0x80u * (u32)(slot))	/* slot array 0x80067528, stride 0x80 */
#define TEXT_Y(slot)  MEM16(0x8006752eu + 0x80u * (u32)(slot))

static void hud_text(s32 slot, s32 x, s32 y, u16 font, u16 pal, const char *s)
{
	text_font = font;
	text_palette = pal;
	TEXT_X(slot) = (u16)x;
	TEXT_Y(slot) = (u16)y;
	text_put_string(0, slot, s);
}

static void hud_number(s32 slot, s32 x, s32 y, u16 font, u16 pal, s32 v)
{
	text_font = font;
	text_palette = pal;
	TEXT_X(slot) = (u16)x;
	TEXT_Y(slot) = (u16)y;
	text_put_number(0, slot, v);
}

static void hud_rect(s16 x, s16 y, s16 w, s16 h, u8 r, u8 g, u8 b, u8 a)
{
	s16 rect[4] = { x, y, w, h };
	u8 color[4] = { r, g, b, a };

	tile_rect(rect, color, (u32 *)(uintptr_t)ot_head);
}

#ifndef BUST_NTSC_U
/* 0x80032964 beat_bar_hud - the beat bar and the status texts of the dance turn.
 * Bar (x0 = player * 0x100 + 0x32, y 0x80, 0xaa wide, 0xf tall): a yellow frame (4 tiles), a
 * grey playhead that follows (music_clock - beat start) / beat length, a white marker kept at the
 * position where a face button was last pressed (the pad record's newly-pressed word & 0xf0), a green band for the confirm window, and a
 * semi-transparent grey backing.  Texts (slots 0x14-0x1a): LEVEL label and number, POINTS label and
 * score, REST BEATS label (+ a second Italian word) and beats remaining.  The texts sit on the
 * OPPONENT side of the screen ((player + 1) % 2 * 0xfa).  beat_cursor advances by 4 when the
 * music clock passes beat_times[beat_cursor].  Colours are the raw values. */
#else
/* 0x80032964 beat_bar_hud - the beat bar and the status texts of the dance turn.
 * Bar (x0 = player * 0x100 + 0x32, y 0x78 (NTSC; PAL 0x80), 0xaa wide, 0xf tall): a yellow frame (4 tiles), a
 * grey playhead that follows (music_clock - beat start) / beat length, a white marker kept at the
 * position where a face button was last pressed (the pad record's newly-pressed word & 0xf0), a green band for the confirm window, and a
 * semi-transparent grey backing.  Texts (slots 0x14-0x1a): LEVEL label and number, POINTS label and
 * score, REST BEATS label (+ a second Italian word) and beats remaining.  The texts sit on the
 * OPPONENT side of the screen ((player + 1) % 2 * 0xfa).  beat_cursor advances by 4 when the
 * music clock passes beat_times[beat_cursor].  Colours are the raw values. */
#endif
void beat_bar_hud(s32 player)
{
	s32 base_x = player * 0x100;
	s16 x0 = (s16)base_x + 0x32;
	s32 c = beat_cursor;
	s32 span, t0, px, ws, we, level, num_slot;
	s16 mark, lx, tx;

	if (beat_times(c) < music_clock)
		beat_cursor += 4;

#ifndef BUST_NTSC_U
	hud_rect(x0, 0x80, 0xac, 2, 0xff, 0xff, 0, 0xff);
	hud_rect(x0, 0x80, 2, 0x11, 0xff, 0xff, 0, 0xff);
	hud_rect(x0, 0x8f, 0xac, 2, 0xff, 0xff, 0, 0xff);
	hud_rect((s16)base_x + 0xdc, 0x80, 2, 0x11, 0xff, 0xff, 0, 0xff);
#else
	hud_rect(x0, 0x78, 0xac, 2, 0xff, 0xff, 0, 0xff);	/* NTSC: PAL 0x80 */
	hud_rect(x0, 0x78, 2, 0x11, 0xff, 0xff, 0, 0xff);	/* NTSC: PAL 0x80 */
	hud_rect(x0, 0x87, 0xac, 2, 0xff, 0xff, 0, 0xff);	/* NTSC: PAL 0x8f */
	hud_rect((s16)base_x + 0xdc, 0x78, 2, 0x11, 0xff, 0xff, 0, 0xff);	/* NTSC: PAL 0x80 */
#endif

	c = beat_cursor;
	t0 = beat_times(c - 4);
	span = beat_times(c) - t0;
	px = (s32)((u32)((music_clock - t0) * 0x1000) / (u32)span) * 0xaa;
	if (px < 0)
		px += 0xfff;
	mark = (s16)(px >> 12);
#ifndef BUST_NTSC_U
	hud_rect(x0 + mark, 0x80, 2, 0xf, 0x80, 0x80, 0x80, 0xff);	/* playhead */
#else
	hud_rect(x0 + mark, 0x78, 2, 0xf, 0x80, 0x80, 0x80, 0xff);	/* NTSC: PAL 0x80; playhead */
#endif
	if ((pad_edge(active_player) & PAD_DIRS) != 0)
		bar_mark_x = mark;
#ifndef BUST_NTSC_U
	hud_rect(bar_mark_x + x0, 0x80, 2, 0xf, 0xff, 0xff, 0xff, 0xff);	/* last press */
#else
	hud_rect(bar_mark_x + x0, 0x78, 2, 0xf, 0xff, 0xff, 0xff, 0xff);	/* NTSC: PAL 0x80; last press */
#endif

	/* confirm window: [last-beat tick + 5 - scan frames, last-beat tick + 5] mapped onto 0xaa */
	c = beat_cursor;
	t0 = beat_times(c - 4);
	span = beat_times(c) - t0;
	ws = ((((beat_times(c - 1) + 5) - pad_scan_frames - t0) * 0x1000) / span) * 0xaa;
	if (ws < 0)
		ws += 0xfff;
	we = (((beat_times(c - 1) - (t0 - 5)) * 0x1000) / span) * 0xaa;
	if (we < 0)
		we += 0xfff;
	{
		s16 start = (s16)(ws >> 12) + 4;
		s16 width = ((s16)(we >> 12) - start) + 5;

#ifndef BUST_NTSC_U
		hud_rect(x0 + start, 0x80, width, 0xf, 0, 0xa8, 0x25, 0xff);	/* confirm window band */
#else
		hud_rect(x0 + start, 0x78, width, 0xf, 0, 0xa8, 0x25, 0xff);	/* NTSC: PAL 0x80; confirm window band */
#endif
	}
#ifndef BUST_NTSC_U
	hud_rect(x0, 0x80, 0xaa, 0xf, 0x80, 0x80, 0x80, 2);			/* semi-transparent backing */
#else
	hud_rect(x0, 0x78, 0xaa, 0xf, 0x80, 0x80, 0x80, 2);			/* NTSC: PAL 0x80; semi-transparent backing */
#endif

	text_font = 2;
	text_palette = 0;
	lx = (s16)(((player + 1) % 2) * 0xfa);
	tx = lx + 0x3c;
	lx = lx + 0x14;
	text_row_clear(0x14);
#ifndef BUST_NTSC_U
	hud_text(0x14, lx, 0x3a, 2, 0, STR(TAB_STR_LEVEL, language));
#else
	hud_text(0x14, lx, 0x32, 2, 0, STR(TAB_STR_LEVEL, language));	/* NTSC: PAL 0x3a */
#endif

	text_row_clear(0x15);
	level = PLAYER(player)->level + 1;
	if (level > 7)
		level = 7;
#ifndef BUST_NTSC_U
	hud_number(0x15, tx, 0x49, 2, 0, level);
#else
	hud_number(0x15, tx, 0x41, 2, 0, level);	/* NTSC: PAL 0x49 */
#endif

	text_row_clear(0x16);
#ifndef BUST_NTSC_U
	hud_text(0x16, lx, 0x62, 2, 0, STR(TAB_STR_POINTS, language));
#else
	hud_text(0x16, lx, 0x5a, 2, 0, STR(TAB_STR_POINTS, language));	/* NTSC: PAL 0x62 */
#endif

	text_row_clear(0x17);
#ifndef BUST_NTSC_U
	hud_number(0x17, tx, 0x71, 2, 0, score_word(player));
#else
	hud_number(0x17, tx, 0x69, 2, 0, score_word(player));	/* NTSC: PAL 0x71 */
#endif

	text_row_clear(0x18);
#ifndef BUST_NTSC_U
	hud_text(0x18, lx, 0x8a, 2, 0, STR(TAB_STR_REST_BEATS, language));
#else
	hud_text(0x18, lx, 0x82, 2, 0, STR(TAB_STR_REST_BEATS, language));	/* NTSC: PAL 0x8a */
#endif
	num_slot = 0x19;
	if (language == LANG_I) {
		/* Italian: the label is two words, the second one gets its own slot */
		text_row_clear(0x19);
#ifndef BUST_NTSC_U
		hud_text(0x19, lx, 0x99, 2, 0, STR_REST_BEATS_IT2);
#else
		hud_text(0x19, lx, 0x91, 2, 0, STR_REST_BEATS_IT2);	/* NTSC: PAL 0x99 */
#endif
		num_slot = 0x1a;
	}
	text_row_clear(num_slot);
#ifndef BUST_NTSC_U
	hud_number(num_slot, tx, (language == LANG_I) ? 0xa8 : 0x99, 2, 0, beat_total - beat_counter);
#else
	hud_number(num_slot, tx, (language == LANG_I) ? 0xa0 : 0x91, 2, 0, beat_total - beat_counter);	/* NTSC: PAL 0xa8 : 0x99 */
#endif
	text_row_clear(num_slot + 1);
}

/* 0x80032fdc turn_beat_handler - once per confirm pulse (beat_gate & BG_CONFIRM): finish the
 * previous turn and evaluate the player's input.
 *
 *	per frame: clear PF_SCORED|PF_RESET, clamp level to 0..8
 *	on BG_CONFIRM: ps->pad0c = 0; clear PF_MOVE_ARMED|PF_HOLD_CLIP; score_word = 0; energy = 2;
 *	  turns_played++.  If PF_SPECIAL_DONE is clear: scan the player's pad history backwards (up
 *	  to pad_scan_frames entries of the 150-entry ring at 0x80068840 + player * 0x4b0) for the
 *	  newest entry with a d-pad direction bit; if found, arm the move (PF_MOVE_ARMED), store
 *	  |age - 5| in pad0c and run pad_matcher against the moveset's pad records.  No match
 *	  (-1) -> player_reset (and the miss sound 0x15 when a move is armed).
 *	  If PF_SPECIAL_DONE is set: count a scored turn; when combo > 6 and level <= code % 256
 *	  (fn_800244c8 of the last move), play the level-up voice, raise the level, show the banner
 *	  (levelup_timer = 0x3c); count a finish combo.
 *	then score_move_result(player, match) and accumulate total_score.
 * The two dead stores of the original (beat_total - beat_counter into a local) are omitted.
 * The meaning of the PlayerState fields is the b-range's. */
void turn_beat_handler(s32 player)
{
	volatile PlayerState *ps = PLAYER(player);
	s32 match = -1;

	ps->flags &= 0xfff9;
	if (ps->level > 8)
		ps->level = 8;
	if (ps->level < 0)
		ps->level = 0;

	if (beat_gate & BG_CONFIRM) {
		ps->pad0c = 0;
		ps->flags &= 0xf7bf;
		score_word(player) = 0;
		ps->energy = 2;
		turns_played++;

		if ((ps->flags & PF_SPECIAL_DONE) == 0) {
			const u8 *record = (const u8 *)(uintptr_t)MEM32(TAB_PAD_RECORDS + 4u * (u32)moveset_index(player));

			if (pad_scan_frames > 0) {
				u32 hist = 0x80068840u + (u32)player * 0x4b0u;
				s32 idx = pad_history_head;
				s32 age;

				for (age = 0; age < pad_scan_frames; age++) {
					u32 e = hist + (u32)idx * 8u;

					if ((MEM16(e + 2) & PAD_DIRS) != 0) {
						ps->flags |= PF_MOVE_ARMED;
						match = age - 5;
						if (match < 0)
							match = 5 - age;
						ps->pad0c = (u16)match;
						pad_dir_nibble = MEM16(e);
						match = pad_matcher((const void *)(uintptr_t)hist, record, pad_match_param);
						break;
					}
					if (--idx < 0)
						idx = 0x95;
				}
			}
			if (match == -1) {
				player_reset(player);
				if (PLAYER(player)->flags & PF_MOVE_ARMED)
					fn_800261c4(0x15);
			}
		} else {
			s32 code, lvl;

			hits_scored++;
			code = fn_800244c8(ps->last_move);
			lvl = code % 256;	/* Ghidra: code + (code >> 8) * -0x100 with the +0xff bias for negatives */
			if (ps->combo > 6 && ps->level <= lvl) {
				sfx_play_slot(0x17, MEM16(TAB_EFFECT_ID + 2u * (u32)ps->level), 0xffff, 0xffff, 0xffff);
				sfx_play(0x20, -1, -1, -1);
				levelup_timer = 0x3c;
				ps->level += 1;
			}
			finish_combos++;
		}
	}
	score_move_result(player, match);
	if (beat_gate & BG_CONFIRM) {
		total_score += score_word(player);
		if (PLAYER(player)->flags & PF_SCORED)
			hits_scored++;
	}
}

/* 0x80033784 level_up_banner - the blinking "LEVEL UP" text while levelup_timer runs, or the
 * "MAX LEVEL / GREAT" texts when the level is already 7+.  All positions come from the
 * per-language tables (TAB_LU_X, TAB_MAXLV_X, TAB_GREAT_X); languages 2-4 (G, I, S) use a second
 * text line.  The 'level < 7' branch returns before the MAX LEVEL block, as in the original.
 */
void level_up_banner(s32 player)
{
	s32 n = 0, slot;
	u32 lang = language;

	for (s32 i = 0; i < 5; i++)
		text_row_clear(i);
	if (levelup_timer < 0)
		return;
	levelup_timer--;

	if (PLAYER(active_player)->level < 7) {
		s32 blink = (((s32)levelup_timer % 10) * 0x10000) >> 16;

		text_font = 2;
		text_palette = 4;
		TEXT_X(0) = MEM16(TAB_LU_X + 2u * lang + 0x10u * (u32)player);
#ifndef BUST_NTSC_U
		TEXT_Y(0) = 0x98;
#else
		TEXT_Y(0) = 0x90;	/* NTSC: PAL 0x98 */
#endif
		if (blink < 5)
			text_put_string(0, 0, STR(TAB_STR_LEVEL_UP, lang));
		if (lang - 2 < 3) {
			n = 1;
			text_font = 2;
			text_palette = 4;
			TEXT_X(1) = MEM16(TAB_LU_X + 2u * (lang + 3) + 0x10u * (u32)player);
#ifndef BUST_NTSC_U
			TEXT_Y(1) = 0xa4;
#else
			TEXT_Y(1) = 0x9c;	/* NTSC: PAL 0xa4 */
#endif
			if (blink < 5)
				text_put_string(0, 1, STR(TAB_STR_LEVEL_UP, lang + 3));
		}
		if (PLAYER(active_player)->level < 7)
			return;
	}

	slot = n + 1;
	text_row_clear(slot);
	text_font = 2;
	text_palette = 4;
	TEXT_X(slot) = MEM16(TAB_MAXLV_X + 2u * lang) + (u16)(player * 0x100);
#ifndef BUST_NTSC_U
	TEXT_Y(slot) = (lang == LANG_E || lang == LANG_S) ? 0x44 : 0x3a;
#else
	TEXT_Y(slot) = (lang == LANG_E || lang == LANG_S) ? 0x3c : 0x32;	/* NTSC: PAL 0x44 : 0x3a */
#endif
	text_put_string(0, slot, STR(TAB_STR_MAX_LEVEL, lang));
	if (lang != LANG_E && lang != LANG_S) {
		slot = n + 2;
		text_row_clear(slot);
		text_font = 2;
#ifndef BUST_NTSC_U
		TEXT_Y(slot) = 0x46;
#else
		TEXT_Y(slot) = 0x3e;	/* NTSC: PAL 0x46 */
#endif
		TEXT_X(slot) = MEM16(TAB_MAXLV_X + 2u * (lang + 4)) + (u16)(player * 0x100);
		text_palette = 4;
		text_put_string(0, slot, STR(TAB_STR_MAX_LEVEL, lang + 4));
	}
	slot++;
	text_row_clear(slot);
	text_font = 2;
	TEXT_X(slot) = MEM16(TAB_GREAT_X + 2u * ((u32)player * 5 + lang));
#ifndef BUST_NTSC_U
	TEXT_Y(slot) = 0x58;
#else
	TEXT_Y(slot) = 0x50;	/* NTSC: PAL 0x58 */
#endif
	text_palette = 4;
	text_put_string(0, slot, STR(TAB_STR_GREAT, lang));
}

#ifndef BUST_NTSC_U
/* 0x80033348 hud_status - the move prompt row, the combo digits and the transient messages.
 *
 * Prompt row (when hud_prompts_on): record = MOVE_REC[next move]; the record index is the
 * packed code of the last move (fn_80024468), minus 1 above move 0x15, and the previous
 * record is used when level > code % 256 and the move is 0x15 or lower (the
 * intent, inferred: show the move the player is about to need).  Then the combo digits at
 * (player * 0x100 + 0x80, 0xb2).
 * Messages: PF_RESET shows the "reset" text (or the "input miss" one when PF_MOVE_ARMED is set),
 * PF_SCORED shows the "dancin'" text; either is shown for 30 frames in text slot 0x13 at
 * y = 0xc2, x from the per-language tables TAB_MISS_X0/1/2. */
#else
/* 0x80033348 hud_status - the move prompt row, the combo digits and the transient messages.
 *
 * Prompt row (when hud_prompts_on): record = MOVE_REC[next move]; the record index is the
 * packed code of the last move (fn_80024468), minus 1 above move 0x15, and the previous
 * record is used when level > code % 256 and the move is 0x15 or lower (the
 * intent, inferred: show the move the player is about to need).  Then the combo digits at
 * (player * 0x100 + 0x80, 0xaa; NTSC, PAL 0xb2).
 * Messages: PF_RESET shows the "reset" text (or the "input miss" one when PF_MOVE_ARMED is set),
 * PF_SCORED shows the "dancin'" text; either is shown for 30 frames in text slot 0x13 at
 * y = 0xba (NTSC; PAL 0xc2), x from the per-language tables TAB_MISS_X0/1/2. */
#endif
void hud_status(s32 player)
{
	volatile PlayerState *ps = PLAYER(player);
	u32 lang = language;

	if (hud_prompts_on != 0) {
		const u8 *rec;
		s32 row = fn_80024468(ps->last_move);

		if (row < 0) {
			rec = EMPTY_PROMPT;
		} else {
			s32 packed;

			if (ps->last_move > 0x15)
				row--;
			packed = fn_800244c8(row);
			if (ps->level < packed % 256 || ps->last_move > 0x15)
				rec = (const u8 *)(uintptr_t)MEM32(TAB_MOVE_REC + 8u * (u32)row);
			else
				rec = (const u8 *)(uintptr_t)MEM32(TAB_MOVE_REC + 8u * (u32)(row - 1));
		}
#ifndef BUST_NTSC_U
		fn_80023744(rec, (player << 8) | 0x32, 0x6e, player);
		fn_80023c28((player << 8) | 0x2f, 0x6c);
#else
		fn_80023744(rec, (player << 8) | 0x32, 0x66, player);	/* NTSC: PAL 0x6e */
		fn_80023c28((player << 8) | 0x2f, 0x64);	/* NTSC: PAL 0x6c */
#endif
	}
#ifndef BUST_NTSC_U
	fn_800261d0((s16)(player * 0x100 + 0x80), 0xb2, ps->combo);
#else
	fn_800261d0((s16)(player * 0x100 + 0x80), 0xaa, ps->combo);	/* NTSC: PAL 0xb2 */
#endif

	if (ps->flags & PF_RESET) {
		if ((ps->flags & PF_MOVE_ARMED) == 0) {
			miss_text_ptr(player) = MEM32(TAB_MISS_TEXT + 12u * lang + 0);
			miss_text_timer(player) = 0x1e;
			hud_msg_x = LANG_U16(TAB_MISS_X0, lang);
		} else {
			miss_text_ptr(player) = MEM32(TAB_MISS_TEXT + 12u * lang + 8);
			miss_text_timer(player) = 0x1e;
			hud_msg_x = LANG_U16(TAB_MISS_X1, lang);
		}
	}
	if (PLAYER(player)->flags & PF_SCORED) {
		miss_text_ptr(player) = MEM32(TAB_MISS_TEXT + 12u * lang + 4);
		miss_text_timer(player) = 0x1e;
		hud_msg_x = LANG_U16(TAB_MISS_X2, lang);
	}
	text_row_clear(0x13);
	if (miss_text_ptr(player) != 0) {
#ifndef BUST_NTSC_U
		hud_text(0x13, hud_msg_x + player * 0x100, 0xc2, 1, 0, (const char *)(uintptr_t)miss_text_ptr(player));
#else
		hud_text(0x13, hud_msg_x + player * 0x100, 0xba, 1, 0, (const char *)(uintptr_t)miss_text_ptr(player));	/* NTSC: PAL 0xc2 */
#endif
		miss_text_timer(player)--;
		if ((s16)miss_text_timer(player) < 0)
			miss_text_ptr(player) = 0;
	}
}

#ifndef BUST_NTSC_U
/* One level-arrow sprite with a draw-mode packet in front (7 words from the pool), linked at
 * OT bucket 0 so it is drawn last: DR_MODE(dfe=1, dtd=1, tpage 0) then SPRT 0x16 x 0xd at
 * (x, 0x6a), texel (u, 0x40), clut 0x40, grey 0x7f. */
#else
/* One level-arrow sprite with a draw-mode packet in front (7 words from the pool), linked at
 * OT bucket 0 so it is drawn last: DR_MODE(dfe=1, dtd=1, tpage 0) then SPRT 0x16 x 0xd at
 * (x, 0x62; NTSC, PAL 0x6a), texel (u, 0x40), clut 0x40, grey 0x7f. */
#endif
static void level_arrow(u16 x, u8 u)
{
	u32 *dr = (u32 *)(uintptr_t)prim_pool;
	u32 *spr = dr + 2;
	u32 *ot = (u32 *)(uintptr_t)ot_head;

	prim_pool += 7 * 4;
	set_sprt(spr);
	((u8 *)dr)[0xc] = 0x7f;
	((u8 *)dr)[0xd] = 0x7f;
	((u8 *)dr)[0xe] = 0x7f;
	*(u16 *)((u8 *)dr + 0x10) = x;
	*(u16 *)((u8 *)dr + 0x18) = 0x16;
#ifndef BUST_NTSC_U
	*(u16 *)((u8 *)dr + 0x12) = 0x6a;
#else
	*(u16 *)((u8 *)dr + 0x12) = 0x62;	/* NTSC: PAL 0x6a */
#endif
	((u8 *)dr)[0x14] = u;
	((u8 *)dr)[0x15] = 0x40;
	*(u16 *)((u8 *)dr + 0x16) = 0x40;
	*(u16 *)((u8 *)dr + 0x1a) = 0xd;
	set_draw_mode(dr, 1, 1, 0);
	*spr = (*spr & 0xff000000u) | (*ot & 0xffffffu);
	*ot = (*ot & 0xff000000u) | ((u32)(uintptr_t)spr & 0xffffffu);
	*dr = (*dr & 0xff000000u) | ((u32)(uintptr_t)spr & 0xffffffu);
	*ot = (*ot & 0xff000000u) | ((u32)(uintptr_t)dr & 0xffffffu);
}

#ifndef BUST_NTSC_U
/* 0x80033bb0 practice_level_select - phase 0/1 screen: "PRACTICE", "SELECT START LEVEL"
 * (French has a second line), the level number (1..7) at (0xf8, 0x6c) and left/right arrows
 * (right arrow while level + 1 < 7 at x 0x114, left arrow while level + 1 > 1 at x 0xd6, u 0x80
 * and 0x96).  d-pad left/right (pad edge) change the level 0..6 with the cue 0x1f; cross confirms
 * (cue 0x24, practice_done = 1).  The player argument is unused (active_player is used).
 */
#else
/* 0x80033bb0 practice_level_select - phase 0/1 screen: "PRACTICE", "SELECT START LEVEL"
 * (French has a second line), the level number (1..7) at (0xf8, 0x64; NTSC, PAL 0x6c) and left/right arrows
 * (right arrow while level + 1 < 7 at x 0x114, left arrow while level + 1 > 1 at x 0xd6, u 0x80
 * and 0x96).  d-pad left/right (pad edge) change the level 0..6 with the cue 0x1f; cross confirms
 * (cue 0x24, practice_done = 1).  The player argument is unused (active_player is used).
 */
#endif
void practice_level_select(s32 player)
{
	volatile PlayerState *ps = PLAYER(active_player);
	u32 lang = language;
	s32 n, lvl, new_lvl;
	u16 pad;

	(void)player;
	text_clear_all();
	if (practice_done != 0)
		return;

#ifndef BUST_NTSC_U
	hud_text(0, LANG_U16(TAB_PRACTICE_X, lang), 0x3a, 2, 0, STR(TAB_STR_PRACTICE, lang));
#else
	hud_text(0, LANG_U16(TAB_PRACTICE_X, lang), 0x32, 2, 0, STR(TAB_STR_PRACTICE, lang));	/* NTSC: PAL 0x3a */
#endif
	n = 1;
	if (lang == LANG_F) {
#ifndef BUST_NTSC_U
		hud_text(1, LANG_U16(TAB_SELECT_X, lang), 0x4a, 2, 0, STR(TAB_STR_SELECT, lang));
#else
		hud_text(1, LANG_U16(TAB_SELECT_X, lang), 0x42, 2, 0, STR(TAB_STR_SELECT, lang));	/* NTSC: PAL 0x4a */
#endif
		n = 2;
#ifndef BUST_NTSC_U
		hud_text(2, 0x78, 0x5a, 2, 0, STR_PRACTICE_START_FR2);
#else
		hud_text(2, 0x78, 0x52, 2, 0, STR_PRACTICE_START_FR2);	/* NTSC: PAL 0x5a */
#endif
	} else {
#ifndef BUST_NTSC_U
		hud_text(1, LANG_U16(TAB_SELECT_X, lang), 0x58, 2, 0, STR(TAB_STR_SELECT, lang));
#else
		hud_text(1, LANG_U16(TAB_SELECT_X, lang), 0x50, 2, 0, STR(TAB_STR_SELECT, lang));	/* NTSC: PAL 0x58 */
#endif
	}
#ifndef BUST_NTSC_U
	hud_number(n + 1, 0xf8, 0x6c, 2, 0, ps->level + 1);
#else
	hud_number(n + 1, 0xf8, 0x64, 2, 0, ps->level + 1);	/* NTSC: PAL 0x6c */
#endif

	lvl = ps->level;
	if (lvl + 1 < 7)
		level_arrow(0x114, 0x80);
	if (lvl + 1 > 1)
		level_arrow(0xd6, 0x96);

	pad = pad_edge(active_player);
	new_lvl = lvl;
	if ((pad & PAD_LEFT) != 0 && (new_lvl = lvl - 1) < 0)
		new_lvl = 0;
	if ((pad & PAD_RIGHT) != 0 && (new_lvl = new_lvl + 1) > 6)
		new_lvl = 6;
	if (lvl != new_lvl)
		sfx_play(0x1f, -1, -1, -1);
	PLAYER(active_player)->level = (s16)new_lvl;
	if (pad_edge(active_player) & PAD_CROSS) {
		sfx_play(0x24, -1, -1, -1);
		practice_done = 1;
	}
}

/* 0x800340f8 result_screen - phase 3/4.  d-pad left/right pick RETRY (0) or QUIT (1) (cue 0x1f
 * on change).  Rows (slots 0-8): RESULT title, DANCE SCORE = total_score, DANCE RATE =
 * hits * 100 / turns, FINISH COMBO = finish_combos, TOTAL SCORE = rate + (total_score / 24000 *
 * 100) / (turns / 9) + finish * 100 / (turns / 9) (the turns / 9 divisor is truncated to s16 as in
 * the original; no divide-by-zero guard exists).  The first frame plays the jingle by total:
 * < 200 -> 0x4c00, < 270 -> 0x4c02, else 0x4c01 (on voice slot 0x17).  A semi-transparent blue
 * tile highlights the selected option, which is drawn in slots 9 (RETRY) and 10 (QUIT).  Start or
 * cross: RETRY restarts the practice (beat_gate |= 0x800, fn_8003a07c) ; QUIT leaves to mode 0x1f
 * like the teardown. */
void result_screen(s32 player)
{
	u32 lang = language;
	u16 pad;
	s32 rate, total, third;
	s8 old_sel = menu_choice;
	s16 sel_w;
	s16 rect[4];
	u8 col[4];

	(void)player;
	text_clear_all();
	pad = pad_edge(active_player);
	if (pad & PAD_LEFT)
		menu_choice = 0;
	if (pad & PAD_RIGHT)
		menu_choice = 1;
	if (old_sel != menu_choice)
		sfx_play(0x1f, -1, -1, -1);

#ifndef BUST_NTSC_U
	hud_text(0, LANG_U16(TAB_RESULT_X, lang), 0x30, 2, 0, STR(TAB_STR_RESULT, lang));
	hud_text(1, (lang == LANG_I) ? 0x12 : 0x32, 0x53, 2, 0, STR(TAB_STR_DANCE_SCORE, lang));
	hud_number(2, 0x180, 0x53, 2, 0, total_score);
	hud_text(3, (lang == LANG_I) ? 0x12 : 0x32, 0x67, 2, 0, STR(TAB_STR_DANCE_RATE, lang));
#else
	hud_text(0, LANG_U16(TAB_RESULT_X, lang), 0x28, 2, 0, STR(TAB_STR_RESULT, lang));	/* NTSC: PAL 0x30 */
	hud_text(1, (lang == LANG_I) ? 0x12 : 0x32, 0x4b, 2, 0, STR(TAB_STR_DANCE_SCORE, lang));	/* NTSC: PAL 0x53 */
	hud_number(2, 0x180, 0x4b, 2, 0, total_score);	/* NTSC: PAL 0x53 */
	hud_text(3, (lang == LANG_I) ? 0x12 : 0x32, 0x5f, 2, 0, STR(TAB_STR_DANCE_RATE, lang));	/* NTSC: PAL 0x67 */
#endif
	rate = (hits_scored * 100) / (s32)turns_played;
#ifndef BUST_NTSC_U
	hud_number(4, 0x180, 0x67, 2, 0, rate);
	hud_text(5, (lang == LANG_I) ? 0x12 : 0x32, 0x7b, 2, 0, STR(TAB_STR_FINISH, lang));
	hud_number(6, 0x180, 0x7b, 2, 0, finish_combos);
#else
	hud_number(4, 0x180, 0x5f, 2, 0, rate);	/* NTSC: PAL 0x67 */
	hud_text(5, (lang == LANG_I) ? 0x12 : 0x32, 0x73, 2, 0, STR(TAB_STR_FINISH, lang));	/* NTSC: PAL 0x7b */
	hud_number(6, 0x180, 0x73, 2, 0, finish_combos);	/* NTSC: PAL 0x7b */
#endif
	third = (s16)((s32)turns_played / 9);
	total = rate + ((total_score / 24000) * 100) / third + (finish_combos * 100) / third;
	text_font = 2;
	text_palette = 0;
#ifndef BUST_NTSC_U
	hud_text(7, (lang == LANG_I) ? 0x12 : 0x32, 0xa3, 2, 0, STR(TAB_STR_TOTAL, lang));
	hud_number(8, 0x180, 0xa3, 2, 0, total);
#else
	hud_text(7, (lang == LANG_I) ? 0x12 : 0x32, 0x9b, 2, 0, STR(TAB_STR_TOTAL, lang));	/* NTSC: PAL 0xa3 */
	hud_number(8, 0x180, 0x9b, 2, 0, total);	/* NTSC: PAL 0xa3 */
#endif

	if (mode_step == 0) {
		u32 cue;

		if (total < 0x10e)
			cue = (total < 200) ? 0x4c00 : 0x4c02;
		else
			cue = 0x4c01;
		sfx_play_slot(0x17, (u16)cue, 0xffff, 0xffff, 0xffff);
		mode_step = 1;
	}

	col[0] = 0;
	col[1] = 0;
	col[2] = 0xff;
	col[3] = 0;
	sel_w = LANG_U16(TAB_SEL_W, lang);
	if (menu_choice == 0)
		rect[0] = (s16)(LANG_U16(TAB_RETRY_X, lang) - 1);
	else
		rect[0] = (s16)(((0xf0 - sel_w) >> 1) + 0x100);
#ifndef BUST_NTSC_U
	rect[1] = 200;
#else
	rect[1] = 0xc0;	/* NTSC: PAL 200 */
#endif
	rect[2] = sel_w + 0x10;
	rect[3] = 0x10;
	tile_rect(rect, col, (u32 *)(uintptr_t)ot_head);

#ifndef BUST_NTSC_U
	hud_text(9, LANG_U16(TAB_RETRY_X, lang) + 7, 0xcb, 2, 0, STR(TAB_STR_RETRY, lang));
	hud_text(10, LANG_U16(TAB_QUIT_X, lang) + 0x100, 0xcb, 2, 0, STR(TAB_STR_QUIT, lang));
#else
	hud_text(9, LANG_U16(TAB_RETRY_X, lang) + 7, 0xc3, 2, 0, STR(TAB_STR_RETRY, lang));	/* NTSC: PAL 0xcb */
	hud_text(10, LANG_U16(TAB_QUIT_X, lang) + 0x100, 0xc3, 2, 0, STR(TAB_STR_QUIT, lang));	/* NTSC: PAL 0xcb */
#endif

	if (pad & (PAD_START | PAD_CROSS)) {
		if (menu_choice == 0) {
			sfx_play(0x24, -1, -1, -1);
			beat_gate |= 0x800;
			fn_8003a07c();
			mode_substate = 0;
			mode_stage = 0;
			mode_step = 0;
		} else {
			mode_substate = 0;
			mode_stage = 0;
			mode_step = 0;
			sfx_banks_free_from(1);
			sfx_play(0x24, -1, -1, -1);
			clear_bg = 1;
			master_volume(0, 0);
			cd_volume = tempo_byte_saved;
			xa_music_set_volume(tempo_byte_saved);
			mode_index = 0x1f;
			scene_arg_b = 5;
			scene_arg_a = 5;
		}
	}
}
