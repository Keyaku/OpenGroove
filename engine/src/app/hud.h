/* hud.h — the heads-up display: the score, the enthusiasm gauge, and the
 * prompt arrows.
 *
 * The font is a built-in 5x7 bitmap. The disc's own font (DFS1/ASCIFONT.DFS) is drawn by app/ascifont.h (the Dance View's
 * menu); the HUD keeps the small built-in so it needs no textures.
 */
#ifndef BUST_APP_HUD_H
#define BUST_APP_HUD_H

#include "battle.h"
#include "pad_icons.h"
#include "scene.h"
#include "settings.h"

/* Draws the HUD. `battle` supplies the score, the gauge and the prompt; `settings` whether to draw at all. The prompts'
 * face buttons are the icon set in force (app/pad_icons.h bust_padicons_scheme). */
void bust_hud_draw(bust_renderer *r, bust_battle_state const *battle, bust_settings const *settings);

/* The prompts' face buttons of battle side `side` (0, 1): the icon set its player's prompts follow, and by the step's
 * face nibble bit (0 triangle, 1 circle, 2 cross, 3 square) the position that player presses each at (BUST_BTN_*, by
 * their rebind) and the key bound to it. main.c sets both sides every pass: in versus each player's own (player 2's pad
 * or keys), else the CPU's side shows the human's. A side never set follows bust_padicons_scheme. */
void bust_hud_set_faces(int side, bust_icons_scheme const *sc, int const btn[4], char const *const key[4]);
/* A face step (`nib`: 1 triangle, 2 circle, 4 cross, 8 square) of battle side `side` centred in the w x h slot at (x, y):
 * the face's symbol for a pad, the key's cap for the keyboard, the short name as a cap for the text; dimmed when not
 * `lit`. False under ORIGINAL (the caller draws the disc's). */
/* A battle HUD word at (x, y): the built-in 5 x 7 font, or without the disc's font the open pixel font (font_text.h
 * BUST_TF_PIXEL) at the same 6-unit cell when it is there. */
void bust_hud_word(bust_renderer *r, int x, int y, char const *text, u32 color);
bool bust_hud_face(bust_renderer *r, int side, int x, int y, int w, int h, int nib, bool lit);
/* The four face symbols of each side's icon set made ready for a round's prompts and attack buttons (bust_padicons_warm):
 * called behind a round's loading page, so no pass of the round reads an icon's file. */
void bust_hud_warm_faces(bust_renderer *r);
/* A step or button shown as not to press (ENTERED STEPS, ATTACK BUTTON): its plain picture at BUST_HUD_DIM_SHADE (0x80 full);
 * on the beat's flash an entered step's plain picture rises to BUST_HUD_DIM_FLASH, never the lit one. */
enum { BUST_HUD_DIM_SHADE = 0x30, BUST_HUD_DIM_FLASH = 0x60 };
/* The same, shown as not to press: at BUST_HUD_DIM_SHADE (BUST_HUD_DIM_FLASH when `flash`), a keycap darkened. */
bool bust_hud_face_dimmed(bust_renderer *r, int side, int x, int y, int w, int h, int nib, bool flash);
/* The port's ATTACK BUTTON: side p's attack button (bust_battle_code_face) beside its stock icons, left of player 1's, right of
 * player 2's; lit while bust_battle_attack_ready, dimmed otherwise. `edge` the icons' left edge (player 1) or right edge
 * (player 2), `y` and `h` their row. */
void bust_hud_attack_button(bust_renderer *r, bust_battle_state const *b, int p, int edge, int y, int h);

/* The built-in 5x7 font's glyph of c ('?' outside ASCII): 5 columns, the low 7 bits the rows, top first. */
u8 const *bust_hud_glyph5x7(char c);

/* True when the banner sprites are drawn from the sheet (hud_art), so the text stand-ins stay off. */
struct bust_hud_art;
void bust_hud_set_art(struct bust_hud_art const *art);

/* The HUD's text in the EXE's font (hud_player 0x8002313c), between bust_gfx_begin / end: the name plates (font 2, y 0xdf,
 * player 0 at x 0x4c in palette 2, player 1 at name_x + 0x122 in palette 4) and the reset's MISS (font 1, y 0xc2, x
 * 0x80054d88 + p * 0x100). Not in practice (mode 0x16 draws its own). With a font set, bust_hud_draw leaves the names out. */
struct bust_ascifont;
void bust_hud_set_font(struct bust_ascifont const *font);
void bust_hud_draw_text(bust_renderer *r, bust_battle_state const *battle, bust_settings const *settings);

/* Draws a string with the built-in font. */
void bust_hud_text(bust_renderer *r, int x, int y, char const *text, u32 color);

/* Draws the frame rate, in the top right under the opponent's score. The
 * engine's own rate is the original's 50 frames a second, so a rate well
 * below that means the machine cannot keep up. */
void bust_hud_fps(bust_renderer *r, int frames_per_second);
/* Netplay's connection meter: the last round trip in milliseconds, green under 80, yellow under 200, red above (a network
 * round's bottom right: layout notice.net_meter). */
void bust_hud_net_meter(bust_renderer *r, u32 rtt_ms);

#endif
