/*
 * c_80022958_scene.c - scene-graph node loading, primitive-pool baking and the
 * per-node matrix binder (0x8002962c-0x80029dd0, plus the load-time prim
 * template builder 0x80028148).
 *
 * Data model (.claude/docs/formats/Meshes.md "Per-node 0x28 transform block", .claude/docs/formats/Animations.md):
 *   - The on-disc model is a stream: for every node a "geometry block" (first
 *     word = block type) followed by a 0x28-byte transform block, then the
 *     node's subtrees in the same stream.
 *   - A node is a 0x100-byte record in RAM.  scene_walk (0x80029a74) copies the
 *     transform block into node[0..0x28), points node->geom at the geometry
 *     block, and lays the block's sub-tables out with node_layout_build
 *     (0x800296f4).  node_dir_fixup (0x800299ac) turns the on-disc node
 *     directory into the pointer links.
 *   - pool_fill (0x80029bac) walks the tree and lets prim_template_build
 *     (0x80028148) pre-build GPU packets (type, length, tex coords, clut, tpage)
 *     into a packet pool, one per template, so the draw code only has to patch
 *     the vertex positions.
 */
#include "types.h"

/* Callees in other ranges (names: .claude/docs/decomp/Functions.md, libgpu/libgte as identified
 * from the bytes they write; the i-range owns the real definitions). */
extern void fn_8004fbc0(void *p);	/* SetPolyF3:  tag len 4, code 0x20 */
extern void fn_8004fbe0(void *p);	/* SetPolyFT3: len 7, code 0x24 */
extern void fn_8004fc00(void *p);	/* SetPolyG3:  len 6, code 0x30 */
extern void fn_8004fc20(void *p);	/* SetPolyGT3: len 9, code 0x34 */
extern void fn_8004fc40(void *p);	/* SetPolyF4:  len 5, code 0x28 */
extern void fn_8004fc60(void *p);	/* SetPolyFT4: len 9, code 0x2c */
extern void fn_8004fc80(void *p);	/* SetPolyG4:  len 8, code 0x38 */
extern void fn_8004fca0(void *p);	/* SetPolyGT4: len 12, code 0x3c */
extern void fn_8004fb60(void *p, s32 on);	/* SetSemiTrans: code bit 1 */
extern void fn_8004fb20(void *head, void *p);	/* AddPrim: insert p after head */
extern void fn_8004fd40(void *p, s32 dfe, s32 dtd, s32 tpage);	/* SetDrawMode (DR_MODE, GP0 0xe1) */
extern u16  fn_8004fac0(s32 tp, s32 abr, s32 x, s32 y);	/* GetTPage */
extern void memcpy_words(void *dst, const void *src, s32 bytes);	/* 0x8001e0ec */
extern void fn_8001dfac(const SVECTOR *euler, MATRIX *m);	/* RotMatrix, M = Rz*Ry*Rx (.claude/docs/decomp/Functions.md) */
extern void fn_80050bd0(s32 code, s32 line);	/* fatal-error / assert hook ((file id, line) arguments inferred) */

/* ------------------------------------------------------------------------ */
/* Scene node (0x100 bytes) and the stream's geometry block                  */
/* ------------------------------------------------------------------------ */

enum {
	NODE_STRIDE = 0x100,
	/* geometry-block type (first word of the block == SceneNode.type) */
	GEOM_NONE   = 0,	/* no geometry */
	GEOM_MESH   = 1,	/* full polygon block, laid out by node_layout_build */
	GEOM_SHARED = 2,	/* instance: reuses another node's block (index in the stream) */
	GEOM_VERTS  = 3,	/* vertex list only, no polygons */
	GEOM_SHADOW = 4		/* blob/shadow block: dark semi-transparent F3/F4 */
};

typedef struct SceneNode {
	SVECTOR rot;		/* +0x00 euler, 4096 = 360 deg (transform block) */
	s32 scale[3];		/* +0x08 transform block, 1.0 = 4096 */
	s32 trans[3];		/* +0x14 transform block */
	s32 extra[2];		/* +0x20 transform block; extra[0] = bone X offset */
	u32 matrix;		/* +0x28 MATRIX* bound by node_matrix_bind (0x80029d4c) */
	u8  pad2c[0xdc - 0x2c];	/* +0x2c not touched by this range */
	u32 geom;		/* +0xdc geometry block (GEOM_*) or, for type 2, the node holding it */
	u32 parent;		/* +0xe0 node_dir_fixup */
	u32 next_sibling;	/* +0xe4 (names inferred; scene_walk visits +0xe4 first, then +0xe8) */
	u32 first_child;	/* +0xe8 */
	u32 root_link;		/* +0xec */
	u32 type;		/* +0xf0 GEOM_* (copy of the stream block type) */
	u32 prim_size;		/* +0xf4 bytes of packet pool this node owns (set by pool_fill) */
	u32 prim_pool[2];	/* +0xf8 pool address per draw buffer (double buffered) */
} SceneNode;

