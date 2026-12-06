/*
 * f_8003586c_loader.c - the battle scene loader (0x800391dc-0x8003af7c).
 *
 * The scene is built in a fixed order by loading_screen_step() (0x8003af7c),
 * a per-frame state machine driven from the mode code, which reads each DFS
 * from the disc with cd_load_file_start() and, when a file is complete, hands
 * the buffer to one of the finishers below:
 *
 *   state 0/1  P1 texture DFS  PLAYER1E\P_<CODE>A1.DFS   -> p1_assets_load
 *   state 2/3  P2 texture DFS  PLAYER1E\P_<CODE>B1.DFS   -> p2_assets_load
 *   state 4/5  stage DFS       STAGEE\ST_<CODE>.DFS      -> stage_load   (the STAGE loader; see below)
 *   state 6/7  P1 model DFS    PLAYER2\P_<CODE>A2.DFS    -> p1_dancer_finish
 *   state 8/9  P2 model DFS    PLAYER2\P_<CODE>B2.DFS    -> (read; built in state 0xb)
 *   state 10   wait for the announcer voice lines to finish
 *   state 0xb  p2_dancer_finish, flag setup, scene_start
 *   state 0xc  done: returns 0
 *   state 0xd/0xe  (single-dancer modes) PRACTI_x.DFS or DAN_VIEW.DFS -> view_assets_load
 * Missing players (selector byte 0xff) skip their states.
 *
 * NAMING: the seed table (decomp/symbols/seed.tsv) calls 0x8003a674 "stage_load".
 * It loads the STAGE (stage id = 0x80097a78): it installs the stage overlay,
 * picks a BGM, builds the stage StageCtx via workcel_build() and writes the
 * stage lighting.  The name is kept for cross-references.
 *
 * Check: cc -std=c11 -fsyntax-only -Wall -Idecomp decomp/f_8003586c_loader.c
 */
#include <stddef.h>
#include "types.h"

/* ---- the per-dancer structure -------------------------------------------- */

/*
 * One dancer's animation/render structure (a.k.a. "charStruct", "s3" in the
 * docs).  Built by dancer_build()/dancer_companion_build().  Offsets verified
 * from the loader and .claude/docs/decomp/Functions.md / .claude/docs/formats/Animations.md; fields not touched by this
 * range are pads.  A companion (second body of the same slot, e.g. a pet) is a
 * second DancerCel linked from the slot's out[1].
 */
typedef struct DancerCel {
	u8  primary;		/* +0x00 1 = the slot's main body, 0 = companion (companion promoted to 1 for dancer 10) */
	u8  field01;		/* +0x01 cleared at build/reset */
	u8  dancer;		/* +0x02 dancer id (0..13), 0xff = empty slot; companions: companion type */
	u8  side;		/* +0x03 0 = P1 slot, 1 = P2 slot (companions: side + 2) */
	u8  variant;		/* +0x04 selector high nibble (0 = PLAYER1E/2 tree, 1 = PLAYER3E/4 tree) */
	u8  flag05;		/* +0x05 set by scene_start (0x8003a8ac); 0 elsewhere (role not established) */
	u16 pad06;		/* +0x06 */
	u32 geom;		/* +0x08 sub-entry: node directory (entry0) */
	u32 anim;		/* +0x0c sub-entry: clip archive (companions copy the primary's) */
	u32 end;		/* +0x10 first byte after this build (pool cursor) */
	u8  nodes[0x2f14 - 0x14];	/* +0x14 node array, 0x100 per node (node+0xec = root link) */
	u8  tracks[0x36b4 - 0x2f14];	/* +0x2f14 30 * 0x20 track structs, then 30 * 0x20 out matrices at +0x32d4 */
	u8  node_map[0x1e];	/* +0x36b4 node -> clip-group map, 0xff = unmapped (filled here, written by the dancer overlay) */
	u8  pad36d2[0x3704 - 0x36d2];
	u32 clip_count;		/* +0x3704 */
	u32 clip_ptrs;		/* +0x3708 u32[clip_count] clip pointers */
	u32 clip_u16;		/* +0x370c u16[clip_count] */
	u32 clip_sorted;	/* +0x3710 u32[clip_count] */
	u32 field3714;		/* +0x3714 cleared */
	u8  pad3718[0x4378 - 0x3718];
	u32 field4378;		/* +0x4378 cleared */
	u32 field437c;		/* +0x437c cleared */
	u8  pad4380[0x43e8 - 0x4380];
	u16 time;		/* +0x43e8 current time, reset to 0x1000 (unit scale) */
	u8  pad43ea[0x4400 - 0x43ea];
	MATRIX light;		/* +0x4400 light-direction matrix */
	MATRIX color;		/* +0x4420 light-colour matrix */
	u8  back_rgb[3];	/* +0x4440 back colour */
} DancerCel;

_Static_assert(offsetof(DancerCel, geom) == 0x08 && offsetof(DancerCel, nodes) == 0x14, "DancerCel head");
_Static_assert(offsetof(DancerCel, node_map) == 0x36b4 && offsetof(DancerCel, clip_count) == 0x3704, "DancerCel clips");
_Static_assert(offsetof(DancerCel, time) == 0x43e8 && offsetof(DancerCel, light) == 0x4400, "DancerCel tail");
_Static_assert(offsetof(DancerCel, color) == 0x4420 && offsetof(DancerCel, back_rgb) == 0x4440, "DancerCel lights");

/* ---- globals ---------------------------------------------------------------- */
#define PTR(T, v)		((T)(uintptr_t)(v))

#define PRIM_POOL		MEM32(0x80056d9c)	/* GPU packet pool bump pointer */
#define OT_HEAD			MEM32(0x8007753c)	/* ordering table of the frame being built */
#define FRAME_DT		MEM32(0x80077540)
#define LANGUAGE		MEM8(0x80061498)	/* 0..4 */
#define SCENE_KIND		MEMS16(0x800615b8)	/* 0..4 (role not known) */
#define ACTIVE_PLAYER		MEM8(0x80068782)
#define CHART_CURSOR		MEM8(0x80068763)	/* used by the loading page as the round number index */
#define CLEAR_BG		MEM32(0x800615c8)	/* DRAWENV.isbg for both buffers (b_8001be08 main loop): 1 = the GPU clears the frame to the background (screen blank) while loading, cleared once the load finished */
#define SCORE_TIER		MEM8(0x8006876c)
#define SCORE_TIER_PREV		MEM8(0x80097a28)

#define STAGE_CTX		MEM32(0x80097a2c)	/* StageCtx* */
#define STAGE_POOL_END		MEM32(0x80097a30)
#define LOADER_STAGE_ID		MEM8(0x80097a78)	/* stage id 0..11 (in roster order) */
#define STAGE_POOL		MEM32(0x80097a74)	/* base of the stage build area */
#define STAGE_SETUP_ARG		MEM32(0x80097a70)	/* last argument of stage_setup(), reused by battle_scene_reset */
#define P1_SEL			MEM8(0x80097a84)	/* P1 selector: low nibble dancer, high nibble tree; 0xff none */
#define P2_SEL			MEM8(0x80097a85)
#define P1_BUF			MEM32(0x80097a7c)	/* P1 model DFS read buffer (also P1 pool base) */
#define P2_BUF			MEM32(0x80097a80)
#define LOAD_STEP		MEM8(0x80097a4d)	/* loading_screen_step state */
#define LOAD_FRAMES		MEM8(0x80097a4c)	/* frames the loading page has been built */
#define LOAD_TICKS		MEM32(0x80097a48)
#define LOAD_BUF		MEM32(0x80097a50)	/* current file buffer */
#define LOAD_SIZE1		MEM32(0x80097a54)	/* size of the P1 model file */
#define LOAD_SIZE2		MEM32(0x80097a58)	/* size of the P2 model file */
#define VOICE_HANDLE		MEM32(0x80097a5c)
#define SND_BANK1		MEM32(0x80097a60)	/* P1 sound bank copy */
#define SND_BANK2_TAIL		MEM32(0x80097a64)	/* end of the P1 bank copy (aligned) */
#define SND_BANK_P2		MEM32(0x80097a68)	/* P2 sound bank copy (placed at the top of the P2 buffer) */
#define VOICE_STAGE		MEM8(0x80097a6c)	/* announcer sequence 0..4 */
#define VOICE_BANK_ID		MEM8(0x80097a6d)	/* value returned by fn_80034e08 for bank 1, closed later */
#define VOICE_MISC		MEM8(0x80087666)

