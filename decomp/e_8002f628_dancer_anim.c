#ifndef BUST_NTSC_U
/*
 * e_8002f628_dancer_anim.c - dancer animation controller and per-frame driver
 * (0x800300d0-0x800321e0).
 *
 * Range 0x8002f628-0x80035678, slice "dancer".  Everything that moves a dancer's
 * clip forward, translates move ids to clip indices, blends the sampled pose and
 * renders the result.  Names of the per-dancer fields follow .claude/docs/decomp/Functions.md
 * ("Per-player anim struct s3") and .claude/docs/formats/Animations.md; every offset below is taken
 * from the disassembly.
 *
 * Two structures:
 *
 *	DancerAnim ("anim", the doc's s3, WorkCel base - 0x14).  Huge (0x4740+ bytes),
 *	accessed by byte offset through ANIM(); the offsets used in this range are the
 *	A_* constants below.
 *
 *	DancerCtrl (0x44 bytes, 4 live: 0x80069400/0x80069444 for side 0, +0x88 for side 1;
 *	the second one of each pair drives the partner dancer).  Holds the clip
 *	cursor in 4.28 fixed point and the crossfade state.  Defined below.
 *
 * Clip time: 'rate' is frames per tick in 4.28 fixed point (0x9999999 = 0.6);
 * each tick adds it to 'frac'; the carry (bits 28+) advances the clip frame
 * anim->frame.  A tick is one unit of frame_dt (0x80077540).
 *
 * Callers pass the dancer as the DancerCtrl pointer (b_8001be08_dancer.c calls it
 * "dancer"): dancer_cmd / clip_advance below are its entry points.
 */
#else
/*
 * e_8002f628_dancer_anim.c - dancer animation controller and per-frame driver
 * (0x800300d0-0x800321e0).
 *
 * Range 0x8002f628-0x80035678, slice "dancer".  Everything that moves a dancer's
 * clip forward, translates move ids to clip indices, blends the sampled pose and
 * renders the result.  Names of the per-dancer fields follow .claude/docs/decomp/Functions.md
 * ("Per-player anim struct s3") and .claude/docs/formats/Animations.md; every offset below is taken
 * from the disassembly.
 *
 * Two structures:
 *
 *	DancerAnim ("anim", the doc's s3, WorkCel base - 0x14).  Huge (0x4740+ bytes),
 *	accessed by byte offset through ANIM(); the offsets used in this range are the
 *	A_* constants below.
 *
 *	DancerCtrl (0x44 bytes, 4 live: 0x80069400/0x80069444 for side 0, +0x88 for side 1;
 *	the second one of each pair drives the partner dancer).  Holds the clip
 *	cursor in 4.28 fixed point and the crossfade state.  Defined below.
 *
 * Clip time: 'rate' is frames per tick in 4.28 fixed point (0x8000000 = 0.5: 30 animation
 * frames a second at 60 ticks; PAL 0x9999999 = 0.6 at 50, the same 30 frames a second);
 * each tick adds it to 'frac'; the carry (bits 28+) advances the clip frame
 * anim->frame.  A tick is one unit of frame_dt (0x80077540).
 *
 * Callers pass the dancer as the DancerCtrl pointer (b_8001be08_dancer.c calls it
 * "dancer"): dancer_cmd / clip_advance below are its entry points.
 */
#endif
#include "types.h"

/* ---- globals ------------------------------------------------------------- */
#define frame_dt          MEMS32(0x80077540)	/* ticks elapsed since last frame (0 when paused) */
#define stage_ctx         MEM32(0x80097a2c)	/* active stage/render context; byte +0 = stage id (roster order), +0xc = stage WorkCel array */
#define scene_kind        MEM32(0x800615b8)	/* 3/4 = non-battle presentations (checked as "== 4" and "not 3/4"; inferred); 0 in the battle modes */
#define VIEW_MATRIX      ((MATRIX *)(uintptr_t)0x80061410u) /* the camera MATRIX passed to every GTE load */
#define light_matrix_ptr   MEM32(0x800693c0)	/* = current anim + 0x4400 (set each render_driver call) */
#define g_dancer_char2    MEM32(0x800693d0)	/* last anim rendered with char_id 2 (FRIE) */
#define g_dancer_char4    MEM32(0x800693d4)	/* last anim rendered with char_id 4 */
#define g_dancer_char7    MEM32(0x800693dc)	/* last anim rendered with char_id 7 */
#define dancer_slots(i)  MEM32(0x800693e8u + 4u * (u32)(i)) /* [2*side] main anim, [2*side+1] partner anim */
#define partner_anim(side) MEM32(0x800693ecu + 8u * (u32)(side))
#define scratch_sp_save   MEM32(0x1f8003fc)	/* scratchpad word that holds the caller's $sp while the stack lives in the scratchpad */
#define sfx_player_hint   MEM16(0x80087666)	/* 0xffff for side 0, 1 for side 1 before sfx_play; cleared by sfx_play (also see b_8001be08 player_side_hint) */
#define sprite_visible_cnt MEMS32(0x80061474)	/* > 0 enables the shadow pass in render_driver (inferred: shadow/reflection count) */

/* ---- tables in the EXE (addresses; the byte values are in .claude/docs/decomp/e_8002f628.md) --------- */
#define T_CLIP_CMD(i)     MEM8(0x80055884u + (u32)(i))	/* move id 0..35 -> e1 clip */
#define T_CLIP_ALT(r, k)  MEM8(0x800558a8u + 4u * (u32)(r) + (u32)(k)) /* 15 rows {base, alt, cond0, cond1} */
#define T_CLIP_SOLO(i)    MEM8(0x800558e4u + (u32)(i))	/* ids 50-52, 60-62, 70-72 -> clips 51..59 */
#define T_CLIP_STATE(i)   MEM8(0x800558f0u + (u32)(i))	/* ids 100-179 -> clips (0xff = unused) */
#define T_CLIP_PAIR_A(i)  MEM8(0x80055940u + (u32)(i))	/* letter ids 200+: first clip */
#define T_CLIP_PAIR_B(i)  MEM8(0x80055948u + (u32)(i))	/* letter ids 200+: second clip, played after the first */
#define T_CHAR_SCALE(c)   MEM8(0x80055950u + (u32)(c))	/* per-character model scale, 4096 = 1.0 (values 34..144, mostly ~128 = 0.031); index char_id */
#define T_CHAR_FN(c, s)   MEM32(0x80055978u + 4u * (u32)(c) + 0x38u * (u32)(s)) /* per-character frame callback (overlay addresses) */
#define T_STR_DBI(i)      MEM32(0x80055960u + 4u * (u32)(i)) /* char* table: bin1\game.dbi, view.dbi, select.dbi, select2p.dbi */