_Static_assert(__builtin_offsetof(SceneNode, geom) == 0xdc, "SceneNode.geom");
_Static_assert(__builtin_offsetof(SceneNode, type) == 0xf0, "SceneNode.type");

/*
 * Geometry block header (the stream words node_layout_build lays out).  Offsets
 * are bytes from the block start.  For GEOM_MESH:
 *   +0x04 .. +0x70   table base pointers, one per table, written by
 *                    node_layout_build (word index k at +4*k)
 *   +0x74            vertex count (8-byte SVECTORs)
 *   +0x78            (not read in this range)
 *   +0x7c, +0x80     counts of variable-length records ((n<<3)+8 bytes each)
 *   +0x84, +0x88     counts of 4-byte export / import gather entries (.claude/docs/formats/Meshes.md "seam tables")
 *   +0x8c .. +0xba   s16 primitive counts, one per primitive slot (GS_* below)
 *   +0xbc            render context pointer, written by scene_walk for type 1
 *   +0xf0            first table (vertices)
 * A primitive slot with count offset c keeps its template table pointer at
 * byte 0x14 + 2*(c - 0x8c); GEOM_TBL() computes it.
 */
#define GEOM_CNT(g, c)	(*(volatile s16 *)((u8 *)(uintptr_t)(g) + (c)))
#define GEOM_TBL(g, c)	((u8 *)(uintptr_t)*(volatile u32 *)((u8 *)(uintptr_t)(g) + 0x14 + 2 * ((c) - 0x8c)))
#define GEOM_U32(g, o)	(*(volatile u32 *)((u8 *)(uintptr_t)(g) + (o)))
#define GEOM_S16(g, o)	(*(volatile s16 *)((u8 *)(uintptr_t)(g) + (o)))

/* Primitive slots (count offset in the block). Roles follow the packet each one builds. */
enum {
	GS_F3      = 0x8c,	/* flat tri, no template data */
	GS_F4      = 0x8e,	/* flat quad, no template data */
	GS_FT3     = 0x90,	/* textured tri, 16-byte template */
	GS_FT4     = 0x92,	/* textured quad, 16-byte template */
	GS_GT3     = 0x94,	/* gouraud textured tri, 20-byte template */
	GS_GT4     = 0x96,	/* gouraud textured quad, 24-byte template */
	GS_G3      = 0x98,	/* gouraud tri, no template data */
	GS_G4      = 0x9a,	/* gouraud quad, no template data */
	GS_G3_GT3  = 0x9c,	/* G3 merged with GT3 into one 15-word GPU packet */
	GS_G4_GT4  = 0x9e,	/* G4 linked to GT4 (two packets) */
	GS_FT3_C   = 0xa0,	/* FT3 whose RGB word comes from the template */
	GS_FT4_C   = 0xa2,	/* FT4 whose RGB word comes from the template */
	GS_G3_FT3  = 0xa4,	/* G3 linked to FT3 (rgb 0x80) */
	GS_G4_FT4  = 0xa6,	/* G4 linked to FT4 (rgb 0x80) */
	GS_F3_FT3  = 0xa8,	/* F3 linked to FT3 */
	GS_F4_FT4  = 0xaa,	/* F4 linked to FT4 */
	GS_F3_C    = 0xac,	/* F3, RGB word from the template */
	GS_F4_C    = 0xae,	/* F4, RGB word from the template */
	GS_F3_ST   = 0xb0,	/* DR_MODE + semi-trans F3 (blend from template) */
	GS_F4_ST   = 0xb2,	/* DR_MODE + semi-trans F4 */
	GS_G3_ST   = 0xb4,	/* DR_MODE + semi-trans G3 */
	GS_G4_ST   = 0xb6,	/* DR_MODE + semi-trans G4 */
	GS_F3_CST  = 0xb8,	/* DR_MODE + semi-trans F3, RGB from the template */
	GS_F4_CST  = 0xba	/* DR_MODE + semi-trans F4, RGB from the template */
};

/* Material descriptor table (argument a1 of prim_template_build), 0x30 bytes per entry. */
enum {
	MAT_STRIDE = 0x30,
	MAT_U0     = 0x0e,	/* u8 texture-window origin added to the template u */
	MAT_V0     = 0x0f,	/* u8 origin added to the template v */
	MAT_CLUT   = 0x14,	/* s16 base CLUT; the template's palette row * 0x40 is added */
	MAT_TPAGE  = 0x16	/* u16 base tpage; the blend mode adds (mode-1) << 5 */
};

/* ------------------------------------------------------------------------ */
/* 0x80028148 prim_template_build                                            */
/* ------------------------------------------------------------------------ */

/* Add the material origin to a template uv pair and store it in the packet. */
static void bake_uv(u8 *dst, const u8 *src, const u8 *mat)
{
	dst[0] = src[0] + mat[MAT_U0];
	dst[1] = src[1] + mat[MAT_V0];
}

