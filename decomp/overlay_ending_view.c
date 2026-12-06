/*
 * overlay_ending_view.c - ENDING.DBI (modes 25/26, the credits) and the VIEW.DBI hooks of the Dance View (modes 23/24).
 * Overlay-local addresses (rows `ENDING@` / `VIEW@` of decomp/symbols/overlay_stage.tsv).  Drawing is not reconstructed.
 * See .claude/docs/decomp/overlay_ending.md and .claude/docs/decomp/overlay_view.md.
 */
#include "psx.h"

#define mode_index        MEMS32(0x800674ec)
#define scene_next_mode   MEMS32(0x800693c8)
#define scene_overlay     MEMS32(0x800693cc)
#define frame_dt          MEMS32(0x80077540)
#define xa_channel        MEMS16(0x80097abc)
#define active_player     (*(volatile s8 *)(uintptr_t)0x80068782)
#define moveset_index(p)  MEMS32(0x80068770 + 4 * (p))
#define alt_costume(p)    MEM8(0x80068754 + (p))
#define alt_song_flag     MEM8(0x800615d4)
#define PAD_EDGE(p)       MEM16(0x800687ea + 8 * (p))

/* ---- ENDING ------------------------------------------------------------------------------------------ */
#define ending_page       MEMS32(0x80193160)   /* 0..12 */
#ifndef BUST_NTSC_U
#define ending_page_time  MEMS32(0x80193164)   /* ticks in the page, 0x226 per page */
#else
#define ending_page_time  MEMS32(0x80193164)   /* ticks in the page, 0x294 per page (NTSC; PAL 0x226) */
#endif
#define ending_total_time MEMS32(0x80193168)   /* credit scroll clock */
#ifndef BUST_NTSC_U
#define ending_scroll_end MEMS32(0x8019316c)   /* set once ending_total_time > 0x186c */
#else
#define ending_scroll_end MEMS32(0x8019316c)   /* set once ending_total_time > 0x1d9c (NTSC; PAL 0x186c) */
#endif

/* 0x8009ddb4 mode 25: loads dfs1\ending.bpe to 0x8009ef20 (BPE), uploads two TIM tables, starts music 0xf. */
void ending_mode25_init(void)
{
	ending_page = ending_page_time = ending_total_time = ending_scroll_end = 0;
	mode_index = 0x1a;
}

/* 0x8009deb0 mode 26. */
void ending_mode26_update(void)
{
	ending_page_time += frame_dt;
#ifndef BUST_NTSC_U
	if (ending_page_time > 0x225 && ending_page < 0xc) {
		ending_page_time -= 0x226;
#else
	if (ending_page_time > 0x293 && ending_page < 0xc) {	/* NTSC: PAL 0x225 */
		ending_page_time -= 0x294;	/* NTSC: PAL 0x226 */
#endif
		ending_page++;                       /* pages 2..10 also retire a picture slot (0x8004d0d8) */
	}
	if (ending_scroll_end == 0) {
		ending_total_time += frame_dt;
#ifndef BUST_NTSC_U
		if (ending_total_time > 0x186c)
#else
		if (ending_total_time > 0x1d9c)	/* NTSC: PAL 0x186c */
#endif
			ending_scroll_end = 1;
	}
#ifndef BUST_NTSC_U
	/* picture fade: t < 50: 128*t/50; 50..499: 128; t >= 500: 128*(0x226 - t)/50 */
	/* ending_text_draw(0x8009e71c, 0xa2, 0x100 - ending_total_time) */
#else
	/* picture fade: t < 60: 128*t/60; 60..599: 128; t >= 600: 128*(0x294 - t)/60 (NTSC; PAL 50, 500, 0x226, /50) */
	/* ending_text_draw(0x8009e71c, 0xa2, 0xf0 - ending_total_time) (NTSC; PAL 0x100 - t) */
#endif
	if (xa_channel == -1 || (PAD_EDGE(active_player) & 0x800)) {
		/* SetDispMask(0) */
		mode_index = 0x1f;
		scene_overlay = 5;
		scene_next_mode = 5;
	}
}

/* ---- VIEW hooks ---------------------------------------------------------------------------------------- */

/* 0x8009f58c: loader arguments of the Dance View dancer.  `loader` is the 0x80097a74.. argument block. */
void view_init_hook(void)
{
	volatile u8 *char_a = (volatile u8 *)(uintptr_t)0x80097a84;     /* port 0 dancer (+0x10 = costume B) */
	volatile u8 *char_b = (volatile u8 *)(uintptr_t)0x80097a85;
	volatile u8 *stage = (volatile u8 *)(uintptr_t)0x80097a78;
	u8 s;

	/* 0x8001d110(0x800db210, 0x800e6210): decompress the character archive */
	if (active_player == 0) {
		*char_a = (u8)moveset_index(0) + (alt_costume(0) == 1 ? 0x10 : 0);
		*char_b = 0xff;
	} else {
		*char_b = (u8)moveset_index(1) + (alt_costume(1) == 1 ? 0x10 : 0);
		*char_a = 0xff;
	}
	s = (u8)moveset_index(active_player);
	if (s == 12)
		s = 5;
	else if (s == 13)
		s = 3;
	*stage = s;
	MEM32(0x80097a7c) = 0x800e6210;
	MEM32(0x80097a80) = 0x80160340;
	MEM32(0x80097a74) = 0x8009ff30;
	/* fn_8003af7c(0): start the loader */
}

/* 0x8009d28c: aim the camera angles at point p (relative to the camera position 0x80061470..78). */
extern s32 atan2_fix(s32 y, s32 x);                  /* 0x8004c5b0 */
extern s32 sqrt_fix(s32 v);                          /* 0x8004a5e0 */
void view_look_at(const s32 *p)
{
	s32 dx = p[0] - MEMS32(0x80061470);
	s32 dy = p[1] - MEMS32(0x80061474);
	s32 dz = p[2] - MEMS32(0x80061478);

	MEMS16(0x80061468) = (s16)-atan2_fix(dy, sqrt_fix(dx * dx + dz * dz));
	MEMS16(0x8006146a) = (s16)(0x400 - (s16)atan2_fix(dz, dx));
	MEMS16(0x8006146c) = 0x800;
}
