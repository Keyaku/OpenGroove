/*
 * overlay_adver_flow.c - control flow of the ADVER.DBI front-end overlay (mode handlers 1-6, 9-10, 19-20, 27-28).
 *
 * ADVER.DBI is overlay index 5 (BIN1\ADVER.DBI), installed at 0x8009cca8 by mode 31 (dbi_load_sync 0x80030b84).
 * Overlay-local addresses below are valid only while ADVER is installed (.claude/docs/decomp/overlay_adver.md).
 * Rendering (prim building, OT links, fades, GTE) is NOT reconstructed here: each draw call is named and left as an
 * extern.  State machines, inputs, tables and every global the screens write are.
 */
#include "psx.h"

/* ---- EXE globals ------------------------------------------------------------------------------------------ */
#define mode_index        MEMS32(0x800674ec)
#define mode_substate     MEMS32(0x800674f0)
#define mode_stage        MEMS32(0x800674f4)
#define mode_step         MEMS32(0x800674f8)
#define skip_present      MEMS32(0x800615b4)  /* nonzero while a STR movie owns the display */
#define scene_kind        MEM16(0x800615b8)   /* 1 story/arcade, 2 versus, 3 practice, 4 dance view (set by the main menu) */
#define scene_next_mode   MEMS32(0x800693c8)  /* read by mode 31 */
#define scene_overlay     MEMS32(0x800693cc)  /* BIN1 DBI index read by mode 31 */
#define language          MEM8(0x80061498)    /* 0..4 = E F G I S */
#define frame_dt          MEMS16(0x80077540)  /* ticks since the previous frame (low half used) */
#define active_player     MEMS8_(0x80068782)
#define moveset_index(p)  MEMS32(0x80068770 + 4 * (p))
#define stage_id          MEMS16(0x80068752)
#define difficulty        MEMS8_(0x80068762)  /* 0 EASY, 1 NORMAL, 2 HARD */
#define hud_prompts_on    MEM32(0x80068768)
#define alt_song_flag     MEM8(0x800615d4)
#define mono_mode         MEM8(0x800615cc)
#define cd_volume         MEM8(0x80097a9a)
#define master_scale      MEMS16(0x80077658)
#define xa_channel        MEMS16(0x80097abc)  /* -1 when no XA channel is open */
#define record_flag_a     MEM8(0x80051c14)
#define record_flag_b     MEM8(0x80051c15)
#define record_cleared(i) MEM8(0x80051c18 + (i))
/* pad records: 8 bytes per port at 0x800687e8, +0 held word, +2 rising-edge word (d-pad bits 12-15, Start 0x800, Select 0x100,
 * face buttons 0x10..0x80: 0x40 Cross, 0x10 Triangle).  Port 1 is p = 0, port 2 is p = 1. */
#define PAD_HELD(p)       MEM16(0x800687e8 + 8 * (p))
#define PAD_EDGE(p)       MEM16(0x800687ea + 8 * (p))
#define PAD_UP    0x1000
#define PAD_RIGHT 0x2000
#define PAD_DOWN  0x4000
#define PAD_LEFT  0x8000
#define PAD_START 0x0800
#define PAD_SELECT 0x0100
#define PAD_CONFIRM 0x0840                    /* Start or Cross */
#define MEMS8_(a) (*(volatile s8 *)(uintptr_t)(a))