/* CLUT = material base + palette row * 0x40; tpage = material tpage, plus the semi-trans
 * blend (mode - 1) << 5 when the template's blend mode is non-zero. */
static void bake_clut_tpage(u8 *prim, s32 clut_off, s32 tpage_off, const u8 *mat, u8 pal_row, u8 blend)
{
	*(u16 *)(prim + clut_off) = *(s16 *)(mat + MAT_CLUT) + pal_row * 0x40;
	if (blend == 0)
		*(u16 *)(prim + tpage_off) = *(u16 *)(mat + MAT_TPAGE);
	else
		*(u16 *)(prim + tpage_off) = *(u16 *)(mat + MAT_TPAGE) | (blend - 1) * 0x20;
}

/* Template flag byte: bits 0-4 material index, bits 5-7 blend mode (0 = opaque). */
#define TPL_MAT(mats, flag)	((u8 *)(uintptr_t)(mats) + ((flag) & 0x1f) * MAT_STRIDE)
#define TPL_BLEND(flag)		((u8)(flag) >> 5)

/*
 * 0x80028148 - LOAD-time prim-template builder.
 *   geom = geometry block, mats = material table, pool = packet pool cursor.
 * Walks every primitive slot of the block in a fixed order and builds one packet
 * per template at `pool` (header only plus the tex coords / clut / tpage; the
 * vertex positions are patched every frame).  Returns the new pool cursor.
 */