/* ---- DancerAnim field offsets (see .claude/docs/decomp/e_8002f628.md) ---------------------------------- */
#define ANIM(a, T, off)   (*(T *)((u8 *)(a) + (off)))
enum {
	A_ENABLED      = 0x00, /* u8   nonzero: dancer is drawn (render_driver) / exists (handles) */
	A_POSE_VALID   = 0x01, /* u8   0 until the first sampled frame has been rendered */
	A_CHAR_ID      = 0x02, /* u8   roster index 0..13 (0xff = empty slot) */
	A_SIDE         = 0x03, /* u8   player side 0/1 (2/3 = extra stage dancers) */
	A_FLAG5        = 0x05, /* u8   stage-11 (ROBO) only: alternate-position flag (inferred) */
	A_DRAWN        = 0x06, /* u8   set to 1 when the dancer passed the screen cull this frame */
	A_WORKCEL      = 0x14, /* WorkCel array, stride 0x100; node = anim + 0x14 + 0x100 * i */
	A_TRACKS       = 0x2f14, /* MATRIX[30] sampled pose */
	A_OUT_MATS     = 0x32d4, /* MATRIX[30] copy of the pose used for rendering */
	A_AUX_MAT      = 0x3694, /* MATRIX passed to the overlay samplers */
	A_NODE_MAP     = 0x36b4, /* u8[30] node -> channel-group map */
	A_MIRROR_TAB   = 0x36d2, /* u8[20] mirror/order table */
	A_POS          = 0x36f4, /* s32[3] world position x,y,z (RotTransPers input) */
	A_CLIP_PTRS    = 0x3708, /* u32 *clip data table */
	A_CLIP_LEN     = 0x370c, /* u16 *clip frame counts */
	A_CLIP_HDR     = 0x3710, /* u32 *clip header table */
	A_PLAY_CTX     = 0x3714, /* play context (clip_seek/clip_apply) */
	A_ROOT_VALS    = 0x3b00, /* s16[3] live root values (play ctx + 0x3ec) */
	A_POSE_CACHE   = 0x3bf8, /* MATRIX[30] x 2 cached sampled poses (slot stride 0x3c0) */
	A_CACHE_CLIP   = 0x4378, /* u32 clip ptr per cache slot [2] */
	A_CACHE_FRAME  = 0x4380, /* u32 frame per cache slot [2] */
	A_XFORM        = 0x4388, /* MATRIX: R = identity, T = A_XFORM_T (dancer placement) */
	A_XFORM_T      = 0x439c, /* s32[3] translation inside A_XFORM */
	A_SCALE        = 0x43a8, /* s32[3] per-axis scale (all = char scale) */
	A_SCALE2       = 0x43b8, /* s32[3] copy of A_SCALE */
	A_HOME         = 0x43c8, /* s32[3] initial position */
	A_NODE0_SCL    = 0x43d8, /* s32[3] node-0 local translation * scale >> 12 */
	A_POSE_SCALE   = 0x43e8, /* u16  Y squash factor, 0x1000 = 1.0 */
	A_BLEND        = 0x43ea, /* u16  pose blend weight (0x1000 = fully the sampled pose) */
	A_SUBFRAME     = 0x43ec, /* u16  fractional position between frame and frame_next (0..0xfff) */
	A_CLIP         = 0x43f0, /* s32  current clip index */
	A_CLIP_NEXT    = 0x43f4, /* s32  clip index of the second sample (== A_CLIP after the tick) */
	A_FRAME        = 0x43f8, /* u32  current frame */
	A_FRAME_NEXT   = 0x43fc, /* u32  second sample frame (frame + 1, clamped) */
	A_L1           = 0x4400, /* struct handed to the node transforms (light_matrix_ptr) */
	A_COLOR_MAT    = 0x4420, /* MATRIX for SetColorMatrix (lighting colour) */
	A_BACK_COLOR   = 0x4440  /* u8[3] for SetBackColor */
};

/* ---- DancerCtrl ------------------------------------------------------------ */
typedef struct DancerCtrl {	/* 0x44 bytes */
	u32 anim;		/* +0x00 DancerAnim address (0 = no dancer) */
	u16 blend;		/* +0x04 crossfade weight 0..0x1000 */
	u16 blend_start;	/* +0x06 weight a new clip starts its crossfade at (0x400 default) */
	u16 blend_step;		/* +0x08 weight added per tick (0x100 default) */
	u8  sync_idx;		/* +0x0a index of the next sync point in the clip header */
	u8  follow_on;		/* +0x0b nonzero: keep the dancer near follow_pos */
	u32 frac;		/* +0x0c 4.28 fractional frame accumulator */
	s32 rate;		/* +0x10 frames per tick, 4.28 */
	s32 resync_ticks;	/* +0x14 ticks until the rate is recomputed, -1 = never */
	u32 clip_ticks;		/* +0x18 total ticks the clip is asked to last */
	s32 ticks_left;		/* +0x1c ticks of the request still to run */
	s32 last_target;	/* +0x20 clip frame of the last sync point */
	s32 follow_pos[4];	/* +0x24 target position x,y,z (+0x30 unused/uninitialised) */
	s32 follow_radius;	/* +0x34 distance beyond which the dancer is pulled back */
	s32 follow_radius2;	/* +0x38 = 0x1e0 at init, unused here */
	u8  pending_idx;	/* +0x3c letter-pair index while the second clip is queued */
	u8  pad3d[3];
	s32 pending_ticks;	/* +0x40 ticks until the queued second clip starts (0 = none) */
} DancerCtrl;

#define CTRL_ANIM(c)	((u8 *)(uintptr_t)(c)->anim)
#define CTRL_SIDE_REC(s) ((DancerCtrl *)(uintptr_t)(0x80069400u + 0x88u * (u32)(s))) /* main ctrl of side s; +0x44 = partner ctrl */

/* start modes of dancer_ctrl_tick / dancer_cmd (param 'start') */
enum {
	START_NONE     = 0, /* just advance */
	START_RESTART  = 1, /* new clip from frame 0, crossfade from blend_start */
	START_KEEP     = 2, /* new clip, frame kept modulo the new length, crossfade */
	START_RESTART_HARD = 3, /* new clip from frame 0, no crossfade restart */
	START_KEEP_HARD    = 4  /* new clip, frame kept, no crossfade restart */
};

/* ---- callees in other ranges ------------------------------------------------ */
extern void  matrix_copy(void *dst, const void *src);          /* 0x8001e17c, 32 bytes */
extern void *memcpy_words(void *dst, const void *src, u32 n);  /* 0x8001e0ec */
extern void  tracks_copy(const void *src, void *dst);          /* 0x80016b30: 30 MATRIX, skips T.x == 0x80000000 */
extern void  tracks_blend(void *a, void *b, void *dst, s32 weight, s32 count); /* 0x80015738 */
extern void  vec_lerp32(const s32 *a, const s32 *b, s32 wa, s32 wb, s32 *out);  /* 0x8004a920 */
extern void  clip_seek(void *play_ctx, u32 clip, void *clip_data, u32 frame);   /* 0x80015c64 */
extern void  clip_apply(void *play_ctx, void *tracks, void *node_map);          /* 0x80015f4c */
extern void  clip_sample_root(void *anim, u32 clip, void *clip_data, s32 *root3, u32 frame); /* 0x80015e44 */
extern void  sampler_blend_1604c(void *wc, void *xform, void *scale, void *aux, u32 w, void *pos); /* 0x8001604c */
extern void  sampler_exact_164f4(void *wc, void *xform, void *scale, void *aux, u32 w, void *pos); /* 0x800164f4 */
extern void  pose_compose_163ec(void *wc, void *xform, void *scale);  /* 0x800163ec */
extern void  render_walk_start(void *workcel);                  /* 0x8002dce8: render_walk() */
extern void  shadow_pass(u32 root, void *workcel, void *mirror_tab); /* 0x8002e338 */
extern void  post_render_fx(void *anim);                        /* 0x80019fcc */
extern void  char_event_a(void *anim, u32 id);                  /* 0x800391dc dispatch via table 0x8005940c[char + 0x38*side] */
extern void  char_event_b(void *anim, u32 id, s32 ticks_left);  /* 0x8003922c dispatch via table 0x8005947c */
extern void  sfx_play(u32 id, s32 a, s32 b, s32 c);             /* 0x80035204 */
extern void  rot_y_matrix(s32 angle, void *matrix);             /* 0x8004c270: rotates the matrix around Y by angle (4096 = full turn) */
extern u32   isqrt(s32 v);                                      /* 0x8004a5e0 */
extern void  set_rot_matrix(const MATRIX *m);                   /* 0x8004b150 */
extern void  set_trans_matrix(const MATRIX *m);                 /* 0x8004b1e0 */
extern void  set_color_matrix(const void *m);                   /* 0x8004b1b0: ctc2 $16-$20 */
extern void  set_back_color(u32 r, u32 g, u32 b);               /* 0x8004b350: ctc2 $13-$15 = c << 4 */
extern s32   rot_trans_pers(const s16 *v, s16 *sxy, s32 *p, u32 *flag); /* 0x8004b5d0, returns SZ >> 2 */
extern s32   rand_(void);                                       /* 0x80050250 */
extern void  fatal_error(u32 a, u32 b);                         /* 0x80050bd0 (does not return, inferred) */
extern void  cd_load_file_sync(const char *name, void *buf);    /* 0x8001e5f0 */
extern s32   is_dbi(void *buf);                                 /* 0x8001e80c: 0 = not (yet) a valid DBI_ image */
extern void  overlay_install(void *buf, void *dst);             /* 0x8001e768 */
extern void  fn_8003c86c(void);                                 /* range g: stops the music/XA before a scene reload */
extern void  sfx_clear_voices(void);                            /* 0x80034f84 (this range) */
extern void  ovl_pose(void *wc, void *xform, void *scale, void *aux, u32 w, void *pos); /* overlay samplers 0x801db618/468/374, 0x801dee34/c84/b90 */
extern void  ovl_post(void *anim);                              /* overlay 0x801dc76c / 0x801dff88 */

/* ---- 0x800300d0 clip_advance - has this dancer's clip finished? ----------- */
extern u32 dancer_clip_status(DancerCtrl *c);

/* Returns 0 while a queued second clip is pending, else dancer_clip_status().
 * Callers test bit 0 (b_8001be08 clip_advance). */
