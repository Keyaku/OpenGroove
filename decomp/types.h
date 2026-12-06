/*
 * types.h - structs shared between the reconstructed sources.
 *
 * Add a struct only when two or more files need it, under a section headed
 * by the address range of the file that discovered it, and CHECK what is
 * already here first.  Layouts are byte offsets read from the EXE; keep the
 * offset in a comment on every field.  Pad explicitly so sizeof matches.
 */
#ifndef DECOMP_TYPES_H
#define DECOMP_TYPES_H

#include "psx.h"

/* ---- range 0x8001be08-0x80022204 (b_8001be08_*.c) ----------------------- */

/*
 * Per-player battle state, array of 2 at 0x800687b0, stride 0x14.
 * Several words are phase-multiplexed (see .claude/docs/mechanics/Timing.md,
 * .claude/docs/decomp/c_80022958.md, Enthusiasm.md "+0x10"); the names here are
 * the battle-phase meanings.
 */
typedef struct PlayerState {
	u16 last_move;      /* +0x00 id of the last move played (dancer clip id) */
	u16 pad02;          /* +0x02 never touched by 0x8001be08..0x80022204 */
	s16 combo;          /* +0x04 combo count (move-result / scoring chain) */
	u16 flags;          /* +0x06 PF_* bits */
	u16 chain_state;    /* +0x08 battle: last scored code of the chain; dancer state-machine state in the dancer phase (UNION, seen in the writers) */
	s16 countdown;      /* +0x0a windup / reaction countdown (gates) */
	u16 pad0c;          /* +0x0c */
	s16 energy;         /* +0x0e input/energy count a special-attack move consumes */
	s16 level;          /* +0x10 enthusiasm level 0-6 (rest-beats count in the turn phase: UNION) */
	s16 attack_param;   /* +0x12 move-set index of the queued attack */
} PlayerState;

#define PLAYER_STATE_BASE 0x800687b0u
#define PLAYER_STATE(p) ((volatile PlayerState *)(uintptr_t)(PLAYER_STATE_BASE + (u32)(p) * 0x14u))

/* PlayerState.flags. Names are role names; confidence in .claude/docs/decomp/b_8001be08.md. */
enum {
	PF_SPECIAL_DONE   = 0x0001, /* a special (codes 0x1d..0x23) was played; blocks scoring while set */
	PF_RESET          = 0x0002, /* set by player_reset (0x800221c8) */
	PF_SCORED         = 0x0004, /* a move was scored this beat */
	PF_ATTACK_QUEUED  = 0x0008, /* attack move confirmed, awaiting the next gate (0x8002171c promotes it) */
	PF_STEAL_PENDING  = 0x0010, /* steal/attack landing pending on the opponent */
	PF_CHAIN_ACTIVE   = 0x0020, /* a multi-input move chain is in progress */
	PF_HOLD_CLIP      = 0x0040, /* dancer was told to hold; cleared by dancer state machine */
	PF_WINDUP         = 0x0080, /* AI mid-windup: countdown at +0xa runs, no new decision */
	PF_REJECTED       = 0x0100, /* move rejected as too hard / too early (set with PF_MOVE_ARMED) */
	PF_AHEAD          = 0x0200, /* player ahead of (or tied with) the opponent when a clip finishes */
	PF_TURN_DANCER    = 0x0400, /* this is the active (turn) player's dancer */
	PF_MOVE_ARMED     = 0x0800  /* a move was armed/scheduled for the bar */
};

/* Beat/confirm gate word at 0x8006875c. */
enum {
	BG_BEAT        = 0x0001, /* set on every beat */
	BG_CONFIRM     = 0x0002, /* one-frame confirm pulse (Timing.md) */
	BG_TURN_MASK   = 0x000c, /* bits 2-3: turn (0 free, 1 = player 0, 2 = player 1) */
	BG_BAR         = 0x0010, /* set on every 4th beat */
	BG_CODE_EDGE   = 0x0020, /* a new stream code was loaded this beat */
	BG_STREAM_END  = 0x0040, /* the stream ended and the confirm pulse fired at/after the last beat */
	BG_LATE_WINDOW = 0x0080, /* music clock inside the late-acceptance window */
	BG_FLAG_100    = 0x0100,
	BG_FLAG_200    = 0x0200,
	BG_FLAG_400    = 0x0400,
	BG_FLAG_800    = 0x0800
};

/* ---- range 0x8004a040-0x80051270 (i_8004a040_*.c): libgte / libgpu types ---
 * Layouts are the PsyQ SDK ones; sizes confirmed against the libgpu Set*
 * helpers (0x8004fbc0..0x8004fd40) and the libgte matrix loaders
 * (0x8004b150..0x8004b1e0).  All fields little-endian. */