u8 *prim_template_build(u32 geom, u32 mats, u8 *pool)
{
	s32 i;

	/* F3: no template data */
	for (i = 0; i < GEOM_CNT(geom, GS_F3); i++) {
		fn_8004fbc0(pool);
		pool += sizeof(POLY_F3);
	}
	/* G3 */
	for (i = 0; i < GEOM_CNT(geom, GS_G3); i++) {
		fn_8004fc00(pool);
		pool += sizeof(POLY_G3);
	}
	/* FT3: rec = {.. u0 v0 u1 v1 u2 v2 @8, flag @0xe, palette row @0xf} */
	for (i = 0; i < GEOM_CNT(geom, GS_FT3); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_FT3) + i * 0x10;
		u8 blend = TPL_BLEND(rec[0xe]);
		const u8 *mat = TPL_MAT(mats, rec[0xe]);
		fn_8004fbe0(pool);
		if (blend)
			fn_8004fb60(pool, 1);
		bake_uv(pool + 0x0c, rec + 8, mat);
		bake_uv(pool + 0x14, rec + 10, mat);
		bake_uv(pool + 0x1c, rec + 12, mat);
		bake_clut_tpage(pool, 0x0e, 0x16, mat, rec[0xf], blend);
		pool += sizeof(POLY_FT3);
	}
	/* GT3: rec = {.. uv @0xc,0xe,0x10, flag @0x12, row @0x13} */
	for (i = 0; i < GEOM_CNT(geom, GS_GT3); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_GT3) + i * 0x14;
		u8 blend = TPL_BLEND(rec[0x12]);
		const u8 *mat = TPL_MAT(mats, rec[0x12]);
		fn_8004fc20(pool);
		if (blend)
			fn_8004fb60(pool, 1);
		bake_uv(pool + 0x0c, rec + 0x0c, mat);
		bake_uv(pool + 0x18, rec + 0x0e, mat);
		bake_uv(pool + 0x24, rec + 0x10, mat);
		bake_clut_tpage(pool, 0x0e, 0x1a, mat, rec[0x13], blend);
		pool += sizeof(POLY_GT3);
	}
	/* G3 + GT3 merged: both GPU commands share one tag of 15 words */
	for (i = 0; i < GEOM_CNT(geom, GS_G3_GT3); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_G3_GT3) + i * 0x18;
		u8 *gt = pool + 0x1c;	/* the GT3 is built at +0x1c, then slid down 4 bytes */
		u8 blend = TPL_BLEND(rec[0x16]);
		const u8 *mat = TPL_MAT(mats, rec[0x16]);
		fn_8004fc00(pool);
		fn_8004fc20(gt);
		if (blend)
			fn_8004fb60(gt, 1);
		bake_uv(gt + 0x0c, rec + 0x10, mat);
		bake_uv(gt + 0x18, rec + 0x12, mat);
		bake_uv(gt + 0x24, rec + 0x14, mat);
		bake_clut_tpage(gt, 0x0e, 0x1a, mat, rec[0x17], blend);
		/* drop the GT3's own tag word: its 9 command words now follow the G3's 6 */
		memcpy_words(gt, pool + 0x20, 0x24);
		pool[3] = 0x0f;	/* tag length = 15 words (6 + 9) */
		pool += 0x40;
	}
	/* F4 */
	for (i = 0; i < GEOM_CNT(geom, GS_F4); i++) {
		fn_8004fc40(pool);
		pool += sizeof(POLY_F4);
	}
	/* G4 */
	for (i = 0; i < GEOM_CNT(geom, GS_G4); i++) {
		fn_8004fc80(pool);
		pool += sizeof(POLY_G4);
	}
	/* FT4: rec uv @6 (v0), @0xc (v1), @8 (v2), @0xa (v3); flag @0xe, row @0xf */
	for (i = 0; i < GEOM_CNT(geom, GS_FT4); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_FT4) + i * 0x10;
		u8 blend = TPL_BLEND(rec[0xe]);
		const u8 *mat = TPL_MAT(mats, rec[0xe]);
		fn_8004fc60(pool);
		if (blend)
			fn_8004fb60(pool, 1);
		bake_uv(pool + 0x0c, rec + 6, mat);
		bake_uv(pool + 0x14, rec + 0xc, mat);
		bake_uv(pool + 0x1c, rec + 8, mat);
		bake_uv(pool + 0x24, rec + 10, mat);
		bake_clut_tpage(pool, 0x0e, 0x16, mat, rec[0xf], blend);
		pool += sizeof(POLY_FT4);
	}
	/* GT4: rec uv @0xc (v0), @0x12 (v1), @0xe (v2), @0x10 (v3); flag @0x14, row @0x15 */
	for (i = 0; i < GEOM_CNT(geom, GS_GT4); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_GT4) + i * 0x18;
		u8 blend = TPL_BLEND(rec[0x14]);
		const u8 *mat = TPL_MAT(mats, rec[0x14]);
		fn_8004fca0(pool);
		if (blend)
			fn_8004fb60(pool, 1);
		bake_uv(pool + 0x0c, rec + 0x0c, mat);
		bake_uv(pool + 0x18, rec + 0x12, mat);
		bake_uv(pool + 0x24, rec + 0x0e, mat);
		bake_uv(pool + 0x30, rec + 0x10, mat);
		bake_clut_tpage(pool, 0x0e, 0x1a, mat, rec[0x15], blend);
		pool += sizeof(POLY_GT4);
	}
	/* G4 + GT4 as two linked packets */
	for (i = 0; i < GEOM_CNT(geom, GS_G4_GT4); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_G4_GT4) + i * 0x20;
		u8 *gt = pool + sizeof(POLY_G4);
		u8 blend = TPL_BLEND(rec[0x1c]);
		const u8 *mat = TPL_MAT(mats, rec[0x1c]);
		fn_8004fc80(pool);	/* the decompile drops this argument; the packet is `pool` */
		fn_8004fca0(gt);
		if (blend)
			fn_8004fb60(gt, 1);
		bake_uv(gt + 0x0c, rec + 0x14, mat);
		bake_uv(gt + 0x18, rec + 0x1a, mat);
		bake_uv(gt + 0x24, rec + 0x16, mat);
		bake_uv(gt + 0x30, rec + 0x18, mat);
		bake_clut_tpage(gt, 0x0e, 0x1a, mat, rec[0x1d], blend);
		fn_8004fb20(pool, gt);
		pool += sizeof(POLY_G4) + sizeof(POLY_GT4);
	}
	/* FT3 with template RGB: rec rgb word @4, uv @8,10,12, flag @0xe, row @0xf */
	for (i = 0; i < GEOM_CNT(geom, GS_FT3_C); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_FT3_C) + i * 0x10;
		u8 blend = TPL_BLEND(rec[0xe]);
		const u8 *mat = TPL_MAT(mats, rec[0xe]);
		bake_uv(pool + 0x0c, rec + 8, mat);
		bake_uv(pool + 0x14, rec + 10, mat);
		bake_uv(pool + 0x1c, rec + 12, mat);
		bake_clut_tpage(pool, 0x0e, 0x16, mat, rec[0xf], blend);
		*(u32 *)(pool + 4) = *(const u32 *)(rec + 4);
		fn_8004fbe0(pool);
		if (blend)
			fn_8004fb60(pool, 1);
		pool += sizeof(POLY_FT3);
	}
	/* FT4 with template RGB: uv @8 (v0), @0xe (v1), @10 (v2), @12 (v3); flag @0x10, row @0x11 */
	for (i = 0; i < GEOM_CNT(geom, GS_FT4_C); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_FT4_C) + i * 0x14;
		u8 blend = TPL_BLEND(rec[0x10]);
		const u8 *mat = TPL_MAT(mats, rec[0x10]);
		bake_uv(pool + 0x0c, rec + 8, mat);
		bake_uv(pool + 0x14, rec + 0x0e, mat);
		bake_uv(pool + 0x1c, rec + 10, mat);
		bake_uv(pool + 0x24, rec + 12, mat);
		bake_clut_tpage(pool, 0x0e, 0x16, mat, rec[0x11], blend);
		*(u32 *)(pool + 4) = *(const u32 *)(rec + 4);
		fn_8004fc60(pool);
		if (blend)
			fn_8004fb60(pool, 1);
		pool += sizeof(POLY_FT4);
	}
	/* G3 + FT3: rec uv @0xc,0xe,0x10; flag @0x12, row @0x13; FT3 at +0x1c with rgb 0x80 */
	for (i = 0; i < GEOM_CNT(geom, GS_G3_FT3); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_G3_FT3) + i * 0x14;
		u8 *ft = pool + sizeof(POLY_G3);
		u8 blend = TPL_BLEND(rec[0x12]);
		const u8 *mat = TPL_MAT(mats, rec[0x12]);
		fn_8004fc00(pool);
		fn_8004fbe0(ft);
		if (blend)
			fn_8004fb60(ft, 1);
		ft[4] = ft[5] = ft[6] = 0x80;
		bake_uv(ft + 0x0c, rec + 0x0c, mat);
		bake_uv(ft + 0x14, rec + 0x0e, mat);
		bake_uv(ft + 0x1c, rec + 0x10, mat);
		bake_clut_tpage(ft, 0x0e, 0x16, mat, rec[0x13], blend);
		fn_8004fb20(pool, ft);
		pool += sizeof(POLY_G3) + sizeof(POLY_FT3);	/* 0x3c */
	}
	/* G4 + FT4: rec uv @0xc (v0), @0x12 (v1), @0xe (v2), @0x10 (v3); flag @0x14, row @0x15 */
	for (i = 0; i < GEOM_CNT(geom, GS_G4_FT4); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_G4_FT4) + i * 0x18;
		u8 *ft = pool + sizeof(POLY_G4);
		u8 blend = TPL_BLEND(rec[0x14]);
		const u8 *mat = TPL_MAT(mats, rec[0x14]);
		fn_8004fc80(pool);
		fn_8004fc60(ft);
		if (blend)
			fn_8004fb60(ft, 1);
		ft[4] = ft[5] = ft[6] = 0x80;
		bake_uv(ft + 0x0c, rec + 0x0c, mat);
		bake_uv(ft + 0x14, rec + 0x12, mat);
		bake_uv(ft + 0x1c, rec + 0x0e, mat);
		bake_uv(ft + 0x24, rec + 0x10, mat);
		bake_clut_tpage(ft, 0x0e, 0x16, mat, rec[0x15], blend);
		fn_8004fb20(pool, ft);
		pool += 0x4c;
	}
	/* F3 + FT3: rec uv @8,10,12, flag @0xe, row @0xf */
	for (i = 0; i < GEOM_CNT(geom, GS_F3_FT3); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_F3_FT3) + i * 0x10;
		u8 *ft = pool + sizeof(POLY_F3);
		u8 blend = TPL_BLEND(rec[0xe]);
		const u8 *mat = TPL_MAT(mats, rec[0xe]);
		fn_8004fbc0(pool);
		fn_8004fbe0(ft);
		if (blend)
			fn_8004fb60(ft, 1);
		bake_uv(ft + 0x0c, rec + 8, mat);
		bake_uv(ft + 0x14, rec + 10, mat);
		bake_uv(ft + 0x1c, rec + 12, mat);
		bake_clut_tpage(ft, 0x0e, 0x16, mat, rec[0xf], blend);
		fn_8004fb20(pool, ft);
		pool += 0x34;
	}
	/* F4 + FT4: rec uv @8 (v0), @0xe (v1), @10 (v2), @12 (v3); flag @0x10, row @0x11 */
	for (i = 0; i < GEOM_CNT(geom, GS_F4_FT4); i++) {
		const u8 *rec = GEOM_TBL(geom, GS_F4_FT4) + i * 0x14;
		u8 *ft = pool + sizeof(POLY_F4);
		u8 blend = TPL_BLEND(rec[0x10]);
		const u8 *mat = TPL_MAT(mats, rec[0x10]);
		fn_8004fc40(pool);
		fn_8004fc60(ft);
		if (blend)
			fn_8004fb60(ft, 1);
		bake_uv(ft + 0x0c, rec + 8, mat);
		bake_uv(ft + 0x14, rec + 0x0e, mat);
		bake_uv(ft + 0x1c, rec + 10, mat);
		bake_uv(ft + 0x24, rec + 12, mat);
		bake_clut_tpage(ft, 0x0e, 0x16, mat, rec[0x11], blend);
		fn_8004fb20(pool, ft);
		pool += 0x40;
	}
	/* F3 / F4 with template RGB word (rec + 4) */
	for (i = 0; i < GEOM_CNT(geom, GS_F3_C); i++) {
		*(u32 *)(pool + 4) = *(u32 *)(GEOM_TBL(geom, GS_F3_C) + i * 8 + 4);
		fn_8004fbc0(pool);
		pool += sizeof(POLY_F3);
	}
	for (i = 0; i < GEOM_CNT(geom, GS_F4_C); i++) {
		*(u32 *)(pool + 4) = *(u32 *)(GEOM_TBL(geom, GS_F4_C) + i * 8 + 4);
		fn_8004fc40(pool);
		pool += sizeof(POLY_F4);
	}
	/* DR_MODE + semi-trans flat/gouraud prims; the DR_MODE tpage carries the blend mode */
	for (i = 0; i < GEOM_CNT(geom, GS_F3_ST); i++) {
		u8 *dm = pool, *prim = pool + 8;
		const u8 *rec = GEOM_TBL(geom, GS_F3_ST) + i * 8;
		pool += 0x1c;
		fn_8004fd40(dm, 1, 1, fn_8004fac0(0, *(const u16 *)(rec + 6) - 1, 0, 0));
		fn_8004fbc0(prim);
		fn_8004fb60(prim, 1);
		fn_8004fb20(dm, prim);
	}
	for (i = 0; i < GEOM_CNT(geom, GS_F4_ST); i++) {
		u8 *dm = pool, *prim = pool + 8;
		const u8 *rec = GEOM_TBL(geom, GS_F4_ST) + i * 8;
		pool += 0x20;
		fn_8004fd40(dm, 1, 1, fn_8004fac0(0, *(const u16 *)(rec + 6) - 1, 0, 0));
		fn_8004fc40(prim);
		fn_8004fb60(prim, 1);
		fn_8004fb20(dm, prim);
	}
	for (i = 0; i < GEOM_CNT(geom, GS_G3_ST); i++) {
		u8 *dm = pool, *prim = pool + 8;
		const u8 *rec = GEOM_TBL(geom, GS_G3_ST) + i * 0x0c;
		pool += 0x24;
		fn_8004fd40(dm, 1, 1, fn_8004fac0(0, *(const u16 *)(rec + 10) - 1, 0, 0));
		fn_8004fc00(prim);
		fn_8004fb60(prim, 1);
		fn_8004fb20(dm, prim);
	}
	for (i = 0; i < GEOM_CNT(geom, GS_G4_ST); i++) {
		u8 *dm = pool, *prim = pool + 8;
		const u8 *rec = GEOM_TBL(geom, GS_G4_ST) + i * 0x10;
		pool += 0x2c;
		fn_8004fd40(dm, 1, 1, fn_8004fac0(0, *(const s32 *)(rec + 0x0c) - 1, 0, 0));
		fn_8004fc80(prim);
		fn_8004fb60(prim, 1);
		fn_8004fb20(dm, prim);
	}
	for (i = 0; i < GEOM_CNT(geom, GS_F3_CST); i++) {
		u8 *dm = pool, *prim = pool + 8;
		const u8 *rec = GEOM_TBL(geom, GS_F3_CST) + i * 8;
		pool += 0x1c;
		*(u32 *)(dm + 0x0c) = *(const u32 *)(rec + 4);	/* prim RGB word */
		fn_8004fd40(dm, 1, 1, fn_8004fac0(0, rec[7] - 1, 0, 0));
		fn_8004fbc0(prim);
		fn_8004fb60(prim, 1);
		fn_8004fb20(dm, prim);
	}
	for (i = 0; i < GEOM_CNT(geom, GS_F4_CST); i++) {
		u8 *dm = pool, *prim = pool + 8;
		const u8 *rec = GEOM_TBL(geom, GS_F4_CST) + i * 8;
		pool += 0x20;
		*(u32 *)(dm + 0x0c) = *(const u32 *)(rec + 4);
		fn_8004fd40(dm, 1, 1, fn_8004fac0(0, rec[7] - 1, 0, 0));
		fn_8004fc40(prim);
		fn_8004fb60(prim, 1);
		fn_8004fb20(dm, prim);
	}
	return pool;
}