/* ---- overlay BSS (0x801a44c8..0x801a45a9) ------------------------------------------------------------------- */
#define logo_index        MEM16(0x801a4500)
#define title_blink       MEM16(0x801a45a0)
#define title_blink_on    MEM8(0x801a45a2)
#define title_dt          MEMS16(0x801a45a4)
#define title_fade        MEM16(0x801a45a6)
#define title_ready       MEM8(0x801a45a8)
#define menu_state        MEM8(0x801a44da)
#define menu_sub          MEM16(0x801a44dc)
#define menu_dt           MEMS16(0x801a44de)
#define menu_sfx          MEMS32(0x801a44e8)
#define menu_cleared      MEM16(0x801a44f4)
#define menu_any_cleared  MEM8(0x801a44f6)
#define menu_timeout      MEM8(0x801a44f7)
#define menu_one_pad      MEM8(0x801a44f8)
#define menu_bank         MEM8(0x801a44f9)
#define menu_cursor       MEMS16(0x801a44fc)
#define menu_hold         MEM16(0x801a44ec)
#define menu_hold_fast    MEM8(0x801a44f3)
#define opt_page          MEM16(0x801a4508)
#define opt_page_next     MEM16(0x801a450a)
#define opt_cursor_menu   MEMS16(0x801a4528)
#define opt_cursor_sound  MEMS16(0x801a452a)
#define opt_cursor_game   MEMS16(0x801a452c)
#define opt_edit_difficulty MEMS16(0x801a4538)
#define opt_edit_prompts  MEM16(0x801a453a)
#define opt_edit_alt_song MEM16(0x801a4548)
#define opt_edit_mono     MEM16(0x801a454a)
#define opt_edit_volume   MEM16(0x801a454c)
#define opt_edit_scale    MEMS16(0x801a4550)

/* ---- EXE functions used --------------------------------------------------------------------------------------- */
extern s32 sfx_play(u32 id, s32 a, s32 b, s32 c);             /* 0x80035204 */
extern void sfx_banks_free_from(u32 bank);
extern void gfx_state_init(void);                             /* 0x80034a18 */
extern void xa_fade_out(u32 ticks);                           /* 0x8003cc0c */
extern void xa_cue_channel(u32 channel);                      /* 0x8003caa4 */
extern void xa_open(u32 channel, u32 flags);
extern void movie_open(const char *path, void *buffer, u32 frames);   /* ov 0x800ac6d0 */
extern void movie_frame(void);                                /* ov 0x800aca20 */
extern void movie_close(void);                                /* ov 0x800acb50 */
extern void logo_draw(void);                                  /* ov 0x800a2de0 */
extern void card_save_ui(void);                               /* EXE 0x8002c1f8 */
extern void card_load_ui(void);                               /* EXE 0x8002ba80 */

/* ======================================================================================================== */
/* Modes 1-4: publisher logos and the opening movie.  mode_substate counts the logos.                       */

/* 0x800a2bac mode 1: load dfs1\m_logo.bpe (BPE), upload the five logo TIM pairs, start mode 2. */
void adver_mode1_logo_init(void)
{
#ifndef BUST_NTSC_U
	/* text_clear_all, music_reset, clock_mode = 0, display_set_size(0x200, 0x100), gfx_state_init; load + bpe_decode of
	 * "dfs1\\m_logo.bpe" at 0x800b0288; tex_table_load_hl(0x800ae5ec) */
#else
	/* text_clear_all, music_reset, clock_mode = 0, display_set_size(0x200, 0xf0) (NTSC; PAL 0x100), gfx_state_init; load + bpe_decode of
	 * "dfs1\\m_logo.bpe" at 0x800b0288; tex_table_load_hl(0x800ae5ec) */
#endif
	logo_index = 0;
	mode_substate = mode_stage = mode_step = 0;
	mode_index = 2;
}

#ifndef BUST_NTSC_U
/* 0x800a2de0 logo step: mode_stage 0 fade in (colour = 255 - step*255/50, 50 steps), 1 one tick, 2 hold 50 steps,
 * 3 fade out (50 steps).  After stage 3 the logo advances (mode_substate++, logo_index += 2).  Start skips the rest. */
#else
/* 0x800a2de0 logo step: mode_stage 0 fade in (colour = 255 - step*255/60, 60 steps), 1 one tick, 2 hold 60 steps,
 * 3 fade out (60 steps).  After stage 3 the logo advances (mode_substate++, logo_index += 2).
 * NTSC: 60-step stages and /60 fades (PAL 50, /50), the logo drawn on 240 lines, and no Start skip. */