typedef struct SVECTOR {	/* 8 bytes */
	s16 vx, vy, vz;		/* +0 +2 +4 */
	s16 pad;		/* +6 */
} SVECTOR;

typedef struct VECTOR {		/* 16 bytes */
	s32 vx, vy, vz;		/* +0 +4 +8 */
	s32 pad;		/* +c */
} VECTOR;

typedef struct CVECTOR {	/* 4 bytes */
	u8 r, g, b, cd;
} CVECTOR;

typedef struct MATRIX {		/* 32 bytes: GTE rotation + translation */
	s16 m[3][3];		/* +0x00 row-major 3x3, 1.3.12 fixed point */
	s16 pad;		/* +0x12 */
	s32 t[3];		/* +0x14 translation */
} MATRIX;

typedef struct RECT {		/* 8 bytes: VRAM rectangle */
	s16 x, y, w, h;
} RECT;

/* GPU primitive packets.  tag: low 24 bits = next packet address, high 8 =
 * word count.  code is the GP0 command byte (bit 1 = semi-transparent). */
typedef struct POLY_F3 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0, x1, y1, x2, y2; } POLY_F3;	/* 0x14 */
typedef struct POLY_F4 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0, x1, y1, x2, y2, x3, y3; } POLY_F4;	/* 0x18 */
typedef struct POLY_FT3 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 u0, v0; u16 clut; s16 x1, y1; u8 u1, v1; u16 tpage; s16 x2, y2; u8 u2, v2; u16 pad; } POLY_FT3;	/* 0x20 */
typedef struct POLY_FT4 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 u0, v0; u16 clut; s16 x1, y1; u8 u1, v1; u16 tpage; s16 x2, y2; u8 u2, v2; u16 pad0; s16 x3, y3; u8 u3, v3; u16 pad1; } POLY_FT4;	/* 0x28 */
typedef struct POLY_G3 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 r1, g1, b1, p1; s16 x1, y1; u8 r2, g2, b2, p2; s16 x2, y2; } POLY_G3;	/* 0x1c */
typedef struct POLY_G4 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 r1, g1, b1, p1; s16 x1, y1; u8 r2, g2, b2, p2; s16 x2, y2; u8 r3, g3, b3, p3; s16 x3, y3; } POLY_G4;	/* 0x24 */
typedef struct POLY_GT3 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 u0, v0; u16 clut; u8 r1, g1, b1, p1; s16 x1, y1; u8 u1, v1; u16 tpage; u8 r2, g2, b2, p2; s16 x2, y2; u8 u2, v2; u16 pad; } POLY_GT3;	/* 0x28 */
typedef struct POLY_GT4 { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 u0, v0; u16 clut; u8 r1, g1, b1, p1; s16 x1, y1; u8 u1, v1; u16 tpage; u8 r2, g2, b2, p2; s16 x2, y2; u8 u2, v2; u16 pad2; u8 r3, g3, b3, p3; s16 x3, y3; u8 u3, v3; u16 pad3; } POLY_GT4;	/* 0x34 */
typedef struct SPRT { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; u8 u0, v0; u16 clut; s16 w, h; } SPRT;	/* 0x14 */
typedef struct TILE { u32 tag; u8 r0, g0, b0, code; s16 x0, y0; s16 w, h; } TILE;	/* 0x10 */

_Static_assert(sizeof(MATRIX) == 0x20 && sizeof(VECTOR) == 0x10 && sizeof(SVECTOR) == 8 && sizeof(RECT) == 8, "gte types");
_Static_assert(sizeof(POLY_F3) == 0x14 && sizeof(POLY_F4) == 0x18 && sizeof(POLY_FT3) == 0x20 && sizeof(POLY_FT4) == 0x28, "poly sizes");
_Static_assert(sizeof(POLY_G3) == 0x1c && sizeof(POLY_G4) == 0x24 && sizeof(POLY_GT3) == 0x28 && sizeof(POLY_GT4) == 0x34, "poly sizes");
_Static_assert(sizeof(SPRT) == 0x14 && sizeof(TILE) == 0x10, "poly sizes");

/* ---- range 0x8003586c-0x8003c8d4 (f_8003586c_*.c) -----------------------
 * TexEntry and StageCtx are shared by f_8003586c_sprites.c / _tex_load.c /
 * _loader.c / _stage_render.c.  Pointer-valued fields are u32 (PS1 addresses)
 * so offsets and sizeof match the 32-bit original on a 64-bit host.
 * Details: .claude/docs/decomp/f_8003586c.md. */

/*
 * One picture-table record, stride 0x30.  Static tables of these (name pointer
 * first, terminated by an empty name) live in the EXE's data (e.g. 0x8005904c);
 * the TIM loaders (0x80038438, 0x800387dc, 0x80038adc, 0x80038e68) fill the
 * derived half from the TIM header, and the sprite builders read +0xe..+0x16.
 */
