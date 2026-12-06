/*
 * f_8003586c_view_xa.c - the view-mode update/init (0x8003c3a8, 0x8003c73c) and
 * the CD-XA music opener (0x8003c7bc-0x8003c8d4).
 *
 *   0x8003c3a8 view_mode_update   mode 0x18 per-frame: finish the scene load, then a CANCEL / QUIT dialog on Start
 *   0x8003c73c view_mode_init     its init: prepare the display, start the load (0x80097a88 = 1), select mode 0x18
 *   0x8003c7bc xa_init            wait for the drive, locate the five DANCEXA?.XA files, reset the player, volume 0x7f
 *   0x8003c86c music_reset        stop the music and clear the XA bookkeeping
 *   0x8003c8d4 xa_open            open music channel (channel >> 3 = file, channel & 7 = interleave class)
 *
 * Check: cc -std=c11 -fsyntax-only -Wall -Idecomp decomp/f_8003586c_view_xa.c
 */
#include "types.h"

/* ---- globals ------------------------------------------------------------- */
#define MODE			MEM32(0x800674ec)
#define DISPLAY_MODE		MEM32(0x80067400)
#define FONT			MEM16(0x80068458)
#define PALETTE			MEM16(0x8006845a)
#define CLEAR_BG		MEM32(0x800615c8)
#define LANGUAGE		MEM8(0x80061498)
#define ACTIVE_PLAYER		MEM8(0x80068782)
#define OT_HEAD			MEM32(0x8007753c)
#define LOAD_STATE_B		MEM32(0x800693c8)
#define LOAD_STATE_C		MEM8(0x800693cc)
#define LOADING			MEM8(0x80097a88)	/* 1 while loading_screen_step() is still running */
#define DLG_CURSOR		MEM8(0x80097a89)	/* 0 = first line (CANCEL), 1 = second line (QUIT) */
#define DLG_STATE		MEM8(0x80097a8a)	/* 0 closed, 1 open, 2 QUIT chosen */

/* Per-language placement of the two dialog lines and the highlight (u16[5] each). */
#define DLG_X_LINE0		0x80059c08u
#define DLG_X_LINE1		0x80059c14u
#define DLG_W			0x80059c20u
#define TBL_CANCEL		0x80055598u	/* char *[5] */
#define TBL_QUIT		0x800555acu	/* char *[5] */
#define TEXT_ROW0_X		MEM16(0x8006752c)	/* pixel x of text row 0 */
#define TEXT_ROW0_Y		MEM16(0x8006752e)
#define TEXT_ROW1_X		MEM16(0x800675ac)	/* text row struct stride is 0x80 */
#define TEXT_ROW1_Y		MEM16(0x800675ae)

/* pad_state[p]: held @+0, newly pressed @+2, stride 8 at 0x800687e8. */
#define PAD_RISE(p)		MEM16(0x800687eau + (p) * 8u)

/* XA music driver state. */
#define XA_LOC_TBL		0x80097aa0u	/* CdlLOC (4 bytes) per XA file */
#define CD_VOLUME		MEM8(0x80097a9a)
#define XA_FLAGS		MEM16(0x80097ab4)	/* bit 0: stop at end (no loop) */
#define XA_POSITION		MEM32(0x80097ab8)	/* packed MSF (minute<<16 | second<<8 | sector) of the song start */
#define XA_CHANNEL		MEMS16(0x80097abc)	/* -1 = nothing open */
#define MUSIC_CLOCK		MEM32(0x80097ac0)
#define XA_POSITION_COPY	MEM32(0x80097ac4)
#define XA_INTERLEAVE		MEM8(0x80097ac8)	/* channel & 7 */
#define XA_FILE_NAMES		0x80059c2cu	/* char *[5]: "\XA\DANCEXA{1..5}.XA;1" */

