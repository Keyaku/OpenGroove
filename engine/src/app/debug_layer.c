/* debug_layer.c — see debug_layer.h. Three blocks apart (where the round stands, the dancers, the camera) and the keys
 * along the bottom, outlined in black so the text reads over any picture; the rest of the state is the console's
 * (`state`, `dancers`). */
#include "debug_layer.h"

#include <stdio.h>
#include <string.h>

#include "../game/roster.h"
#include "hud.h"

enum {
	LINE_H = 9,
	GAP = 6,
	PAD = 1,
};
#define OUTLINE 0x00101010u
#define WHITE 0x00ffffffu
#define YELLOW 0x00ffff60u
#define GREY 0x00b0b0b0u

typedef struct {
	char text[4][160];
	u32 colour[4];
	int count;
} block;

static void add(block *const b, u32 const colour, char const *const text)
{
	if (b->count >= 4) {
		return;
	}
	snprintf(b->text[b->count], sizeof b->text[0], "%s", text);
	b->colour[b->count++] = colour;
}

/* a line outlined: the text in black a unit off in the eight directions, then in its colour (the layer is drawn after
 * the frame's end, where nothing blends: a darkened box cannot be had there) */
static void outlined(bust_renderer *const r, int const x, int y, char const *const text, u32 const colour)
{
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			if (dx || dy) {
				bust_hud_text(r, x + dx, y + dy, text, OUTLINE);
			}
		}
	}
	bust_hud_text(r, x, y, text, colour);
}

/* the block at (x, y); returns the y under it */
static int draw(bust_renderer *const r, block const *const b, int const x, int y)
{
	for (int i = 0; i < b->count; i++) {
		outlined(r, x, y + i * LINE_H, b->text[i], b->colour[i]);
	}
	return y + b->count * LINE_H;
}

static char const *phase_name(int const phase)
{
	switch (phase) {
	case BUST_PHASE_PLAY: return "PLAY";
	case BUST_PHASE_SONG_END: return "SONG END";
	case BUST_PHASE_RESULT: return "RESULT";
	case BUST_PHASE_DONE: return "DONE";
	default: return "?";
	}
}

void bust_debug_layer_draw(bust_renderer *const r, bust_battle_state const *const b, bust_battle_setup const *const s, bool const in_battle,
	int const fe_screen, int frame)
{
	char t[160];
	int const x = 4 + PAD;
	int y = 4 + PAD;
	block keys = { 0 };
	add(&keys, GREY, "F9 resume   N one frame (hold: on)   H hide   console: state, dancers");
	draw(r, &keys, x, bust_gfx_height(r) - LINE_H - 2 - PAD);
	block head = { 0 };
	if (!in_battle || !b) {
		snprintf(t, sizeof t, "DEBUG FREEZE   frame %d   front end, screen %d", frame, fe_screen);
		add(&head, YELLOW, t);
		draw(r, &head, x, y);
		return;
	}
	bust_battle_ctx const *const c = &b->ctx;
	snprintf(t, sizeof t, "DEBUG FREEZE   %s   frame %d", bust_stage_code(b->stage), frame);
	add(&head, YELLOW, t);
	snprintf(t, sizeof t, "tick %u   beat %d / %u   %s", b->clock.tick, c->beat_counter, b->clock.beats, phase_name((int)b->phase));
	add(&head, WHITE, t);
	y = draw(r, &head, x, y) + GAP;
	block dancers = { 0 };
	for (int p = 0; p < BUST_BATTLE_PLAYERS; p++) {
		int const id = c->moveset[p];
		snprintf(t, sizeof t, "P%d %-4s%s  score %d   level %d   combo %d", p + 1, id >= 0 && id < BUST_ROSTER_MAX ? bust_roster_codes[id] : "?",
			p == b->human ? "*" : " ", c->score[p], c->ps[p].level, c->ps[p].combo);
		add(&dancers, WHITE, t);
	}
	y = draw(r, &dancers, x, y) + GAP;
	if (s) {
		block cam = { 0 };
		snprintf(t, sizeof t, "camera   eye %.0f %.0f %.0f   target %.0f %.0f %.0f", (double)s->placement.eye.x,
			(double)s->placement.eye.y, (double)s->placement.eye.z, (double)s->placement.target.x, (double)s->placement.target.y,
			(double)s->placement.target.z);
		add(&cam, WHITE, t);
		draw(r, &cam, x, y);
	}
}