#define DANCER_SLOTS			MEM32(0x800693e8)	/* DancerCel* P1 */
#define DANCER_SLOT_P1_COMP		MEM32(0x800693ec)	/* DancerCel* P1 companion or 0 */
#define DANCER_SLOT_P2			MEM32(0x800693f0)
#define DANCER_SLOT_P2_COMP		MEM32(0x800693f4)
#define POOL_END_P1		MEM32(0x800693f8)
#define POOL_END_P2		MEM32(0x800693fc)
#define PROP_ROOT_P1		MEM32(0x800693d8)	/* extra "prop" root chain of P1's dancer (stages 3/7/9/13 types) */
#define PROP_ROOT_P2		MEM32(0x800693e0)

/* Tables (EXE data). */
#define TBL_DANCER_INIT		0x80057f1cu	/* u32[2][14]: per-dancer overlay init fn (side*14 + id) */
#define TBL_DANCER_POST		0x80057f8cu	/* u32[2][14]: per-dancer post-build / reset hook */
#define TBL_DANCER_TEXDESC	0x80057eacu	/* u32[2][14]: TexEntry table of the dancer (BSS 0x80056e2c..) */
#define TBL_STAGE_TEXDESC	0x80058fecu	/* u32[12]: TexEntry table per stage */
#define TBL_STAGE_SETUP		0x8005901cu	/* u32[12]: stage overlay setup fn(pool) -> end ptr */
#define TBL_DANCER_HOOK_A	0x8005940cu	/* u32[2][14] */
#define TBL_DANCER_HOOK_B	0x8005947cu	/* u32[2][14] */
#define TBL_COMM_NAMES		0x800594fcu	/* char *[5]: "DFS1\G_COMM_{E,F,G,I,S}.DFS" */
#define TBL_P1_A1_NAMES		0x80059510u	/* char *[5 langs][56]: PLAYER1E/3E P_xxxA1/B1 names */
#define TBL_P2_B1_NAMES		0x80059548u	/* same table shifted by 14 entries (B column) */
#define TBL_P1_A2_NAMES		0x80059970u	/* char *[56]: PLAYER2/4 P_xxxA2/B2 names */
#define TBL_P2_B2_NAMES		0x800599a8u
#define TBL_STAGE_NAMES		0x80059a50u	/* char *[5 langs][12]: STAGE?\ST_xxxx.DFS */
#define TBL_PRACTI_NAMES	0x80059b40u	/* char *[5] */
#define TBL_ROUND_NAMES		0x80059b54u	/* char *[]: " 1".." 12" */
#define TBL_VOICE		0x80059bd0u	/* u16[14][2]: announcer sfx id per dancer */
#define TBL_LABEL_UVWH		0x80059b94u	/* u8[5][4]: u,v,w,h of the centre label per language */
#define TBL_BAR_UVWH		0x80059ba8u	/* u8[5][8]: two bottom-label rects per language */
#define TBL_RECTS_P1		0x8005937cu	/* s16[N][4]: VRAM placement overrides, P1 layout */
#define TBL_RECTS_P2		0x80059394u	/* s16[N][4]: P2 layout */
#define TBL_PLAYER1_TIM		0x800591fcu	/* TexEntry[]: player1.tim ... */
#define TBL_PLAYER2_TIM		0x800592bcu
#define TBL_VIEW_TIM		0x8005919cu
#define TBL_NOW_TIM		0x8005931cu
#define TBL_KYOTU_TIM		0x8005904cu
#define OVERLAY_DEST_P1		MEM32(0x8001209c)	/* 0x801da7f0 */
#define OVERLAY_DEST_P2		MEM32(0x800120a0)	/* 0x801de00c */
#define OVERLAY_DEST_STAGE	MEM32(0x800120a4)	/* 0x801e1828 */

/* Constants. */
enum {
	NODE_STRIDE      = 0x100,
	NODE_ROOT_LINK   = 0xec,	/* node+0xec: next root */
	NODE_CHILD_LINK  = 0xe8,	/* node+0xe8: first child (.claude/docs/decomp/Functions.md: scene walker) */
	DANCER_EMPTY     = 0xff,
	SEL_NONE         = 0xff,
	DANCERS          = 14,
	TRACK_COUNT      = 30,		/* 30 track structs / out matrices / map bytes */
	PET_TYPE         = 0xc,		/* companion body type of dancer 5 */
	CLONE_TYPE       = 0xa,		/* companion body type of dancer 10 */
	STAGE_WITH_CLIPS = 3,
	TIME_ONE         = 0x1000,
	STEP_P1_TEX      = 0, STEP_P1_TEX_WAIT = 1, STEP_P2_TEX = 2, STEP_P2_TEX_WAIT = 3,
	STEP_STAGE       = 4, STEP_STAGE_WAIT = 5, STEP_P1_MODEL = 6, STEP_P1_MODEL_WAIT = 7,
	STEP_P2_MODEL    = 8, STEP_P2_MODEL_WAIT = 9, STEP_VOICE_WAIT = 10, STEP_FINISH = 11,
	STEP_DONE        = 12, STEP_VIEW = 13, STEP_VIEW_WAIT = 14
};

/* ---- externs ------------------------------------------------------------------ */
extern u32  archive_subentry(const u8 *base, s32 index, const u8 **data);	/* 0x8001e83c */
extern u32 *memcpy_words(u32 *dst, const u32 *src, u32 n);		/* 0x8001e0ec; n in bytes */
extern void overlay_install(const u8 *blob, u8 *dest);			/* 0x8001e768 */
extern s32  cd_load_file_sync(const char *name, void *dest);		/* 0x8001e5f0 */
/* 0x8001e694 / 0x8001e70c: the original returns their callee's v0 (file size / CdReadSync status) although
 * decomp/b_8001be08_lib.c declares them void; this file uses the returned values. */
extern s32  cd_load_file_start(const char *name, void *dest);		/* 0x8001e694: returns the file size */
extern s32  cd_read_poll(void);						/* 0x8001e70c: CdReadSync(1) result: -1 error, 0 done, >0 busy */
extern s32  is_dfs(const u32 *header);					/* 0x8001e7f4 */
extern void text_put_string(s32 col, s32 row, const char *str);		/* 0x8001ea68 */
extern u32  node_dir_fixup(const u8 *entry0, u8 *nodes);		/* 0x800299ac: returns the walk state */
extern u32  scene_walk(u8 *node, u32 state, u32 flag);			/* 0x80029a74 */
extern u8  *fn_80029d4c(u8 *node, u8 *pool);				/* per-node pool assignment, returns new pool */
extern u32  fn_80029d20(u8 *node, const void *texdesc, u32 pool, u32 pass);	/* per-node prim-template pass */
extern s32  tex_table_load_hl(TexEntry *table, const u8 *archive, s32 idx);	/* 0x80038798 */
extern s32  fn_800159e4(u32 clip_archive, u8 *out);			/* clip-pointer table builder: returns the clip count */
extern void fn_80015a14(DancerCel *c);					/* per-clip u16 sampler */
extern void fn_80015a68(u32 ptrs, u32 sorted, u32 count);		/* sorted clip index */
extern s32  fn_80016edc(u32 entry, u8 *out);				/* builds u32[] from a sub-entry; returns count */
extern void fn_8001a1f4(DancerCel *c);					/* animation start for a freshly built dancer */
extern void fn_80034a18(void);
extern void fn_80034fc8(void);
extern s32  fn_80034e08(const u8 *data, s32 idx);			/* sound bank/sequence open; returns a handle (stored at 0x80097a6d) */
extern void fn_80034e9c(s32 handle);					/* its close */
extern s32  fn_80035204(s32 id, s32 a, s32 b, s32 c);			/* sfx trigger; returns a handle */
extern s32  rand_(void);						/* 0x80050250 */
extern void fn_8004b370(s32 r, s32 g, s32 b);				/* SetFarColor */
extern void fn_8004a440(s32 near, s32 far, s32 h);			/* SetFogNearFar */
extern void fn_8004fc60(POLY_FT4 *p);					/* SetPolyFT4 */
extern void fn_8004fc80(POLY_G4 *p);					/* SetPolyG4 */
extern void fn_8004fcc0(SPRT *p);					/* SetSprt */
extern void fn_8004fce0(TILE *p);					/* SetTile */
extern void fn_8004fd40(u32 *dr, s32 dfe, s32 dtd, s32 tpage);		/* SetDrawMode(DR_MODE, ...) (no tw) */
/* Direct calls into the loaded P-overlay (addresses beyond the EXE image). */
extern void overlay_dancer12_init_p1(DancerCel *c);			/* 0x801daa68 */
extern void overlay_dancer12_init_p2(DancerCel *c);			/* 0x801de284 */

