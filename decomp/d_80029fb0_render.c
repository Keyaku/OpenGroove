/*
 * d_80029fb0_render.c - node-tree pose + draw walkers, the per-node draw
 * (vertex transform, light pass, seam gather, primitive packers) and the planar
 * shadow (EXE 0x8002d66c-0x8002f50c).
 *
 * Frame flow for one character (callers are in other ranges):
 *
 *   pose_draw_walk_entry 0x8002dfa0 -> pose_draw_walk 0x8002dd20
 *        per node: build local matrix, compose world matrix, light matrix, view matrix,
 *        then draw_frame() for type 1/2 nodes
 *   render_walk_entry    0x8002dce8 -> render_walk    0x8002dc08
 *        draw-only variant: the matrices are already in the nodes (written by an
 *        earlier pose pass, 0x80030100)
 *   shadow_draw          0x8002e338 -> shadow_walk    0x8002e25c -> shadow_node_draw 0x8002dfd8
 *
 *   draw_frame 0x8002d66c (one geometry block):
 *        gte_project_verts 0x8002e54c   RTPT/RTPS of the block's own vertices
 *        gte_light_pass    0x8002e618   per-vertex colours into the shade table
 *        export/import seam gather      share vertices between neighbouring nodes
 *        13 packers (0x8002e81c..0x8002f50c) + the packers of the next range
 *
 * The packers do NOT build primitives: the packets already exist in the node's
 * double-buffered pool (their uv/clut/tpage/len/code were baked at load time).  A
 * packer only back-face culls, writes screen XY and per-vertex colour, and links
 * the packet into the ordering table.  Culled packets stay in the pool unlinked.
 */
#include "types.h"

/* ------------------------------------------------------------------ globals */

#define FRAME_PARITY		MEMS32(0x80077544u)	/* double-buffer index of the node prim pools */
#define OT_HEAD		MEM32(0x8007753cu)	/* ordering-table base pointer (bytes) */
#define PRIM_POOL	MEM32(0x80056d9cu)	/* global primitive pool cursor (shadow packets) */
#define LIGHT_MATRIX_PTR		MEM32(0x800693c0u)	/* pointer to the scene light-direction matrix */
#define VIEW_MATRIX		((MATRIX *)(uintptr_t)0x80061410u)	/* camera VIEW, rewritten per frame by 0x80016cf0 */

#define SCRATCH_XY		((u32 *)(uintptr_t)0x1f800000u)	/* scratchpad: packed SXY per vertex */
#define SCRATCH_Z		((u32 *)(uintptr_t)0x1f800200u)	/* scratchpad: SZ per vertex (when it fits) */
#define SCRATCH_BANK1		SCRATCH_Z			/* shadow_node_draw uses this bank for its XY */
#define SCRATCH_Z_LIMIT		0x80	/* own + imported vertices that still fit */

/* OT geometry: depth bin = (zA + zB) >> 3, one u32 per bin, base biased by -0x180 bytes. */
#define OT_BIAS_BYTES		0x180
#define OT_SHADOW_SLOT_BYTES	0x3f9c	/* fixed far bin used by the shadow */

/* ----------------------------------------------------------------- GTE access */

/*
 * COP2 data registers (plain numbers; psx.h's setCopReg() takes the register
 * number, NOT the Ghidra-style (n << 11) spelling).
 */
enum {
	GTE_VXY0 = 0, GTE_VZ0 = 1, GTE_VXY1 = 2, GTE_VZ1 = 3, GTE_VXY2 = 4, GTE_VZ2 = 5,
	GTE_RGBC = 6, GTE_IR0 = 8, GTE_IR1 = 9, GTE_IR2 = 10, GTE_IR3 = 11,
	GTE_SXY0 = 12, GTE_SXY1 = 13, GTE_SXY2 = 14, GTE_SXYP = 15,
	GTE_SZ0 = 16, GTE_SZ1 = 17, GTE_SZ2 = 18, GTE_SZ3 = 19,
	GTE_RGB0 = 20, GTE_RGB1 = 21, GTE_RGB2 = 22, GTE_MAC0 = 24
};

/* COP2 command words used in this range (bits 0-5 = opcode, sf=bit 19, lm=bit 10). */
#define GTE_CMD_RTPS	0x0180001u	/* perspective transform, one vertex (V0) */
#define GTE_CMD_RTPT	0x0280030u	/* perspective transform, three vertices (V0..V2) */
#define GTE_CMD_NCDS	0x0e80413u	/* normal colour depth cue, V0 */
#define GTE_CMD_NCDT	0x0f80416u	/* normal colour depth cue, V0..V2 */
#define GTE_CMD_MVMVA_LLM_V0 0x04a6412u	/* IR = (LLM * V0) >> 12, no translation, lm=1 */
#define GTE_CMD_SQR	0x0a80428u	/* IR = IR*IR >> 12, lm=1 */
#define GTE_CMD_CDP	0x1280414u	/* colour depth cue from IR (light intensity), RGBC */
#define GTE_CMD_NCLIP	0x1400006u	/* MAC0 = signed area of SXY0,SXY1,SXY2 */

static inline void gte_set(u32 reg, u32 v) { setCopReg(2, reg, v); }
static inline u32 gte_get(u32 reg) { return getCopReg(2, reg); }

/* RTPS: V0 -> SXY (reg 14, pushed onto the FIFO), SZ3 (reg 19), IR0 = depth-cue factor. */
static inline void gte_rtps(u32 vxy, u32 vz)
{
	gte_set(GTE_VXY0, vxy);
	gte_set(GTE_VZ0, vz);
	copFunction(2, GTE_CMD_RTPS);
}

/* NCDS: RGB2 = depth-cued (toward the far colour by IR0) light(V0 normal) * RGBC. */
static inline void gte_ncds(u32 nxy, u32 nz)
{
	gte_set(GTE_VXY0, nxy);
	gte_set(GTE_VZ0, nz);
	copFunction(2, GTE_CMD_NCDS);
}

/* NCLIP: MAC0 = SX0*SY1 + SX1*SY2 + SX2*SY0 - SX0*SY2 - SX1*SY0 - SX2*SY1, in software
 * here (the original loads SXY0..2 with lwc2 12..14 and reads MAC0 via mfc2 24).
 * > 0 means front facing for these packets. */