enum {
	PAD_UP = 0x1000, PAD_DOWN = 0x4000, PAD_START = 0x0800, PAD_CONFIRM = 0x0840,
	SFX_MENU_MOVE = 0x1f, SFX_MENU_OPEN = 0x23, SFX_MENU_SELECT = 0x24,
	DLG_CLOSED = 0, DLG_OPEN = 1, DLG_QUIT = 2,
	CD_CMD_MUTE = 0x0b, CD_CMD_DEMUTE = 0x0c, CD_CMD_SETFILTER = 0x0d, CD_CMD_SETMODE = 0x0e,
	CD_CMD_READS = 0x1b,
	CD_MODE_XA_DOUBLE = 200,	/* 0xc8: double speed | XA-ADPCM | 2340-byte sectors */
	XA_FILES = 5,
	XA_CHANNELS = 0x28,
	XA_NONE = 0xffff,
	MODE_VIEW = 0x18,
	MODE_NEXT = 0x1f
};

/* ---- externs -------------------------------------------------------------- */
extern void set_geom_screen_rt(void);			/* 0x800348a8 */
extern void fn_80034fc8(void);
extern void fn_80034a18(void);
extern void fn_80034e9c(s32 handle);
extern s32  fn_80035204(s32 id, s32 a, s32 b, s32 c);
extern void text_clear_all(void);			/* 0x8001e9dc */
extern void text_put_string(s32 col, s32 row, const char *str);	/* 0x8001ea68 */
extern void fn_8001de18(s32 w, s32 h);
extern u32  loading_screen_step(s32 run);		/* 0x8003af7c */
extern void tile_draw(const u16 *rect, const u8 *color, u32 *ot_head);	/* 0x800377f8 */
extern void fn_8003ca3c(void);				/* music/XA stop (g_8003ca3c range) */
extern void fn_8003cb14(s32 volume);			/* music volume set (g range) */
extern void fn_8004cd94(s32 a);				/* SetDispMask-like */
extern s32  fn_80045a50(void);				/* CD drive-ready poll */
extern s32  fn_80047a90(void *cdl_file, const char *name);	/* CdSearchFile */
extern s32  fn_80045d4c(s32 cmd, const void *param, void *result);	/* CdControl-family, fire-and-forget */
extern s32  fn_80045fbc(s32 cmd, const void *param, void *result);	/* CdControl-family, nonzero = accepted */
/* Overlay functions of the view mode (beyond the EXE image). */
extern void overlay_view_frame(void);			/* 0x8009d348, called once per frame while no load is pending */
extern void overlay_view_load_done(void);		/* 0x8009f6ac, called when the load has finished */
extern void overlay_view_init(void);			/* 0x8009f58c, called by the mode init */
void music_reset(void);					/* 0x8003c86c, defined below */

/* ---- 0x8003c3a8 view_mode_update ------------------------------------------ */

/*
 * While LOADING, step the scene loader until it reports done (0) and then call the overlay's
 * "load done" hook.  Afterwards: call the overlay's per-frame hook, and drive the dialog:
 *   closed -> Start (0x800 of the ACTIVE player's newly-pressed bits) opens it (cursor 0, sfx 0x23);
 *   open   -> Up/Down move the cursor (sfx 0x1f on change); the dialog is two text lines (CANCEL, QUIT)
 *             with a blue highlight tile and a grey dimming tile (semi-transparent) behind them;
 *             Start/Cross: on CANCEL close (sfx 0x24), on QUIT set state 2.
 * State 2 stops the music, closes bank 1, blanks the scene and selects mode 0x1f.
 */