/* The default lighting every scene object receives (role inferred): two opposing lights. */
static const MATRIX DEFAULT_LIGHT = { { { 0x0b33, 0x0b33, 0 }, { -0x0b33, -0x0b33, 0 }, { 0, 0, 0 } }, 0, { 0, 0, 0 } };
static const MATRIX DEFAULT_COLOR = { { { 0x1000, -0x0800, 0 }, { 0x1000, -0x0800, 0 }, { 0x1000, -0x0800, 0 } }, 0, { 0, 0, 0 } };

/* ---- small helpers ------------------------------------------------------------ */
static u32 link_of(u32 node)
{
	return MEM32(node + NODE_ROOT_LINK);
}

static u32 fn_table(u32 base, u32 index)
{
	return MEM32(base + index * 4u);
}

typedef void (*DancerFn)(DancerCel *);

/* ============================================================================ */

/* 0x800391dc dancer_hook_a - dispatch TBL_DANCER_HOOK_A[side * 14 + dancer](c) (called from the overlay/frame code). */
void dancer_hook_a(DancerCel *c)
{
	((DancerFn)(uintptr_t)fn_table(TBL_DANCER_HOOK_A, c->dancer + c->side * (u32)DANCERS))(c);
}

/* 0x8003922c dancer_hook_b - dispatch TBL_DANCER_HOOK_B[side * 14 + dancer](c). */
void dancer_hook_b(DancerCel *c)
{
	((DancerFn)(uintptr_t)fn_table(TBL_DANCER_HOOK_B, c->dancer + c->side * (u32)DANCERS))(c);
}

/* Clear the animation bookkeeping of a dancer after (re)build. */
static void dancer_clear_runtime(DancerCel *c)
{
	c->field01 = 0;
	c->field3714 = 0;
	c->field437c = 0;
	c->field4378 = 0;
}

/* Fill the clip tables of c from its clip archive, return the end pointer (clip tables follow clip_ptrs). */
static u32 dancer_clip_tables(DancerCel *c, u32 anim_archive, u32 clip_area)
{
	u32 sorted;
	s32 n = fn_800159e4(anim_archive, PTR(u8 *, clip_area));

	c->clip_count = n;
	c->clip_u16 = clip_area + n * 4u;
	sorted = (clip_area + n * 4u + n * 2u + 3u) & ~3u;
	c->clip_sorted = sorted;
	return sorted + c->clip_count * 4u;
}

/* Build the node tree of c from `geom` and assign per-node work areas; returns nothing (nodes live in c). */
static void dancer_nodes(DancerCel *c, const u8 *geom)
{
	u8 *track_pool = (u8 *)c + 0x2f14;
	u32 state = node_dir_fixup(geom, c->nodes);
	u8 *node;
	u32 i = 0;

	for (node = c->nodes; node != NULL; node = PTR(u8 *, link_of((u32)(uintptr_t)node))) {
		state = scene_walk(node, state, 0);
		if (i < 2)
			track_pool = fn_80029d4c(node, track_pool);
		i++;
	}
	for (i = 0; i < TRACK_COUNT; i++)
		c->node_map[i] = 0xff;
}

/* Run the two prim-template passes over every root of c with descriptor table `texdesc`. */
static u32 dancer_templates(DancerCel *c, const void *texdesc, u32 pool)
{
	u8 *node;

	for (node = c->nodes; node != NULL; node = PTR(u8 *, link_of((u32)(uintptr_t)node)))
		pool = fn_80029d20(node, texdesc, pool, 0);
	for (node = c->nodes; node != NULL; node = PTR(u8 *, link_of((u32)(uintptr_t)node)))
		pool = fn_80029d20(node, texdesc, pool, 1);
	return pool;
}

/*
 * 0x8003927c dancer_companion_build - build the companion body of a dancer into
 * the pool after the primary.  desc = TexEntry table of the primary, out[0] =
 * the primary (read), out[1] = result.  `sel` is (variant << 4) | companion
 * type.  *subentry consumes one archive sub-entry (the companion's node
 * directory).  Returns the bytes used from `pool`.
 */
s32 dancer_companion_build(const void *desc, s32 side, u32 pool, u32 *out, u32 sel, const u8 *archive,
			   s32 *subentry)
{
	const u8 *geom;
	DancerCel *c;
	u32 clip_area, end;
	u32 anim_archive;

	archive_subentry(archive, (*subentry)++, &geom);
	c = PTR(DancerCel *, (pool + 3) & ~3u);
	clip_area = (u32)(uintptr_t)c + 0x4750;
	anim_archive = PTR(DancerCel *, out[0])->anim;
	c->dancer = (u8)(sel & 0xf);
	c->variant = (u8)(sel >> 4);
	c->side = (u8)(side + 2);
	c->geom = (u32)(uintptr_t)geom;
	c->clip_ptrs = clip_area;
	c->anim = anim_archive;
	end = dancer_clip_tables(c, anim_archive, clip_area);
	fn_80015a14(c);
	fn_80015a68(c->clip_ptrs, c->clip_sorted, c->clip_count);
	dancer_nodes(c, geom);

	if (c->dancer == PET_TYPE) {
		/* dancer 12 as a companion uses dedicated overlay entry points instead of the table */
		if (side == 0)
			overlay_dancer12_init_p1(c);
		else
			overlay_dancer12_init_p2(c);
	} else {
		((DancerFn)(uintptr_t)fn_table(TBL_DANCER_INIT, c->dancer + (u32)side * DANCERS))(c);
	}
	c->end = end;

	end = dancer_templates(c, desc, end);
	c->primary = 0;
	c->field01 = 0;
	c->field3714 = 0;
	c->field437c = 0;
	c->field4378 = 0;
	c->time = TIME_ONE;
	out[1] = (u32)(uintptr_t)c;
	return (s32)(end - pool);
}

/* 0x80039b20 stage_clip_u16_fill - clip_u16[i] = *(u16 *)(clip_ptrs[i] + 4) for every clip of a StageCtx. */
void stage_clip_u16_fill(StageCtx *ctx)
{
	u32 i;

	for (i = 0; i < ctx->clip_count; i++)
		*PTR(u16 *, ctx->clip_u16 + i * 2u) = *PTR(u16 *, MEM32(ctx->clip_ptrs + i * 4u) + 4u);
}

/*
 * 0x80039524 dancer_build - build one dancer slot's DancerCel (and its
 * companion / prop chain) from the model archive.  sel = (variant << 4) | dancer id,
 * side 0/1, `pool` = 4-aligned build area, out[0] receives the primary, out[1]
 * the companion (or 0).  Archive sub-entries consumed starting at `idx`:
 * node directory, clip archive, [companion directory], [prop directory for ids 3/7/9/13].
 * Returns the bytes used from `pool`.
 */