typedef struct TexEntry {
	u32 name;		/* +0x00 ptr to the file/sub-entry name; "" ends a table */
	u8  compressed;		/* +0x04 1 = the sub-entry is BPE-compressed (decoded via 0x8001e454) */
	u8  pad05;		/* +0x05 */
	s16 clut_x;		/* +0x06 CLUT rect x override, -1 = keep the TIM's */
	s16 clut_y;		/* +0x08 CLUT rect y override */
	s16 img_x;		/* +0x0a pixel rect x override, -1 = keep */
	s16 img_y;		/* +0x0c pixel rect y override */
	u8  u;			/* +0x0e texel u of the image's left edge inside its texpage */
	u8  v;			/* +0x0f texel v of the top edge */
	u16 w;			/* +0x10 width in texels */
	u16 h;			/* +0x12 height */
	u16 clut;		/* +0x14 GetClut() id, 0xffff = no CLUT */
	u16 tpage;		/* +0x16 GetTPage() id */
	u32 clut_data;		/* +0x18 ptr to the TIM CLUT pixel data (0 once uploaded) */
	u32 pix_data;		/* +0x1c ptr to the TIM pixel data (0 once uploaded) */
	RECT clut_rect;		/* +0x20 CLUT VRAM rectangle (copied from the TIM) */
	RECT img_rect;		/* +0x28 pixel VRAM rectangle (copied from the TIM) */
} TexEntry;

/*
 * The per-stage render context built by workcel_build (0x80039b74); the active
 * one is *(u32 *)0x80097a2c.  type is the stage id 0..11.  The node array
 * (0x100 bytes per node) starts at +0x7c.
 */
typedef struct StageCtx {
	u8  type;		/* +0x00 stage id (selects the setup/frame/draw hooks) */
	u8  root_count;		/* +0x01 number of root nodes (nodes chained through node+0xec) */
	u16 pad02;		/* +0x02 */
	u32 entry0;		/* +0x04 copy of archive sub-entry 0 (node directory); entry0[0] = node count N */
	u32 pool_next;		/* +0x08 first free byte after the build (descriptor/pool cursor) */
	u32 node_base;		/* +0x0c first node (= first root) */
	u32 node_pool;		/* +0x10 N * 0x20 bytes, handed to 0x80029d4c per node (NOT sized by roots) */
	u32 root_xform;		/* +0x14 root_count * MATRIX (0x20): per-root top matrix (identity R, T from the root TRS) */
	u32 root_aux;		/* +0x18 root_count * 0x10 (built, first 8 bytes seeded with a copy of the scaled T) */
	u32 root_scale;		/* +0x1c root_count * 0x10: per-root scale (0x600,0x600,0x600,0) = 0.375 */
	MATRIX light;		/* +0x20 light-direction matrix (the engine publishes &ctx->light as 0x800693c0) */
	MATRIX color;		/* +0x40 light-colour matrix (SetColorMatrix) */
	u8  back_rgb[3];	/* +0x60 SetBackColor r,g,b */
	u8  pad63;		/* +0x63 */
	u32 index_count;	/* +0x64 element count returned by 0x80016edc */
	u32 index_ptr;		/* +0x68 u32[index_count] built by 0x80016edc from the 2nd sub-entry */
	u32 clip_count;		/* +0x6c stage 3 only: clip count (0 otherwise) */
	u32 clip_ptrs;		/* +0x70 stage 3: clip pointer array */
	u32 clip_u16;		/* +0x74 stage 3: u16[clip_count] copied from clip+4 */
	u32 clip_sorted;	/* +0x78 stage 3: u32[clip_count] filled by 0x80015a68 */
} StageCtx;			/* sizeof = 0x7c; nodes follow */

_Static_assert(sizeof(TexEntry) == 0x30, "TexEntry");
_Static_assert(sizeof(StageCtx) == 0x7c, "StageCtx");

/* ---- range 0x800156c4-0x8001ba88 (a_800156c4_*.c) ----------------------
 * Clip player, pose-node tree and CharStruct field offsets shared by the clip,
 * pose, camera and fx slices.  Pointer fields are real pointers: offsets in the
 * comments are those of the 32-bit original (sizeof differs on a 64-bit host).
 * Details: .claude/docs/decomp/a_800156c4.md. */

#define CLIP_SLOTS 31	/* slot 0 = root translation, slots 1..30 = node groups (id + 1) */

/*
 * Per-character e1 clip player, at CharStruct+0x3714 (WorkCel+0x3700).  One
 * "slot" is a channel group of 3 axes.  Slot 0 is the root translation (x,y,z);
 * slot id+1 is the euler triple of node group `id`.
 */
