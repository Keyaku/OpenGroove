/*
 * f_8003586c_sprites.c - 2D/3D sprite packet builders (range 0x8003586c-0x800377f8).
 *
 * Thirteen functions that each append ONE primitive to the frame's GPU packet
 * pool (bump allocator at 0x80056d9c) and link it into an ordering table:
 *
 *   - a POLY_FT4 textured quad (10 words) for every sprite/billboard variant;
 *   - a TILE (flat rectangle, 4 words), optionally preceded by a DR_MODE, for
 *     tile_draw.
 *
 * The world-space variants project a SVECTOR through the GTE (RotTransPers),
 * cull on the returned OT depth, and size the quad by scale / depth.  The
 * texture source is either explicit arguments (u, v, w, h, clut, tpage) or a
 * TexEntry (the 0x30-byte picture-table record built by the texture loaders in
 * f_8003586c_tex_load.c; fields +0xe..+0x16).  The two forms are numerically
 * identical; the "rec" functions just read the fields from the entry.
 *
 * Reconstruction note: the original has eleven near-identical copies of the
 * quad builder.  The shared core is factored into billboard_core(),
 * billboard_rot_core() and strip_core(); each exported function keeps its own
 * address and argument order and only selects the variant flags.  Arithmetic
 * (shifts, the /5 horizontal aspect correction, s16 truncations) is kept as in
 * the binary and follows the disassembly of 0x8003586c and
 * 0x80035b50.
 *
 * Check: cc -std=c11 -fsyntax-only -Wall -Idecomp decomp/f_8003586c_sprites.c
 */
#include "types.h"

/* ---- globals (see decomp/symbols/f_8003586c.tsv) -------------------------- */

/* Packet-pool bump pointer: address of the next free packet. */
#define PRIM_POOL	MEM32(0x80056d9c)
/* The libgte VIEW matrix; also loaded by billboard variants that set it. */
#define VIEW_MATRIX	((MATRIX *)(uintptr_t)0x80061410u)
/* 4096-unit sine table, s16[0x1400]: sin(a) = T[a & 0xfff], cos(a) = T[(a & 0xfff) + 0x400]. */
#define SIN_TABLE	((const s16 *)(uintptr_t)0x80051cc8u)

/* ---- constants ------------------------------------------------------------ */

enum {
	OTZ_MIN         = 0x60,		/* nearest accepted OT depth; OT slot = otz - OTZ_MIN */
	OTZ_RANGE       = 0x1000,	/* OT length: slots 0..0xfff */
	ASPECT_DIV      = 5,		/* horizontal size is scaled by 32/5 (x6.4) vs vertical x4 */
	TILE_TAG_WORDS  = 3,		/* TILE tag length byte */
	GP0_TILE        = 0x60,		/* flat rectangle command */
	GP0_SEMI_TRANS  = 0x02,		/* semi-transparency bit of a GP0 command byte */
	DRMODE_DFE      = 0x400,	/* "draw to display area" bit of an 0xE1 texpage word */
	DRMODE_ABR_SHIFT = 5		/* semi-transparency mode field of a texpage */
};

/* Libgte / libgpu leaves (SDK).  Signatures from the libgte/libgpu headers. */
typedef struct Sxy { s16 x, y; } Sxy;	/* one projected screen vertex, as stored by RotTransPers */
extern void set_rot_matrix(const MATRIX *m);			/* 0x8004b150 SetRotMatrix */
extern void set_trans_matrix(const MATRIX *m);			/* 0x8004b1e0 SetTransMatrix */
extern s32  rot_trans_pers(const SVECTOR *v, Sxy *sxy, s32 *p, s32 *flag);	/* 0x8004b5d0; returns SZ>>2 (OT depth) */
extern s32  rot_trans_pers3(const SVECTOR *v0, const SVECTOR *v1, const SVECTOR *v2,
			    Sxy *sxy0, Sxy *sxy1, Sxy *sxy2, s32 *p, s32 *flag);	/* 0x8004b600; returns SZ3>>2 */