s32 dancer_build(u32 sel, s32 side, u8 *pool, u32 *out, const u8 *archive, s32 idx)
{
	const u8 *geom;
	const u8 *anim;
	DancerCel *c = (DancerCel *)pool;
	u32 clip_area, end, cursor;
	const void *desc;
	u32 node;

	archive_subentry(archive, idx++, &geom);
	archive_subentry(archive, idx++, &anim);
	clip_area = ((u32)(uintptr_t)pool + 0x4753u) & ~3u;
	c->dancer = (u8)(sel & 0xf);
	c->variant = (u8)(sel >> 4);
	c->side = (u8)side;
	c->geom = (u32)(uintptr_t)geom;
	c->clip_ptrs = clip_area;
	c->anim = (u32)(uintptr_t)anim;
	end = dancer_clip_tables(c, (u32)(uintptr_t)anim, clip_area);
	fn_80015a14(c);
	fn_80015a68(c->clip_ptrs, c->clip_sorted, c->clip_count);
	dancer_nodes(c, geom);

	((DancerFn)(uintptr_t)fn_table(TBL_DANCER_INIT, c->dancer + (u32)side * DANCERS))(c);
	c->end = end;

	desc = PTR(const void *, fn_table(TBL_DANCER_TEXDESC, (u32)side * DANCERS + c->dancer));
	end = dancer_templates(c, desc, end);
	c->primary = 1;
	c->field01 = 0;
	c->field3714 = 0;
	c->field437c = 0;
	c->field4378 = 0;
	c->time = TIME_ONE;
	out[0] = (u32)(uintptr_t)c;

	if (c->dancer == 5) {
		end += dancer_companion_build(desc, side, end, out, ((u32)c->variant << 4) | PET_TYPE, archive, &idx);
	} else if (c->dancer == 10) {
		end += dancer_companion_build(desc, side, end, out, ((u32)c->variant << 4) | CLONE_TYPE, archive, &idx);
		((DancerFn)(uintptr_t)fn_table(TBL_DANCER_POST, CLONE_TYPE + (u32)side * DANCERS))(PTR(DancerCel *, out[1]));
		/* walk the first-child chain of the companion's second root and cut each node's child link (flattens it, inferred) */
		node = link_of(out[1] + 0x14);
		while (node != 0) {
			u32 next = MEM32(node + NODE_CHILD_LINK);

			MEM32(node + NODE_CHILD_LINK) = 0;
			node = next;
		}
		PTR(DancerCel *, out[1])->primary = 1;
	} else {
		out[1] = 0;
	}

	/* same child-link cut on the primary's second root */
	node = link_of((u32)(uintptr_t)c->nodes);
	while (node != 0) {
		u32 next = MEM32(node + NODE_CHILD_LINK);

		MEM32(node + NODE_CHILD_LINK) = 0;
		node = next;
	}

	switch (c->dancer) {
	case 3: case 7: case 9: case 13: {
		/* an extra "prop" body: directory in the next sub-entry, its own node chain placed after the dancer */
		const u8 *prop_entry;
		u32 count, prop_pool, node_pool, state;
		u32 prop = end;
		u32 n;

		archive_subentry(archive, idx++, &prop_entry);
		count = *(const u32 *)prop_entry;
		if (c->dancer == 9)
			count = 2;
		prop_pool = prop + count * NODE_STRIDE;
		node_pool = prop_pool + count * 0x20;
		state = node_dir_fixup(prop_entry, PTR(u8 *, prop));
		for (n = prop; n != 0; n = link_of(n)) {
			state = scene_walk(PTR(u8 *, n), state, 1);
			prop_pool = (u32)(uintptr_t)fn_80029d4c(PTR(u8 *, n), PTR(u8 *, prop_pool));
		}
		if (c->dancer == 9) {
			u32 second = prop + NODE_STRIDE;

			state = node_dir_fixup(prop_entry, PTR(u8 *, second));
			for (n = second; n != 0; n = link_of(n)) {
				state = scene_walk(PTR(u8 *, n), state, 1);
				prop_pool = (u32)(uintptr_t)fn_80029d4c(PTR(u8 *, n), PTR(u8 *, prop_pool));
			}
			MEM32(prop + NODE_ROOT_LINK) = second;
		}
		cursor = node_pool;
		for (n = prop; n != 0; n = link_of(n))
			cursor = fn_80029d20(PTR(u8 *, n), desc, cursor, 0);
		for (n = prop; n != 0; n = link_of(n))
			cursor = fn_80029d20(PTR(u8 *, n), desc, cursor, 1);
		if (side == 0)
			PROP_ROOT_P1 = prop;
		else
			PROP_ROOT_P2 = prop;
		break;
	}
	default:
		if (side == 0)
			PROP_ROOT_P1 = 0;
		else
			PROP_ROOT_P2 = 0;
		cursor = end;
		break;
	}
	((DancerFn)(uintptr_t)fn_table(TBL_DANCER_POST, (u32)c->dancer + (u32)side * DANCERS))(c);
	return (s32)(cursor - (u32)(uintptr_t)pool);
}

/*
 * 0x80039b74 workcel_build - build the stage render context (StageCtx).
 * type = stage id 0..11, pool = destination (the loader's STAGE_POOL),
 * *out = the new ctx, archive/idx = the stage DFS and the first sub-entry to use.
 * Layout of the pool: [entry0 copy][entry1 copy][entry2 copy (type 3)][StageCtx][N nodes * 0x100]
 * [N * 0x20][root_count * (0x20 + 0x10 + 0x10)][index array][clip tables (type 3)][prim templates].
 * Returns bytes used.  From the disassembly (0x80039b74..) and .claude/docs/decomp/Functions.md.
 */
s32 workcel_build(s32 type, u32 *pool, u32 *out, const u8 *archive, s32 idx)
{
	const u8 *e;
	u32 size;
	u32 entry1;
	u32 third = 0;
	StageCtx *ctx;
	u32 cursor, node_count;
	u32 state, node, k;
	u32 pool_cursor;

	size = archive_subentry(archive, idx, &e);
	memcpy_words(pool, (const u32 *)e, size);
	entry1 = ((u32)(uintptr_t)pool + size + 3) & ~3u;
	size = archive_subentry(archive, idx + 1, &e);
	memcpy_words(PTR(u32 *, entry1), (const u32 *)e, size);
	ctx = PTR(StageCtx *, (entry1 + size + 3) & ~3u);
	if (type == STAGE_WITH_CLIPS) {
		size = archive_subentry(archive, idx + 2, &e);
		third = (u32)(uintptr_t)ctx;
		memcpy_words((u32 *)ctx, (const u32 *)e, size);
		ctx = PTR(StageCtx *, ((u32)(uintptr_t)ctx + size + 3) & ~3u);
	}

	cursor = (u32)(uintptr_t)ctx + sizeof(StageCtx);
	ctx->type = (u8)type;
	ctx->entry0 = (u32)(uintptr_t)pool;
	node_count = pool[0];
	ctx->node_base = cursor;
	cursor += node_count * NODE_STRIDE;
	ctx->node_pool = cursor;
	cursor += node_count * 0x20;
	state = node_dir_fixup((const u8 *)pool, PTR(u8 *, ctx->node_base));

	ctx->root_count = 0;
	for (node = ctx->node_base; node != 0; node = link_of(node))
		ctx->root_count++;
	ctx->root_xform = cursor;
	cursor += ctx->root_count * 0x20u;
	ctx->root_aux = cursor;
	cursor += ctx->root_count * 0x10u;
	ctx->root_scale = cursor;
	cursor += ctx->root_count * 0x10u;	/* cursor now = the byte after root_scale: the original's puVar12 */

	for (node = ctx->node_base; node != 0; node = link_of(node))
		state = scene_walk(PTR(u8 *, node), state, 0);

	/* seed every root's top matrix: identity rotation, translation = root TRS translation * 0.375 (0x600/4096) */
	node = ctx->node_base;
	for (k = 0; node != 0; k++, node = link_of(node)) {
		s32 *scale = PTR(s32 *, ctx->root_scale + k * 0x10u);
		MATRIX *xf = PTR(MATRIX *, ctx->root_xform + k * 0x20u);
		s32 *aux = PTR(s32 *, ctx->root_aux + k * 0x10u);
		s32 t[3];
		u32 i;

		scale[0] = 0x600; scale[1] = 0x600; scale[2] = 0x600; scale[3] = 0;
		xf->m[0][0] = 0x1000; xf->m[0][1] = 0; xf->m[0][2] = 0;
		xf->m[1][0] = 0;      xf->m[1][1] = 0x1000; xf->m[1][2] = 0;
		xf->m[2][0] = 0;      xf->m[2][1] = 0;      xf->m[2][2] = 0x1000;
		xf->pad = 0;
		for (i = 0; i < 3; i++) {
			/* root TRS translation words at node+0x18/+0x1c/+0x20; (a * s) / 4096 rounding toward zero */
			s32 v = (s32)MEM32(node + 0x18u + i * 4u) * scale[i];

			if (v < 0)
				v += 0xfff;
			t[i] = v >> 12;
			xf->t[i] = t[i];
			aux[i] = t[i];
		}
		MEM32(node + 0x18) = 0;
		MEM32(node + 0x1c) = 0;
		MEM32(node + 0x20) = 0;
	}

	pool_cursor = ctx->node_pool;
	for (node = ctx->node_base; node != 0; node = link_of(node))
		pool_cursor = (u32)(uintptr_t)fn_80029d4c(PTR(u8 *, node), PTR(u8 *, pool_cursor));
	(void)pool_cursor;

	ctx->index_ptr = cursor;
	ctx->index_count = fn_80016edc(entry1, PTR(u8 *, cursor));
	cursor += ctx->index_count * 4u;
	if (type == STAGE_WITH_CLIPS) {
		s32 n;

		ctx->clip_ptrs = cursor;
		n = fn_800159e4(third, PTR(u8 *, cursor));
		ctx->clip_count = n;
		ctx->clip_u16 = cursor + n * 4u;
		ctx->clip_sorted = (cursor + n * 4u + n * 2u + 3u) & ~3u;
		cursor = ctx->clip_sorted + ctx->clip_count * 4u;
		stage_clip_u16_fill(ctx);
		fn_80015a68(ctx->clip_ptrs, ctx->clip_sorted, ctx->clip_count);
	} else {
		ctx->clip_count = 0;
	}
	ctx->pool_next = cursor;
	{
		const void *desc = PTR(const void *, fn_table(TBL_STAGE_TEXDESC, (u32)type));

		for (node = ctx->node_base; node != 0; node = link_of(node))
			cursor = fn_80029d20(PTR(u8 *, node), desc, cursor, 0);
		for (node = ctx->node_base; node != 0; node = link_of(node))
			cursor = fn_80029d20(PTR(u8 *, node), desc, cursor, 1);
	}
	*out = (u32)(uintptr_t)ctx;
	return (s32)(cursor - (u32)(uintptr_t)pool);
}