/* ------------------------------------------------------------------------ */
/* 0x8002962c shadow-block packets (block type 4)                            */
/* ------------------------------------------------------------------------ */

/*
 * 0x8002962c - packets for a GEOM_SHADOW block: s16 counts at +0x14 (F3) and
 * +0x16 (F4); every packet is a dark (0x30,0x30,0x30) semi-transparent flat poly.
 * Returns the new pool cursor.
 */
u8 *shadow_prims_build(u32 geom, u8 *pool)
{
	s32 i;

	for (i = 0; i < GEOM_S16(geom, 0x14); i++) {
		*(u32 *)(pool + 4) = 0x303030;
		fn_8004fbc0(pool);
		fn_8004fb60(pool, 1);
		pool += sizeof(POLY_F3);
	}
	for (i = 0; i < GEOM_S16(geom, 0x16); i++) {
		*(u32 *)(pool + 4) = 0x303030;
		fn_8004fc40(pool);
		fn_8004fb60(pool, 1);
		pool += sizeof(POLY_F4);
	}
	return pool;
}

/* ------------------------------------------------------------------------ */
/* 0x800296f4 node_layout_build                                              */
/* ------------------------------------------------------------------------ */

/*
 * 0x800296f4 - lay the sub-tables of a geometry block out back to back after
 * its header and record each table's base address in the header (word k at
 * +4*k).  Returns the address just past the block, where the transform block
 * of the node starts.  Per-table element sizes (words) are in the order the
 * tables appear; the comment gives the count field that sizes the table.
 */