extern void fn_8004fc60(POLY_FT4 *p);				/* 0x8004fc60 SetPolyFT4: tag len 9, code 0x2c */
extern void fn_8004fb60(POLY_FT4 *p, s32 on);			/* 0x8004fb60 SetSemiTrans: code |= 2 */
extern void fn_8004fce0(TILE *p);				/* 0x8004fce0 SetTile: tag len 3, code 0x60 */

/* ---- packet helpers ------------------------------------------------------- */

/* Take n bytes from the packet pool. */
static void *prim_alloc(u32 bytes)
{
	u32 p = PRIM_POOL;

	PRIM_POOL = p + bytes;
	return (void *)(uintptr_t)p;
}

/* AddPrim: link prim after the OT head `slot` (tag low 24 bits = next address). */
static void ot_link(u32 *slot, void *prim)
{
	u32 *tag = prim;
	u32 addr = (u32)(uintptr_t)prim;

	*tag = (*tag & 0xff000000u) | (*slot & 0x00ffffffu);
	*slot = (*slot & 0xff000000u) | (addr & 0x00ffffffu);
}

/* OT slot for projected depth otz in the table `ot` (slot 0 = depth OTZ_MIN). */
static u32 *ot_slot(u32 *ot, s32 otz)
{
	return ot + (otz - OTZ_MIN);
}

/* Depth/behind-camera test shared by every world-space variant. */
static int visible(s32 otz, s32 gte_flag)
{
	return (u32)(otz - OTZ_MIN) < OTZ_RANGE && gte_flag >= 0;
}

/* Semi-transparency: abr == 0 leaves the quad opaque, otherwise abr-1 is the
 * texpage blend mode.  Returns the tpage to store. */
static u16 apply_semi_trans(POLY_FT4 *p, u16 tpage, s32 abr)
{
	if (abr != 0) {
		fn_8004fb60(p, 1);
		tpage = tpage | (u16)((s16)(abr - 1) * (1 << DRMODE_ABR_SHIFT));
	}
	return tpage;
}

/* Fill the texture half of a FT4 (u,v corners from w,h; mirror swaps left/right). */
static void ft4_set_uv(POLY_FT4 *p, u8 u, u8 v, u8 w, u8 h, u16 clut, int mirror)
{
	u8 u_far = (u8)(w + u - 1);	/* original builds this in an s8, i.e. wraps at 8 bits */
	u8 v_far = (u8)(h + v - 1);
	u8 u_left = mirror ? u_far : u;
	u8 u_right = mirror ? u : u_far;

	p->u0 = u_left;  p->v0 = v;
	p->u1 = u_right; p->v1 = v;
	p->u2 = u_left;  p->v2 = v_far;
	p->u3 = u_right; p->v3 = v_far;
	p->clut = clut;
}

/* ---- variant flags of the unrotated billboard core ------------------------ */
enum {
	BB_SET_VIEW = 1,	/* load VIEW as rotation+translation before projecting */
	BB_MIRROR   = 2,	/* flip the texture horizontally */
	BB_STAND    = 4		/* anchor the quad's bottom edge at the projected point */
};

/*
 * Projected textured quad.  Half-width (px) = w * scale * 32 / 5 / otz,
 * half-height = h * scale * 4 / otz (so w,h are full texel sizes and `scale`
 * is a fixed-point factor; its unit is not normalised anywhere).  The quad is
 * CENTRED on the projected point, or for BB_STAND spans [sy - 2*dy, sy].
 */