/* 0x80039fd8 stage_fx_reset - blank the scene, black far colour, fog near/far 0xc48/0x1060 (h 0x60), score tier 0. */
void stage_fx_reset(void)
{
	CLEAR_BG = 1;
	fn_8004b370(0, 0, 0);		/* SetFarColor */
	fn_8004a440(0xc48, 0x1060, 0x60);	/* SetFogNearFar(near, far, h) */
	SCORE_TIER = 0;
}

/* 0x8003a020 stage_setup - remember `pool`, reset fx, run the stage overlay's setup (TBL_STAGE_SETUP); returns bytes used. */
s32 stage_setup(u32 pool)
{
	u32 (*setup)(u32);
	u32 end;

	STAGE_SETUP_ARG = pool;
	stage_fx_reset();
	setup = (u32 (*)(u32))(uintptr_t)fn_table(TBL_STAGE_SETUP, PTR(StageCtx *, STAGE_CTX)->type);
	end = setup(pool);
	return (s32)(end - pool);
}

/* Reset one slot (primary + companion) for a new run; shared by both sides of battle_scene_reset. */
static void slot_reset(u32 primary, u32 companion)
{
	DancerCel *c = PTR(DancerCel *, primary);

	if (c->dancer == DANCER_EMPTY)
		return;
	dancer_clear_runtime(c);
	c->time = TIME_ONE;
	fn_8001a1f4(c);
	if (companion != 0) {
		DancerCel *k = PTR(DancerCel *, companion);

		dancer_clear_runtime(k);	/* note: the companion's time is NOT reset here (as in the original) */
		fn_8001a1f4(k);
	}
	((DancerFn)(uintptr_t)fn_table(TBL_DANCER_POST, c->dancer + (u32)c->side * DANCERS))(c);
}

/* 0x8003a07c battle_scene_reset - restart both dancers and the stage without reloading anything. */
void battle_scene_reset(void)
{
	fn_80034a18();
	slot_reset(DANCER_SLOTS, DANCER_SLOT_P1_COMP);
	slot_reset(DANCER_SLOT_P2, DANCER_SLOT_P2_COMP);
	stage_fx_reset();
	{
		u32 (*setup)(u32) = (u32 (*)(u32))(uintptr_t)fn_table(TBL_STAGE_SETUP, PTR(StageCtx *, STAGE_CTX)->type);

		setup(STAGE_SETUP_ARG);
	}
	SCORE_TIER_PREV = 0;
}

/*
 * 0x8003a244 common_assets_load - load DFS1\G_COMM_<lang>.DFS into `buf`
 * (retrying until it parses as a DFS), copy sub-entry 0 to `dest`, build its
 * u32 index array and load the shared "kyotu" TIM table (sub-entries from 1).
 * *out receives {count, ptr}.  Returns bytes used from dest.
 */
s32 common_assets_load(u32 dest, u32 **out, u8 *buf)
{
	const u8 *e;
	u32 size;
	u32 *rec;
	u8 *array;
	s32 count;

	do {
		cd_load_file_sync(PTR(const char *, fn_table(TBL_COMM_NAMES, LANGUAGE)), buf);
	} while (is_dfs((const u32 *)buf) == 0);
	size = archive_subentry(buf, 0, &e);
	memcpy_words(PTR(u32 *, dest), (const u32 *)e, size);
	rec = PTR(u32 *, (dest + size + 3) & ~3u);
	array = (u8 *)(rec + 2);
	rec[1] = (u32)(uintptr_t)array;
	count = fn_80016edc(dest, array);
	rec[0] = (u32)count;
	tex_table_load_hl(PTR(TexEntry *, TBL_KYOTU_TIM), buf, 1);
	*out = rec;
	return (s32)((u32)(uintptr_t)array + count * 4u - dest);
}

/* Copy the s16[4] placement rectangles at `rects` into the override fields (+6..+0xc) of a TexEntry table. */
static void tex_apply_rects(TexEntry *table, const s16 *rects)
{
	TexEntry *e;

	for (e = table; *PTR(const s8 *, e->name) != 0; e++, rects += 4) {
		e->clut_x = rects[0];
		e->clut_y = rects[1];
		e->img_x = rects[2];
		e->img_y = rects[3];
	}
}

/*
 * 0x8003a338 p1_assets_load - P1's texture DFS (buffer `buf`): the player1 TIM
 * table, then the slot-0 overlay code blob, then P1's dancer TexEntry table
 * (with the P1 placement rectangles), then a sound bank; when both players are
 * present the next sub-entry is copied to STAGE_POOL as P1's second bank.
 */
void p1_assets_load(const u8 *buf)
{
	const u8 *e;
	TexEntry *tbl;
	s32 idx;
	u32 size;

	idx = tex_table_load_hl(PTR(TexEntry *, TBL_PLAYER1_TIM), buf, 0);
	archive_subentry(buf, idx, &e);
	overlay_install(e, PTR(u8 *, OVERLAY_DEST_P1));
	tbl = PTR(TexEntry *, fn_table(TBL_DANCER_TEXDESC, P1_SEL & 0xf));
	if (*PTR(const s8 *, tbl->name) != 0)
		tex_apply_rects(tbl, PTR(const s16 *, TBL_RECTS_P1));
	idx = tex_table_load_hl(tbl, buf, idx + 1);
	archive_subentry(buf, idx, &e);
	fn_80034e08(e, 0);
	if (P1_SEL != SEL_NONE && P2_SEL != SEL_NONE) {
		SND_BANK1 = STAGE_POOL;
		size = archive_subentry(buf, idx + 1, &e);
		memcpy_words(PTR(u32 *, SND_BANK1), (const u32 *)e, size);
		SND_BANK2_TAIL = (SND_BANK1 + size + 3) & ~3u;
	}
}

/*
 * 0x8003a4d8 p2_assets_load - as p1_assets_load for P2: slot-1 overlay (to the
 * address in OVERLAY_DEST_P2), P2's TexEntry table (row 1 of the table, P2 rectangles),
 * P2's sound bank copied to the top of P2's buffer, and, with two players, the
 * next sub-entry copied to SND_BANK2_TAIL.
 */
void p2_assets_load(const u8 *buf)
{
	const u8 *e;
	TexEntry *tbl;
	s32 idx;
	u32 size, aligned;

	idx = tex_table_load_hl(PTR(TexEntry *, TBL_PLAYER2_TIM), buf, 0);
	archive_subentry(buf, idx, &e);
	idx++;
	overlay_install(e, PTR(u8 *, OVERLAY_DEST_P2));
	tbl = PTR(TexEntry *, fn_table(TBL_DANCER_TEXDESC, DANCERS + (P2_SEL & 0xf)));
	if (*PTR(const s8 *, tbl->name) != 0)
		tex_apply_rects(tbl, PTR(const s16 *, TBL_RECTS_P2));
	idx = tex_table_load_hl(tbl, buf, idx);
	size = archive_subentry(buf, idx, &e);
	aligned = (size + 3) & ~3u;
	/* destination = P2 buffer + 0x7a130 - aligned: the bank sits at the top of a 0x7a130-byte area (BSS arithmetic as in the original) */
	SND_BANK_P2 = P2_BUF - (aligned - 0x7a130u);
	memcpy_words(PTR(u32 *, SND_BANK_P2), (const u32 *)e, aligned);
	if (P1_SEL != SEL_NONE && P2_SEL != SEL_NONE) {
		size = archive_subentry(buf, idx + 1, &e);
		memcpy_words(PTR(u32 *, SND_BANK2_TAIL), (const u32 *)e, size);
	}
}

/*
 * 0x8003a674 stage_load (the STAGE loader; see file header).  `buf` = the stage
 * DFS.  Sub-entry 0 is the stage overlay (installed at OVERLAY_DEST_STAGE),
 * sub-entry 1 a list of sequences (count at +4, 3 words per record): one is
 * started (stages with bit set in 0xc07 - ids 0,1,2,10,11 - always start
 * record 0 and then a random one of the rest, the others a random one of all);
 * with two players the two bank copies are opened and the voice sequencer is
 * reset.  Then the stage's TexEntry table is loaded (sub-entries from 2),
 * the StageCtx built (workcel_build) and the default lighting written.
 */