void view_mode_update(void)
{
	set_geom_screen_rt();
	fn_80034fc8();

	if (LOADING != 0) {
		if (loading_screen_step(1) == 0) {
			overlay_view_load_done();
			LOADING = 0;
		}
		return;
	}

	overlay_view_frame();
	{
		u32 pressed = PAD_RISE(ACTIVE_PLAYER);

		if (DLG_STATE == DLG_OPEN) {
			u8 old = DLG_CURSOR;
			u32 lang = LANGUAGE;
			u16 rect[4];
			u8 color[4];

			if (pressed & PAD_UP)
				DLG_CURSOR = 0;
			if (pressed & PAD_DOWN)
				DLG_CURSOR = 1;
			if (old != DLG_CURSOR)
				fn_80035204(SFX_MENU_MOVE, -1, -1, -1);

			TEXT_ROW0_X = MEM16(DLG_X_LINE0 + lang * 2);
#ifndef BUST_NTSC_U
			TEXT_ROW0_Y = 0x58;
#else
			TEXT_ROW0_Y = 0x50;	/* NTSC: PAL 0x58 */
#endif
			FONT = 2;
			PALETTE = 0;
			text_put_string(0, 0, (const char *)(uintptr_t)MEM32(TBL_CANCEL + lang * 4));
			FONT = 2;
			PALETTE = 0;
			TEXT_ROW1_X = MEM16(DLG_X_LINE1 + lang * 2);
#ifndef BUST_NTSC_U
			TEXT_ROW1_Y = 0x6c;
#else
			TEXT_ROW1_Y = 0x64;	/* NTSC: PAL 0x6c */
#endif
			text_put_string(0, 1, (const char *)(uintptr_t)MEM32(TBL_QUIT + lang * 4));

			/* highlight tile on the chosen line: blue, semi-transparent (abr 0) */
			color[0] = 0; color[1] = 0; color[2] = 0xff; color[3] = 0;
			rect[0] = MEM16(DLG_X_LINE0 + lang * 2) - 4;
#ifndef BUST_NTSC_U
			rect[1] = (u16)(DLG_CURSOR * 0x14 + 0x55);
#else
			rect[1] = (u16)(DLG_CURSOR * 0x14 + 0x4d);	/* NTSC: PAL 0x55 */
#endif
			rect[2] = MEM16(DLG_W + lang * 2) + 8;
			rect[3] = 0xf;
			tile_draw(rect, color, (u32 *)(uintptr_t)OT_HEAD);
			/* dimming panel behind both lines: grey, semi-transparent (abr 2) */
			color[0] = 0xc4; color[1] = 0xc4; color[2] = 0xc4; color[3] = 2;
			rect[0] = MEM16(DLG_X_LINE0 + lang * 2) - 8;
#ifndef BUST_NTSC_U
			rect[1] = 0x4e;
#else
			rect[1] = 0x46;	/* NTSC: PAL 0x4e */
#endif
			rect[2] = MEM16(DLG_W + lang * 2) + 0x10;
			rect[3] = 0x32;
			tile_draw(rect, color, (u32 *)(uintptr_t)OT_HEAD);

			if ((pressed & PAD_CONFIRM) != 0) {
				if (DLG_CURSOR == 0) {
					fn_80035204(SFX_MENU_SELECT, -1, -1, -1);
					DLG_STATE = DLG_CLOSED;
				} else {
					DLG_STATE = DLG_QUIT;
				}
			}
		} else if (DLG_STATE == DLG_CLOSED && (PAD_RISE(ACTIVE_PLAYER) & PAD_START) != 0) {
			DLG_CURSOR = 0;
			DLG_STATE = DLG_OPEN;
			fn_80035204(SFX_MENU_OPEN, -1, -1, -1);
		}
	}

	if (DLG_STATE > DLG_OPEN) {
		fn_8003ca3c();
		fn_80034e9c(1);
		fn_80035204(SFX_MENU_SELECT, -1, -1, -1);
		CLEAR_BG = 1;
		MODE = MODE_NEXT;
		LOAD_STATE_C = 5;
		LOAD_STATE_B = 5;
		fn_8004cd94(0);
	}
}

/* ---- 0x8003c73c view_mode_init -------------------------------------------- */

#ifndef BUST_NTSC_U
/* display mode 2, 512x256, music reset, font 2 / palette 0, overlay init, start the load, select mode 0x18. */
#else
/* display mode 2, 512x240, music reset, font 2 / palette 0, overlay init, start the load, select mode 0x18. */
#endif
void view_mode_init(void)
{
	DISPLAY_MODE = 2;
#ifndef BUST_NTSC_U
	fn_8001de18(0x200, 0x100);
#else
	fn_8001de18(0x200, 0xf0);	/* NTSC: PAL 0x100 */
#endif
	music_reset();
	FONT = 2;
	PALETTE = 0;
	text_clear_all();
	fn_80034a18();
	overlay_view_init();
	LOADING = 1;
	MODE = MODE_VIEW;
	DLG_STATE = DLG_CLOSED;
}

