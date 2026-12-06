/* hud_art.h — the HUD's label sprites, cut from the common sheet.
 *
 * The round banner and the continue countdown are `hud_sprite` calls whose
 * texture page and palette come from the "kyotu20" entry of the EXE's table at
 * `0x8005904c` (the clut is that entry's clut id + 0x180, i.e. its CLUT row 6):
 * sub-entry 3 of DFS1/G_COMM_<lang>.DFS, a 256x256 4bpp page at VRAM (576,256)
 * with a 16x7 CLUT. The rectangles are EXE tables (English = language 0).
 * See .claude/docs/mechanics/FrontEnd.md, "Battle banners".
 */
#ifndef BUST_APP_HUD_ART_H
#define BUST_APP_HUD_ART_H

#include "../game/exe.h"
#include "../game/roster.h"
#include "battle.h"
#include "scene.h"
#include "settings.h"

enum { BUST_HUD_ART_CLUT_ROW = 6 };

typedef struct bust_hud_art {
	u32 tex;                 /* 0 when the sheet is not there */
	u8 combo_glyph[7][4];    /* {u, v, w, h}[7] at 0x80054e04: the combo number / big-combo sprites */
	/* The banners, {u, v, w, h} for language 0 (hud_banner_* 0x80026c5c..0x800272bc, hud_name_banner's word) */
	u8 b_draw[4], b_over[4], b_lose[4], b_ready[4], b_go[4], b_wins[4];
	u32 tex_lvl;             /* the same page with kyotu13's palette: the level plates */
	u32 tex_no_pad;          /* the pause's picture while no pad is connected (the art set's no_pad), its size */
	int no_pad_w, no_pad_h;
	s8 stock_frame[4];       /* the stock icon's frame per beat of the bar (0x80054d94) */
	u32 tex_btn;             /* kyotu00's page with kyotu12's palette: the prompt icons and beat markers */
	u32 tex_fx;              /* kyotu00's page with kyotu10's palette: the orbit, the rising puffs and the flash (bust_fx_sprite.pal) */
	/* the countdown (hud_countdown 0x80027474) */
	u8 cd_label[3];          /* u, v, w; height 0x11 */
	u8 cd_digit_v, cd_digit_u[10], cd_digit_w[10];
	u8 cd_digit_v_low;   /* the Japanese countdown: digits 0..7 on this row, 8 and 9 on cd_digit_v (0: one row) */
	/* the dancers' name sprites: entry 1 of each dancer's texture DFS (4bpp, 18 rows), 0 when absent */
	/* the result banner's name (hud_name_banner 0x80027794): a strip of the dancer's material page, by the EXE's 5-byte
	 * entries at 0x80054ed8 { u, v, material, palette row, width } (material k is the texture file's entry k + 3: the RAM's
	 * material descriptors against the pages' VRAM places), 17 rows */
	u32 name_tex[BUST_ROSTER_MAX];
	u16 name_w[BUST_ROSTER_MAX];
	u8 name_u[BUST_ROSTER_MAX], name_v[BUST_ROSTER_MAX], name_row[BUST_ROSTER_MAX];
	/* the round banner (hud_round_banner 0x80027adc) */
	u8 rb_label[4];          /* u, v, w, h */
	u8 rb_digit_v, rb_digit_u[10], rb_digit_w[10];
	/* the port's banner letters: cut from the sheet's words (READY, DRAW, GO!, GAME OVER, WINS!, YOU LOSE, STAGE,
	 * CONTINUE ?) at their shared outline columns; letter_w[c - 'A'] = 0 when no word has it (bust_hud_art_word) */
	u8 letter_u[26], letter_v[26], letter_w[26];
} bust_hud_art;

/* Reads the tables from the EXE and the sheet from the disc (language 0 = English). */
void bust_hud_art_load(bust_hud_art *a, bust_assets *assets, bust_renderer *r);
void bust_hud_art_free(bust_hud_art *a, bust_renderer *r);