void stage_load(const u8 *buf)
{
	const u8 *e;
	StageCtx *ctx;
	u32 first = 0, count, pick;
	s32 idx;

	archive_subentry(buf, 0, &e);
	overlay_install(e, PTR(u8 *, OVERLAY_DEST_STAGE));
	archive_subentry(buf, 1, &e);
	count = *(const u32 *)(e + 4) / 3;
	if ((1u << (LOADER_STAGE_ID & 0x1f)) & 0xc07u) {
		fn_80034e08(e, 0);
		first = 1;
		count = count - 1;
	}
	pick = (u32)rand_() % count;
	fn_80034e08(e, (s32)(first + pick));
	if (P1_SEL != SEL_NONE && P2_SEL != SEL_NONE) {
		VOICE_BANK_ID = (u8)fn_80034e08(PTR(const u8 *, SND_BANK1), 0);
		fn_80034e08(PTR(const u8 *, SND_BANK2_TAIL), 0);
		VOICE_STAGE = 0;
	}
	idx = tex_table_load_hl(PTR(TexEntry *, fn_table(TBL_STAGE_TEXDESC, LOADER_STAGE_ID)), buf, 2);
	STAGE_POOL_END = (u32)workcel_build(LOADER_STAGE_ID, PTR(u32 *, STAGE_POOL), (u32 *)(uintptr_t)0x80097a2c, buf, idx);
	ctx = PTR(StageCtx *, STAGE_CTX);
	STAGE_POOL_END = STAGE_POOL + STAGE_POOL_END;
	ctx->back_rgb[2] = ctx->back_rgb[1] = ctx->back_rgb[0] = 0x80;
	SCORE_TIER_PREV = 0;
	ctx->color = DEFAULT_COLOR;
	ctx->light = DEFAULT_LIGHT;
}

/*
 * 0x8003a8ac scene_start - choose which slot(s) get flag05 = 1 from SCENE_KIND
 * (only when both players exist), then run the stage setup and advance STAGE_POOL_END.
 *   mode 0           : both slots
 *   mode 1, 3, 4     : the slot that is NOT ACTIVE_PLAYER's (P1 when ACTIVE_PLAYER != 0)
 *   mode 2 or > 4    : neither
 */
void scene_start(void)
{
	CLEAR_BG = 1;
	if (P1_SEL != SEL_NONE && P2_SEL != SEL_NONE) {
		u8 f1 = 0, f2 = 0;

		switch (SCENE_KIND) {
		case 0:
			f1 = 1; f2 = 1;
			break;
		case 1: case 3: case 4:
			if (ACTIVE_PLAYER == 0) { f1 = 0; f2 = 1; }
			else                    { f1 = 1; f2 = 0; }
			break;
		default:
			break;
		}
		PTR(DancerCel *, DANCER_SLOTS)->flag05 = f1;
		if (DANCER_SLOT_P1_COMP != 0)
			PTR(DancerCel *, DANCER_SLOT_P1_COMP)->flag05 = f1;
		PTR(DancerCel *, DANCER_SLOT_P2)->flag05 = f2;
		if (DANCER_SLOT_P2_COMP != 0)
			PTR(DancerCel *, DANCER_SLOT_P2_COMP)->flag05 = f2;
	}
	STAGE_POOL_END = STAGE_POOL_END + (u32)stage_setup(STAGE_POOL_END);
}

/* The lighting every dancer receives (note back colour 0xc0, brighter than the stage's 0x80). */
static void dancer_set_lighting(DancerCel *c)
{
	c->back_rgb[2] = c->back_rgb[1] = c->back_rgb[0] = 0xc0;
	c->color = DEFAULT_COLOR;
	c->light = DEFAULT_LIGHT;
}

/* 0x8003a9cc p1_dancer_finish - build P1's dancer (archive `buf` of `size` bytes, pool after it), light it, start animation. */
void p1_dancer_finish(u32 buf, s32 size)
{
	u32 pool = (P1_BUF + (u32)size + 3) & ~3u;

	POOL_END_P1 = (u32)dancer_build(P1_SEL, 0, PTR(u8 *, pool), (u32 *)(uintptr_t)0x800693e8, PTR(const u8 *, buf), 0);
	POOL_END_P1 = pool + POOL_END_P1;
	dancer_set_lighting(PTR(DancerCel *, DANCER_SLOTS));
	fn_8001a1f4(PTR(DancerCel *, DANCER_SLOTS));
	if (DANCER_SLOT_P1_COMP != 0) {
		dancer_set_lighting(PTR(DancerCel *, DANCER_SLOT_P1_COMP));
		fn_8001a1f4(PTR(DancerCel *, DANCER_SLOT_P1_COMP));
	}
}

/* 0x8003abc4 p2_dancer_finish - as p1_dancer_finish for P2; first opens P2's sound bank. */
void p2_dancer_finish(u32 buf, s32 size)
{
	u32 pool;

	fn_80034e08(PTR(const u8 *, SND_BANK_P2), 0);
	pool = (P2_BUF + (u32)size + 3) & ~3u;
	POOL_END_P2 = (u32)dancer_build(P2_SEL, 1, PTR(u8 *, pool), (u32 *)(uintptr_t)0x800693f0, PTR(const u8 *, buf), 0);
	POOL_END_P2 = pool + POOL_END_P2;
	dancer_set_lighting(PTR(DancerCel *, DANCER_SLOT_P2));
	fn_8001a1f4(PTR(DancerCel *, DANCER_SLOT_P2));
	if (DANCER_SLOT_P2_COMP != 0) {
		dancer_set_lighting(PTR(DancerCel *, DANCER_SLOT_P2_COMP));
		fn_8001a1f4(PTR(DancerCel *, DANCER_SLOT_P2_COMP));
	}
}

/*
 * 0x8003add0 view_assets_load - single-dancer modes: the "now" TIM table, then
 * either (SCENE_KIND 3) a sound bank, or the view1 TIM table with the placement
 * rectangles of P2's layout when P1 exists, else P1's (the layout of the present dancer).
 */
void view_assets_load(const u8 *buf)
{
	const u8 *e;
	s32 idx = tex_table_load_hl(PTR(TexEntry *, TBL_NOW_TIM), buf, 0);

	if (SCENE_KIND == 3) {
		archive_subentry(buf, idx, &e);
		fn_80034e08(e, 0);
	} else {
		TexEntry *tbl = PTR(TexEntry *, TBL_VIEW_TIM);
		const s16 *rects = PTR(const s16 *, P1_SEL == SEL_NONE ? TBL_RECTS_P1 : TBL_RECTS_P2);

		if (*PTR(const s8 *, tbl->name) != 0)
			tex_apply_rects(tbl, rects);
		tex_table_load_hl(tbl, buf, idx);
	}
}

/* 0x8003aee0 dancer_slot_clear - mark the missing player's slot empty (dancer = 0xff) and clear all flag05 bytes. */
void dancer_slot_clear(void)
{
	DancerCel *c;

	if (P1_SEL == SEL_NONE) {
		DANCER_SLOT_P1_COMP = 0;
		DANCER_SLOTS = P1_BUF;
		c = PTR(DancerCel *, P1_BUF);
	} else {
		DANCER_SLOT_P2_COMP = 0;
		DANCER_SLOT_P2 = P2_BUF;
		c = PTR(DancerCel *, P2_BUF);
	}
	c->primary = 0;
	c->dancer = DANCER_EMPTY;
	PTR(DancerCel *, DANCER_SLOTS)->flag05 = 0;
	if (DANCER_SLOT_P1_COMP != 0)
		PTR(DancerCel *, DANCER_SLOT_P1_COMP)->flag05 = 0;
	PTR(DancerCel *, DANCER_SLOT_P2)->flag05 = 0;
	if (DANCER_SLOT_P2_COMP != 0)
		PTR(DancerCel *, DANCER_SLOT_P2_COMP)->flag05 = 0;
}

/* ---- loading screen --------------------------------------------------------- */

static void *prim_alloc(u32 bytes)
{
	u32 p = PRIM_POOL;

	PRIM_POOL = p + bytes;
	return PTR(void *, p);
}

/* AddPrim at OT slot `slot` (a pointer into the table). */
static void ot_add(u32 *slot, void *prim)
{
	u32 *tag = prim;

	*tag = (*tag & 0xff000000u) | (*slot & 0x00ffffffu);
	*slot = (*slot & 0xff000000u) | ((u32)(uintptr_t)prim & 0x00ffffffu);
}