typedef struct ClipPlayer {
	const u32 *clip;		/* +0x000 bound clip (pointer to clip+4: hdrlen word first) */
	u16 clip_id;			/* +0x004 */
	u16 frame_count;		/* +0x006 raw keyframe count from the clip header */
	u32 cur_kf;			/* +0x008 keyframe the live cursors are at */
	const u8 *orig[CLIP_SLOTS * 3];	/* +0x00c delta-stream start per channel (0 = channel absent; slot*3+axis) */
	const u8 *live[CLIP_SLOTS * 3];	/* +0x180 delta-stream cursor per channel */
	s16 seed[CLIP_SLOTS][4];	/* +0x2f4 keyframe-0 values (3 used, 1 pad) */
	s16 value[CLIP_SLOTS][4];	/* +0x3ec values at cur_kf; slot 0 = root x,y,z (engine halves them) */
} ClipPlayer;				/* 0x4e4 on the 32-bit original */

/*
 * Pose node (the "WorkCel" node), stride 0x100, array at CharStruct+0x14 /
 * StageCtx+0x7c.  Only the fields the pose walkers touch are named.
 */
typedef struct PoseNode {
	u8 head[8];			/* +0x00 rest euler (s16[3]) + pad */
	s32 scale[3];			/* +0x08 per-node scale, 1.0 = 0x1000 */
	s32 unk14;			/* +0x14 */
	s32 rest_trans[3];		/* +0x18 rest translation (x,y,z) */
	s32 unk24;			/* +0x24 */
	MATRIX *local;			/* +0x28 pointer to this node's track/local MATRIX */
	MATRIX world;			/* +0x2c hierarchy-accumulated matrix */
	MATRIX light;			/* +0x4c light matrix (world rotation vs the light) */
	MATRIX view;			/* +0x6c VIEW * world, loaded into the GTE at draw time */
	u8 pad8c[0xe4 - 0x8c];		/* +0x8c */
	struct PoseNode *sibling;	/* +0xe4 */
	struct PoseNode *child;		/* +0xe8 */
} PoseNode;

/* CharStruct ("s3", the per-dancer anim/battle object, array slots at 0x800693e8). */
#define CH_PTR(ch, T, off)	(*(T *)((u8 *)(ch) + (off)))
enum {
	CH_KIND         = 0x02,	/* u8 character mode: 10 = couple/tag, 11 = special, 0xff = none */
	CH_SIDE         = 0x03,	/* u8 side/partner index (0/1) */
	CH_FLAG5        = 0x05,	/* u8 nonzero for the second dancer in the captured FRIE-vs-FRIE run (side/CPU flag, not known) */
	CH_NODES        = 0x14,	/* PoseNode array, stride 0x100 */
	CH_HEAD_NODE_A  = 0x36f2,	/* u8 node index of a head node */
	CH_HEAD_NODE_B  = 0x36f3,	/* u8 node index of the second head node */
	CH_ROOT_POS     = 0x36f4,	/* s32[3] world position (+0x3700 extra word) */
	CH_CLIP_COUNT   = 0x3704,	/* u32 */
	CH_CLIP_TABLE   = 0x3708,	/* clip pointer array */
	CH_CLIP_FRAMES  = 0x370c,	/* u16[] raw frame count per clip */
	CH_CLIP_PLAYER  = 0x3714,	/* ClipPlayer */
	CH_CAM_X        = 0x43c8,	/* s32 camera aim x offset */
	CH_FLOOR_Y      = 0x43cc,	/* s32 (floor/base height; effect spawn y) */
	CH_AIM_Y        = 0x43dc,	/* s32 camera aim height */
	CH_CLIP_INDEX   = 0x43f0,	/* s32 current clip index */
	CH_FX_BASE      = 0x4444	/* effect record array, stride 0x4c, 10 records */
};

/* ---- range 0x80022958-0x80029eb4 (c_80022958_*.c) ----------------------- */

/*
 * Per-dancer move set, 0x60 bytes, table of 14 pointers at 0x80056d64
 * (indexed by moveset_index[p], i.e. the dancer).  12 entries for the chain
 * codes (t-5)*4 + k (code = t*10 + k, t = 5..7, k = 0..3), from the
 * address arithmetic in score_active_turn (0x80022958) and hud_player (0x8002313c);
 * the prompt string format is described at hud_prompt_row (0x80023744).
 */
typedef struct MoveEntry {
	s16 enth_mult;	/* +0 gauge gain base (x 0x100 in 8.8) */
	s16 base_score;	/* +2 score gain base */
	u32 prompt;	/* +4 pointer to the prompt string [n][sym..][0xff] */
} MoveEntry;
typedef struct MoveSet {
	MoveEntry entry[12];
} MoveSet;
_Static_assert(sizeof(MoveSet) == 0x60, "MoveSet size");

#endif /* DECOMP_TYPES_H */