static void billboard_core(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, s16 w, s16 h,
			   u16 clut, u16 tpage, s32 scale, s32 abr, u32 *ot, u32 flags)
{
	Sxy sxy;
	s32 pers_p;
	s32 gte_flag;
	s32 otz;
	POLY_FT4 *p;
	s16 dx, dy;

	if (flags & BB_SET_VIEW) {
		set_rot_matrix(VIEW_MATRIX);
		set_trans_matrix(VIEW_MATRIX);
	}
	otz = rot_trans_pers(pos, &sxy, &pers_p, &gte_flag);
	if (!visible(otz, gte_flag))
		return;

	p = prim_alloc(sizeof(POLY_FT4));
	fn_8004fc60(p);
	tpage = apply_semi_trans(p, tpage, abr);

	p->r0 = r; p->g0 = g; p->b0 = b;
	ft4_set_uv(p, u, v, (u8)w, (u8)h, clut, (flags & BB_MIRROR) != 0);
	p->tpage = tpage;

	dx = (s16)(((w * scale * 0x20) / ASPECT_DIV) / otz);
	dy = (s16)((h * scale * 4) / otz);

	p->x0 = sxy.x - dx; p->x2 = p->x0;
	p->x1 = sxy.x + dx; p->x3 = p->x1;
	if (flags & BB_STAND) {
		/* original multiplies the already-truncated s16 by -2 */
		p->y0 = sxy.y + (s16)dy * -2; p->y1 = p->y0;
		p->y2 = sxy.y;                 p->y3 = sxy.y;
	} else {
		p->y0 = sxy.y - dy; p->y1 = p->y0;
		p->y2 = sxy.y + dy; p->y3 = p->y2;
	}
	ot_link(ot_slot(ot, otz), p);
}

/* ---- the unrotated billboards -------------------------------------------- */

/* 0x80036030 billboard_draw - world point -> textured quad (explicit u,v,w,h,clut,tpage). No matrix load. */
void billboard_draw(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, u16 clut, s16 w, s16 h,
		    u16 tpage, s32 scale, s32 abr, u32 *ot)
{
	billboard_core(r, g, b, pos, u, v, w, h, clut, tpage, scale, abr, ot, 0);
}

/* 0x800364e0 billboard_rec - as billboard_draw, texture fields taken from a TexEntry. */
void billboard_rec(u8 r, u8 g, u8 b, const SVECTOR *pos, const TexEntry *tex, s32 scale, s32 abr, u32 *ot)
{
	billboard_core(r, g, b, pos, tex->u, tex->v, (s16)tex->w, (s16)tex->h, tex->clut, tex->tpage,
		       scale, abr, ot, 0);
}

/* 0x80036288 billboard_draw_flipx - billboard_draw with the texture mirrored left/right. */
void billboard_draw_flipx(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, u16 clut, s16 w, s16 h,
			  u16 tpage, s32 scale, s32 abr, u32 *ot)
{
	billboard_core(r, g, b, pos, u, v, w, h, clut, tpage, scale, abr, ot, BB_MIRROR);
}

/* 0x80035b50 billboard_draw_view - billboard_draw after loading VIEW into the GTE rotation/translation. */
void billboard_draw_view(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, u16 clut, s16 w, s16 h,
			 u16 tpage, s32 scale, s32 abr, u32 *ot)
{
	billboard_core(r, g, b, pos, u, v, w, h, clut, tpage, scale, abr, ot, BB_SET_VIEW);
}

/* 0x80035dc4 billboard_rec_view - billboard_rec after loading VIEW. */
void billboard_rec_view(u8 r, u8 g, u8 b, const SVECTOR *pos, const TexEntry *tex, s32 scale, s32 abr, u32 *ot)
{
	billboard_core(r, g, b, pos, tex->u, tex->v, (s16)tex->w, (s16)tex->h, tex->clut, tex->tpage,
		       scale, abr, ot, BB_SET_VIEW);
}

/* 0x80036730 billboard_stand_draw_view - bottom-anchored billboard (quad stands on the projected point), VIEW loaded. */
void billboard_stand_draw_view(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, u16 clut, s16 w, s16 h,
			       u16 tpage, s32 scale, s32 abr, u32 *ot)
{
	billboard_core(r, g, b, pos, u, v, w, h, clut, tpage, scale, abr, ot, BB_SET_VIEW | BB_STAND);
}

