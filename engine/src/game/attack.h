/* attack.h — the dancers' attack effects: what a dancer overlay's char_event_b (table 0x8005947c) starts and its
 * per-frame function (table 0x80055978) moves and draws (.claude/docs/decomp/overlay_dancers.md). The engine knows no effect: each
 * is a script (engine/scripts/effects/, run by script/effect.c) the dancer's data/dancers attack_effect names. One
 * state per side; a dancer without an effect does nothing. */
#ifndef BUST_GAME_ATTACK_H
#define BUST_GAME_ATTACK_H

#include "../util/bust_a_groove.h"
#include "scoring.h"

enum { BUST_ATTACK_QUADS = 700 };   /* the quads an effect may draw in a frame */

/* The attacking dancer's posed body: `point` maps a model-space vector through WorkCel node `node`'s world matrix
 * (ApplyMatrix with its +0x2c rotation, plus its +0x40 translation) to a world point; false when it cannot. */
typedef struct {
	bool (*point)(void *user, int node, s16 const v[3], s32 out[3]);
	/* the node a hand slot holds now: `parent`'s first child after the hand commands (0 for the default) */
	int (*hand)(void *user, int parent);
	/* a world point in view space (RotTrans with the camera's VIEW) */
	bool (*to_view)(void *user, s32 const world[3], s32 out[3]);
	void *user;
	int head;           /* the head node (CharStruct + 0x36f2) */
	int chest;          /* the second (CharStruct + 0x36f3) */
	s32 pos[3];         /* the dancer's position (CharStruct + 0x36f4) */
	s32 home[3];        /* its placement (CharStruct + 0x43c8) */
	u16 flags;          /* its PlayerState flags (0x800687b0 + 6) and countdown (+0xa) */
	s16 countdown;
	int dancer;         /* its id */
	s32 scale;          /* its char scale (CharStruct + 0x43a8..0x43c0 at rest) */
	s32 pair_shift;     /* a couple's (data/dancers couple.pair_shift): a prop dropped on it lands this far outside */
	/* as a target (data/dancers target): a small-world beam aims at its feet; a dropped prop aims head_offset
	 * higher and grows by prop_scale_add (0: the default 0xe6); a squash also squashes its companion, and stops at
	 * squash_floor (0: the default 0x18) */
	bool beam_ground;
	s32 head_offset[3];
	s32 prop_scale_add;
	bool squash_companion;
	s32 companion_z;    /* its companion's rest z (the companion rig's char scale) */
	s32 squash_floor;
} bust_attack_body;

/* One side's attack effect: a script (script/effect.h) the dancer's data/dancers attack_effect names, and what it
 * hands the engine each frame. */
typedef struct {
	int dancer;         /* the dancer id, -1 none */
	int side;
	bool scripted;      /* the effect's script is made */
	int cues[4];        /* the cues the last frame played */
	int cue_slots[4];   /* the voice slot each plays on (-1 the first free) */
	int cue_count;
	/* the voices the last frame changed: `vol_l` < 0 stops the slot, else its levels (0..127) */
	struct { int slot, vol_l, vol_r; } voice_ops[4];
	int voice_op_count;
	u32 gate;           /* input: the beat/confirm gate word (0x8006875c) when the frame runs */
	bool other2_on;     /* input: the other dancer's companion is out (0x800693ec[side]), its body */
	bust_attack_body other2;
	/* output: the dancer's prop as the frame placed it (0x800169a8's parent translation and scale, 4096 = 1) */
	bool prop_on;
	s32 prop_pos[3], prop_scale[3];
	s16 prop_rot[3];
	/* output: the steering pins this frame set on the other dancer (0) and its companion (1): 1 pinned (follow_radius
	 * 0x7fffffff), 2 restored (from its +0x38) */
	u8 pin[2];
	bool prop2_on;      /* the prop's second copy, no rotation */
	s32 prop2_pos[3], prop2_scale[3];
	/* output: the other dancer's z scale (CharStruct + 0x43b0) and Y squash (+ 0x43e8, 4096 = 1) as the effect wrote them
	 * (they stay until written again), applied by the caller while other_deformed */
	bool other_deformed;
	s32 other_z, other_squash;
	/* the same for the other dancer's companion */
	bool other2_deformed;
	s32 other2_z, other2_squash;
} bust_attack;