u32 node_layout_build(u32 *g)
{
	u32 *p;
	s32 i;

	if (g[0] == GEOM_VERTS) {
		/* header 3 words: +8 = number of 8-byte vertices */
		u32 count = g[2];
		p = g + 3;
		g[1] = (u32)(uintptr_t)p;
		return (u32)(uintptr_t)(p + count * 2);
	}
	if (g[0] == GEOM_SHADOW) {
		/* header 0x13 words: +0x10 vertex count (8 bytes each), s16 +0x14 / +0x16 poly counts */
		u32 count = (u32)*(s16 *)((u8 *)g + 0x16);
		p = g + 0x13;
		g[1] = (u32)(uintptr_t)p;
		g[2] = (u32)(uintptr_t)(p + g[4] * 2);
		p = p + g[4] * 2 + (s16)g[5] * 2;
		g[3] = (u32)(uintptr_t)p;
		return (u32)(uintptr_t)(p + count * 2);
	}
	if (g[0] > GEOM_SHARED) {
		/* any other type: nothing laid out; the original returns its second argument unchanged */
		return 0;
	}

	/* full mesh block */
	g[1] = (u32)(uintptr_t)(g + 0x3c);			/* +0x04 vertices, +0x74 count x 8 bytes */
	p = g + 0x3c + g[0x1d] * 2;
	g[2] = (u32)(uintptr_t)p;				/* +0x08 variable records (+0x7c + +0x80 of them) */
	for (i = 0; i < (s32)(g[0x1f] + g[0x20]); i++)
		p = p + p[1] * 2 + 2;				/* each: (*(p+4) << 3) + 8 bytes */
	g[3] = (u32)(uintptr_t)p;  p += g[0x21];		/* +0x0c export entries, +0x84 x 4 bytes */
	g[4] = (u32)(uintptr_t)p;  p += g[0x22];		/* +0x10 import entries, +0x88 x 4 bytes */
	/* tables 5..28: k -> {count field offset, element words} (see GS_* for the slot roles) */
	{
		static const struct { u8 cnt_off; u8 words; } slots[] = {
			{ 0x8c, 2 }, { 0x8e, 2 }, { 0x90, 4 }, { 0x92, 4 }, { 0x94, 5 }, { 0x96, 6 },
			{ 0x98, 3 }, { 0x9a, 3 }, { 0x9c, 6 }, { 0x9e, 8 }, { 0xa0, 4 }, { 0xa2, 5 },
			{ 0xa4, 5 }, { 0xa6, 6 }, { 0xa8, 4 }, { 0xaa, 5 }, { 0xac, 2 }, { 0xae, 2 },
			{ 0xb0, 2 }, { 0xb2, 2 }, { 0xb4, 3 }, { 0xb6, 4 }, { 0xb8, 2 }, { 0xba, 2 }
		};
		for (i = 0; i < 24; i++) {
			g[5 + i] = (u32)(uintptr_t)p;
			p += (s32)*(s16 *)((u8 *)g + slots[i].cnt_off) * slots[i].words;
		}
	}
	return (u32)(uintptr_t)p;
}