/* 0x800369a0 billboard_stand_rec_view - TexEntry form of billboard_stand_draw_view. */
void billboard_stand_rec_view(u8 r, u8 g, u8 b, const SVECTOR *pos, const TexEntry *tex, s32 scale, s32 abr,
			      u32 *ot)
{
	billboard_core(r, g, b, pos, tex->u, tex->v, (s16)tex->w, (s16)tex->h, tex->clut, tex->tpage,
		       scale, abr, ot, BB_SET_VIEW | BB_STAND);
}

/* ---- rotated billboards (screen-space roll about the projected point) ----- */

/*
 * The quad corners are the half-extent vector (+-w, +-h) rotated by `angle`
 * (4096 = 360 deg, sine table at SIN_TABLE), scaled by `scale` >> 12, then the
 * x part gets the 32/5 aspect factor and both are divided by the depth.
 * Always loads VIEW first.
 */
static void billboard_rot_core(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, s16 w, s16 h,
			       u16 clut, u16 tpage, s32 scale, u32 angle, s32 abr, u32 *ot)
{
	Sxy sxy;
	s32 pers_p;
	s32 gte_flag;
	s32 otz;
	POLY_FT4 *p;
	s32 sn, cs, hw_sn, hw_cs, hh_sn, hh_cs;
	s16 x1, y1, x2, y2;

	set_rot_matrix(VIEW_MATRIX);
	set_trans_matrix(VIEW_MATRIX);
	otz = rot_trans_pers(pos, &sxy, &pers_p, &gte_flag);
	if (!visible(otz, gte_flag))
		return;

	cs = SIN_TABLE[(angle & 0xfff) + 0x400];
	sn = SIN_TABLE[angle & 0xfff];
	hh_sn = sn * h;			/* sin * h */
	hh_cs = cs * h;			/* cos * h */
	hw_sn = sn * w;
	hw_cs = cs * w;

	p = prim_alloc(sizeof(POLY_FT4));
	fn_8004fc60(p);
	tpage = apply_semi_trans(p, tpage, abr);

	p->r0 = r; p->g0 = g; p->b0 = b;
	ft4_set_uv(p, u, v, (u8)w, (u8)h, clut, 0);
	p->tpage = tpage;

	x1 = (s16)(((((hw_cs - hh_sn) * scale >> 12) << 5) / ASPECT_DIV) / otz);
	y1 = (s16)((((hw_sn + hh_cs) * scale >> 12) << 2) / otz);
	x2 = (s16)(((((-hw_cs - hh_sn) * scale >> 12) << 5) / ASPECT_DIV) / otz);
	y2 = (s16)((((-hw_sn + hh_cs) * scale >> 12) << 2) / otz);

	p->x0 = sxy.x - x1; p->y0 = sxy.y - y1;
	p->x1 = sxy.x - x2; p->y1 = sxy.y - y2;
	p->x2 = sxy.x + x2; p->y2 = sxy.y + y2;
	p->x3 = sxy.x + x1; p->y3 = sxy.y + y1;
	ot_link(ot_slot(ot, otz), p);
}

/* 0x80036c08 billboard_rot_draw_view - rotated billboard, explicit texture fields, VIEW loaded. */
void billboard_rot_draw_view(u8 r, u8 g, u8 b, const SVECTOR *pos, u8 u, u8 v, u16 clut, s16 w, s16 h,
			     u16 tpage, s32 scale, u32 angle, s32 abr, u32 *ot)
{
	billboard_rot_core(r, g, b, pos, u, v, w, h, clut, tpage, scale, angle, abr, ot);
}