/* A screen-space textured quad as the overlay builds it: corners 0 1 / 2 3, page-relative uv, `shade` each corner's
 * brightness (0x80 = the texel as is), `row` the palette row of the dancer's effect texture, `abr` the semi-transparency
 * (the tpage's ABR 0..3) or -1 opaque; `otz` its ordering depth. */
typedef struct {
	s16 x[4], y[4];
	u8 u[4], v[4];
	u8 shade[4];
	u8 row;
	s8 abr;
	bool flat;          /* untextured (a POLY_F4 in `shade`) */
	bool rgb;           /* `col` gives each corner's colour instead of `shade` */
	u8 col[4][3];
	bool atlas;         /* textured from the dancer's body atlas (own TIM 0) instead of the effect texture */
	bool common;        /* textured from the shared effects sheet (kyotu00 with the kyotu12 palette) */
	bool frame;         /* textured from the finished frame (a DR_MOVE's source), at `fu` / `fv` in screen pixels */
	s16 fu[4], fv[4];
	s32 otz;            /* 0: in front of everything (the OT's head) */
} bust_attack_quad;

/* The projection the drawing needs: the screen point of a world point and its otz (RotTransPers); false when behind. */
typedef bool (*bust_attack_project)(void *user, s32 const world[3], s32 *sx, s32 *sy, s32 *otz);

/* The frame table the effects' frames come from ({u, v} per frame) and the effect texture: content of the dancer's overlay. */
typedef struct {
	u8 uv[14][2];
	u8 tex_u, tex_v;    /* the effect TIM's page origin (descriptor +0x3e / +0x3f) */
	s16 vec[2][3];      /* model-space offsets the overlay applies through a node (STRI: the beam's two ends) */
	bool common;        /* the effect draws from the shared effects sheet (kyotu00 with the kyotu12 palette) */
	u8 rows[4];         /* a palette row per frame (STRI's sparks) */
	s16 tab[14];        /* a per-dancer table of the overlay (GAS: the prop's height scale / 4, 0x801dcf44) */
	s16 cells[16][4];   /* {u, v, w, h} cells of the overlay (GAS's smoke on the shared sheet, 0x801dcec4) */
	s16 points[4][3];   /* offsets through a node (GAS's smoke, 0x801dcf7c: VECTORs) */
} bust_attack_art;

void bust_attack_init(bust_attack *a, int dancer, int side);

/* What the attack's first event would otherwise make in mid-round (its art's table for the script), made now. */
void bust_attack_warm(bust_attack const *a, bust_attack_art const *art);


/* char_event_b: the clip's type-0x10 event `arg` with `timer` ticks of the clip left. `own` / `other` are the dancers'
 * positions (CharStruct + 0x36f4), `other_scale` the other dancer's CH_FX_INTENSITY, `body` the attacker's nodes, `other_body`
 * the target's (with its target traits). Returns the cue the start plays, or -1. */
int bust_attack_event(bust_attack *a, bust_attack_art const *art, int arg, s32 timer, s32 const own[3], s32 const other[3],
	s32 other_scale, bool small_world, bust_attack_body const *body, bust_attack_body const *other_body,
	bust_rng *rng);

/* One game frame of `dt` ticks (the per-frame function's update half), with the game's rand(); the cues it plays are in
 * `cues` / `cue_count` afterwards. */
void bust_attack_frame(bust_attack *a, s32 dt, bust_rng *rng, bool small_world, bust_attack_body const *body,
	bust_attack_body const *other);

/* The quads to draw now (the per-frame function's draw half); returns their count. */
int bust_attack_draw(bust_attack const *a, bust_attack_art const *art, bust_attack_project project,
	bust_attack_project project_view, void *user, bust_attack_quad *out, int max);

bool bust_attack_active(bust_attack const *a);

/* A clip's hand command (char_event_a) for the effects that keep their own flags. */
void bust_attack_hand_command(bust_attack *a, bust_attack_art const *art, int cmd, bust_attack_body const *body, bust_rng *rng);

#endif