u32 clip_advance(DancerCtrl *c)
{
	if (c->pending_ticks > 0)
		return 0;
	return dancer_clip_status(c);
}

/* ---- 0x80030100 pose_walk - recursive local->world transform ---------------- */
/* WorkCel node layout, only the fields this range touches. */
typedef struct WorkCelNode {
	u8     pad00[0x2c];
	MATRIX local;		/* +0x2c */
	MATRIX composed;	/* +0x4c  local composed with the camera/L1 matrix (800163ec output) */
	MATRIX world;		/* +0x6c */
	u8     pad8c[0xe4 - 0x8c];
	u32    child;		/* +0xe4 first child (32-bit address on the PS1) */
	u32    sibling;		/* +0xe8 next sibling */
	u8     padec[0x100 - 0xec];
} WorkCelNode;
#define NODE_AT(a)	((WorkCelNode *)(uintptr_t)(a))

extern void gte_node_xform(const MATRIX *view, const MATRIX *local, MATRIX *world); /* 0x8004acc0 */

/* Walks the node tree: world = view * local for the node, then child and sibling.
 * (The original also carries a dead $v0 through the recursion.) */
void pose_walk(u32 node_addr)
{
	WorkCelNode *n = NODE_AT(node_addr);

	if (n == 0)
		return;
	gte_node_xform(VIEW_MATRIX, &n->local, &n->world);
	pose_walk(n->child);
	pose_walk(n->sibling);
}

/* ---- 0x80031094 pose_scale_y - squash the pose vertically ---------------------- */
/* Multiplies row 1 of every node's local matrix (m[1][0..2]) and its translation Y
 * by factor/4096, over the whole tree (child + sibling).  The 4th multiply uses the
 * unsigned shift of the original; the rows use 32-bit products >> 12 truncated to
 * s16 (disasm 0x80031094). */
void pose_scale_y(u32 node_addr, u32 factor)
{
	WorkCelNode *n = NODE_AT(node_addr);

	if (n == 0)
		return;
	n->local.m[1][0] = (s16)((u32)(n->local.m[1][0] * factor) >> 12);
	n->local.m[1][1] = (s16)((u32)(n->local.m[1][1] * factor) >> 12);
	n->local.m[1][2] = (s16)((u32)(n->local.m[1][2] * factor) >> 12);
	n->local.t[1] = (s32)((u32)(n->local.t[1] * factor) >> 12);
	pose_scale_y(n->child, factor);
	pose_scale_y(n->sibling, factor);
}

/* ---- 0x80030b84 / 0x80030bf0 - scene archive reload --------------------------------- */
/* 0x80030b84 dbi_load_sync: reads the named bin1\*.dbi (index into the 4-name table at
 * 0x80055960: game, view, select, select2p) into a 86080-byte stack buffer, retrying until
 * the image validates, then installs it to the overlay area (0x8009cca8, read from the
 * word at 0x80012098). */
void dbi_load_sync(s32 index)
{
	static u8 buf[86080];
	s32 ok;

	do {
		cd_load_file_sync((const char *)(uintptr_t)T_STR_DBI(index), buf);
		ok = is_dbi(buf);
	} while (ok == 0);
	overlay_install(buf, (void *)(uintptr_t)MEM32(0x80012098));
}

/* 0x80030bf0 scene_reload_and_switch: stop audio, reload the archive picked by
 * scene_arg_b (0x800693cc), silence the voices, then select mode scene_arg_a
 * (0x800693c8) as the next mode.  The two args are the b-range names. */
void scene_reload_and_switch(void)
{
	fn_8003c86c();
	dbi_load_sync(MEMS32(0x800693cc));
	sfx_clear_voices();
	MEMS32(0x800674ec) = MEMS32(0x800693c8);
}

/* ---- 0x80030c34 pose_sample - sample the clip into A_TRACKS --------------------- */
/*
 * Two sampled poses are cached (A_POSE_CACHE[2], keyed by clip pointer + frame, tags at
 * A_CACHE_CLIP/A_CACHE_FRAME).  A tick samples frame f0 = A_FRAME and f1 = A_FRAME_NEXT
 * and blends them by A_SUBFRAME (0..0xfff).  When the clip DATA byte +6 (A_CLIP_PTRS table; "key stride")
 * is > 1 and both samples are the same clip, the two frames are snapped to the key stride
 * first.  Quirk preserved: when a sample misses the cache, BOTH cache tags are written
 * with the clip of A_CLIP and the frame f0 (the second tag uses A_CLIP and f0, not
 * A_CLIP_NEXT/f1), so the f1 slot never hits next frame.
 */
static u8 *tracks_cache_slot(u8 *anim, u32 slot)
{
	return anim + A_POSE_CACHE + slot * 0x3c0;	/* 30 MATRIX per slot */
}

void pose_sample(u8 *anim)
{
	u32 sub = ANIM(anim, u16, A_SUBFRAME);
	u32 f0 = ANIM(anim, u32, A_FRAME);
	u32 f1 = ANIM(anim, u32, A_FRAME_NEXT);
	s32 clip0 = ANIM(anim, s32, A_CLIP);
	s32 clip1 = ANIM(anim, s32, A_CLIP_NEXT);
	u32 *clip_ptrs = ANIM(anim, u32 *, A_CLIP_PTRS);
	u8 *play = anim + A_PLAY_CTX;
	u8 *node_map = anim + A_NODE_MAP;
	u8 *tracks = anim + A_TRACKS;

	if (clip0 == clip1) {
		u8 *hdr = (u8 *)(uintptr_t)clip_ptrs[clip0];
		u32 stride = hdr[6];

		if (stride > 1 && f0 <= f1) {
			u32 pos = f0 * 0x1000 + (((f1 * 0x1000 - f0 * 0x1000) * sub) >> 12);
			u32 len = ANIM(anim, u16 *, A_CLIP_LEN)[clip0];

			f0 = (pos / (stride << 12)) * stride;
			f1 = f0 + stride;
			if (f1 >= len)
				f1 = len - 1;
			sub = (f0 == f1) ? 0 : (pos - f0 * 0x1000) / (f1 - f0);
		}
	}

	if (sub == 0) {
		/* exactly on a frame: sample it straight into the output tracks */
		clip_seek(play, (u16)clip0, (void *)(uintptr_t)clip_ptrs[clip0], f0);
		clip_apply(play, tracks, node_map);
		tracks_copy(tracks, anim + A_POSE_CACHE);
		ANIM(anim, u32, A_CACHE_FRAME) = f0;
		ANIM(anim, u32, A_CACHE_CLIP) = clip_ptrs[clip0];
	} else {
		u32 s0 = 0xffffffffu, s1 = 0xffffffffu;	/* cache slot holding f0 / f1, -1 = miss */
		u32 miss0 = 0, miss1 = 0;			/* slot to fill on a miss */
		u32 clipp0 = clip_ptrs[clip0];
		u32 clipp1 = clip_ptrs[clip1];

		if (clipp0 == ANIM(anim, u32, A_CACHE_CLIP) && f0 == ANIM(anim, u32, A_CACHE_FRAME))
			s0 = 0;
		else if (clipp0 == ANIM(anim, u32, A_CACHE_CLIP + 4) && f0 == ANIM(anim, u32, A_CACHE_FRAME + 4))
			s0 = 1;

		if (clipp1 == ANIM(anim, u32, A_CACHE_CLIP) && f1 == ANIM(anim, u32, A_CACHE_FRAME))
			s1 = 0;
		else if (clipp1 == ANIM(anim, u32, A_CACHE_CLIP + 4) && f1 == ANIM(anim, u32, A_CACHE_FRAME + 4))
			s1 = 1;

		/* choose the slot each miss will overwrite so that it never evicts the other sample */
		if (s0 == 0xffffffffu) {
			if (s1 == 0xffffffffu) {
				miss0 = 0;
				miss1 = 1;
			} else {
				miss0 = s1 ^ 1;
			}
		} else if (s1 == 0xffffffffu) {
			miss1 = s0 ^ 1;
		}

		if (s0 == 0xffffffffu) {
			clip_seek(play, (u16)clip0, (void *)(uintptr_t)clipp0, f0);
			clip_apply(play, tracks_cache_slot(anim, miss0), node_map);
			ANIM(anim, u32, A_CACHE_FRAME + 4 * miss0) = f0;
			ANIM(anim, u32, A_CACHE_CLIP + 4 * miss0) = clip_ptrs[clip0];
			s0 = miss0;
		}
		if (s1 == 0xffffffffu) {
			clip_seek(play, (u16)clip1, (void *)(uintptr_t)clipp1, f1);
			clip_apply(play, tracks_cache_slot(anim, miss1), node_map);
			ANIM(anim, u32, A_CACHE_FRAME + 4 * miss1) = f0;	/* sic: f0 (see header) */
			ANIM(anim, u32, A_CACHE_CLIP + 4 * miss1) = clip_ptrs[clip0]; /* sic: A_CLIP */
			s1 = miss1;
		}
		tracks_blend(tracks_cache_slot(anim, s1), tracks_cache_slot(anim, s0), tracks, sub, 30);
		/* root translation: lerp of the two cached node-0 translations (MATRIX.t at +0x14) */
		vec_lerp32((s32 *)(tracks_cache_slot(anim, s1) + 0x14), (s32 *)(tracks_cache_slot(anim, s0) + 0x14),
		           sub, 0x1000 - sub, (s32 *)(anim + A_TRACKS + 0x14));
	}

	if (ANIM(anim, u16, A_BLEND) < 0x1000) {
		/* crossfade with the previous pose kept in A_OUT_MATS */
		tracks_blend(tracks, anim + A_OUT_MATS, tracks, ANIM(anim, u16, A_BLEND), 30);
	}
}