/* 0x80036fac billboard_rot_rec_view - TexEntry form of billboard_rot_draw_view. */
void billboard_rot_rec_view(u8 r, u8 g, u8 b, const SVECTOR *pos, const TexEntry *tex, s32 scale, u32 angle,
			    s32 abr, u32 *ot)
{
	billboard_rot_core(r, g, b, pos, tex->u, tex->v, (s16)tex->w, (s16)tex->h, tex->clut, tex->tpage,
			   scale, angle, abr, ot);
}

/* ---- two-point strips ------------------------------------------------------ */

/*
 * A strip between two world points: both points are projected in one
 * RotTransPers3 call (v0 = a, v1 = v2 = b), the returned depth is that of b
 * (SZ3), and the quad is a ribbon whose top edge is centred on a and bottom
 * edge on b, each half-width = w * scale * 4 / otz.  `h` only sets the v
 * extent of the texture.  VIEW is loaded first.
 */
static void strip_core(u8 r, u8 g, u8 b, const SVECTOR *a, const SVECTOR *bpos, u8 u, u8 v, s16 w, s16 h,
		       u16 clut, u16 tpage, s32 scale, s32 abr, u32 *ot)
{
	Sxy sa, sb;
	s32 pers_p;
	s32 gte_flag;
	s32 otz;
	POLY_FT4 *p;
	s16 d;

	set_rot_matrix(VIEW_MATRIX);
	set_trans_matrix(VIEW_MATRIX);
	/* sxy1 and sxy2 are the same slot: the vertex-2 result (b) overwrites vertex 1 (also b). */
	otz = rot_trans_pers3(a, bpos, bpos, &sa, &sb, &sb, &pers_p, &gte_flag);
	if (!visible(otz, gte_flag))
		return;

	p = prim_alloc(sizeof(POLY_FT4));
	fn_8004fc60(p);
	tpage = apply_semi_trans(p, tpage, abr);

	p->r0 = r; p->g0 = g; p->b0 = b;
	ft4_set_uv(p, u, v, (u8)w, (u8)h, clut, 0);
	p->tpage = tpage;

	d = (s16)((w * scale * 4) / otz);
	p->x0 = sa.x - d; p->y0 = sa.y;
	p->x1 = sa.x + d; p->y1 = sa.y;
	p->x2 = sb.x - d; p->y2 = sb.y;
	p->x3 = sb.x + d; p->y3 = sb.y;
	ot_link(ot_slot(ot, otz), p);
}

/* 0x80037340 strip_draw_view - two-point ribbon, explicit texture fields. */
void strip_draw_view(u8 r, u8 g, u8 b, const SVECTOR *a, const SVECTOR *bpos, u8 u, u8 v, u16 clut, s16 w,
		     s16 h, u16 tpage, s32 scale, s32 abr, u32 *ot)
{
	strip_core(r, g, b, a, bpos, u, v, w, h, clut, tpage, scale, abr, ot);
}

/* 0x8003759c strip_rec_view - TexEntry form of strip_draw_view. */
void strip_rec_view(u8 r, u8 g, u8 b, const SVECTOR *a, const SVECTOR *bpos, const TexEntry *tex, s32 scale,
		    s32 abr, u32 *ot)
{
	strip_core(r, g, b, a, bpos, tex->u, tex->v, (s16)tex->w, (s16)tex->h, tex->clut, tex->tpage,
		   scale, abr, ot);
}

/* ---- screen-space rotated sprite ------------------------------------------ */

/*
 * 0x8003586c sprite_rot_screen - a TexEntry drawn as a rotated quad centred on
 * the SCREEN point (cx, cy) - no GTE.  `angle` is 12-bit (4096 = 360 deg).
 * `scale` is a fixed-point factor where 256 = 1.0 (the products below carry
 * sin(4096) * scale and are shifted >> 20).  The x extent additionally gets
 * the 8/5 aspect factor.  abr as in billboard_core.  Follows the
 * disassembly (0x8003586c..0x80035b4c).
 */
