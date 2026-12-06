/* practice_screen.h — practice's two screens as the EXE draws them (decomp/e_8002f628_practice_mode.c):
 * practice_level_select `0x80033bb0` and result_screen `0x800340f8`. Text in the EXE's font 2, palette 0, at the English
 * column of the per-language x tables; the level arrows are the HUD's direction icons; the result's choice is the blue
 * tile of the pause menu. The layout and the strings are read from the EXE (defaults without it). */
#ifndef BUST_APP_PRACTICE_SCREEN_H
#define BUST_APP_PRACTICE_SCREEN_H

#include "../game/exe.h"
#include "../gfx/gfx.h"
#include "ascifont.h"
#include "battle.h"
#include "hud_art.h"

typedef struct {
	int practice_x, select_x, result_x, retry_x, quit_x, sel_w;   /* 0x80055a50 / 5c / 68 / 74 / 80 / 8c [language 0] */
	char practice[24], select[32], result[16], dance_score[24], dance_rate[24], finish[24], total[24], retry[16], quit[16];
	/* the play's texts: beat_bar_hud, level_up_banner, hud_status */
	int lu_x[2], maxlv_x, great_x[2], msg_x[3];   /* 0x80055a0c [lang + 8 p], 0x80055a2c, 0x80055a3c [5 p], 0x800559e8 / f4 / 0x80055a00 */
	char level[16], points[16], rest[24], level_up[16], max_level[16], great[16], msg[3][16];
} bust_practice_screen;

void bust_practice_screen_init(bust_practice_screen *s, bust_exe const *exe);
/* The level select: PRACTICE (y 0x3a), SELECT START LEVEL (y 0x58), the level `level + 1` at (0xf8, 0x6c), the right arrow
 * (x 0x114) while level + 1 < 7 and the left one (x 0xd6) while level + 1 > 1, at y 0x6a. Between bust_gfx_begin / end. */
void bust_practice_screen_draw_level(bust_practice_screen const *s, bust_renderer *r, bust_ascifont const *font,
	bust_hud_art const *hud, int level);
/* The result: RESULT (y 0x30), the four rows at x 0x32 with their values at 0x180 (y 0x53, 0x67, 0x7b, 0xa3), the blue
 * tile on the choice (0 RETRY, 1 QUIT) at y 200 and the two words at y 0xcb. */
void bust_practice_screen_draw_result(bust_practice_screen const *s, bust_renderer *r, bust_ascifont const *font,
	int score, int rate, int finish, int total, int choice);

/* The dance's HUD of practice (mode22_run, phase 2): the beat bar of the active player (x p * 0x100 + 0x32, y 0x80), LEVEL /
 * POINTS / REST BEATS on the other side, the turn's message (font 1, y 0xc2) and the LEVEL UP / MAX LEVEL banner (palette 4). */
/* The play's beat bar alone (beat_bar_hud 0x80032964), `dy` lines below its place: the Tutorial's, a prompt row lower. */
void bust_practice_screen_draw_bar(bust_renderer *r, bust_battle_state const *b, int dy);
void bust_practice_screen_draw_play(bust_practice_screen const *s, bust_renderer *r, bust_ascifont const *font,
	bust_battle_state const *b);

#endif
