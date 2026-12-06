/* fx.h — the dancers' spark-burst effects (decomp a_800156c4_fx.c, b_8001be08_fx.c).
 *
 * `BUST_EV_COMBO_EXPR` is the original's `fx_start(dancer, kind)` (the event's name in the rules says "expression" for
 * historical reasons). Kinds 1 (orbit), 2 (rise, variant 0), 3 (flash), 4 / 5 (ring pulses), 6 (four sparks flying out),
 * 7 (a five-spark burst) and 8 (an eight-spark burst with a centre glow) are ported, with the ring every burst kind draws.
 * Each spark is a 48 x 48 additive star billboard (kyotu00's cell (0x58, 0x60), palette row 6) on a circle around the
 * dancer's world position, in the plane facing the camera. The records keep the original's layout (CharStruct + 0x4444,
 * 0x4c each) and a start writes only what the original's init writes; kinds 4, 7 and 8 replay the real game frame by frame
 * (tests/test_fx_replay.c, .claude/docs/mechanics/Effects.md).
 */
#ifndef BUST_GAME_FX_H
#define BUST_GAME_FX_H

#include "../util/bust_a_groove.h"
#include "scoring.h"

enum {
	BUST_FX_RECS = 10,     /* ring + 8 sparks + control */
	BUST_FX_SPRITES = 18,  /* the most sprites one frame lists */
};

typedef struct {
	s32 x, y;
	s32 alpha;        /* brightness 0..0x80 */
	s32 g, b;
	s32 radius, angle, angle_spin;
	s32 f38, f3c;
	s32 fading;
	s32 spin;         /* the sprite's scale */
	s32 spawn_delay;
} bust_fx_rec;

typedef struct {
	bust_fx_rec rec[BUST_FX_RECS];   /* slot 0 ring, 1..8 sparks, 9 control (kind, stage, count) */
	s32 root[3];                      /* the dancer's world position */
	/* kind 2 (rising sparkles): eight particles */
	struct { s32 pos[3], shade, radius, age, tick, index, size, blend, frame, angle; } rise[8];
	s32 rise_first, rise_count, rise_timer;
	int rise_variant;                 /* kind 2: 0, kind 0x66: 7 (the sprite cell by frame, palette row 7) */
	int couple;                       /* 0 none, 1 left / 2 right of a kind-10 pair */
	bool special_stage;               /* stage 11: the pair's shift is 0x20, not 0x100 */
	s32 intensity;                    /* CH_FX_INTENSITY (CharStruct + 0x43bc): the dancer's char scale */
	/* input, set before a frame: the orbit's anchor, the head node's (+0x36f2) world translation plus twice its matrix's
	 * column 1 (0x8001a964); without it the root plus BUST_FX_HEAD_Y */
	bool has_head;
	s32 head[3];
	/* output of a frame: a cue to play (0 none). The orbit (kind 1) plays cue 0x0e (the birds, JOCYUS_E VAG 7) whenever its
	 * voice is free (fx_orbit_update 0x8001aa2c: the flag at fx + 0x474e, cleared when the voice's slot frees); the port
	 * re-arms after the clip's length, `cue_wait` ticks. */
	int cue;
	s32 cue_wait;
} bust_fx;

/* Cue 0x0e's clip: JOCYUS_E sound 6, 3948 samples at 12375 Hz = 0.319 s = 16 ticks. */
enum {
	BUST_FX_ORBIT_CUE = 0x0e,
	BUST_FX_ORBIT_CUE_TICKS = 16,
};

typedef struct {
	s32 x, y, z;      /* world */
	s32 bright;       /* 0..0x80 -> the sprite's r = g = b */
	s32 scale;
	u8 u, v, w, h;    /* the cell in kyotu00's page */
	u8 clut_row;      /* the palette's row */
	u8 blend;         /* the original's argument: 0 opaque, 2 additive, 3 subtractive */
	s16 move[3];      /* the orbit's birds: the frame's movement, old position less new; the sprite is mirrored when it points against the
	                   * camera's right (fx_orbit_update 0x8001aa2c: its dot with the camera matrix's row 0 negative). 0: never mirrored */
	u8 pal;           /* the palette: 0 kyotu12's (the bursts: the effect table's entry 3, 0x8005904c + 0xa4), 1 kyotu10's (the orbit, the rising
	                   * puffs, the flash: entry 1, + 0x44) */
} bust_fx_sprite;

/* The ring every burst kind (4..8) draws (fx_ring_draw): a 16-triangle gouraud fan around the dancer, centre colour (r, g, b),
 * rim black, additive. `radius` is `intensity * 300 / 400 / 500 / 600` for kinds 4 / 5 / 6 / 7-8, where the intensity is the
 * character's scale (`CharStruct + 0x43bc` = `+0x43b8`: 132 for FRIE, 128 for HEAT, 122 for KERY); the screen radius is `radius / otz`
 * pixels, x squeezed by 512 / 320. */
typedef struct {
	s32 x, y, z;      /* the anchor (the dancer's root, shifted for a kind-10 pair) */
	s32 radius;
	s32 r, g, b;
} bust_fx_ring;
bool bust_fx_ring_get(bust_fx const *fx, bust_fx_ring *out);
enum {
	BUST_FX_INTENSITY = 132,   /* FRIE's char scale: the default without a dancer */
	BUST_FX_HEAD_Y = 696,   /* the orbit's anchor above the root without a head node: FRIE's rest pose in the frozen RAM (head node 12's world y 1199 + 2 * its axis 131 - the root's 765) */
};

void bust_fx_stop(bust_fx *fx);
bool bust_fx_active(bust_fx const *fx);
/* fx_start: the kind's init (kinds 9.. other than 0x66 do nothing). `root` = CH_ROOT_POS, `intensity` the dancer's char scale
 * (bust_char_scale; CH_FX_INTENSITY). */
void bust_fx_start(bust_fx *fx, int kind, s32 const root[3], s32 intensity, int couple, bool special_stage, bust_rng *rng);
/* One game frame (`dt` ticks): updates the effect and lists the sprites to draw (up to 9). Returns their count. */
int bust_fx_frame(bust_fx *fx, s32 dt, bust_rng *rng, bust_fx_sprite out[BUST_FX_SPRITES]);

/* The sprite cell of the bursts in kyotu00's page, and its palette row (kyotu12 row 6). */
enum {
	BUST_FX_CELL_U = 0x58,
	BUST_FX_CELL_V = 0x60,
	BUST_FX_CELL_W = 0x30,
	BUST_FX_CELL_H = 0x30,
	BUST_FX_CLUT_ROW = 6,
};

#endif