void sprite_rot_screen(u8 r, u8 g, u8 b, s16 cx, s16 cy, const TexEntry *tex, s32 scale, u32 angle,
		       s32 abr, u32 *ot_head)
{
	s32 cs = SIN_TABLE[(angle & 0xfff) + 0x400];
	s32 sn = SIN_TABLE[angle & 0xfff];
	u32 hw = tex->w >> 1;
	u32 hh = tex->h >> 1;
	s32 cw = cs * hw, sw = sn * hw, ch = cs * hh, sh = sn * hh;
	POLY_FT4 *p;
	s16 x1, y1, x2, y2;

	p = prim_alloc(sizeof(POLY_FT4));
	fn_8004fc60(p);
	p->r0 = r; p->g0 = g; p->b0 = b;

	x1 = (s16)(((((cw - sh) * scale) >> 10 << 3) / ASPECT_DIV) >> 10);
	y1 = (s16)(((sw + ch) * scale) >> 20);
	x2 = (s16)(((((-cw - sh) * scale) >> 10 << 3) / ASPECT_DIV) >> 10);
	y2 = (s16)(((-sw + ch) * scale) >> 20);

	p->x0 = cx - x1; p->y0 = cy - y1;
	p->x1 = cx - x2; p->y1 = cy - y2;
	p->x2 = cx + x2; p->y2 = cy + y2;
	p->x3 = cx + x1; p->y3 = cy + y1;
	ft4_set_uv(p, tex->u, tex->v, (u8)tex->w, (u8)tex->h, tex->clut, 0);
	if (abr == 0) {
		p->tpage = tex->tpage;
	} else {
		fn_8004fb60(p, 1);
		p->tpage = tex->tpage | (u16)((s16)(abr - 1) * (1 << DRMODE_ABR_SHIFT));
	}
	ot_link(ot_head, p);
}

/* ---- flat rectangle ------------------------------------------------------- */

/*
 * 0x800377f8 tile_draw - flat rectangle (GP0 0x60 TILE), linked at the OT head `ot_head`.
 *   rect   : s16[4] = x, y, w, h
 *   color  : u8[4]  = r, g, b, abr   (abr == 0xff: opaque; otherwise the tile is
 *            semi-transparent and a DR_MODE packet 0xE1 with blend mode `abr`
 *            and the "draw to display area" bit is linked IN FRONT of it)
 * Note the original does not zero-init the tile's tag length through SetTile:
 * it stores tag 0x03000000 and code 0x60 directly, equivalent to SetTile.
 * The TILE is 4 words; the DR_MODE (when used) takes the next 2 words.
 */
void tile_draw(const u16 *rect, const u8 *color, u32 *ot_head)
{
	u32 *tile = (u32 *)(uintptr_t)PRIM_POOL;	/* NOT yet reserved: reserved after init */
	u8 *tile8 = (u8 *)tile;
	u32 *dr;

	tile[0] = TILE_TAG_WORDS << 24;
	tile8[7] = GP0_TILE;
	((u16 *)tile)[4] = rect[0];	/* x */
	((u16 *)tile)[5] = rect[1];	/* y */
	((u16 *)tile)[6] = rect[2];	/* w */
	((u16 *)tile)[7] = rect[3];	/* h */
	tile8[4] = color[0];
	tile8[5] = color[1];
	tile8[6] = color[2];
	ot_link(ot_head, tile);
	PRIM_POOL += 4 * sizeof(u32);

	if (color[3] != 0xff) {
		tile8[7] |= GP0_SEMI_TRANS;
		dr = (u32 *)(uintptr_t)PRIM_POOL;
		dr[0] = 1u << 24;
		dr[1] = ((u32)color[3] << DRMODE_ABR_SHIFT) | 0xe1000000u | DRMODE_DFE;
		ot_link(ot_head, dr);
		PRIM_POOL += 2 * sizeof(u32);
	}
}