#endif
void adver_logo_step(void)
{
	mode_step++;
	if (mode_stage == 1) {
		mode_stage = 2;
		mode_step = 0;
	} else if (mode_stage == 0) {
#ifndef BUST_NTSC_U
		if (mode_step > 0x31) {
#else
		if (mode_step > 0x3b) {
#endif
			mode_step = 0;
			mode_stage = 1;
		}
	} else if (mode_stage == 2) {
#ifndef BUST_NTSC_U
		if (mode_step > 0x31) {
#else
		if (mode_step > 0x3b) {
#endif
			mode_step = 0;
			mode_stage = 3;
		}
#ifndef BUST_NTSC_U
	} else if (mode_stage == 3 && mode_step > 0x31) {
#else
	} else if (mode_stage == 3 && mode_step > 0x3b) {
#endif
		mode_substate++;
		mode_stage = 0;
		mode_step = 0;
		logo_index += 2;
		return;
	}
	logo_draw();
#ifndef BUST_NTSC_U
	if ((PAD_EDGE(0) | PAD_EDGE(1)) & PAD_START) {
		mode_substate = 5;
		mode_stage = 0;
		mode_step = 0;
	}
#else
	/* NTSC: no Start test here (PAL: Start -> mode_substate 5, the logos are skipped) */
#endif
}

#ifndef BUST_NTSC_U
/* 0x800a2c88 mode 2: substates 0..4 are the five logos, 5 ends. */
#else
/* 0x800a2c88 mode 2.  NTSC: substate 0 plays a movie first (0x800a2d04, NTSC-U address 0x800a2ca0: adver_movie_open(.., .., 0x4d) and its
 * player; the logo movie STR\989STUDI.STR, inferred), substates 1..5 are the five logos, >= 6 ends
 * (PAL: 0..4 the logos, 5 ends; PAL keeps the movie step at 0x800a2d04 unreferenced). */
#endif
void adver_mode2_logo_update(void)
{
	/* fn_8003cc30(0); sfx_tick(); set_geom_screen_rt(); */
#ifndef BUST_NTSC_U
	if (mode_substate <= 4) {
#else
	if (mode_substate == 0) {
		/* fn_800a2ca0(): the movie, then the next substate */
	} else if (mode_substate <= 5) {
#endif
		adver_logo_step();
#ifndef BUST_NTSC_U
	} else if (mode_substate == 5) {
#else
	} else {
#endif
		/* 0x800a32ac */
		/* SetDispMask(0) */
		mode_substate = mode_stage = mode_step = 0;
		mode_index = 3;
	}
}

/* 0x800a32ec mode 3: open \STR\OPENING.STR;1 (0x259 frames) into 0x800b0288. */
void adver_mode3_movie_open(void)
{
	movie_open("\\STR\\OPENING.STR;1", (void *)0x800b0288, 0x259);
	mode_index = 4;
}

/* 0x800a3334 mode 4: play; Start or Cross (either port) closes the movie; skip_present drops to 0 at the end. */
void adver_mode4_movie_play(void)
{
	movie_frame();
	if (((PAD_EDGE(0) | PAD_EDGE(1)) & 0x840) != 0)
		movie_close();
	if (skip_present == 0)
		mode_index = 5;
}

/* ======================================================================================================== */
/* Modes 5-6: title.                                                                                         */

/* 0x800ad038 mode 5: load dfs1\title.dfs (DFS), upload TIMs, mode 6. */
void adver_mode5_title_init(void)
{
	title_blink = 0;
	title_blink_on = 1;
	title_fade = 0;
	title_ready = 0;
	mode_substate = 0;                         /* idle tick counter */
	mode_index = 6;
}

#ifndef BUST_NTSC_U
/* 0x800ad0f0 mode 6.  PUSH START (EXE string pointer table 0x80055810 by language) blinks every 0x1a ticks once the
 * fade-in (0x400 units, +0x20 per tick, 0x800ad2bc) is finished.  Start on either port: sfx 0x24, mode 9.
 * 0x5dc frames without input: mode 31 {next mode 7 (demo battle), overlay 0 (GAME)}. */
#else
/* 0x800ad0f0 mode 6.  PUSH START (EXE string pointer table 0x80055810 by language) blinks every 0x1a ticks once the
 * fade-in (0x400 units, +0x20 per tick, 0x800ad2bc) is finished.  Start on either port: sfx 0x24, mode 9.
 * 0x708 frames without input (NTSC; PAL 0x5dc): mode 31 {next mode 7 (demo battle), overlay 0 (GAME)}. */
#endif
void adver_mode6_title(void)
{
	mode_substate++;
	title_dt = frame_dt > 0 ? frame_dt : 1;
	if (title_ready == 1) {
		title_blink += title_dt;
#ifndef BUST_NTSC_U
		if (title_blink > 0x19) {
#else
		if (title_blink > 0x1f) {	/* NTSC: PAL 0x19 */
#endif
			title_blink = 0;
			title_blink_on ^= 1;
		}
		/* if (title_blink_on == 1) text_put_string(...) centred at x = 0x100 - width/2, y = 0xa0, font 2 palette 6 */
	}
	/* title_draw(): fade-in */
	if ((PAD_EDGE(0) | PAD_EDGE(1)) & PAD_START) {
		sfx_play(0x24, -1, -1, -1);
		mode_index = 9;
	}
#ifndef BUST_NTSC_U
	if (mode_substate > 0x5db) {
#else
	if (mode_substate > 0x707) {	/* NTSC: 1800 ticks (PAL 0x5db, 1500) */
#endif
		mode_substate = 0;
		mode_index = 0x1f;
		scene_overlay = 0;
		scene_next_mode = 7;
	}
}

/* ======================================================================================================== */
/* Modes 9-10: main menu (dfs1\modesel.dfs).                                                                  */

/* 0x8009d6f4 mode 9. */
void adver_mode9_menu_init(void)
{
	u32 i;

	/* load dfs1\modesel.dfs, sfx bank (entry 0), XA channel 0x1e + 2*language is opened */
	menu_sub = 0;
	mode_substate = 0;
	mode_index = 10;
	moveset_index(0) = 0;
	moveset_index(1) = 2;                      /* 0x80068774 */
	stage_id = 0;
	menu_cursor = 0;
	menu_cleared = 0;
	for (i = 0; i < 14; i++)
		menu_cleared += record_cleared(i);
	menu_any_cleared = menu_cleared != 0;      /* shows the fifth item */
	/* menu_one_pad = 0 only when both controller ids read "digital pad" (high byte 0x41, status 0) */
}

/* 0x8009da64: Up/Down, wraps in the visible items.  Item 1 (VS) is skipped while menu_one_pad == 1; the list has 4
 * items, 5 when any dancer is cleared.  Hold repeat: first after 20 ticks, then every 10. */
static void menu_move(int dir)
{
	int top = menu_any_cleared ? 5 : 4;

	menu_cursor += dir;
	if (menu_one_pad == 1 && menu_cursor == 1)
		menu_cursor = dir < 0 ? 0 : 2;
	if (menu_cursor < 0)
		menu_cursor = top - 1;
	if (menu_cursor >= top)
		menu_cursor = 0;
	sfx_play(0x101, -1, -1, -1);
}

void adver_menu_cursor(void)
{
	if (PAD_EDGE(0) & PAD_UP)
		menu_move(-1);
	if (PAD_EDGE(0) & PAD_DOWN)
		menu_move(1);
	/* auto repeat of the held Up/Down on either port: menu_hold += dt until 20 - 10*menu_hold_fast */
}

/* 0x8009ee7c: runs once the confirm voice (sfx 0x100) has ended (xa_channel == -1).  Table: cursor -> next mode, overlay,
 * scene_kind. */
void adver_menu_dispatch(void)
{
	if (xa_channel != -1)
		return;
	switch (menu_cursor) {
	case 0: scene_next_mode = 0xb; scene_overlay = 2; scene_kind = 1; mode_index = 0x1f; break;   /* 1P: SELECT */
	case 1: scene_next_mode = 0xf; scene_overlay = 3; scene_kind = 2; mode_index = 0x1f; break;   /* VS: SELECT2P */
	case 2: scene_next_mode = 0xb; scene_overlay = 2; scene_kind = 3; mode_index = 0x1f; break;   /* practice: SELECT */
	case 3: mode_index = 0x13; break;                                                              /* option, no reload */
	case 4: scene_next_mode = 0xb; scene_overlay = 2; scene_kind = 4; mode_index = 0x1f; break;   /* dance view: SELECT */
	}
}

/* 0x8009e52c: first Start/Cross rising edge on either port (port 1 wins) fixes active_player. */
void adver_menu_press(void)
{
	if (PAD_EDGE(0) & PAD_CONFIRM)
		active_player = 0;
	else if (PAD_EDGE(1) & PAD_CONFIRM)
		active_player = 1;
	else
		return;
	menu_sfx = sfx_play(0x100, -1, -1, -1);
	menu_sub++;
}

/* 0x8009efa4: the idle voice ended with no input. */
void adver_menu_timeout(void)
{
	mode_index = 0x1f;
	scene_overlay = 5;
	scene_next_mode = 5;
}

/* ======================================================================================================== */
/* Modes 27-28: ending movie.                                                                                */

extern const char *adver_end_movie_path[11];   /* 0x800ae2bc, stride 8: path pointer, then frame count */
extern u32 adver_end_movie_frames[11];

/* 0x8009d5c4 mode 27: dancers 0..10 have an ending movie (\STR\<NAME>_END.STR;1); 11..13 skip to the credits. */
void adver_mode27_end_open(void)
{
	s32 d = moveset_index(active_player);

	/* music_reset */
	if (d < 0xb) {
		movie_open(adver_end_movie_path[d], (void *)0x800b0288, adver_end_movie_frames[d]);
		mode_index = 0x1c;
		/* SetDispMask(1) */
	} else {
		mode_index = 0x1f;
		scene_overlay = 4;                  /* ENDING */
		scene_next_mode = 0x19;
	}
}

/* 0x8009d66c mode 28: Start of the ACTIVE player skips. */
void adver_mode28_end_play(void)
{
	movie_frame();
	if (PAD_EDGE(active_player) & PAD_START)
		movie_close();
	if (skip_present == 0) {
		mode_index = 0x1f;
		scene_overlay = 4;
		scene_next_mode = 0x19;
	}
}

/* ======================================================================================================== */
/* Modes 19-20: option screen (dfs1\option.dfs).  Pages: 0 menu, 1 SOUND, 2 GAME, 3 MEMORY CARD, 4 exit.        */

/* 0x800a339c mode 19: the edit copies start from the live settings. */
void adver_mode19_option_init(void)
{
	/* load option.dfs, sfx bank, xa_cue_channel(0xc), xa_open(0xc, 0); all option cursors and page = 0 */
	mode_stage = mode_substate = 0;
	mode_index = 0x14;
	opt_edit_alt_song = alt_song_flag;
	opt_edit_mono = mono_mode;
	opt_edit_volume = cd_volume;
	opt_edit_scale = master_scale;
	opt_edit_difficulty = difficulty;
	opt_edit_prompts = (u16)hud_prompts_on;
}

/* 0x800a4f28(rows): Up/Down on the page cursor with wrap (the cursor of the current page, g_801a4528 + 2*page). */
extern void option_vertical(volatile s16 *cursor, int rows);

/* 0x800a3898 page 0: 4 rows.  Start or Cross enters page = cursor + 1 and re-seeds the edit copies from the live
 * settings; Start+Select goes straight to page 4. */
void adver_option_page_menu(void)
{
	u16 e = PAD_EDGE(active_player);

	option_vertical(&opt_cursor_menu, 4);
	if ((e & PAD_START) && ((e | PAD_HELD(active_player)) & PAD_SELECT)) {
		opt_page = opt_page_next = 4;
		xa_fade_out(0x1e);
	} else if (e & PAD_CONFIRM) {
		opt_edit_alt_song = alt_song_flag;
		opt_edit_mono = mono_mode;
		opt_edit_volume = cd_volume;
		opt_edit_scale = master_scale;
		opt_edit_difficulty = difficulty;
		opt_edit_prompts = (u16)hud_prompts_on;
		opt_page = opt_page_next = opt_cursor_menu + 1;
		if (opt_page == 4)
			xa_fade_out(0x1e);
		sfx_play(0x100, -1, -1, -1);
	}
}

/* 0x800a80cc SOUND input (8 rows).  Row: 0 alt_song (2 values), 1 mono (2), 2 cd_volume (0..0x7f step 4), 3 test music
 * (12), 4 master_scale (0..0x1000 step 0x80), 5 test sfx (0x25), 6 DEFAULT, 7 OK.  Values are applied to the live
 * globals only on OK or Start+Select; Triangle just stops the test sound. */
void adver_sound_commit(void)
{
	mono_mode = (u8)opt_edit_mono;
	cd_volume = (u8)opt_edit_volume;
	alt_song_flag = (u8)opt_edit_alt_song;
	master_scale = opt_edit_scale;
}

void adver_sound_defaults(void)
{
	alt_song_flag = 0;
	opt_edit_alt_song = 0;
	mono_mode = 0;
	opt_edit_mono = 0;
	cd_volume = 0x7f;
	opt_edit_volume = 0x7f;
	master_scale = 0x1000;
	opt_edit_scale = 0x1000;
}

void adver_sound_confirm(void)
{
	u16 e = PAD_EDGE(active_player);

	if ((e & PAD_START) && ((e | PAD_HELD(active_player)) & PAD_SELECT)) {
		adver_sound_commit();
		opt_page = opt_page_next = 0;
	} else if (e & PAD_CONFIRM) {
		if (opt_cursor_sound == 6)
			adver_sound_defaults();
		else if (opt_cursor_sound == 7) {
			adver_sound_commit();
			opt_page = opt_page_next = 0;
		}
		/* rows 3 and 5 start the test music / test sfx */
	}
}

/* 0x800a877c GAME: row 0 difficulty (3 values), row 1 hud_prompts_on (2), row 2 OK.  Start+Select or OK commits. */
void adver_option_page_game(void)
{
	u16 e = PAD_EDGE(active_player);

	option_vertical(&opt_cursor_game, 3);
	if (((e & PAD_START) && ((e | PAD_HELD(active_player)) & PAD_SELECT)) ||
	    (opt_cursor_game == 2 && (e & PAD_CONFIRM))) {
		opt_page = opt_page_next = 0;
		difficulty = (s8)opt_edit_difficulty;
		hud_prompts_on = opt_edit_prompts;
		sfx_play(0x100, -1, -1, -1);
	}
}

/* 0x800a9ef0 MEMORY CARD page: mode_stage 0 menu (0 SAVE -> 1, 1 LOAD -> 2, 2 back), 1 card_save_ui, 2 card_load_ui. */
void adver_option_page_card(void)
{
	switch (mode_stage) {
	case 0: break;                              /* 0x800aa278 */
	case 1: card_save_ui(); break;
	case 2: card_load_ui(); break;
	}
}

/* 0x800aabdc page 4: wait for the leaving voice, then back to the main menu. */
void adver_option_page_exit(void)
{
	/* only when the leaving voice slot (sfx handle at 0x801a450c) has ended and xa_channel == -1 */
	if (xa_channel == -1) {
		sfx_banks_free_from(MEM8(0x801a4556));
		mode_index = 9;
	}
}