/* ---- 0x8003105c pose_sample_on_scratchpad ---------------------------------------- */
/* Saves $sp at scratchpad 0x1f8003fc, runs pose_sample with the stack living in the
 * scratchpad (the data cache is not coherent for DMA-free speed), restores $sp.  In C the
 * stack switch has no equivalent; only the call remains. */
void pose_sample_on_scratchpad(u8 *anim)
{
	pose_sample(anim);
}

/* ---- clip header (anim->clip_hdr[clip]) ------------------------------------------- */
/*
 *	+0x00 u16 phase offset added before the wrap test (dancer_ctrl_tick)
 *	+0x02 u16 n    number of sync points + 1
 *	+0x04 u8  wrap_phase   0 = the phase offset applies to the wrap test
 *	+0x05 u8  hold_at_end  nonzero = clamp at the last frame instead of wrapping
 *	+0x06 u16 sync[n-1]    clip frame of each sync point (0 = unused entry)
 *	+0x04+2n  event records {u16 type, u16 frame, u16 arg}, terminated by type 0
 * From the readers 0x800317dc, 0x80031858 and 0x800319c8; the meaning of the
 * sync points (beat marks the playback rate is re-fitted to) is inferred from 0x800318e4.
 */
#define HDR(anim, clip)		((u8 *)(uintptr_t)ANIM(anim, u32 *, A_CLIP_HDR)[clip])
#define HDR_PHASE(h)		(*(u16 *)((h) + 0))
#define HDR_NSYNC(h)		(*(u16 *)((h) + 2))
#define HDR_WRAP_PHASE(h)	((h)[4])
#define HDR_HOLD(h)		((h)[5])
#define HDR_SYNC(h, i)		(*(u16 *)((h) + 6 + 2 * (i)))
#define HDR_EVENTS(h)		((u16 *)((h) + 4 + 2 * HDR_NSYNC(h)))

#define CLIP_LEN(anim, clip)	(ANIM(anim, u16 *, A_CLIP_LEN)[clip])

/* clip event types (record word 0) */
enum {
	EV_END    = 0,
	EV_ACTION = 1,    /* char_event_a(anim, arg) when the playhead crosses 'frame' */
	EV_SOUND  = 2,    /* sfx cue 'arg' (voice line) */
	EV_ACTION_T = 0x10 /* char_event_b(anim, arg, ticks_left) */
};

/* 0x800317dc dancer_clip_status - bit0: clip will be over after the next two ticks;
 * bit1: the clip holds its last frame instead of looping. */
u32 dancer_clip_status(DancerCtrl *c)
{
	u8 *anim = CTRL_ANIM(c);
	s32 clip = ANIM(anim, s32, A_CLIP);
	u32 ahead = (c->frac + (u32)c->rate * (u32)frame_dt * 2u) >> 28;
	u32 status = CLIP_LEN(anim, clip) <= ANIM(anim, u32, A_FRAME) + ahead;

	if (HDR_HOLD(HDR(anim, clip)) != 0)
		status |= 2;
	return status;
}

/* 0x80031858 clip_next_sync - find the next non-zero sync point at or after index 'idx'.
 * Returns the new index and stores the target frame in *frame; when the list is
 * exhausted returns n and *frame = last frame of the clip. */
u32 clip_next_sync(u8 *anim, u32 idx, u32 *frame)
{
	u8 *hdr = HDR(anim, ANIM(anim, s32, A_CLIP));
	u32 n = HDR_NSYNC(hdr);
	u32 v;

	do {
		if (n - 1 <= idx) {
			*frame = CLIP_LEN(anim, ANIM(anim, s32, A_CLIP)) - 1;
			return n;
		}
		v = HDR_SYNC(hdr, idx);
		idx++;
	} while (v == 0);
	*frame = v;
	return idx;
}

/* 0x800318e4 dancer_rate_fit - recompute the playback rate so the clip reaches the next sync
 * frame after the ticks this sync interval is worth (clip_ticks scaled by sync index / n).
 * rate = ((target - last_target) << 12) / interval_ticks << 16, i.e. 4.28.  When the last
 * sync point was consumed (idx == n) the fit is final (resync_ticks = -1). */
void dancer_rate_fit(DancerCtrl *c)
{
	u8 *anim = CTRL_ANIM(c);
	u32 n = HDR_NSYNC(HDR(anim, ANIM(anim, s32, A_CLIP)));
	u32 target;
	u32 idx = clip_next_sync(anim, c->sync_idx, &target);
	u32 ticks = (c->clip_ticks * idx) / n - (c->clip_ticks * c->sync_idx) / n;

	c->rate = (s32)((((u32)(target - (u32)c->last_target) * 0x1000u) / ticks) << 16);
	c->resync_ticks = (n == idx) ? -1 : (s32)ticks;
	c->sync_idx = (u8)idx;
	c->last_target = (s32)target;
}

/* 0x8003166c dancer_root_rebase - after a (re)start, make the dancer's placement translation
 * (A_XFORM_T x,z) continue from the sampled root value so the clip does not jump.
 * T.x = pos.x - root.x ; T.z = (pos.z - root.z) * scale[2] / scale[0] (plain difference when
 * the two scales are equal).  T.y is left alone. */
void dancer_root_rebase(u8 *anim)
{
	s32 root[3];
	s32 dz;
	s32 *scale = &ANIM(anim, s32, A_SCALE);

	clip_sample_root(anim, (u16)ANIM(anim, s32, A_CLIP),
	                 (void *)(uintptr_t)ANIM(anim, u32 *, A_CLIP_PTRS)[ANIM(anim, s32, A_CLIP)],
	                 root, ANIM(anim, u32, A_FRAME));
	ANIM(anim, s32, A_XFORM_T) = ANIM(anim, s32, A_POS) - root[0];
	dz = ANIM(anim, s32, A_POS + 8) - root[2];
	if (scale[0] != scale[2])
		dz = (dz * scale[2]) / scale[0];
	ANIM(anim, s32, A_XFORM_T + 8) = dz;
}

/* 0x80031714 follow_steer - pull *out back toward 'target' by 1/32 of the x/z offset when the
 * dancer (cur) is farther than radius from it. */
void follow_steer(const s32 *target, const s32 *cur, u32 radius, s32 *out)
{
	if (radius < isqrt((target[0] - cur[0]) * (target[0] - cur[0]) + (target[2] - cur[2]) * (target[2] - cur[2]))) {
		out[0] -= (cur[0] - target[0]) >> 5;
		out[2] -= (cur[2] - target[2]) >> 5;
	}
}

/* ---- 0x80031138 render_driver - sample, pose, cull and draw one dancer ------------- */
typedef void (*CharFrameFn)(u8 *anim);

#define PROJ_DEPTH_MIN	0x60
#define PROJ_DEPTH_SPAN	0x1000
#define PROJ_CULL_K	0x24000