static s32 gte_nclip(u32 sxy0, u32 sxy1, u32 sxy2)
{
	long long x0 = (s16)sxy0, y0 = (s16)(sxy0 >> 16);
	long long x1 = (s16)sxy1, y1 = (s16)(sxy1 >> 16);
	long long x2 = (s16)sxy2, y2 = (s16)(sxy2 >> 16);

	return (s32)(x0 * y1 + x1 * y2 + x2 * y0 - x0 * y2 - x1 * y0 - x2 * y1);
}

/* ------------------------------------------------------------------- callees */

/* libgte (range i). */
extern void RotMatrix(const SVECTOR *r, MATRIX *m);				/* 0x8001dfac */
extern void CompMatrix(const MATRIX *a, const MATRIX *b, MATRIX *out);	/* 0x8004acc0 (seed: gte_node_xform) out = a * b, T = a.T + a.R*b.T */
extern void gte_light_matrix_build(const MATRIX *light, const MATRIX *world, MATRIX *out); /* 0x8004abb0 (role inferred) */
extern void ScaleMatrix(MATRIX *m, const s32 *scale);				/* 0x8001e1c4 columns *= scale >> 12 */
extern void copy_matrix(MATRIX *dst, const MATRIX *src);			/* 0x8001e17c 32-byte copy */
extern void SetRotMatrix(const MATRIX *m);				/* 0x8004b150 */
extern void SetLightMatrix(const MATRIX *m);				/* 0x8004b180 */
extern void SetTransMatrix(const MATRIX *m);				/* 0x8004b1e0 */
extern void rot_trans_pers_n(const SVECTOR *v, u32 *xy, u32 *z, u32 n);	/* 0x8001e278 RotTransPersN */
extern void SetDrawMask(void *p, s32 sbit, s32 mbit);				/* 0x8004dcb0 E6 packet, 3 words */
extern void SetDrawMode(void *p, s32 dfe, s32 dtd, u32 tpage);			/* 0x8004fd40 */
extern u32 GetTPage(u32 tp, u32 abr, u32 x, u32 y);				/* 0x8004fac0 */