/* ---- 0x8003c7bc xa_init ---------------------------------------------------- */

/*
 * Wait for the CD to become ready (fn_80045a50 != 0), then look up each of the five music files by
 * name and store the first word of its CdlFILE (the CdlLOC start position) in XA_LOC_TBL[i], retrying
 * until the search succeeds (result not 0 or -1).  Then music_reset(), CD_VOLUME = 0x7f and set the volume.
 */
u32 xa_init(void)
{
	u32 loc[6];	/* CdlFILE: pos[4], size, name... (only pos is kept) */
	s32 r;
	u32 i;

	do {
		r = fn_80045a50();
	} while (r == 0);
	for (i = 0; i < XA_FILES; i++) {
		do {
			r = fn_80047a90(loc, (const char *)(uintptr_t)MEM32(XA_FILE_NAMES + i * 4u));
		} while ((u32)(r + 1) < 2);
		MEM32(XA_LOC_TBL + i * 4u) = loc[0];
	}
	music_reset();
	CD_VOLUME = 0x7f;
	fn_8003cb14(0x7f);
	return 0;
}

/* ---- 0x8003c86c music_reset ------------------------------------------------ */

/* Stop the music, mark no channel open, zero the clock, and Mute the CD. */
void music_reset(void)
{
	fn_8003ca3c();
	XA_CHANNEL = (s16)XA_NONE;
	XA_FLAGS = 0;
	MUSIC_CLOCK = 0;
	XA_INTERLEAVE = 0;
	XA_POSITION_COPY = 0xffffffffu;
	XA_POSITION = 0xffffffffu;
	fn_80045d4c(CD_CMD_MUTE, 0, 0);
}

/* ---- 0x8003c8d4 xa_open ----------------------------------------------------- */

/*
 * Open music channel 0..0x27 (flag bit 0: stop at the end instead of looping).  Refuses (-1) when the
 * channel is out of range or one is already open.  Sequence: Mute; Setfilter(file 1, channel = channel & 7);
 * Setmode(0xc8); ReadS at the song file's start position (retried until accepted); Demute.  Publishes the
 * channel, the flag, resets the clock and records the file's start position (minute, second, sector) packed
 * as minute<<16 | second<<8 | sector.  Returns 0 on success.
 */
u32 xa_open(s32 channel, u16 flags)
{
	u8 filter[2];
	u8 mode;
	u32 loc_off;
	s32 accepted;

	if (channel >= XA_CHANNELS)
		return 0xffffffffu;
	if (XA_CHANNEL != -1)
		return 0xffffffffu;

	fn_80045d4c(CD_CMD_MUTE, 0, 0);
	filter[0] = 1;			/* XA file number */
	XA_INTERLEAVE = (u8)(channel - (channel / 8) * 8);	/* channel & 7 (channel >= 0 here) */
	filter[1] = XA_INTERLEAVE;
	fn_80045fbc(CD_CMD_SETFILTER, filter, 0);
	mode = CD_MODE_XA_DOUBLE;
	fn_80045fbc(CD_CMD_SETMODE, &mode, 0);
	loc_off = (u32)(channel / 8) * 4u;
	do {
		accepted = fn_80045fbc(CD_CMD_READS, (const void *)(uintptr_t)(XA_LOC_TBL + loc_off), 0);
	} while (accepted == 0);
	fn_80045d4c(CD_CMD_DEMUTE, 0, 0);
	XA_CHANNEL = (s16)channel;
	XA_FLAGS = flags & 1;
	MUSIC_CLOCK = 0;
	XA_POSITION = (u32)MEM8(XA_LOC_TBL + loc_off + 2) + (u32)MEM8(XA_LOC_TBL + loc_off + 1) * 0x100u +
		      (u32)MEM8(XA_LOC_TBL + loc_off) * 0x10000u;
	XA_POSITION_COPY = XA_POSITION;
	return 0;
}