void render_driver(u8 *anim)
{
	u16 saved_blend = 0;
	u8 char_id;

	if (ANIM(anim, u8, A_POSE_VALID) == 0) {
		/* first frame: render the pose at full weight, restore the weight afterwards */
		saved_blend = ANIM(anim, u16, A_BLEND);
		ANIM(anim, u16, A_BLEND) = 0x1000;
	}
	pose_sample_on_scratchpad(anim);
	light_matrix_ptr = (u32)(uintptr_t)(anim + A_L1);

	void *wc = anim + A_WORKCEL;
	void *xf = anim + A_XFORM;
	void *scl = anim + A_SCALE;
	void *aux = anim + A_AUX_MAT;
	u32 w = ANIM(anim, u16, A_BLEND);
	void *pos = anim + A_POS;
	u8 side = ANIM(anim, u8, A_SIDE);
	u32 pose_scale = ANIM(anim, u16, A_POSE_SCALE);
	int composed = 1;	/* 800163ec runs unless the "exact" sampler (0x800164f4) is used */

	char_id = ANIM(anim, u8, A_CHAR_ID);
	switch (char_id) {
	case 4:
		g_dancer_char4 = (u32)(uintptr_t)anim;
		ovl_pose(wc, xf, scl, aux, w, pos);	/* 0x801db618 (side 0) / 0x801dee34 (side != 0) */
		if (pose_scale < 0x1000)
			pose_scale_y((u32)(uintptr_t)wc, pose_scale);
		break;
	case 2:
		g_dancer_char2 = (u32)(uintptr_t)anim;
		ovl_pose(wc, xf, scl, aux, w, pos);	/* 0x801db468 / 0x801dec84 */
		if (pose_scale < 0x1000)
			pose_scale_y((u32)(uintptr_t)wc, pose_scale);
		break;
	case 7:
		g_dancer_char7 = (u32)(uintptr_t)anim;
		ovl_pose(wc, xf, scl, aux, w, pos);	/* 0x801db374 / 0x801deb90 */
		if (pose_scale < 0x1000)
			pose_scale_y((u32)(uintptr_t)wc, pose_scale);
		break;
	case 5:
		sampler_blend_1604c(wc, xf, scl, aux, w, pos);
		ovl_post(anim);				/* 0x801dc76c (side 0) / 0x801dff88 */
		if (pose_scale < 0x1000)
			pose_scale_y((u32)(uintptr_t)wc, pose_scale);
		break;
	default:
		if (ANIM(anim, s16, A_POSE_SCALE) == 0x1000) {
			sampler_exact_164f4(wc, xf, scl, aux, w, pos);
			composed = 0;
		} else {
			sampler_blend_1604c(wc, xf, scl, aux, w, pos);
			pose_scale_y((u32)(uintptr_t)wc, pose_scale);
		}
		break;
	}
	if (composed)
		pose_compose_163ec(wc, xf, scl);

	ANIM(anim, u8, A_DRAWN) = 0;
	set_rot_matrix(VIEW_MATRIX);
	set_trans_matrix(VIEW_MATRIX);

	/* project the dancer's position (low 16 bits of each coordinate, as the original does) */
	{
		s16 v[4];
		s16 sxy[2];
		s32 p;
		u32 flag;
		s32 depth;

		v[0] = (s16)ANIM(anim, u16, A_POS);
		v[1] = (s16)ANIM(anim, u16, A_POS + 4);
		v[2] = (s16)ANIM(anim, u16, A_POS + 8);
		depth = rot_trans_pers(v, sxy, &p, &flag);
		if ((u32)(depth - PROJ_DEPTH_MIN) < PROJ_DEPTH_SPAN && (s32)flag >= 0) {
			s32 m = PROJ_CULL_K / depth;	/* guard band shrinks with distance */

			if (-m < sxy[0] && sxy[0] < m + 0x200 &&
#ifndef BUST_NTSC_U
			    -m < sxy[1] && sxy[1] < m + 0x100 &&
#else
			    -m < sxy[1] && sxy[1] < m + 0xf0 &&	/* NTSC: PAL 0x100 (0x80031418; the instruction is an addiu off a register, so exe_map calls this function relocated) */
#endif
			    ANIM(anim, u8, A_ENABLED) != 0) {
				u8 stage = *(u8 *)(uintptr_t)stage_ctx;

				set_color_matrix(anim + A_COLOR_MAT);
				set_back_color(ANIM(anim, u8, A_BACK_COLOR), ANIM(anim, u8, A_BACK_COLOR + 1),
				               ANIM(anim, u8, A_BACK_COLOR + 2));
				ANIM(anim, u8, A_DRAWN) = 1;
				render_walk_start(wc);
				if (((stage != 1 && stage != 0xb) ||
				     (stage == 0xb && ANIM(anim, u8, A_FLAG5) != 0 && char_id == 0xb)) &&
				    sprite_visible_cnt > 0) {
					u8 *chain = (u8 *)(uintptr_t)ANIM(anim, u32, 0x100);	/* WorkCel[0].+0xec */
					shadow_pass(*(u32 *)(chain + 0xec), wc, anim + A_MIRROR_TAB);
				}
			}
		}
	}

	tracks_copy(anim + A_TRACKS, anim + A_OUT_MATS);
	if (ANIM(anim, u8, A_POSE_VALID) == 0) {
		ANIM(anim, u16, A_BLEND) = saved_blend;
		ANIM(anim, u8, A_POSE_VALID) = 1;
	}
	if (side < 2) {
		CharFrameFn fn = (CharFrameFn)(uintptr_t)T_CHAR_FN(char_id, side);

		fn(anim);	/* per-character per-frame hook; table 0x80055978 */
	}
	post_render_fx(anim);
}

/* ---- 0x800319c8 dancer_ctrl_tick - advance one dancer and render it -------------------- */
#ifndef BUST_NTSC_U
/*
 * c        controller (c->anim == 0: nothing to do)
 * start    START_* (0 = only advance)
 * clip     new clip index (used when start != 0; may be 0xffffffff for an unmapped move id)
 * blend_cap  upper bound of the crossfade weight written to anim->blend (0x1000 = no cap)
 * duration ticks the clip should last; <= 0 selects a direct rate: rate = -duration * 6 / 5
 *          (4.28), e.g. 0xf8000000 -> 0x9999999 = 0.6 frames/tick
 *
 * Sequence: (1) integrate frame_dt ticks of 'rate' into the frame counter, re-fitting the rate
 * at sync points; (2) fire the clip events whose frame was crossed; (3) wrap or clamp the
 * frame; (4) apply a start request (new clip, per-character start hooks); (5) re-anchor the
 * root on restart/wrap; (6) step the crossfade; (7) steer toward follow_pos; (8) render.
 * Quirk preserved: steps (3) and (4)'s later 'frame + 1' / wrap tests use the length of the
 * clip that is active on entry (old_len), not of the clip just started.
 */
#else
/*
 * c        controller (c->anim == 0: nothing to do)
 * start    START_* (0 = only advance)
 * clip     new clip index (used when start != 0; may be 0xffffffff for an unmapped move id)
 * blend_cap  upper bound of the crossfade weight written to anim->blend (0x1000 = no cap)
 * duration ticks the clip should last; <= 0 selects a direct rate: rate = -duration
 *          (4.28), e.g. 0xf8000000 -> 0x8000000 = 0.5 frames/tick
 *          (NTSC; PAL scales it by 6/5: rate = -duration * 6 / 5, 0xf8000000 -> 0.6)
 *
 * Sequence: (1) integrate frame_dt ticks of 'rate' into the frame counter, re-fitting the rate
 * at sync points; (2) fire the clip events whose frame was crossed; (3) wrap or clamp the
 * frame; (4) apply a start request (new clip, per-character start hooks); (5) re-anchor the
 * root on restart/wrap; (6) step the crossfade; (7) steer toward follow_pos; (8) render.
 * Quirk preserved: steps (3) and (4)'s later 'frame + 1' / wrap tests use the length of the
 * clip that is active on entry (old_len), not of the clip just started.
 */