/*
 * A SPRT preceded by a DR_MODE (dfe 1, dtd 1, tpage 0) at OT slot 0: 7 words
 * from the pool, DR_MODE first, SPRT after; colour 0x80 (neutral).
 */
static void hud_sprite(s32 x, s32 y, u8 u, u8 v, u16 clut, u16 w, u16 h)
{
	u32 *dr = prim_alloc(7 * sizeof(u32));
	SPRT *s = (SPRT *)(dr + 2);
	u32 *ot = PTR(u32 *, OT_HEAD);

	fn_8004fcc0(s);
	s->r0 = 0x80; s->g0 = 0x80; s->b0 = 0x80;
	s->x0 = (s16)x; s->y0 = (s16)y;
	s->u0 = u; s->v0 = v; s->clut = clut;
	s->w = (s16)w; s->h = (s16)h;
	fn_8004fd40(dr, 1, 1, 0);
	/* ot -> dr -> sprite -> old head */
	ot_add(ot, s);
	*dr = (*dr & 0xff000000u) | ((u32)(uintptr_t)s & 0x00ffffffu);
	*ot = (*ot & 0xff000000u) | ((u32)(uintptr_t)dr & 0x00ffffffu);
}

/* A flat black TILE at OT slot `slot_index`. */
static void hud_tile(s32 slot_index, s16 y, s16 h)
{
	TILE *t = prim_alloc(sizeof(TILE));
	u32 *ot = PTR(u32 *, OT_HEAD);

	fn_8004fce0(t);
	t->r0 = 0; t->g0 = 0; t->b0 = 0;
	t->x0 = 0; t->y0 = y; t->w = 0x200; t->h = h;
	ot_add(ot + slot_index, t);
}

/* A POLY_G4 gradient bar black(v0,v2) -> white(v1,v3) at OT slot 0. */
static void hud_gradient(s16 x0, s16 y0, s16 x1, s16 y1, s16 x2, s16 y2, s16 x3, s16 y3)
{
	POLY_G4 *g = prim_alloc(sizeof(POLY_G4));

	fn_8004fc80(g);
	g->r0 = g->g0 = g->b0 = 0;
	g->r2 = g->g2 = g->b2 = 0;
	g->r1 = g->g1 = g->b1 = 0xff;
	g->r3 = g->g3 = g->b3 = 0xff;
	g->x0 = x0; g->y0 = y0; g->x1 = x1; g->y1 = y1;
	g->x2 = x2; g->y2 = y2; g->x3 = x3; g->y3 = y3;
	ot_add(PTR(u32 *, OT_HEAD), g);
}

/* Draw the loading page (built for the first two frames, one per buffer). */
static void loading_page_build(void)
{
	u32 lang = LANGUAGE;
	const u8 *label = PTR(const u8 *, TBL_LABEL_UVWH + lang * 4);
	const u8 *bar = PTR(const u8 *, TBL_BAR_UVWH + lang * 8);

	if ((u32)(SCENE_KIND - 3) > 1) {
		POLY_FT4 *edge;

		if (SCENE_KIND == 1) {
			/* "STAGE" + round number, columns per language from the strings "&%%#$" / ",,,++" */
			static const char *const col_a = "&%%#$";
			static const char *const col_b = ",,,++";

			MEM16(0x80068458) = 2;
			MEM16(0x8006845a) = 0;
			text_put_string(col_a[lang], 2, PTR(const char *, fn_table(0x80055824u, lang)));
			text_put_string(col_b[lang], 2, PTR(const char *, fn_table(TBL_ROUND_NAMES, CHART_CURSOR)));
		}
		/* zero-size placeholder sprites (their w,h are stored as 0 in the original) */
#ifndef BUST_NTSC_U
		hud_sprite(10, 0x26, 0, 0, 0, 0, 0);
		hud_sprite((P1_SEL & 0xf) == 0xd ? 0x15e : 0x180, 0x45, 0, 0, 0x40, 0, 0);
#else
		hud_sprite(10, 0x1e, 0, 0, 0, 0, 0);	/* NTSC: PAL y 0x26 */
		hud_sprite((P1_SEL & 0xf) == 0xd ? 0x15e : 0x180, 0x3d, 0, 0, 0x40, 0, 0);	/* NTSC: PAL y 0x45 */
#endif
		/* 1-pixel-wide vertical strip at the right edge */
		edge = prim_alloc(sizeof(POLY_FT4));
		fn_8004fc60(edge);
		edge->r0 = edge->g0 = edge->b0 = 0x80;
#ifndef BUST_NTSC_U
		edge->x0 = edge->x2 = 0x1f5; edge->y0 = edge->y1 = 0x8a;
		edge->x1 = edge->x3 = 0x1f6; edge->y2 = edge->y3 = 0xd9;
#else
		edge->x0 = edge->x2 = 0x1f5; edge->y0 = edge->y1 = 0x82;	/* NTSC: PAL 0x8a */
		edge->x1 = edge->x3 = 0x1f6; edge->y2 = edge->y3 = 0xd1;	/* NTSC: PAL 0xd9 */
#endif
		edge->u0 = 0;    edge->v0 = 0;
		edge->u1 = 0xff; edge->v1 = 0;
		edge->u2 = 0;    edge->v2 = 0xff;
		edge->u3 = 0xff; edge->v3 = 0xff;
		edge->clut = 0; edge->tpage = 0;
		ot_add(PTR(u32 *, OT_HEAD), edge);
#ifndef BUST_NTSC_U
		hud_sprite((P2_SEL & 0xf) == 0xd ? 0xa2 : 0x80, 0xa9, 0, 0, 0, 0, 0);
#else
		hud_sprite((P2_SEL & 0xf) == 0xd ? 0xa2 : 0x80, 0xa1, 0, 0, 0, 0, 0);	/* NTSC: PAL y 0xa9 */
#endif
		/* centre label, language dependent */
#ifndef BUST_NTSC_U
		hud_sprite(0x100 - (label[2] >> 1), 0x80 - (label[3] >> 1), label[0], label[1], 0, label[2], label[3]);
		hud_gradient(0x80, 0x26, 0x200, 0x26, 0xdc, 0x76, 0x25c, 0x76);
		hud_gradient(0x181, 0x8a, 0, 0x8a, 0x125, 0xda, (s16)0xffa4, 0xda);
#else
		hud_sprite(0x100 - (label[2] >> 1), 0x78 - (label[3] >> 1), label[0], label[1], 0, label[2], label[3]);	/* NTSC: PAL y 0x80 - (label[3] >> 1) */
		hud_gradient(0x80, 0x1e, 0x200, 0x1e, 0xdc, 0x6e, 0x25c, 0x6e);	/* NTSC: PAL y 0x26, 0x76 */
		hud_gradient(0x181, 0x82, 0, 0x82, 0x125, 0xd2, (s16)0xffa4, 0xd2);	/* NTSC: PAL y 0x8a, 0xda */
#endif
		/* black letterbox bars at the far end of the OT (slot 0xfff) */
		hud_tile(0xfff, 0, 0x1e);
		hud_tile(0xfff, 0x6e, 0x14);
		hud_tile(0xfff, 0xd2, 0x1e);
	}
	/* bottom label (all modes), second part only for languages that have one */
#ifndef BUST_NTSC_U
	hud_sprite(0x1e, 0xe0, bar[0], bar[1], 0, bar[2], bar[3]);
#else
	hud_sprite(0x1e, 0xd8, bar[0], bar[1], 0, bar[2], bar[3]);	/* NTSC: PAL y 0xe0 */
#endif
	if (bar[6] != 0)
#ifndef BUST_NTSC_U
		hud_sprite(bar[2] + 0x1e, 0xe0, bar[4], bar[5], 0, bar[6], bar[7]);
#else
		hud_sprite(bar[2] + 0x1e, 0xd8, bar[4], bar[5], 0, bar[6], bar[7]);	/* NTSC: PAL y 0xe0 */
#endif
}

/* Name of the DFS for a (table, language, selector) triple: table[lang*56 + (sel >> 4) * 28 + (sel & 0xf)]. */
static const char *name_lang_sel(u32 base, u32 lang, u32 sel)
{
	return PTR(const char *, fn_table(base, lang * 0x38 + (sel >> 4) * 0x1c + (sel & 0xf)));
}

/* Name without language (PLAYER2/4 trees): table[(sel >> 4) * 28 + (sel & 0xf)]. */
static const char *name_sel(u32 base, u32 sel)
{
	return PTR(const char *, fn_table(base, (sel >> 4) * 0x1c + (sel & 0xf)));
}