/* The packers of the next range, called from draw_frame. */
typedef u8 *(*PackerFn)(s32, u8 *, const u32 *, const u32 *, const u32 *, const u32 *, u32 *);
extern u8 *pack_prim_a6(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002f628 */
extern u8 *pack_prim_a8(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002f774 */
extern u8 *pack_prim_aa(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002f878 */
extern u8 *pack_prim_ac(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002f99c */
extern u8 *pack_prim_ae(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002fa50 */
extern u8 *pack_prim_b0(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002fb20 */
extern u8 *pack_prim_b2(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002fc00 */
extern u8 *pack_prim_b4(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002fcfc */
extern u8 *pack_prim_b6(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002fe10 */
extern u8 *pack_prim_b8(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x8002ff4c */
extern u8 *pack_prim_ba(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot);	/* 0x80030000 */

/* ------------------------------------------------------------- data structures */

/*
 * Geometry block drawn by draw_frame (type 1 nodes; reached through node->geom).  It lives
 * in the scene stream; its array bases and counts are laid out at load time by 0x800296f4.
 */
typedef struct Geom {
	u32 hdr;			/* +0x00 */
	const SVECTOR *verts;		/* +0x04 own model-space vertices */
	const u32 *normals;		/* +0x08 light-pass normal groups (see gte_light_pass) */
	const u32 *export_tbl;		/* +0x0c {dst_global:16, src_local:16} per entry */
	const u32 *import_tbl;		/* +0x10 {dst_local:16, src_global:16} per entry */
	const u32 *prim_idx[24];	/* +0x14..+0x70 one index array per primitive kind */
	s32 vert_count;			/* +0x74 */
	s32 shade_offset;		/* +0x78 first shade-table entry written by this block */
	s32 light_groups;		/* +0x7c diffuse normal groups */
	s32 spec_groups;		/* +0x80 specular normal groups */
	s32 export_count;		/* +0x84 */
	s32 import_count;		/* +0x88 */
	s16 prim_count[24];		/* +0x8c..+0xba count per primitive kind */
} Geom;

/* Primitive kinds, in prim_idx / prim_count order (slot k = 0x8c + 2k counts, 0x14 + 4k indices). */
enum {
	PK_F3 = 0, PK_F4, PK_FT3, PK_FT4, PK_GT3, PK_GT4, PK_G3, PK_G4,
	PK_G3_GT3, PK_G4_GT4, PK_FT3_UNLIT, PK_FT4_UNLIT, PK_G3_FT3
};

/* Draw context: a stack-allocated work area (0x15060-byte frame) shared by the walkers. */
typedef struct DrawCtx {
	u32 xy[0x1e00];		/* +0x00000 global vertex XY (seam sharing) */
	s16 z[0x1e00];		/* +0x07800 global vertex SZ */
	u32 shade[10000];	/* +0x0b400 per-vertex colours written by gte_light_pass */
	u8 *prim_pool;	/* +0x15040 current node's pool pointer (u32 on the PS1) */
} DrawCtx;

#define CTX_Z_OFFSET		0x7800
#define CTX_SHADE_OFFSET	0xb400

/*
 * Scene-graph node (0x100 stride; see .claude/docs/formats/Meshes.md "WorkCel struct").  Only the
 * fields this range touches are named.
 */
typedef struct Node {
	SVECTOR euler;		/* +0x00 rotation, 4096 = 1 turn */
	s32 scale[3];		/* +0x08 own scale, 12-bit fixed point */
	s32 pad14;		/* +0x14 */
	s32 trans[3];		/* +0x18 translation */
	s32 pad24;		/* +0x24 */
	MATRIX *local;		/* +0x28 per-node scratch MATRIX (set by the loader) */
	MATRIX world;		/* +0x2c parent * local, scale applied */
	MATRIX light;		/* +0x4c light matrix */
	MATRIX view;		/* +0x6c VIEW * world (R at +0x6c, T at +0x80) */
	u8 pad8c[0xdc - 0x8c];
	const Geom *geom;	/* +0xdc geometry block (type 1), or node whose +0xdc is the geometry (type 2) */
	struct Node *parent;	/* +0xe0 */
	struct Node *sibling;	/* +0xe4 */
	struct Node *child;	/* +0xe8 */
	struct Node *root_link;	/* +0xec */
	s32 type;		/* +0xf0 dispatch type: 1 geometry, 2 indirect geometry, 4 shadow geometry */
	s32 pad_f4;		/* +0xf4 */
	u8 *pool[2];		/* +0xf8 double-buffered primitive pool */
} Node;

_Static_assert(sizeof(DrawCtx) >= 0x15040, "draw ctx");

/* ------------------------------------------------------------ vertex projection */

/*
 * 0x8002e54c gte_project_verts - project n model-space vertices.
 *
 *   xy[i] = SXY of verts[i] (packed s16 x | y << 16)
 *   z[i]  = SZ3 of verts[i]  (u32 per vertex)
 *
 * The original issues RTPT on groups of three (software pipelined, loading the next
 * group while the GTE runs) and RTPS for the 1-2 remaining vertices; the per-vertex
 * results are identical, so a plain loop is used.  Reads up to 6 words past the array
 * end (look-ahead), harmless.  The GTE rotation/translation registers must already
 * hold the node's view matrix (SetRotMatrix/SetTransMatrix).
 */
void gte_project_verts(const SVECTOR *verts, u32 *xy, u32 *z, s32 n)
{
	s32 i;

	for (i = 0; i < n; i++) {
		const u32 *v = (const u32 *)&verts[i];

		gte_rtps(v[0], v[1]);
		xy[i] = gte_get(GTE_SXY2);
		z[i] = gte_get(GTE_SZ3);
	}
}

/*
 * 0x8002e618 gte_light_pass - compute one colour per vertex into the shade table.
 *
 * `groups` is a sequence of normal groups in two kinds, `a_groups` diffuse then
 * `b_groups` specular; output colours (u32 r,g,b,cd, the RGB2 FIFO word) are written
 * consecutively through `out`.
 *
 * Diffuse group:   u32 rgbc;  u32 count;  SVECTOR normal[count]
 *      out = NCDS(normal) with RGBC = rgbc   (the original uses NCDT on triples)
 * Specular group:  u32 hdr (bits 0-23 colour, 24-31 = k);  u32 count;  SVECTOR normal[count]
 *      per normal: IR = LLM * normal; IR = IR^2 >> 12 repeated k times (SQR);
 *      out = CDP  (colour * light intensity, depth cued)
 *
 * The depth-cue interpolation uses IR0 left by the preceding RTPS/RTPT (gte_project_verts),
 * and the light matrix must hold the node's light matrix (SetLightMatrix).
 */
void gte_light_pass(const u32 *groups, u32 *out, s32 a_groups, s32 b_groups)
{
	const u32 *g = groups;
	s32 grp;

	for (grp = 0; grp < a_groups; grp++) {
		u32 count = g[1];
		u32 i;

		gte_set(GTE_RGBC, g[0]);
		g += 2;
		for (i = 0; i < count; i++) {
			gte_ncds(g[0], g[1]);
			*out++ = gte_get(GTE_RGB2);
			g += 2;
		}
	}

	for (grp = 0; grp < b_groups; grp++) {
		u32 hdr = g[0];
		u32 count = g[1];
		u32 k = hdr >> 24;
		u32 i;

		gte_set(GTE_RGBC, hdr & 0xffffffu);
		g += 2;
		for (i = 0; i < count; i++) {
			u32 j;

			gte_set(GTE_VXY0, g[0]);
			gte_set(GTE_VZ0, g[1]);
			copFunction(2, GTE_CMD_MVMVA_LLM_V0);
			for (j = 0; j < k; j++)
				copFunction(2, GTE_CMD_SQR);
			copFunction(2, GTE_CMD_CDP);
			*out++ = gte_get(GTE_RGB2);
			g += 2;
		}
	}
}

/* ----------------------------------------------------------- packer helpers */

#define VX0(w)	(((w) >> 8) & 0xffu)	/* first vertex index of an index record */
#define VX1(w)	(((w) >> 16) & 0xffu)
#define VX2(w)	((w) >> 24)
#define VX3(w)	((w) & 0xffu)		/* 4th vertex (quads only) */
#define LO16(w)	((w) & 0xffffu)
#define HI16(w)	((w) >> 16)

/* Write the colour of a shade word as the 3 bytes r,g,b at p (swl; the code byte is kept). */
static void put_rgb3(u8 *p, u32 c)
{
	p[0] = (u8)c;
	p[1] = (u8)(c >> 8);
	p[2] = (u8)(c >> 16);
}

static void put_u32(u8 *p, u32 v) { *(u32 *)p = v; }

/*
 * addPrim into depth bin `slot`: link `pkt` in front of whatever the bin pointed to.
 * `tag_off` is the byte offset of the packet tag that receives the old link: 0 for a
 * single packet; the composite packers that chain two packets link the 2nd one here and
 * leave the 1st packet's (load-time) link to it alone.
 */
static void ot_link(u32 *slot, u8 *pkt, u32 tag_off)
{
	u32 *tag = (u32 *)(pkt + tag_off);

	*tag = (*tag & 0xff000000u) | (*slot & 0xffffffu);	/* the original writes only the low 3 bytes */
	*slot = (u32)(uintptr_t)pkt & 0xffffffu;
}

/* OT bin for a primitive from two vertex depths. */
static u32 *ot_bin(u32 *ot, u32 za, u32 zb)
{
	return &ot[(za + zb) >> 3];
}

/* ------------------------------------------------------------------ packers */

/*
 * Common contract of all packers (except where noted):
 *   count  number of primitives
 *   prim   first packet of this kind in the node pool; each iteration advances by `stride`
 *          whether or not the packet was culled; the advanced pointer is returned
 *   idx    index records (see each packer for the size); word 0 packs the vertex indices:
 *          bits 8-15 v0, 16-23 v1, 24-31 v2, 0-7 v3 (quads)
 *   xy     per-vertex packed SXY (scratchpad)
 *   z      per-vertex depth words
 *   shade  per-vertex colour words, indexed by 16-bit values of the index records
 *   ot     ordering table base (already biased by -0x180 bytes)
 * A primitive is drawn only when NCLIP(v0, v1, v2) > 0.  Triangle depth = z[v0] + z[v1];
 * quad depth = z[v0] + z[v2].  The quad vertex-to-slot mapping is (v2, v3, v1, v0).
 */

/* 0x8002e81c F3 (count 0x8c), record 8 bytes {verts, shade}, stride 0x14 */
u8 *pack_f3(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 2, prim += sizeof(POLY_F3)) {
		u32 w = idx[0];
		POLY_F3 *p = (POLY_F3 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x0 = xy[VX0(w)];
		*(u32 *)&p->x1 = xy[VX1(w)];
		*(u32 *)&p->x2 = xy[VX2(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002e8fc G3 (count 0x98), record 12 bytes, stride 0x1c */
u8 *pack_g3(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 3, prim += sizeof(POLY_G3)) {
		u32 w = idx[0];
		POLY_G3 *p = (POLY_G3 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x0 = xy[VX0(w)];
		*(u32 *)&p->x1 = xy[VX1(w)];
		*(u32 *)&p->x2 = xy[VX2(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		put_u32(&p->r1, shade[HI16(idx[1])]);
		put_u32(&p->r2, shade[LO16(idx[2])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002ea10 FT3 (count 0x90), record 16 bytes {verts, shade, 2 unused words}, stride 0x20 */
u8 *pack_ft3(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 4, prim += sizeof(POLY_FT3)) {
		u32 w = idx[0];
		POLY_FT3 *p = (POLY_FT3 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x0 = xy[VX0(w)];
		*(u32 *)&p->x1 = xy[VX1(w)];
		*(u32 *)&p->x2 = xy[VX2(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002eaf4 GT3 (count 0x94), record 20 bytes {verts, shade0|shade1<<16, shade2, 2 unused}, stride 0x28 */
u8 *pack_gt3(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 5, prim += sizeof(POLY_GT3)) {
		u32 w = idx[0];
		POLY_GT3 *p = (POLY_GT3 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x0 = xy[VX0(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		*(u32 *)&p->x1 = xy[VX1(w)];
		put_u32(&p->r1, shade[HI16(idx[1])]);
		*(u32 *)&p->x2 = xy[VX2(w)];
		put_u32(&p->r2, shade[LO16(idx[2])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, 0);
	}
	return prim;
}

/*
 * 0x8002ec04 G3 + GT3 in one 0x40-byte packet (count 0x9c), record 24 bytes
 * {verts, s0|s1<<16, s2|s3<<16, s4|s5<<16, 2 unused}.
 * Packet: tag, GP0 gouraud triangle (rgb0 @4, xy0 @8, rgb1 @0xc, xy1 @0x10, rgb2 @0x14,
 * xy2 @0x18) followed by a GP0 textured gouraud triangle (rgb0 @0x1c, xy0 @0x20, uv/clut
 * @0x24, rgb1 @0x28, xy1 @0x2c, uv/tpage @0x30, rgb2 @0x34, xy2 @0x38, uv @0x3c).
 * Both triangles use the same three screen vertices.
 */
u8 *pack_g3_gt3(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 6, prim += 0x40) {
		u32 w = idx[0];

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		put_u32(prim + 0x08, xy[VX0(w)]);
		put_u32(prim + 0x10, xy[VX1(w)]);
		put_u32(prim + 0x18, xy[VX2(w)]);
		put_u32(prim + 0x20, xy[VX0(w)]);
		put_u32(prim + 0x2c, xy[VX1(w)]);
		put_u32(prim + 0x38, xy[VX2(w)]);
		put_rgb3(prim + 0x04, shade[LO16(idx[1])]);
		put_u32(prim + 0x0c, shade[HI16(idx[1])]);
		put_u32(prim + 0x14, shade[LO16(idx[2])]);
		put_rgb3(prim + 0x1c, shade[HI16(idx[2])]);
		put_u32(prim + 0x28, shade[LO16(idx[3])]);
		put_u32(prim + 0x34, shade[HI16(idx[3])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002ed64 F4 (count 0x8e), record 8 bytes {verts, shade}, stride 0x18 */
u8 *pack_f4(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 2, prim += sizeof(POLY_F4)) {
		u32 w = idx[0];
		POLY_F4 *p = (POLY_F4 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x3 = xy[VX0(w)];
		*(u32 *)&p->x2 = xy[VX1(w)];
		*(u32 *)&p->x1 = xy[VX3(w)];
		*(u32 *)&p->x0 = xy[VX2(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX2(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002ee60 G4 (count 0x9a), record 12 bytes {verts, s0|s1<<16, s2|s3<<16}, stride 0x24 */
u8 *pack_g4(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 3, prim += sizeof(POLY_G4)) {
		u32 w = idx[0];
		POLY_G4 *p = (POLY_G4 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x3 = xy[VX0(w)];
		*(u32 *)&p->x2 = xy[VX1(w)];
		*(u32 *)&p->x0 = xy[VX2(w)];
		*(u32 *)&p->x1 = xy[VX3(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		put_u32(&p->r2, shade[HI16(idx[1])]);
		put_u32(&p->r3, shade[LO16(idx[2])]);
		put_u32(&p->r1, shade[HI16(idx[2])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX2(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002ef9c FT4 (count 0x92), record 16 bytes {verts, shade, 2 unused}, stride 0x28 */
u8 *pack_ft4(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 4, prim += sizeof(POLY_FT4)) {
		u32 w = idx[0];
		POLY_FT4 *p = (POLY_FT4 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x3 = xy[VX0(w)];
		*(u32 *)&p->x2 = xy[VX1(w)];
		*(u32 *)&p->x0 = xy[VX2(w)];
		*(u32 *)&p->x1 = xy[VX3(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX2(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002f098 GT4 (count 0x96), record 24 bytes {verts, s0|s1<<16, s2|s3<<16, 3 unused}, stride 0x34 */
u8 *pack_gt4(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 6, prim += sizeof(POLY_GT4)) {
		u32 w = idx[0];
		POLY_GT4 *p = (POLY_GT4 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x3 = xy[VX0(w)];
		*(u32 *)&p->x2 = xy[VX1(w)];
		*(u32 *)&p->x0 = xy[VX2(w)];
		*(u32 *)&p->x1 = xy[VX3(w)];
		put_rgb3(&p->r0, shade[LO16(idx[1])]);
		put_u32(&p->r2, shade[HI16(idx[1])]);
		put_u32(&p->r3, shade[LO16(idx[2])]);
		put_u32(&p->r1, shade[HI16(idx[2])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX2(w)]), prim, 0);
	}
	return prim;
}

/*
 * 0x8002f1d4 G4 + GT4 as TWO chained packets (count 0x9e), record 32 bytes
 * {verts, s0|s1<<16, s2|s3<<16, s4|s5<<16, s6|s7<<16, 3 unused}, stride 0x58:
 * POLY_G4 at +0x00 (0x24 bytes) then POLY_GT4 at +0x24 (0x34 bytes).  The first packet's
 * tag is pre-linked to the second at load time; here the bin's old link goes into the
 * SECOND packet's tag and the bin points at the first.
 */
u8 *pack_g4_gt4(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 8, prim += sizeof(POLY_G4) + sizeof(POLY_GT4)) {
		u32 w = idx[0];
		POLY_G4 *a = (POLY_G4 *)prim;
		POLY_GT4 *b = (POLY_GT4 *)(prim + sizeof(POLY_G4));

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&a->x3 = xy[VX0(w)];
		*(u32 *)&a->x2 = xy[VX1(w)];
		*(u32 *)&a->x0 = xy[VX2(w)];
		*(u32 *)&a->x1 = xy[VX3(w)];
		put_rgb3(&a->r0, shade[LO16(idx[1])]);
		put_u32(&a->r2, shade[HI16(idx[1])]);
		put_u32(&a->r3, shade[LO16(idx[2])]);
		put_u32(&a->r1, shade[HI16(idx[2])]);
		*(u32 *)&b->x3 = xy[VX0(w)];
		*(u32 *)&b->x2 = xy[VX1(w)];
		*(u32 *)&b->x0 = xy[VX2(w)];
		*(u32 *)&b->x1 = xy[VX3(w)];
		put_rgb3(&b->r0, shade[LO16(idx[3])]);
		put_u32(&b->r2, shade[HI16(idx[3])]);
		put_u32(&b->r3, shade[LO16(idx[4])]);
		put_u32(&b->r1, shade[HI16(idx[4])]);
		ot_link(ot_bin(ot, z[VX0(w)], z[VX2(w)]), prim, sizeof(POLY_G4));
	}
	return prim;
}

/* 0x8002f37c FT3 with fixed colour (count 0xa0), record 16 bytes, stride 0x20: XY only */
u8 *pack_ft3_unlit(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 4, prim += sizeof(POLY_FT3)) {
		u32 w = idx[0];
		POLY_FT3 *p = (POLY_FT3 *)prim;

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x0 = xy[VX0(w)];
		*(u32 *)&p->x1 = xy[VX1(w)];
		*(u32 *)&p->x2 = xy[VX2(w)];
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, 0);
	}
	return prim;
}

/* 0x8002f430 FT4 with fixed colour (count 0xa2), record 20 bytes, stride 0x28: XY only */
u8 *pack_ft4_unlit(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 5, prim += sizeof(POLY_FT4)) {
		u32 w = idx[0];
		POLY_FT4 *p = (POLY_FT4 *)prim;

		/* (the original spins two iterations here to cover GTE latency) */
		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&p->x3 = xy[VX0(w)];
		*(u32 *)&p->x2 = xy[VX1(w)];
		*(u32 *)&p->x0 = xy[VX2(w)];
		*(u32 *)&p->x1 = xy[VX3(w)];
		ot_link(ot_bin(ot, z[VX0(w)], z[VX2(w)]), prim, 0);
	}
	return prim;
}

/*
 * 0x8002f50c G3 + FT3 as TWO chained packets (count 0xa4), record 20 bytes
 * {verts, s0|s1<<16, s2, 2 unused}, stride 0x3c: POLY_G3 at +0x00 (0x1c bytes) then a
 * POLY_FT3 at +0x1c (0x20 bytes) whose colour is fixed (only its XY is written).  Linking as
 * in pack_g4_gt4.  Returns the advanced pool pointer.
 */
u8 *pack_g3_ft3(s32 count, u8 *prim, const u32 *idx, const u32 *xy, const u32 *z, const u32 *shade, u32 *ot)
{
	s32 n;

	for (n = 0; n < count; n++, idx += 5, prim += sizeof(POLY_G3) + sizeof(POLY_FT3)) {
		u32 w = idx[0];
		POLY_G3 *a = (POLY_G3 *)prim;
		POLY_FT3 *b = (POLY_FT3 *)(prim + sizeof(POLY_G3));

		if (gte_nclip(xy[VX0(w)], xy[VX1(w)], xy[VX2(w)]) <= 0)
			continue;
		*(u32 *)&a->x0 = xy[VX0(w)];
		*(u32 *)&a->x1 = xy[VX1(w)];
		*(u32 *)&a->x2 = xy[VX2(w)];
		put_rgb3(&a->r0, shade[LO16(idx[1])]);
		put_u32(&a->r1, shade[HI16(idx[1])]);
		put_u32(&a->r2, shade[LO16(idx[2])]);
		*(u32 *)&b->x0 = xy[VX0(w)];
		*(u32 *)&b->x1 = xy[VX1(w)];
		*(u32 *)&b->x2 = xy[VX2(w)];
		ot_link(ot_bin(ot, z[VX0(w)], z[VX1(w)]), prim, sizeof(POLY_G3));
	}
	return prim;
}

/* ---------------------------------------------------------------- draw_frame */

/*
 * 0x8002d66c draw_frame - draw one geometry block.
 *
 *   geom       the block
 *   prim       its pool cursor (start of the first primitive kind)
 *   ctx_xy     DrawCtx.xy      (global vertex XY, seam sharing)
 *   ctx_z      DrawCtx.z       (global vertex SZ, s16)
 *   ctx_shade  DrawCtx.shade   (shade table; this block's colours start at shade_offset)
 * (a2 = node->world is passed by the callers but unused.)
 *
 * Returns the pool pointer after the last packet of the last primitive kind.
 */
u8 *draw_frame(const Geom *geom, u8 *prim, const MATRIX *unused, u32 *ctx_xy, s16 *ctx_z, u32 *ctx_shade)
{
	u32 stack_z[512];			/* 2048-byte buffer used when the vertices exceed the scratchpad */
	u32 *xy = SCRATCH_XY;
	u32 *z;
	u32 *ot = (u32 *)(uintptr_t)(OT_HEAD - OT_BIAS_BYTES);
	s32 i;

	z = (geom->vert_count + geom->import_count < SCRATCH_Z_LIMIT + 1) ? SCRATCH_Z : stack_z;

	gte_project_verts(geom->verts, xy, z, geom->vert_count);
	gte_light_pass(geom->normals, ctx_shade + geom->shade_offset, geom->light_groups, geom->spec_groups);

	/* EXPORT: copy this block's projected vertices into the context-global arrays. */
	for (i = 0; i < geom->export_count; i++) {
		u32 e = geom->export_tbl[i];

		ctx_xy[e >> 16] = xy[e & 0xffu];		/* only 8 bits of the source index */
		ctx_z[e >> 16] = (s16)z[e & 0xffu];
	}
	/* IMPORT: pull vertices exported by other blocks into local slots >= vert_count. */
	for (i = 0; i < geom->import_count; i++) {
		u32 e = geom->import_tbl[i];

		xy[e >> 16] = ctx_xy[e & 0xffffu];
		z[e >> 16] = (u32)(s32)ctx_z[e & 0xffffu];
	}

	prim = pack_f3(geom->prim_count[PK_F3], prim, geom->prim_idx[PK_F3], xy, z, ctx_shade, ot);
	prim = pack_g3(geom->prim_count[PK_G3], prim, geom->prim_idx[PK_G3], xy, z, ctx_shade, ot);
	prim = pack_ft3(geom->prim_count[PK_FT3], prim, geom->prim_idx[PK_FT3], xy, z, ctx_shade, ot);
	prim = pack_gt3(geom->prim_count[PK_GT3], prim, geom->prim_idx[PK_GT3], xy, z, ctx_shade, ot);
	prim = pack_g3_gt3(geom->prim_count[PK_G3_GT3], prim, geom->prim_idx[PK_G3_GT3], xy, z, ctx_shade, ot);
	prim = pack_f4(geom->prim_count[PK_F4], prim, geom->prim_idx[PK_F4], xy, z, ctx_shade, ot);
	prim = pack_g4(geom->prim_count[PK_G4], prim, geom->prim_idx[PK_G4], xy, z, ctx_shade, ot);
	prim = pack_ft4(geom->prim_count[PK_FT4], prim, geom->prim_idx[PK_FT4], xy, z, ctx_shade, ot);
	prim = pack_gt4(geom->prim_count[PK_GT4], prim, geom->prim_idx[PK_GT4], xy, z, ctx_shade, ot);
	prim = pack_g4_gt4(geom->prim_count[PK_G4_GT4], prim, geom->prim_idx[PK_G4_GT4], xy, z, ctx_shade, ot);
	prim = pack_ft3_unlit(geom->prim_count[PK_FT3_UNLIT], prim, geom->prim_idx[PK_FT3_UNLIT], xy, z, ctx_shade, ot);
	prim = pack_ft4_unlit(geom->prim_count[PK_FT4_UNLIT], prim, geom->prim_idx[PK_FT4_UNLIT], xy, z, ctx_shade, ot);
	prim = pack_g3_ft3(geom->prim_count[PK_G3_FT3], prim, geom->prim_idx[PK_G3_FT3], xy, z, ctx_shade, ot);
	/* The remaining 11 kinds (slots 13..23) are packed by the next range's functions. */
	prim = pack_prim_a6(geom->prim_count[13], prim, geom->prim_idx[13], xy, z, ctx_shade, ot);
	prim = pack_prim_a8(geom->prim_count[14], prim, geom->prim_idx[14], xy, z, ctx_shade, ot);
	prim = pack_prim_aa(geom->prim_count[15], prim, geom->prim_idx[15], xy, z, ctx_shade, ot);
	prim = pack_prim_ac(geom->prim_count[16], prim, geom->prim_idx[16], xy, z, ctx_shade, ot);
	prim = pack_prim_ae(geom->prim_count[17], prim, geom->prim_idx[17], xy, z, ctx_shade, ot);
	prim = pack_prim_b0(geom->prim_count[18], prim, geom->prim_idx[18], xy, z, ctx_shade, ot);
	prim = pack_prim_b2(geom->prim_count[19], prim, geom->prim_idx[19], xy, z, ctx_shade, ot);
	prim = pack_prim_b4(geom->prim_count[20], prim, geom->prim_idx[20], xy, z, ctx_shade, ot);
	prim = pack_prim_b6(geom->prim_count[21], prim, geom->prim_idx[21], xy, z, ctx_shade, ot);
	prim = pack_prim_b8(geom->prim_count[22], prim, geom->prim_idx[22], xy, z, ctx_shade, ot);
	prim = pack_prim_ba(geom->prim_count[23], prim, geom->prim_idx[23], xy, z, ctx_shade, ot);
	return prim;
}

/* ------------------------------------------------------------------ walkers */

/*
 * 0x8002dc08 render_walk - draw the node tree using the matrices already stored in
 * the nodes.  For each node: select the pool for this frame; for type-1 nodes load the
 * light/rot/trans matrices into the GTE and draw_frame().  Then siblings and children.
 */
void render_walk(Node *node, DrawCtx *ctx)
{
	if (node == 0)
		return;
	ctx->prim_pool = node->pool[FRAME_PARITY];
	if (node->type == 1) {
		const Geom *geom = node->geom;

		SetLightMatrix(&node->light);
		SetRotMatrix(&node->view);
		SetTransMatrix(&node->view);
		ctx->prim_pool = draw_frame(geom, ctx->prim_pool, &node->world, ctx->xy,
					      (s16 *)((u8 *)ctx + CTX_Z_OFFSET),
					      (u32 *)((u8 *)ctx + CTX_SHADE_OFFSET));
	}
	render_walk(node->sibling, ctx);
	render_walk(node->child, ctx);
}

/* 0x8002dce8 render_walk_entry - allocate a DrawCtx on the stack (0x15060-byte frame) and walk. */
void render_walk_entry(Node *root)
{
	DrawCtx ctx;

	render_walk(root, &ctx);
}

/*
 * 0x8002dd20 pose_draw_walk - per node: compose the matrices, then draw.
 *
 *   parent   parent's world matrix (unscaled)
 *   scale    accumulated parent scale, 12-bit fixed point, s32[3]
 *
 *   local  = RotMatrix(node->euler), local.T = node->trans
 *   own scale S = scale[k] * node->scale[k] >> 12
 *   node->world = local; node->world.T[k] = local.T[k] * scale[k] >> 12
 *   tmp = parent * node->world                     (CompMatrix)
 *   node->world = tmp
 *   node->light = LightMatrixBuild(*LIGHT_MATRIX_PTR, tmp)
 *   ScaleMatrix(node->world, S)                    (scale applied after the light matrix)
 *   node->view  = VIEW * node->world
 *   type 1/2: set GTE matrices, draw_frame (type 2 draws the geometry of node->geom's node)
 *   sibling gets (parent, scale); child gets (tmp, S)
 *
 * The child receives the UNSCALED composed matrix and the accumulated scale separately.
 */
void pose_draw_walk(Node *node, const MATRIX *parent, const s32 *scale, DrawCtx *ctx)
{
	MATRIX tmp;
	s32 own_scale[3];

	if (node == 0)
		return;
	ctx->prim_pool = node->pool[FRAME_PARITY];

	RotMatrix(&node->euler, node->local);
	node->local->t[0] = node->trans[0];
	node->local->t[1] = node->trans[1];
	node->local->t[2] = node->trans[2];
	own_scale[0] = (s32)(((long long)scale[0] * node->scale[0]) >> 12);
	own_scale[1] = (s32)(((long long)scale[1] * node->scale[1]) >> 12);
	own_scale[2] = (s32)(((long long)scale[2] * node->scale[2]) >> 12);
	copy_matrix(&node->world, node->local);
	node->world.t[0] = (s32)(((long long)node->local->t[0] * scale[0]) >> 12);
	node->world.t[1] = (s32)(((long long)node->local->t[1] * scale[1]) >> 12);
	node->world.t[2] = (s32)(((long long)node->local->t[2] * scale[2]) >> 12);

	CompMatrix(parent, &node->world, &tmp);
	copy_matrix(&node->world, &tmp);
	gte_light_matrix_build((const MATRIX *)(uintptr_t)LIGHT_MATRIX_PTR, &tmp, &node->light);
	ScaleMatrix(&node->world, own_scale);
	CompMatrix(VIEW_MATRIX, &node->world, &node->view);

	if (node->type == 1 || node->type == 2) {
		const Geom *geom = (node->type == 2) ? ((const Node *)node->geom)->geom : node->geom;

		SetLightMatrix(&node->light);
		SetRotMatrix(&node->view);
		SetTransMatrix(&node->view);
		ctx->prim_pool = draw_frame(geom, ctx->prim_pool, &node->world, ctx->xy,
					      (s16 *)((u8 *)ctx + CTX_Z_OFFSET),
					      (u32 *)((u8 *)ctx + CTX_SHADE_OFFSET));
	}
	pose_draw_walk(node->sibling, parent, scale, ctx);
	pose_draw_walk(node->child, &tmp, own_scale, ctx);
}

/* 0x8002dfa0 pose_draw_walk_entry - stack DrawCtx (0x15060-byte frame) and walk from a root. */
void pose_draw_walk_entry(Node *root, const MATRIX *parent, const s32 *scale)
{
	DrawCtx ctx;

	pose_draw_walk(root, parent, scale, &ctx);
}

/* ------------------------------------------------------------------- shadow */

/* Work area of the shadow walk (a stack frame of shadow_draw, 0x48 bytes used). */
typedef struct ShadowCtx {
	MATRIX proj;		/* +0x00 VIEW * planar projection */
	MATRIX tmp;		/* +0x20 proj * character node world, loaded into the GTE */
	u8 *prim_pool;	/* +0x40 */
	const u32 *src;		/* +0x44 points at {-, node_base, index_cursor} (the callee's arg area) */
} ShadowCtx;

typedef struct ShadowSrc {
	u32 unused;
	u8 *node_base;		/* +4 base of the character's node array (0x100 stride) */
	const u8 *index_cursor;	/* +8 byte list: which character node each shadow node follows */
} ShadowSrc;

/*
 * 0x8002dfd8 shadow_node_draw - draw one type-4 (shadow) geometry block.
 *
 * Block layout (differs from Geom): +4 vertices, +8 triangle records (8 bytes: verts,
 * unused), +0xc quad records (8 bytes), +0x10 vertex count, +0x14 s16 triangle count,
 * +0x16 s16 quad count.  Vertices are projected by 0x8001e278 into the scratchpad XY
 * array at 0x1f800200 (the z output goes to 0x1f800000 and is not used here).
 * Back-face culling is done in software with the signed-area test; drawn primitives are
 * unlit F3/F4 packets (stride 0x14 / 0x18) placed in the fixed far OT bin.
 * Returns the advanced pool pointer.
 */
typedef struct ShadowGeom {
	u32 hdr;			/* +0x00 */
	const SVECTOR *verts;		/* +0x04 */
	const u32 *tris;		/* +0x08 */
	const u32 *quads;		/* +0x0c */
	s32 vert_count;			/* +0x10 */
	s16 tri_count;			/* +0x14 */
	s16 quad_count;			/* +0x16 */
} ShadowGeom;

u8 *shadow_node_draw(const ShadowGeom *g, u8 *prim)
{
	u32 *sxy = SCRATCH_BANK1;
	u32 *bin = (u32 *)(uintptr_t)(OT_HEAD + OT_SHADOW_SLOT_BYTES);
	s32 i;

	rot_trans_pers_n(g->verts, sxy, SCRATCH_XY, (u32)g->vert_count);

	for (i = 0; i < g->tri_count; i++) {
		u32 w = g->tris[i * 2];
		u32 a = sxy[VX0(w)], b = sxy[VX1(w)], c = sxy[VX2(w)];
		long long cross_a = (long long)((s16)b - (s16)a) * ((s16)(c >> 16) - (s16)(a >> 16));
		long long cross_b = (long long)((s16)(b >> 16) - (s16)(a >> 16)) * ((s16)c - (s16)a);

		if (cross_b < cross_a) {		/* front facing */
			put_u32(prim + 0x08, a);
			put_u32(prim + 0x0c, b);
			put_u32(prim + 0x10, c);
			ot_link(bin, prim, 0);
		}
		prim += sizeof(POLY_F3);
	}

	for (i = 0; i < g->quad_count; i++) {
		u32 w = g->quads[i * 2];
		u32 a = sxy[VX0(w)], b = sxy[VX1(w)], c = sxy[VX2(w)], d = sxy[VX3(w)];
		long long cross_a = (long long)((s16)b - (s16)a) * ((s16)(c >> 16) - (s16)(a >> 16));
		long long cross_b = (long long)((s16)(b >> 16) - (s16)(a >> 16)) * ((s16)c - (s16)a);

		if (cross_b < cross_a) {
			put_u32(prim + 0x08, c);	/* quad slot order (v2, v3, v1, v0) */
			put_u32(prim + 0x0c, d);
			put_u32(prim + 0x10, b);
			put_u32(prim + 0x14, a);
			ot_link(bin, prim, 0);
		}
		prim += sizeof(POLY_F4);
	}
	return prim;
}

/*
 * 0x8002e25c shadow_walk - walk a shadow tree; every type-4 node is drawn with the
 * projection matrix composed with the world matrix of the matching character node.
 * Each type-4 node consumes one byte of the index list (the n-th shadow node uses list[n]).
 */
void shadow_walk(Node *node, ShadowCtx *ctx)
{
	if (node == 0)
		return;
	ctx->prim_pool = node->pool[FRAME_PARITY];
	if (node->type == 4) {
		const ShadowGeom *geom = (const ShadowGeom *)node->geom;
		ShadowSrc *src = (ShadowSrc *)(uintptr_t)ctx->src;
		u32 idx;

		src->index_cursor++;
		idx = *src->index_cursor;
		CompMatrix(&ctx->proj, (const MATRIX *)(src->node_base + idx * 0x100 + 0x2c), &ctx->tmp);
		SetRotMatrix(&ctx->tmp);
		SetTransMatrix(&ctx->tmp);
		ctx->prim_pool = shadow_node_draw(geom, ctx->prim_pool);
	}
	shadow_walk(node->sibling, ctx);
	shadow_walk(node->child, ctx);
}

/*
 * 0x8002e338 shadow_draw - project a character's shadow onto the ground plane (y = 0)
 * along the scene light direction p = *LIGHT_MATRIX_PTR (s16 x, y, z; used only when
 * p.y > 0).
 *
 * Projection matrix (12-bit):  [1, -p.x/p.y, 0; 0, 0, 0; 0, -p.z/p.y, 1]  (columns act on
 * x, y, z; y is flattened), composed as proj = VIEW * that.
 *
 * Packet order (OT insertion order, later = drawn earlier, all in the far bin):
 *   1. SetDrawMask(0, 0)           -> drawn LAST  (clears the mask-bit modes)
 *   2. the shadow F3/F4 packets    (shadow_walk)
 *   3. SetDrawMask(1, 1)           -> set mask bit on write, skip masked pixels (no double darkening)
 *   4. SetDrawMode(tpage abr=2)    -> drawn FIRST (semi-transparent mode 2: subtractive)
 *
 *   node_base, index_list: see ShadowSrc; the list pointer is decremented first so that
 *   the first shadow node reads list[0].
 */
void shadow_draw(Node *root, u8 *node_base, const u8 *index_list)
{
	const s16 *p = (const s16 *)(uintptr_t)LIGHT_MATRIX_PTR;
	ShadowSrc src;
	ShadowCtx ctx;
	MATRIX m;
	u32 *bin;
	u32 *pkt;
	void *dr;
	int i;

	src.node_base = node_base;
	src.index_cursor = index_list;
	if (p[1] <= 0)
		return;

	for (i = 0; i < 9; i++)
		((s16 *)m.m)[i] = 0;
	m.m[0][0] = 0x1000;
	m.m[0][1] = (s16)((-p[0] * 0x1000) / p[1]);
	m.m[2][1] = (s16)((-p[2] * 0x1000) / p[1]);
	m.m[2][2] = 0x1000;
	m.t[0] = m.t[1] = m.t[2] = 0;
	CompMatrix(VIEW_MATRIX, &m, &ctx.proj);
	ctx.src = (const u32 *)&src;

	bin = (u32 *)(uintptr_t)(OT_HEAD + OT_SHADOW_SLOT_BYTES);
	pkt = (u32 *)(uintptr_t)PRIM_POOL;
	PRIM_POOL += 3 * 4;
	SetDrawMask(pkt, 0, 0);
	ot_link(bin, (u8 *)pkt, 0);

	src.index_cursor--;		/* the walk pre-increments before reading */
	shadow_walk(root, &ctx);

	pkt = (u32 *)(uintptr_t)PRIM_POOL;
	PRIM_POOL += 3 * 4;
	SetDrawMask(pkt, 1, 1);
	dr = (void *)(uintptr_t)PRIM_POOL;
	PRIM_POOL += 2 * 4;
	ot_link(bin, (u8 *)pkt, 0);
	SetDrawMode(dr, 1, 1, GetTPage(0, 2, 0, 0) & 0xffffu);
	ot_link(bin, (u8 *)dr, 0);
}