#endif
void dancer_ctrl_tick(DancerCtrl *c, s32 start, u32 clip, u32 blend_cap, s32 duration)
{
	u8 *anim = CTRL_ANIM(c);
	u32 prev_frame, old_len, frame;
	s32 mode = 0;		/* iVar4: 1 = restart with crossfade, 2 = restart without */
	int wrapped = 0;

	if (anim == 0)
		return;

	prev_frame = ANIM(anim, u32, A_FRAME);
	for (u32 t = 0; t < (u32)frame_dt; t++) {
		u32 sum = c->frac + (u32)c->rate;

		c->frac = sum;
		ANIM(anim, u32, A_FRAME) += sum >> 28;
		c->frac &= 0xfffffffu;
		if (c->resync_ticks != -1 && --c->resync_ticks == 0)
			dancer_rate_fit(c);
	}
	c->ticks_left -= frame_dt;

	if (ANIM(anim, u8, A_SIDE) < 2) {
		u8 *hdr = HDR(anim, ANIM(anim, s32, A_CLIP));
		u16 *ev = HDR_EVENTS(hdr);

		while (ev[0] != EV_END) {
			u32 ev_frame = ev[1];
			u32 arg = ev[2];
			u32 cur = ANIM(anim, u32, A_FRAME);

			if (ev[0] == EV_SOUND) {
				if (ev_frame <= prev_frame || cur < ev_frame ||
				    ((PLAYER_STATE(ANIM(anim, u8, A_SIDE))->flags & PF_HOLD_CLIP) && scene_kind != 4)) {
					ev += 3;
					continue;
				}
				if (*(u8 *)(uintptr_t)stage_ctx == 1) {
					/* stage 1 maps some character voice cues onto three generic ones */
					switch (arg) {
					case 0x1105: case 0x120b: case 0x1404: case 0x1505: case 0x1809:
					case 0x1906: case 0x1a02: case 0x1c04: case 0x1d06:
						arg = 0x4100;
						break;
					case 0x1006: case 0x1605: case 0x1706:
						arg = 0x4101;
						break;
					case 0x120a: case 0x130b:
						arg = 0x4102;
						break;
					}
				}
				if (ANIM(anim, u8, A_CHAR_ID) == 3) {
					if (arg == 0x1302 && (rand_() & 3) != 0)
						arg = 0xffff;	/* char 3 repeats this cue only 1 time in 4 */
				} else if (ANIM(anim, u8, A_CHAR_ID) == 0xd && scene_kind == 4 && arg == 0x1d03) {
					arg = 0xffff;
				}
				if (arg != 0xffff) {
					sfx_player_hint = (ANIM(anim, u8, A_SIDE) == 0) ? 0xffff : 1;
					sfx_play(arg, -1, -1, -1);
				}
			} else if (ev[0] == EV_ACTION) {
				if (prev_frame < ev_frame && ev_frame <= cur)
					char_event_a(anim, arg);
			} else if (ev[0] == EV_ACTION_T) {
				if (prev_frame < ev_frame && ev_frame <= cur && (scene_kind - 3u) > 1u)
					char_event_b(anim, arg, c->ticks_left);
			} else {
				fatal_error(0x50, 0x136);	/* unknown event type */
				continue;
			}
			ev += 3;
		}
	}

	old_len = CLIP_LEN(anim, ANIM(anim, s32, A_CLIP));
	if (old_len <= ANIM(anim, u32, A_FRAME)) {
		if (HDR_HOLD(HDR(anim, ANIM(anim, s32, A_CLIP))) == 0)
			ANIM(anim, u32, A_FRAME) %= old_len;
		else
			ANIM(anim, u32, A_FRAME) = old_len - 1;
	}

	if (start != 0) {
		ANIM(anim, s32, A_CLIP) = (s32)clip;
		c->sync_idx = 0;
		c->clip_ticks = (u32)duration;
		c->ticks_left = duration;
		if (ANIM(anim, u8, A_SIDE) < 2) {
			u8 cid = ANIM(anim, u8, A_CHAR_ID);

			char_event_a(anim, 1);
			char_event_a(anim, 4);
			if (cid == 3 || cid == 0xd) {
				char_event_a(anim, 0x514);
				char_event_a(anim, 0x516);
			} else if (cid == 1) {
				char_event_a(anim, 0x44d);
				char_event_a(anim, 0x44f);
				char_event_a(anim, 0x457);
				char_event_a(anim, 0x459);
			}
		}
		switch (start) {
		case START_KEEP:
		case START_KEEP_HARD:
			ANIM(anim, u32, A_FRAME) %= CLIP_LEN(anim, ANIM(anim, s32, A_CLIP));
			mode = (start == START_KEEP) ? 1 : 2;
			break;
		case START_RESTART:
		case START_RESTART_HARD:
			ANIM(anim, u32, A_FRAME) = 0;
			c->frac = 0;
			mode = (start == START_RESTART) ? 1 : 2;
			break;
		}
		c->last_target = (s32)ANIM(anim, u32, A_FRAME);
		if (duration < 1) {
			c->resync_ticks = -1;
#ifndef BUST_NTSC_U
			c->rate = (duration * -6) / 5;
#else
			c->rate = -duration;	/* NTSC: PAL (duration * -6) / 5 */
#endif
		} else {
			dancer_rate_fit(c);
		}
	}

	frame = ANIM(anim, u32, A_FRAME);
	ANIM(anim, s32, A_CLIP_NEXT) = ANIM(anim, s32, A_CLIP);
	ANIM(anim, u16, A_SUBFRAME) = (u16)(c->frac >> 16);
	ANIM(anim, u32, A_FRAME_NEXT) = (frame < old_len - 1) ? frame + 1 : frame;

	if (ANIM(anim, u8, A_POSE_VALID) != 0 && mode == 0) {
		u8 *hdr = HDR(anim, ANIM(anim, s32, A_CLIP));

		if (HDR_WRAP_PHASE(hdr) == 0) {
			u32 ph = HDR_PHASE(hdr);

			wrapped = (ANIM(anim, u32, A_FRAME) + ph) % old_len < (prev_frame + ph) % old_len;
		}
	}
	if (mode != 0 || wrapped)
		dancer_root_rebase(anim);

	if (mode == 1 || wrapped)
		c->blend = c->blend_start;
	c->blend = (u16)(c->blend + c->blend_step);
	if (c->blend > 0x1000)
		c->blend = 0x1000;
	ANIM(anim, u16, A_BLEND) = (c->blend < blend_cap) ? c->blend : (u16)blend_cap;

	if (ANIM(anim, u8, A_POSE_VALID) != 0 && c->follow_on != 0)
		follow_steer(c->follow_pos, &ANIM(anim, s32, A_POS), (u32)c->follow_radius,
		             &ANIM(anim, s32, A_XFORM_T));

	render_driver(anim);
}

/* ---- 0x800321e0 dancer_ctrl_init - bind a controller to a dancer at a position --------- */
#ifndef BUST_NTSC_U
/*
 * pos points at 4 s32 (x, y, z, and a fourth word the callers never initialise: dancer_ctrl_setup
 * passes a stack buffer whose 4th slot is stale; it lands in follow_pos[3] and is never read).
 * scale = per-character model scale (T_CHAR_SCALE[char_id] / divisor, see dancer_ctrl_setup).
 * Initialises: crossfade 0x1000 (blend_start 0x400, step 0x100), rate 0x9999999 (0.6 frames per
 * tick), no resync, follow on with radius 0x1e0, the A_XFORM MATRIX (identity rotation, T = pos),
 * A_SCALE / A_SCALE2 (all three axes = scale), A_HOME, clip 0 frame 0, and A_NODE0_SCL =
 * node-0 local translation (anim+0x2c..0x34) * scale >> 12 (+scale on y for char 3).
 */
#else
/*
 * pos points at 4 s32 (x, y, z, and a fourth word the callers never initialise: dancer_ctrl_setup
 * passes a stack buffer whose 4th slot is stale; it lands in follow_pos[3] and is never read).
 * scale = per-character model scale (T_CHAR_SCALE[char_id] / divisor, see dancer_ctrl_setup).
 * Initialises: crossfade 0x1000 (blend_start 0x400, step 0x100), rate 0x8000000 (0.5 frames per
 * tick; NTSC, PAL 0x9999999 = 0.6), no resync, follow on with radius 0x1e0, the A_XFORM MATRIX (identity rotation, T = pos),
 * A_SCALE / A_SCALE2 (all three axes = scale), A_HOME, clip 0 frame 0, and A_NODE0_SCL =
 * node-0 local translation (anim+0x2c..0x34) * scale >> 12 (+scale on y for char 3).
 */