/* Result of polling the read that is in flight: returns 1 = file complete and valid, 0 = retry from the start state, -1 = still busy. */
static int read_complete(void)
{
	s32 status = cd_read_poll();

	if (status == -1)
		return 0;
	if (status != 0)
		return -1;
	return is_dfs((const u32 *)PTR(const void *, LOAD_BUF)) != 0 ? 1 : 0;
}

/*
 * 0x8003af7c loading_screen_step - advance the scene load by one frame.
 * Called with 0 to initialise (returns 0xffffffff), then with 1 every frame;
 * returns 1 while loading and 0 when the scene is ready.  See the file header
 * for the state table.  File-complete protocol per state pair (N, N+1): state N
 * starts the read; state N+1 polls: still busy -> keep waiting, error or not a
 * DFS -> back to state N (re-read), complete -> run the finisher and go on.
 * Every call (except the finishing 0) also builds the loading page for states
 * 4..12 during the first two frames and runs the announcer voice sequence.
 */
u32 loading_screen_step(s32 run)
{
	u32 lang = LANGUAGE;
	int r;

	if (run == 0) {
		LOAD_STEP = 0;
		if (P1_SEL == SEL_NONE || P2_SEL == SEL_NONE)
			LOAD_STEP = STEP_VIEW;
		LOAD_TICKS = 0;
		LOAD_FRAMES = 0;
		LOAD_BUF = P1_BUF;
		return 0xffffffffu;
	}

	switch (LOAD_STEP) {
	case STEP_P1_TEX:
		if (P1_SEL == SEL_NONE) {
			LOAD_STEP = STEP_P2_TEX;
			break;
		}
		cd_load_file_start(name_lang_sel(TBL_P1_A1_NAMES, lang, P1_SEL), PTR(void *, LOAD_BUF));
		LOAD_STEP = STEP_P1_TEX_WAIT;
		break;
	case STEP_P1_TEX_WAIT:
		r = read_complete();
		if (r < 0) goto draw;
		if (r > 0) {
			p1_assets_load(PTR(const u8 *, LOAD_BUF));
			LOAD_STEP = STEP_P2_TEX;
		} else {
			LOAD_STEP = STEP_P1_TEX;
		}
		break;
	case STEP_P2_TEX:
		if (P2_SEL == SEL_NONE) {
			LOAD_STEP = STEP_STAGE;
			break;
		}
		cd_load_file_start(name_lang_sel(TBL_P2_B1_NAMES, lang, P2_SEL), PTR(void *, LOAD_BUF));
		LOAD_STEP = STEP_P2_TEX_WAIT;
		break;
	case STEP_P2_TEX_WAIT:
		r = read_complete();
		if (r < 0) goto draw;
		if (r > 0) {
			p2_assets_load(PTR(const u8 *, LOAD_BUF));
			LOAD_STEP = STEP_STAGE;
		} else {
			LOAD_STEP = STEP_P2_TEX;
		}
		break;
	case STEP_STAGE:
		cd_load_file_start(PTR(const char *, fn_table(TBL_STAGE_NAMES, lang * 0xc + LOADER_STAGE_ID)), PTR(void *, LOAD_BUF));
		LOAD_STEP = STEP_STAGE_WAIT;
		break;
	case STEP_STAGE_WAIT:
		r = read_complete();
		if (r < 0) goto draw;
		if (r > 0) {
			stage_load(PTR(const u8 *, LOAD_BUF));
			LOAD_STEP = STEP_P1_MODEL;
		} else {
			LOAD_STEP = STEP_STAGE;
		}
		break;
	case STEP_P1_MODEL:
		if (P1_SEL == SEL_NONE) {
			LOAD_STEP = STEP_P2_MODEL;
			break;
		}
		LOAD_BUF = P1_BUF;
		LOAD_SIZE1 = (u32)cd_load_file_start(name_sel(TBL_P1_A2_NAMES, P1_SEL), PTR(void *, LOAD_BUF));
		LOAD_STEP = STEP_P1_MODEL_WAIT;
		break;
	case STEP_P1_MODEL_WAIT:
		r = read_complete();
		if (r < 0) goto draw;
		if (r > 0) {
			p1_dancer_finish(LOAD_BUF, (s32)LOAD_SIZE1);
			LOAD_STEP = STEP_P2_MODEL;
		} else {
			LOAD_STEP = STEP_P1_MODEL;
		}
		break;
	case STEP_P2_MODEL:
		if (P2_SEL == SEL_NONE) {
			LOAD_STEP = STEP_FINISH;
		} else {
			LOAD_BUF = P2_BUF;
			LOAD_SIZE2 = (u32)cd_load_file_start(name_sel(TBL_P2_B2_NAMES, P2_SEL), PTR(void *, LOAD_BUF));
			LOAD_STEP = STEP_P2_MODEL_WAIT;
		}
		break;
	case STEP_P2_MODEL_WAIT:
		r = read_complete();
		if (r < 0) goto draw;
		if (r > 0)
			LOAD_STEP = STEP_VOICE_WAIT;	/* the P2 build happens in STEP_FINISH */
		else
			LOAD_STEP = STEP_P2_MODEL;
		break;
	case STEP_FINISH:
		if (P2_SEL != SEL_NONE)
			p2_dancer_finish(LOAD_BUF, (s32)LOAD_SIZE2);
		if (P1_SEL == SEL_NONE || P2_SEL == SEL_NONE)
			dancer_slot_clear();
		scene_start();
		LOAD_STEP = STEP_DONE;
		/* fall through */
	case STEP_DONE:
		if (P1_SEL == SEL_NONE || P2_SEL == SEL_NONE || VOICE_STAGE > 3)
			return 0;
		goto draw;
	case STEP_VIEW: {
		const char *name = (SCENE_KIND == 3) ? PTR(const char *, fn_table(TBL_PRACTI_NAMES, lang))
						    : "dfs1\\DAN_VIEW.DFS";

		cd_load_file_start(name, PTR(void *, LOAD_BUF));
		LOAD_STEP = STEP_VIEW_WAIT;
		break;
	}
	case STEP_VIEW_WAIT:
		r = read_complete();
		if (r < 0) goto draw;
		if (r > 0) {
			view_assets_load(PTR(const u8 *, LOAD_BUF));
			LOAD_STEP = STEP_P1_TEX;	/* then the normal chain (empty slots are skipped) */
			break;
		}
		LOAD_STEP = STEP_VIEW;
		break;
	default:
		break;			/* STEP_VOICE_WAIT (10): nothing to start */
	}

draw:
	if ((u32)(LOAD_STEP - STEP_STAGE) < 9) {
		if (LOAD_FRAMES < 2) {
			loading_page_build();
			if (LOAD_FRAMES == 1)
				CLEAR_BG = 0;
			LOAD_FRAMES = LOAD_FRAMES + 1;
		}
		fn_80034fc8();
		if ((u32)(SCENE_KIND - 3) < 2) {
			if (LOAD_STEP == STEP_VOICE_WAIT) {
				LOAD_STEP = STEP_FINISH;
				VOICE_STAGE = 4;
			}
		} else if (VOICE_STAGE == 1) {
			if (MEM16(0x80077598u + VOICE_HANDLE * 8u) & 0x8000) {
				VOICE_HANDLE = (u32)fn_80035204(0x20f0, -1, -1, -1);
				VOICE_STAGE = 2;
			}
		} else if (VOICE_STAGE < 2) {
			if (VOICE_STAGE == 0) {
				VOICE_MISC = 0;
				VOICE_HANDLE = (u32)fn_80035204(MEM16(TBL_VOICE + (P1_SEL & 0xfu) * 4u), -1, -1, -1);
				VOICE_STAGE = 1;
			}
		} else if (VOICE_STAGE == 2) {
			if (MEM16(0x80077598u + VOICE_HANDLE * 8u) & 0x8000) {
				u32 d2 = P2_SEL & 0xf;
				u32 which = 1;

				if ((P1_SEL & 0xf) != d2)
					which = (d2 - 0xb < 2) ^ 1;
				VOICE_HANDLE = (u32)fn_80035204(MEM16(TBL_VOICE + which * 2u + d2 * 4u), -1, -1, -1);
				VOICE_STAGE = 3;
			}
		} else if (VOICE_STAGE == 3 && (MEM16(0x80077598u + VOICE_HANDLE * 8u) & 0x8000) != 0 &&
			   LOAD_STEP == STEP_VOICE_WAIT) {
			fn_80034e9c(VOICE_BANK_ID);
			LOAD_STEP = STEP_FINISH;
			VOICE_STAGE = 4;
		}
	}
	LOAD_TICKS = LOAD_TICKS + FRAME_DT;
	return 1;
}
