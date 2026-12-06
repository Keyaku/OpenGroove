/* cue.h — the sound cues the battle asks for.
 *
 * Every battle sound goes through bust_cue_play(); the rules never reach for
 * a mixer. A cue is the original's `sfx_play_slot(slot, cue, vol_l, vol_r,
 * pitch)` reduced to what the port needs (decomp e_8002f628_sound.c
 * 0x80035060 / 0x80035204; the table of events and cue ids is in
 * .claude/docs/mechanics/Cues.md):
 *
 *   voice_slot   the SPU voice slot, or BUST_CUE_ANY_SLOT for the first free
 *                one of 0..19 (`sfx_play`); BUST_CUE_REACTION_SLOT (0x17) is
 *                the announcer / reaction voice
 *   sfx_id       the cue id looked up in the loaded sound banks' entries
 *                (`SfxEntry.cue`)
 *   volume       0..127 on both channels, or -1 for the entry's default
 *   tick_offset  game ticks (20 ms) to wait before the sound starts; 0 = now
 *
 * The default implementation (this file) logs under bust_cue_debug and
 * hands the cue to the sink the app installed, if any. The audio package
 * replaces cue.c with the mixer-backed implementation; the call sites do not
 * change.
 */
#ifndef BUST_GAME_CUE_H
#define BUST_GAME_CUE_H

#include "../util/bust_a_groove.h"

enum {
	BUST_CUE_ANY_SLOT = -1,
	BUST_CUE_REACTION_SLOT = 0x17,
	BUST_CUE_VOLUME_DEFAULT = -1,
};
/* The dancers' hand clap (the resident bank's): every dancer's clips play it, the first move's near its end. */
enum { BUST_CUE_CLAP = 0x08 };

typedef struct {
	int voice_slot;
	int sfx_id;
	int volume;
	int tick_offset;
	bool stereo;      /* the left and right volumes apart: `volume` the left, `volume_r` the right (sfx_play's vol_l / vol_r) */
	int volume_r;
} bust_cue;

/* The cue ids the battle uses (the original's `SfxEntry.cue` values). */
enum {
	BUST_CUE_HEAT        = 0x0f,   /* combo >= 3: sfx_play(0xf), c_80022958.md */
	BUST_CUE_MISS        = 0x15,   /* player_reset when a move was armed */
	BUST_CUE_MENU_MOVE   = 0x1f,
	BUST_CUE_LEVEL_UP    = 0x20,
	BUST_CUE_PAUSE       = 0x23,   /* pause_check */
	BUST_CUE_CONFIRM     = 0x24
};

/* Plays a cue. Never fails: a cue nothing can play is dropped. */
void bust_cue_play(bust_cue const *c);

/* The default implementation's hooks (cue_sink.c stays when cue.c is
 * replaced; a real implementation may ignore the sink). */
extern int bust_cue_debug;     /* nonzero: log every cue to stderr */
typedef void (*bust_cue_sink_fn)(void *user, bust_cue const *c);
void bust_cue_set_sink(bust_cue_sink_fn fn, void *user);
void bust_cue_sink_dispatch(bust_cue const *c);

#endif