/* kyotu00's page with kyotu12's palette (the stock icons: frame f at u 0x18 f, v 0xf0, 0x16 x 0xd, frame 1 0x10 high; row
 * 0xc lit, 0xd the turn's dimmed), for screens outside the battle; 0 without the disc's file. */
u32 bust_hud_art_icon_page(bust_assets *assets, bust_renderer *r);
/* The same page with kyotu10's palette (the effects' sprites: the chick at (0x28, 0x38), 16 x 16, row 6). */
u32 bust_hud_art_fx_page(bust_assets *assets, bust_renderer *r);

/* The width of `text` (capitals and spaces) set in the banner letters, or -1 when a letter is missing. */
int bust_hud_art_word_width(bust_hud_art const *a, char const *text);
bool bust_hud_art_ready(bust_hud_art const *a);
/* The width in pixels of dancer `m`'s name sprite, 0 when it did not load. */
int bust_hud_art_name_width(bust_hud_art const *a, int m);

/* One prompt row (hud_prompt_row 0x80023744) of battle side `side`: `steps` are the row's step bytes, `x` its left edge
 * before the right-alignment, `y` the row's y; `clut_btn` / `clut_dir` the palette rows (0 lit, 1 not); the first `done`
 * steps dimmed (the port's ENTERED STEPS; 0 the original's row). */
void bust_hud_art_prompt_row(bust_hud_art const *a, bust_renderer *r, int side, u8 const *steps, int len, int x, int y,
	int clut_btn, int clut_dir, int done);
/* The six beat markers (hud_beat_markers 0x80023c28) at (x, y). */
/* `off`: the row's disabled look (practice's freeze beat): every marker in the plain row, the confirm's too */
void bust_hud_art_markers(bust_hud_art const *a, bust_renderer *r, int x, int y, int hi, int hi5, bool off);

/* The "<name> WINS!" banner's layout (hud_name_banner 0x80027794): the word sprite follows a name of
 * `name_width` pixels, the pair centred; `*name_x` / `*wins_x` are in the 512-wide console frame. */
void bust_hud_art_wins_layout(bust_hud_art const *a, int name_width, int *name_x, int *wins_x);

/* The dancers' spark-burst effects (game/fx.h): each sprite is a world point projected through the scene's camera and
 * drawn as a billboard (half-size `w * scale * 0x20 / 5 / otz` by `h * scale * 4 / otz`, otz = view depth / 4, billboard_core),
 * additive. Between bust_gfx_begin and bust_gfx_end, after the scene. */
void bust_hud_art_draw_fx(bust_hud_art const *a, bust_renderer *r, bust_scene const *scene, bust_battle_state const *battle);

void bust_hud_art_draw_fx_rings(bust_renderer *r, bust_scene const *scene, bust_battle_state const *battle);
/* The pause's no-pad picture (pause_menu 0x80025af4 with no digital pad): whole, centred on x 256, its top at pause.no_pad's y. */
void bust_hud_art_draw_no_pad(bust_hud_art const *a, bust_renderer *r);

/* Submits the banners the battle shows now (call between bust_gfx_begin and bust_gfx_end). */
void bust_hud_art_draw(bust_hud_art const *a, bust_renderer *r, bust_battle_state const *battle,
	bust_settings const *settings);

/* For a screen outside the battle (the manual's figures): an attack icon at (x, y) of the frame, lit or the dimmed row's;
 * player 1's level plate at `level` (0..6). */
void bust_hud_art_stock_icon(bust_hud_art const *a, bust_renderer *r, int x, int y, bool lit);
void bust_hud_art_level_plate(bust_hud_art const *a, bust_renderer *r, int x, int y, int level);

/* The continue countdown's digit `n` (0..9) alone, centred at the intro banners' place: the Tutorial's count back into the
 * round. False without the sheet. */
bool bust_hud_art_draw_count(bust_hud_art const *a, bust_renderer *r, int n);

/* One 0x16 x 0xd icon of the prompt page (`tex_btn`) at (x, y) of the frame, texel (u, v), palette row `row`. */
void bust_hud_art_icon(bust_hud_art const *a, bust_renderer *r, int x, int y, int u, int v, int row);

#endif
