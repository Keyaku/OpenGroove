/* cheevos_map.h — the console's memory the achievements read, made from the engine's state
 * (.claude/docs/engine/RETROACHIEVEMENTS.md "The memory map").
 *
 * Each value is written at the original's own address (PAL's, moved to the running edition's by bust_ra), in the
 * original's layout, as the console holds it at a vblank. Only bytes checked against the real game are declared: a
 * condition on any other address stays unserved, and its achievement off.
 *
 * Two parts. The game's (`bust_cheevos_game`): what the menus, the select and the run set, kept as the console keeps
 * them between rounds. The round's (`bust_cheevos_round`): the beat gate and both PlayerStates, taken after a battle
 * tick. The console runs its rules once a game frame, two vblanks, so a round's bytes change on the even ticks only
 * and stand for both vblanks.
 */
#ifndef BUST_APP_CHEEVOS_MAP_H
#define BUST_APP_CHEEVOS_MAP_H

#include "../cheevos/cheevos.h"
#include "battle.h"

/* What the game holds outside a round's rules. */
typedef struct {
	u16 scene_kind;        /* 0x800615b8: 1 the ladder, 2 versus, 3 practice, 4 the Dance View; 0 the attract battle and the boot */
	u8 stage_id;           /* 0x80068752 */
	u8 loader_stage_id;    /* 0x80097a78 */
	u8 alt_costume[2];     /* 0x80068754 */
	u8 difficulty;         /* 0x80068762 */
	u8 cursor;             /* 0x80068763: the ladder's */
	u8 prompts;            /* 0x80068768: the option's command display */
	s32 moveset[2];        /* 0x80068770 */
} bust_cheevos_game;

/* One side's PlayerState fields that are served (0x800687b0 + 0x14 * side). */
typedef struct {
	u16 last_move;         /* +0x00 */
	u16 flags;             /* +0x06 */
	s16 energy;            /* +0x0e */
} bust_cheevos_player;

typedef struct {
	u8 gate;               /* 0x8006875c's low byte */
	u16 beat_counter;      /* 0x80068498's low half */
	bust_cheevos_player ps[2];
	u8 end_frames;         /* the game frames taken since the stream's end */
	/* a CPU side's move of this frame's confirm, shown from the frame's second vblank on */
	bool cpu_late[2];
	u16 cpu_last[2];
} bust_cheevos_round;

/* A round begins (the battle's init: the gate zeroed). */
void bust_cheevos_round_begin(bust_cheevos_round *r);
/* After each tick of the round. */
void bust_cheevos_round_tick(bust_cheevos_round *r, bust_battle_state const *b);

/* Every address the map serves declared, and the console's own constants written (the BIOS's word at 0). */
void bust_cheevos_map_declare(bust_cheevos *ra);
/* The values written; either part may be NULL (left as it stands). */
void bust_cheevos_map_serve(bust_cheevos *ra, bust_cheevos_game const *g, bust_cheevos_round const *r);

#endif