#endif
void dancer_ctrl_init(DancerCtrl *c, u8 *anim, const s32 *pos, u32 scale)
{
	c->anim = (u32)(uintptr_t)anim;
	if (anim == 0)
		return;

	c->blend = 0x1000;
	c->blend_start = 0x400;
	c->blend_step = 0x100;
	c->resync_ticks = -1;
	c->follow_on = 1;
	c->frac = 0;
#ifndef BUST_NTSC_U
	c->rate = 0x9999999;
#else
	c->rate = 0x8000000;	/* NTSC: PAL 0x9999999 */
#endif
	c->follow_pos[0] = pos[0];
	c->follow_pos[1] = pos[1];
	c->follow_pos[2] = pos[2];
	c->follow_pos[3] = pos[3];
	c->follow_radius2 = 0x1e0;
	c->follow_radius = 0x1e0;

	/* A_XFORM: identity rotation (diagonal 0x1000), translation zeroed then set below */
	ANIM(anim, u32, A_XFORM + 0x00) = 0x1000;
	ANIM(anim, u32, A_XFORM + 0x04) = 0;
	ANIM(anim, u32, A_XFORM + 0x08) = 0x1000;
	ANIM(anim, u32, A_XFORM + 0x0c) = 0;
	ANIM(anim, u32, A_XFORM + 0x10) = 0x1000;
	ANIM(anim, u32, A_XFORM + 0x14) = 0;
	ANIM(anim, u32, A_XFORM + 0x18) = 0;
	ANIM(anim, u32, A_XFORM + 0x1c) = 0;

	ANIM(anim, s32, A_POS) = ANIM(anim, s32, A_HOME) = ANIM(anim, s32, A_XFORM_T) = pos[0];
	ANIM(anim, s32, A_POS + 4) = ANIM(anim, s32, A_HOME + 4) = ANIM(anim, s32, A_XFORM_T + 4) = pos[1];
	scale &= 0xffff;
	for (int i = 0; i < 3; i++) {
		ANIM(anim, u32, A_SCALE + 4 * i) = scale;
		ANIM(anim, u32, A_SCALE2 + 4 * i) = scale;
	}
	ANIM(anim, u16, A_SUBFRAME) = 0;
	ANIM(anim, u32, A_CLIP) = 0;
	ANIM(anim, s32, A_POS + 8) = ANIM(anim, s32, A_HOME + 8) = ANIM(anim, s32, A_XFORM_T + 8) = pos[2];
	ANIM(anim, u32, A_FRAME) = 0;
	for (int i = 0; i < 3; i++)
		ANIM(anim, s32, A_NODE0_SCL + 4 * i) = (ANIM(anim, s32, 0x2c + 4 * i) * (s32)scale) / 4096;
	if (ANIM(anim, u8, A_CHAR_ID) == 3)
		ANIM(anim, s32, A_NODE0_SCL + 4) += (s32)scale;
}

/* ---- 0x800308a4 dancer_ctrl_setup - choose the start position, then dancer_ctrl_init ----- */
/*
 * Called per dancer from the battle-mode setup (b_8001be08 step 3) with the controller and
 * the dancer handle.  anim == 0 or char_id == 0xff leaves the controller empty.
 *
 * Position x by stage:
 *	stage 11 (ROBO): the dancer stands on a marker vertex of the stage mesh (own-vertex array of
 *	  stage WorkCel node 12: SVECTOR[side & 1], components * 0x600 / 4096 = x1.5); char 10 adds
 *	  +0x20; sides 2/3 are shifted -/+0x50; the scale divisor is 8 (so the follow radius and
 *	  the model scale are 1/8).  char 11 with A_FLAG5 set starts at the origin.
 *	other stages: scene_kind 4 -> x = +/-0x100 only for char 10 (0 otherwise); else side 0 -> -0x310,
 *	  side 1 -> +0x310 (char 10: +/-0x210), sides 2/3 -> -/+0x590.  y: char 12 -0x40, 13 -0x50,
 *	  5 +0x38.
 * The roster names are inferred (.claude/docs/decomp/Functions.md stage ids).
 */
void dancer_ctrl_setup(DancerCtrl *c, u8 *anim)
{
	s32 pos[4];	/* pos[3] is never written: dancer_ctrl_init copies the stale word (see there) */
	u32 divisor = 1;
	u8 char_id, side;

	if (anim == 0 || (s8)ANIM(anim, u8, A_CHAR_ID) == -1) {
		c->anim = 0;
		return;
	}
	char_id = ANIM(anim, u8, A_CHAR_ID);
	side = ANIM(anim, u8, A_SIDE);

	if (*(u8 *)(uintptr_t)stage_ctx == 0xb) {
		if (char_id == 0xb && ANIM(anim, u8, A_FLAG5) != 0) {
			pos[0] = pos[1] = pos[2] = 0;
		} else {
			u32 workcels = MEM32(stage_ctx + 0xc);
			u32 geom = MEM32(workcels + 0xcdc);		/* stage WorkCel[12].geometry */
			s16 *marker = (s16 *)(uintptr_t)(MEM32(geom + 4) + (side & 1u) * 8u);

			pos[0] = (marker[0] * 0x600) / 4096;
			if (char_id == 10)
				pos[0] += 0x20;
			pos[1] = (marker[1] * 0x600) / 4096;
			pos[2] = (marker[2] * 0x600) / 4096;
			divisor = 8;
			if (side == 2)
				pos[0] -= 0x50;
			else if (side == 3)
				pos[0] += 0x50;
		}
	} else {
		if (scene_kind == 4) {
			if (char_id == 10)
				pos[0] = (side == 0) ? 0x100 : -0x100;
			else
				pos[0] = 0;
		} else if (side == 0) {
			pos[0] = (char_id == 10) ? -0x210 : -0x310;
		} else if (side == 1) {
			pos[0] = (char_id == 10) ? 0x210 : 0x310;
		} else {
			pos[0] = (side == 2) ? -0x590 : 0x590;
		}
		pos[1] = 0;
		pos[2] = 0;
		if (char_id == 12)
			pos[1] = -0x40;
		else if (char_id == 13)
			pos[1] = -0x50;
		else if (char_id == 5)
			pos[1] = 0x38;
	}

	dancer_ctrl_init(c, anim, pos, T_CHAR_SCALE(char_id) / divisor);
	c->pending_ticks = 0;
	c->follow_radius = (s32)((u32)c->follow_radius / divisor);
	if (char_id == 11 && ANIM(anim, u8, A_FLAG5) != 0)
		ANIM(anim, u32, A_XFORM_T + 4) = 0x1000;
}

/* ---- 0x80030160 dancer_cmd - play a move / state on a dancer --------------------------- */
/*
 * c         controller (b_8001be08 DANCER(p), or +0x44 for the partner)
 * start     START_*; 0 = per-frame update only (also runs the queued second clip)
 * move      MOVE ID (not a clip index); translated below.  Id space (.claude/docs/formats/Animations.md "Clip names"):
 *	0..35    command moves, via T_CLIP_CMD, with 15 context-dependent alternates (T_CLIP_ALT:
 *	         {base, alt, cond0, cond1}: if the translated clip equals 'base' and the dancer's
 *	         CURRENT clip equals cond0 or cond1, play 'alt')
 *	50-52, 60-62, 70-72  solo clips (T_CLIP_SOLO)
 *	100..179 states (T_CLIP_STATE); 106 = idle; 105/0x6a also lower the crossfade (blend_start
 *	         0x200, step 0x40); 105 for char 11 with A_FLAG5 maps to clip 0x54
 *	200..299 two-part moves: first clip T_CLIP_PAIR_A, the second one (T_CLIP_PAIR_B) is
 *	         queued and starts when pending_ticks runs out
 *	other    0xffffffff (unmapped; the original stores it as the clip index)
 * blend_cap passed to dancer_ctrl_tick (0x1000 normal, 0x100 hold, 0x200 the armed-miss clip; the finale's 0x2e9 is a duration)
 * duration  ticks the clip should last; (s32)0xf8000000 = natural speed (-0x8000000)
 *
 * Special cases: char 10 plays clip 0x4d (77) as a two-dancer move: the partner (whose anim is
 * partner_anim(side)) gets the 30 pose matrices and a +/-0x200 x offset; for char 5, ids 0xa0/0xa1
 * (outside scene kinds 3/4) link the partner's position to the dancer's; for char 5 the partner
 * controller (+0x44 record) is ticked too.  Names of the roster entries and the caller-visible effect of the special cases are inferred.
 */