/* ------------------------------------------------------------------------ */
/* 0x800299ac node_dir_fixup                                                 */
/* ------------------------------------------------------------------------ */

/*
 * 0x800299ac - convert the on-disc node directory (count, then 4 s32 per node:
 * parent, next-sibling, first-child, root-link; index < 0 = none) into node
 * pointers, node i living at base + i*0x100.  Returns the address after the
 * directory.
 */
s32 *node_dir_fixup(s32 *dir, u32 base)
{
	s32 count = *dir++;
	s32 i;

	for (i = 0; i < count; i++) {
		SceneNode *n = (SceneNode *)(uintptr_t)(base + (u32)i * NODE_STRIDE);
		n->parent       = dir[0] < 0 ? 0 : base + (u32)dir[0] * NODE_STRIDE;
		n->next_sibling = dir[1] < 0 ? 0 : base + (u32)dir[1] * NODE_STRIDE;
		n->first_child  = dir[2] < 0 ? 0 : base + (u32)dir[2] * NODE_STRIDE;
		n->root_link    = dir[3] < 0 ? 0 : base + (u32)dir[3] * NODE_STRIDE;
		dir += 4;
	}
	return dir;
}

/* ------------------------------------------------------------------------ */
/* 0x80029a74 scene_walk                                                     */
/* ------------------------------------------------------------------------ */

/*
 * 0x80029a74 - depth-first load of the node tree from the stream.  For each
 * node: read the block type, bind node->geom, lay the block out, copy the
 * 0x28-byte transform block into node[0..0x28), then recurse into
 * next_sibling and first_child (that order) with the stream cursor threaded
 * through.  `ctx` is stored at +0xbc of a GEOM_MESH block.  Returns the stream
 * cursor after the whole subtree.
 */
