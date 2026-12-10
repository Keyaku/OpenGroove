/* fx_state.h — the game's state a shader effect's stages see (gfx_gl.h BUST_GL_FX_STATE, the library's fx_beat, fx_round,
 * ...; .claude/docs/engine/SHADERS.md "The game"), made from a round as it is drawn. */
#ifndef BUST_APP_FX_STATE_H
#define BUST_APP_FX_STATE_H

#include "../gfx/gfx_gl.h"
#include "battle.h"

/* What the state follows between calls to tell the events apart: the scores and the MISS messages as they were, and the
 * time of each player's last scored move and last miss. One per round shown; a new round (its index or a clock gone back)
 * starts it again. */
typedef struct {
	bool on;
	u32 round, tick;
	s32 score[2];
	bool miss[2];
	f64 hit_at[2], miss_at[2];   /* in ticks; < 0 none yet */
} bust_fx_watch;

/* Off a round: every value 0, the ages large. */
void bust_fx_state_none(f32 st[BUST_GL_FX_STATE]);
/* The round `b` as it is drawn now (its clock's tick and render_sub). */
void bust_fx_state_round(bust_fx_watch *w, bust_battle_state const *b, f32 st[BUST_GL_FX_STATE]);

#endif