void dancer_cmd(DancerCtrl *c, s32 start, u32 move, u32 blend_cap, s32 duration)
{
	u8 *anim = CTRL_ANIM(c);	/* iVar14 */
	s32 mirror = 0;			/* iVar16: partner anim, or +/-0x400 when the char-10 pair move runs */
	s32 xoff;			/* iVar15 */
	u32 clip = move;

	if (start == 0) {
		if (c->pending_ticks > 0) {
			c->pending_ticks -= frame_dt;
			if (c->pending_ticks < 1) {
				/* the queued second clip of a two-part move starts now */
				start = 1;
				duration = (s32)0xf8000000;
				clip = T_CLIP_PAIR_B(c->pending_idx);
			}
		}
	} else {
		c->blend_start = 0x400;
		c->blend_step = 0x100;
		c->pending_ticks = 0;
		if ((s32)move < 0x24) {
			if ((s32)move < 2 && ANIM(anim, u32, A_CLIP) > 1) {
				c->blend_start = 0x200;
				c->blend_step = 0x40;
			}
			clip = T_CLIP_CMD(move);
			for (u32 r = 0; r < 15; r++) {
				if (clip == T_CLIP_ALT(r, 0) &&
				    (ANIM(anim, u32, A_CLIP) == T_CLIP_ALT(r, 2) ||
				     ANIM(anim, u32, A_CLIP) == T_CLIP_ALT(r, 3)))
					clip = T_CLIP_ALT(r, 1);
			}
		} else if ((s32)move < 100) {
			if (move - 0x32 < 3)
				clip = T_CLIP_SOLO(move - 0x32);
			else if (move - 0x3c < 3)
				clip = T_CLIP_SOLO(move - 0x3c + 3);
			else if (move - 0x46 < 3)
				clip = T_CLIP_SOLO(move - 0x46 + 6);
			else
				clip = 0xffffffffu;
		} else if ((s32)move < 200) {
			if ((s32)move < 0xb4) {
				if (move == 0x6a) {
					c->blend_start = 0x200;
					c->blend_step = 0x40;
				}
				if (move == 0x69 && ANIM(anim, u8, A_CHAR_ID) == 0xb && ANIM(anim, u8, A_FLAG5) != 0) {
					ANIM(anim, u32, A_XFORM_T + 4) = 0;
					clip = 0x54;
				} else {
					if (move - 0xa0 < 2 && (scene_kind - 3u) > 1u) {
						ANIM(anim, u8, A_POSE_VALID) = 0;
						if (ANIM(anim, u8, A_CHAR_ID) == 5) {
							u8 *pa = (u8 *)(uintptr_t)partner_anim(ANIM(anim, u8, A_SIDE));

							ANIM(pa, s32, A_POS) = ANIM(anim, s32, A_POS) +
							        (ANIM(pa, s32, A_HOME) - ANIM(anim, s32, A_HOME));
							ANIM(pa, u8, A_POSE_VALID) = 0;
							ANIM(pa, s32, A_POS + 8) = ANIM(anim, s32, A_POS + 8) +
							        (ANIM(pa, s32, A_HOME + 8) - ANIM(anim, s32, A_HOME + 8));
						}
					}
					clip = T_CLIP_STATE(move - 100);
				}
			} else {
				clip = 0xffffffffu;
			}
		} else if (move > 299) {
			clip = 0xffffffffu;
		} else {
			/* two-part move: remember the index, start the first clip, queue the second */
			u32 idx = (move + 0x38) & 0xff;
			u32 second_len;

			c->pending_idx = (u8)idx;
			clip = T_CLIP_PAIR_A(idx);
			second_len = CLIP_LEN(anim, T_CLIP_PAIR_B(c->pending_idx));
#ifndef BUST_NTSC_U
			duration = (s32)((u32)duration - second_len * 10u / 6u);
#else
			duration = (s32)((u32)duration - second_len * 2u);	/* NTSC: 2 ticks a frame; PAL second_len * 10 / 6 */
#endif
			c->pending_ticks = duration;
			if (duration < 1)
				c->pending_ticks = 1;
			duration = (s32)0xf8000000;
		}
	}
	/* NOTE: the two-part branch above is only reached with start != 0, so 'start' stays set. */

	xoff = (ANIM(anim, u8, A_SIDE) != 0) ? 0x200 : -0x200;
	if (*(u8 *)(uintptr_t)stage_ctx == 0xb)
		xoff >>= 3;

	if (ANIM(anim, u8, A_CHAR_ID) == 10 &&
	    ((start != 0 && clip == 0x4d) || ANIM(anim, u32, A_CLIP) == 0x4d)) {
		u8 save[32];
		u8 *m = anim + A_XFORM;

		if (start != 0 && clip == 0x4d) {
			u8 *pa = (u8 *)(uintptr_t)partner_anim(ANIM(anim, u8, A_SIDE));

			tracks_copy(anim + A_OUT_MATS, pa + A_OUT_MATS);
			matrix_copy(pa + A_AUX_MAT, anim + A_AUX_MAT);
			ANIM(pa, s32, 0x36a8) = ANIM(anim, s32, 0x36a8) + xoff;
		}
		mirror = (ANIM(anim, u8, A_SIDE) == 0) ? 0x400 : -0x400;
		matrix_copy(save, m);
		rot_y_matrix(-mirror, m);
		dancer_ctrl_tick(c, start, clip, blend_cap, duration);
		memcpy_words(m, save, 0x14);	/* restore the rotation only (0x14 bytes), keep T */
	} else {
		dancer_ctrl_tick(c, start, clip, blend_cap, duration);
	}

	if (scene_kind != 4 && ANIM(anim, u8, A_CHAR_ID) == 5) {
		u8 side = ANIM(anim, u8, A_SIDE);
		u8 *pa = (u8 *)(uintptr_t)partner_anim(side);

		if (pa[0] != 0)	/* partner exists */
			dancer_ctrl_tick((DancerCtrl *)(uintptr_t)(0x80069444u + 0x88u * (u32)(side != 0)),
			                 start, clip, blend_cap, duration);
	}

	if (ANIM(anim, u8, A_CHAR_ID) == 10) {
		u8 *pa = (u8 *)(uintptr_t)partner_anim(ANIM(anim, u8, A_SIDE));

		if (pa[0] != 0 && ANIM(anim, u8, A_DRAWN) != 0) {
			if (mirror == 0) {
				/* generic mirror: copy the whole posed tree and offset it by xoff */
				for (u32 k = 0; k < 0x17; k++) {
					u32 off = 0x14 + 0x100 * k;

					matrix_copy(pa + off + 0x2c, anim + off + 0x2c);
					matrix_copy(pa + off + 0x4c, anim + off + 0x4c);
					ANIM(pa, s32, off + 0x40) += xoff;
					ANIM(pa, s32, A_POS) = ANIM(anim, s32, A_POS) + xoff;
					ANIM(pa, u32, A_POS + 4) = ANIM(anim, u32, A_POS + 4);
					ANIM(pa, u32, A_POS + 8) = ANIM(anim, u32, A_POS + 8);
				}
				{
					u8 head_a, head_b;

					if (ANIM(anim, u8, A_SIDE) == 0) {
						ANIM(pa, u8, 0x36dd) = MEM8(0x801db2a8);
						head_b = MEM8(0x801db2a9);
						head_a = MEM8(0x801db2a8);
					} else {
						ANIM(pa, u8, 0x36dd) = MEM8(0x801deac4);
						head_b = MEM8(0x801deac5);
						head_a = MEM8(0x801deac4);
					}
					/* relink two sibling slots of the partner's tree to the overlay head nodes */
					ANIM(pa, u32, 0xefc) = (u32)(uintptr_t)(pa + head_a * 0x100u + 0x14);
					ANIM(pa, u32, 0x11fc) = (u32)(uintptr_t)(pa + head_b * 0x100u + 0x14);
					ANIM(pa, u8, 0x36df) = head_b;
				}
				pose_walk((u32)(uintptr_t)(pa + A_WORKCEL));
				set_color_matrix(pa + A_COLOR_MAT);
				set_back_color(ANIM(pa, u8, A_BACK_COLOR), ANIM(pa, u8, A_BACK_COLOR + 1),
				               ANIM(pa, u8, A_BACK_COLOR + 2));
				render_walk_start(pa + A_WORKCEL);
			} else {
				/* char-10 pair move: copy the placement/scale blocks, rotate, offset, tick the partner ctrl */
				matrix_copy(pa + A_XFORM, anim + A_XFORM);
				rot_y_matrix(mirror, pa + A_XFORM);
				ANIM(pa, s32, A_XFORM_T) = ANIM(anim, s32, A_XFORM_T) + xoff;
				ANIM(pa, s32, A_POS) = ANIM(anim, s32, A_POS) + xoff;
				ANIM(pa, u32, A_POS + 8) = ANIM(anim, u32, A_POS + 8);
				memcpy_words(pa + A_SCALE, anim + A_SCALE, 16);
				ANIM(pa, u16, A_POSE_SCALE) = ANIM(anim, u16, A_POSE_SCALE);
				dancer_ctrl_tick((DancerCtrl *)(uintptr_t)(0x80069444u + 0x88u * ANIM(anim, u8, A_SIDE)),
				                 start, clip, blend_cap, duration);
			}
		}
	}
}