u32 *scene_walk(SceneNode *node, u32 *stream, u32 ctx)
{
	u32 *next;
	u32 type;

	if (node == 0)
		return stream;
	type = *stream;
	node->type = type;
	switch (type) {
	case GEOM_NONE:
		node->geom = 0;
		stream = stream + 1;
		break;
	case GEOM_MESH:
		node->geom = (u32)(uintptr_t)stream;
		stream[0x2f] = ctx;
		stream = (u32 *)(uintptr_t)node_layout_build(stream);
		break;
	case GEOM_SHARED: {
		s32 idx = (s32)stream[1];
		stream = stream + 2;
		node->geom = (u32)(uintptr_t)node + (u32)idx * NODE_STRIDE;	/* node `idx` of the same array */
		break;
	}
	case GEOM_VERTS:
	case GEOM_SHADOW:
		node->geom = (u32)(uintptr_t)stream;
		stream = (u32 *)(uintptr_t)node_layout_build(stream);
		break;
	default:
		fn_80050bd0(0x48, 0x2bf);	/* unknown block type */
	}
	memcpy_words(node, stream, 0x28);	/* transform block; the original unrolls it as 4+4+2 words */
	next = scene_walk((SceneNode *)(uintptr_t)node->next_sibling, stream + 10, ctx);
	return scene_walk((SceneNode *)(uintptr_t)node->first_child, next, ctx);
}

/* ------------------------------------------------------------------------ */
/* 0x80029bac pool_fill / 0x80029d20 thunk                                   */
/* ------------------------------------------------------------------------ */

/*
 * 0x80029bac - walk the node tree and let each node bake its packet templates
 * into the pool.  `buf` selects the double-buffer slot stored in
 * node->prim_pool[].  Per node: type 0/3 owns nothing; type 1 builds from its
 * own block; type 2 from the block of the node it shares; type 4 builds the
 * shadow packets.  node->prim_size ends up as the bytes consumed.
 * (The original passes the address of its own spilled 4th argument in `v0`;
 * only the value `buf` matters.)  Returns the pool cursor after the subtree.
 */
static u8 *pool_fill(SceneNode *node, u32 mats, u8 *pool, s32 buf)
{
	u8 *end;

	if (node == 0)
		return pool;
	switch (node->type) {
	case GEOM_NONE:
	case GEOM_VERTS:
		node->prim_size = 0;
		break;
	case GEOM_MESH:
		node->prim_pool[buf] = (u32)(uintptr_t)pool;
		node->prim_size = (u32)(uintptr_t)pool;
		end = prim_template_build(node->geom, mats, pool);
		pool = end;
		node->prim_size = (u32)(uintptr_t)pool - node->prim_size;
		break;
	case GEOM_SHARED:
		node->prim_pool[buf] = (u32)(uintptr_t)pool;
		node->prim_size = (u32)(uintptr_t)pool;
		end = prim_template_build(((SceneNode *)(uintptr_t)node->geom)->geom, mats, pool);
		pool = end;
		node->prim_size = (u32)(uintptr_t)pool - node->prim_size;
		break;
	case GEOM_SHADOW:
		node->prim_pool[buf] = (u32)(uintptr_t)pool;
		node->prim_size = (u32)(uintptr_t)pool;
		end = shadow_prims_build(node->geom, pool);
		pool = end;
		node->prim_size = (u32)(uintptr_t)pool - node->prim_size;
		break;
	default:
		fn_80050bd0(0x48, 0x2f2);
		break;
	}
	pool = pool_fill((SceneNode *)(uintptr_t)node->next_sibling, mats, pool, buf);
	return pool_fill((SceneNode *)(uintptr_t)node->first_child, mats, pool, buf);
}

/* 0x80029d20 - entry point of pool_fill (thunk that spills `buf` to the stack). */
u8 *scene_pool_fill(SceneNode *node, u32 mats, u8 *pool, s32 buf)
{
	return pool_fill(node, mats, pool, buf);
}

/* ------------------------------------------------------------------------ */
/* 0x80029d4c node_matrix_bind                                                */
/* ------------------------------------------------------------------------ */

/*
 * 0x80029d4c - give every node of the tree a MATRIX slot (0x20 bytes each,
 * consecutive from `m`): node->matrix = m, rotation from the node's euler
 * (RotMatrix, M = Rz*Ry*Rx), translation = node.trans[1], trans[2], extra[0]
 * (the offsets +0x18, +0x1c, +0x20; the "(trans[1], trans[2], extra[0])"
 * packing of .claude/docs/decomp/Functions.md).  Returns the next free slot.
 */
MATRIX *node_matrix_bind(SceneNode *node, MATRIX *m)
{
	MATRIX *next;

	if (node == 0)
		return m;
	node->matrix = (u32)(uintptr_t)m;
	fn_8001dfac(&node->rot, m);
	m->t[0] = node->trans[1];
	m->t[1] = node->trans[2];
	m->t[2] = node->extra[0];
	next = node_matrix_bind((SceneNode *)(uintptr_t)node->next_sibling, m + 1);
	return node_matrix_bind((SceneNode *)(uintptr_t)node->first_child, next);
}
