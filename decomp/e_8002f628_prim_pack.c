/*
 * e_8002f628_prim_pack.c - per-frame GPU primitive packers (0x8002f628-0x80030000).
 *
 * Range 0x8002f628-0x80035678, slice "prim packers".  These ten functions are the
 * tail of the family of packers called by the per-node draw 0x8002d66c (see
 * .claude/docs/decomp/Functions.md "Functions"; the earlier ones, 0x8002e81c-0x8002f50c,
 * belong to the preceding range).  They are REFRESH-ONLY: the primitive pool is
 * laid out at load time (uv/clut/tpage, GPU command byte, tag length, intra-chain
 * next pointers) by 0x80028148, so a packer only writes the per-frame fields:
 * screen XY, per-vertex RGB from the shade table, and the ordering-table link.
 *
 * Common signature (a0..a3 in registers, the rest on the stack):
 *
 *	u8 *pack(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
 *	         const u32 *zv, const u32 *shade, u32 *ot);
 *
 *	count  number of face records
 *	prim   next free packet in the node's pool (node+0xf8); returned advanced
 *	face   packed face records, see FACE_* below
 *	sxy    per-vertex screen XY words (u32 = packed s16 x, s16 y), indexed by vertex
 *	zv     per-vertex Z words (the GTE SZ), indexed by vertex
 *	shade  per-vertex/per-face RGB words (the +0xb400 shade buffer), indexed by u16
 *	ot     ordering table base; bucket = (z_a + z_b) >> 3 (no near clip, .claude/docs/Rendering.md)
 *
 * A face is only emitted when NCLIP > 0 (front facing).  The packet is ALWAYS
 * skipped over (prim += stride) even when culled, so the pool layout is static.
 * The GPU vertex order written to the packet is the REVERSE of the mesh order
 * (SXY2 first), which compensates for the Y-down flip (.claude/docs/Rendering.md).
 *
 * Face record (per face, 2-6 words depending on the packer):
 *	w0  bits 0-7 = v3 (4th vertex, quads only), 8-15 = v0, 16-23 = v1, 24-31 = v2
 *	w1  low 16 bits = shade index a, high 16 bits = shade index b
 *	w2  (G3/G4 packers) low 16 = shade index c, high 16 = shade index d
 *
 * Packet-chain conventions (inferred from the stores):
 *	- the ordering-table head receives (prim & 0xffffff), i.e. points at the FIRST
 *	  packet of the composite;
 *	- the tag of the LAST packet in the composite receives the old bucket head
 *	  (24 bits stored with swl into bytes [off..off+2] of that tag);
 *	- the 8-byte header of the "hdr_" packers (tag + one word, DR_MODE sized) is
 *	  never written here: it is a load-time packet whose tag already points at the
 *	  following +8 packet.  Role (draw-mode / semi-transparency set-up) is
 *	  inferred.
 *
 * Verified against the disassembly for every function (REA procedure_assembly /
 * capstone listing): GTE ops are lwc2 SXY0..SXY2 ($12-$14), NCLIP (cop2 0x1400006),
 * mfc2 MAC0 ($24), swc2 $12-$14.
 */
#include "types.h"

/* ---- GTE helpers (semantics documented once) ------------------------------ */

/* mtc2 $12,$13,$14: load the three screen-XY FIFO slots SXY0..SXY2. */
static inline void gte_load_sxy(u32 sxy0, u32 sxy1, u32 sxy2)
{
	setCopReg(2, 12, sxy0);
	setCopReg(2, 13, sxy1);
	setCopReg(2, 14, sxy2);
}

/* cop2 0x1400006 = NCLIP: MAC0 = SX0*SY1 + SX1*SY2 + SX2*SY0 - SX0*SY2 - SX1*SY0 - SX2*SY1;
 * > 0 means the triangle SXY0,SXY1,SXY2 is front facing. */
static inline s32 gte_nclip(void)
{
	copFunction(2, 0x1400006);
	return (s32)getCopReg(2, 24);	/* mfc2 MAC0 */
}

/* mfc2 $12/$13/$14: read back the screen-XY FIFO (unchanged by NCLIP). */
static inline u32 gte_sxy0(void) { return getCopReg(2, 12); }
static inline u32 gte_sxy1(void) { return getCopReg(2, 13); }
static inline u32 gte_sxy2(void) { return getCopReg(2, 14); }

/* ---- packet helpers ------------------------------------------------------- */

#define PW(p, off)	(*(u32 *)((u8 *)(p) + (off)))	/* word store/load into the packet */

/* swl-pair idiom: store the low 24 bits of v into bytes [a, a+1, a+2], leave byte a+3. */
static inline void st24(u8 *a, u32 v)
{
	a[0] = (u8)v;
	a[1] = (u8)(v >> 8);
	a[2] = (u8)(v >> 16);
}

/* Face-record field decoders (word indexes; the original uses byte offsets idx*4). */
#define FACE_V3(w)	((w) & 0xffu)
#define FACE_V0(w)	(((w) >> 8) & 0xffu)
#define FACE_V1(w)	(((w) >> 16) & 0xffu)
#define FACE_V2(w)	(((w) >> 24) & 0xffu)
#define FACE_LO(w)	((w) & 0xffffu)		/* shade index in the low half */
#define FACE_HI(w)	((w) >> 16)		/* shade index in the high half */

/* Link the packet chain starting at 'head' into bucket (za + zb) >> 3 of the OT;
 * 'last_tag' is the byte offset of the final packet's tag inside the composite. */
static inline void ot_insert(u8 *head, u32 last_tag, u32 *ot, u32 za, u32 zb)
{
	u32 *bucket = ot + ((za + zb) >> 3);

	st24(head + last_tag, *bucket);			/* last packet's next = old head */
	*bucket = (u32)(uintptr_t)head & 0xffffffu;	/* sw: replaces the whole word */
}

/* Load SXY0..SXY2 of a face and run NCLIP; v3 is returned for the quad packers. */
static inline s32 face_nclip(const u32 *sxy, u32 w0)
{
	gte_load_sxy(sxy[FACE_V0(w0)], sxy[FACE_V1(w0)], sxy[FACE_V2(w0)]);
	return gte_nclip();
}

/* 0x8002f628 prim_pack_g4_g4 - Gouraud quad + Gouraud quad, same four vertices.
 * Face = 6 words (only w0..w2 are read); packet = 0x4c bytes:
 *	+0x00 POLY_G4 A (0x24): rgb0 +4, xy +8, rgb1 +0xc, xy +0x10, rgb2 +0x14, xy +0x18, rgb3 +0x1c, xy +0x20
 *	+0x24 POLY_G4 B (0x24): xy +0x2c/+0x34/+0x3c/+0x44, rgb baked; +0x48 4 bytes unused
 * A's vertex slots, in order: SXY2, v3, SXY1, SXY0; colours a, d, b, c.  B reuses the same
 * vertices in the same order.  Bucket Z: v0 + v2. */
u8 *prim_pack_g4_g4(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                    const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 6, prim += 0x4c) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];
		u32 w2 = face[2];
		u32 v3xy = sxy[FACE_V3(w0)];
		u32 s0 = gte_sxy0(), s1 = gte_sxy1(), s2 = gte_sxy2();

		PW(prim, 0x20) = s0;
		PW(prim, 0x10) = v3xy;
		PW(prim, 0x34) = v3xy;
		st24(prim + 4, shade[FACE_LO(w1)]);	/* rgb0 of A (code byte +7 is preset) */
		PW(prim, 0x18) = s1;
		PW(prim, 0x14) = shade[FACE_HI(w1)];
		PW(prim, 0x08) = s2;
		PW(prim, 0x1c) = shade[FACE_LO(w2)];
		PW(prim, 0x44) = s0;
		PW(prim, 0x0c) = shade[FACE_HI(w2)];
		PW(prim, 0x3c) = s1;
		PW(prim, 0x2c) = s2;
		ot_insert(prim, 0x24, ot, zv[FACE_V0(w0)], zv[FACE_V2(w0)]);
	}
	return prim;
}

/* 0x8002f774 prim_pack_f3_g3 - flat triangle + Gouraud triangle (composite).
 * Face = 4 words (w0, w1 read); packet = 0x34 bytes:
 *	+0x00 POLY_F3 (0x14): rgb +4 = shade[w1.lo], xy +8 = SXY0, +0xc = SXY1, +0x10 = SXY2
 *	+0x14 POLY_G3 (0x1c): rgb0 +0x18 = shade[w1.hi], xy +0x1c/+0x24/+0x2c = SXY0/1/2,
 *	      rgb1 +0x20 and rgb2 +0x28 baked; +0x30 4 bytes unused
 * Bucket Z: v0 + v1. */
u8 *prim_pack_f3_g3(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                    const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 4, prim += 0x34) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];

		PW(prim, 0x08) = gte_sxy0();
		PW(prim, 0x0c) = gte_sxy1();
		PW(prim, 0x10) = gte_sxy2();
		PW(prim, 0x1c) = gte_sxy0();
		PW(prim, 0x24) = gte_sxy1();
		st24(prim + 4, shade[FACE_LO(w1)]);
		PW(prim, 0x2c) = gte_sxy2();
		st24(prim + 0x18, shade[FACE_HI(w1)]);
		ot_insert(prim, 0x14, ot, zv[FACE_V0(w0)], zv[FACE_V1(w0)]);
	}
	return prim;
}

/* 0x8002f878 prim_pack_f4_g4 - flat quad + Gouraud quad (composite).
 * Face = 5 words (w0, w1 read); packet = 0x40 bytes:
 *	+0x00 POLY_F4 (0x18): rgb +4 = shade[w1.lo], xy +8 = SXY2, +0xc = v3, +0x10 = SXY1, +0x14 = SXY0
 *	+0x18 POLY_G4 (0x24): rgb0 +0x1c = shade[w1.hi], xy +0x20 = SXY2, +0x28 = v3,
 *	      +0x30 = SXY1, +0x38 = SXY0, rgb1..3 baked; +0x3c 4 bytes unused
 * Bucket Z: v0 + v2. */
u8 *prim_pack_f4_g4(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                    const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 5, prim += 0x40) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];
		u32 v3xy = sxy[FACE_V3(w0)];

		PW(prim, 0x14) = gte_sxy0();
		PW(prim, 0x10) = gte_sxy1();
		PW(prim, 0x0c) = v3xy;
		PW(prim, 0x28) = v3xy;
		PW(prim, 0x08) = gte_sxy2();
		PW(prim, 0x38) = gte_sxy0();
		st24(prim + 4, shade[FACE_LO(w1)]);
		PW(prim, 0x30) = gte_sxy1();
		st24(prim + 0x1c, shade[FACE_HI(w1)]);
		PW(prim, 0x20) = gte_sxy2();
		ot_insert(prim, 0x18, ot, zv[FACE_V0(w0)], zv[FACE_V2(w0)]);
	}
	return prim;
}

/* 0x8002f99c prim_pack_f3 - flat triangle, baked colour.
 * Face = 2 words (only w0 read); packet = 0x14 bytes (POLY_F3): xy +8/+0xc/+0x10 = SXY0/1/2.
 * Bucket Z: v0 + v1. */
u8 *prim_pack_f3(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                 const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 2, prim += 0x14) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		PW(prim, 0x08) = gte_sxy0();
		PW(prim, 0x0c) = gte_sxy1();
		PW(prim, 0x10) = gte_sxy2();
		ot_insert(prim, 0x00, ot, zv[FACE_V0(w0)], zv[FACE_V1(w0)]);
	}
	return prim;
}

/* 0x8002fa50 prim_pack_f4 - flat quad, baked colour.
 * Face = 2 words; packet = 0x18 bytes (POLY_F4): xy +8 = SXY2, +0xc = v3, +0x10 = SXY1, +0x14 = SXY0.
 * Bucket Z: v0 + v2. */
u8 *prim_pack_f4(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                 const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 2, prim += 0x18) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		PW(prim, 0x14) = gte_sxy0();
		PW(prim, 0x10) = gte_sxy1();
		PW(prim, 0x08) = gte_sxy2();
		PW(prim, 0x0c) = sxy[FACE_V3(w0)];
		ot_insert(prim, 0x00, ot, zv[FACE_V0(w0)], zv[FACE_V2(w0)]);
	}
	return prim;
}

/* 0x8002fb20 prim_pack_hdr_f3_col - 8-byte header + flat triangle with a shade colour.
 * Face = 2 words (w0, w1 read); packet = 0x1c bytes:
 *	+0x00 header (tag + 1 word, preset)
 *	+0x08 POLY_F3: rgb +0xc = shade[w1.lo], xy +0x10 = SXY0, +0x14 = SXY1, +0x18 = SXY2
 * Chain head = +0, last tag = +8.  Bucket Z: v0 + v1. */
u8 *prim_pack_hdr_f3_col(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                         const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 2, prim += 0x1c) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];

		PW(prim, 0x10) = gte_sxy0();
		PW(prim, 0x14) = gte_sxy1();
		PW(prim, 0x18) = gte_sxy2();
		st24(prim + 0x0c, shade[FACE_LO(w1)]);
		ot_insert(prim, 0x08, ot, zv[FACE_V0(w0)], zv[FACE_V1(w0)]);
	}
	return prim;
}

/* 0x8002fc00 prim_pack_hdr_f4_col - 8-byte header + flat quad with a shade colour.
 * Face = 2 words; packet = 0x20 bytes: header, then POLY_F4 at +8: rgb +0xc = shade[w1.lo],
 * xy +0x10 = SXY2, +0x14 = v3, +0x18 = SXY1, +0x1c = SXY0.  Last tag +8.  Bucket Z: v0 + v2.
 */
u8 *prim_pack_hdr_f4_col(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                         const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 2, prim += 0x20) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];

		PW(prim, 0x1c) = gte_sxy0();
		PW(prim, 0x14) = sxy[FACE_V3(w0)];
		st24(prim + 0x0c, shade[FACE_LO(w1)]);
		PW(prim, 0x18) = gte_sxy1();
		PW(prim, 0x10) = gte_sxy2();
		ot_insert(prim, 0x08, ot, zv[FACE_V0(w0)], zv[FACE_V2(w0)]);
	}
	return prim;
}

/* 0x8002fcfc prim_pack_hdr_g3 - 8-byte header + Gouraud triangle.
 * Face = 3 words (w0..w2 read, w2 is the third of three; w2.hi unused); packet = 0x24 bytes:
 *	+0x08 POLY_G3: rgb0 +0xc = shade[w1.lo], xy +0x10 = SXY0, rgb1 +0x14 = shade[w1.hi],
 *	      xy +0x18 = SXY1, rgb2 +0x1c = shade[w2.lo], xy +0x20 = SXY2
 * Last tag +8.  Bucket Z: v0 + v1. */
u8 *prim_pack_hdr_g3(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                     const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 3, prim += 0x24) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];
		u32 w2 = face[2];

		PW(prim, 0x10) = gte_sxy0();
		PW(prim, 0x18) = gte_sxy1();
		st24(prim + 0x0c, shade[FACE_LO(w1)]);
		PW(prim, 0x14) = shade[FACE_HI(w1)];
		PW(prim, 0x20) = gte_sxy2();
		PW(prim, 0x1c) = shade[FACE_LO(w2)];
		ot_insert(prim, 0x08, ot, zv[FACE_V0(w0)], zv[FACE_V1(w0)]);
	}
	return prim;
}

/* 0x8002fe10 prim_pack_hdr_g4 - 8-byte header + Gouraud quad.
 * Face = 4 words (w3 skipped); packet = 0x2c bytes:
 *	+0x08 POLY_G4: rgb0 +0xc = shade[w1.lo], xy +0x10 = SXY2, rgb1 +0x14 = shade[w2.hi],
 *	      xy +0x18 = v3, rgb2 +0x1c = shade[w1.hi], xy +0x20 = SXY1, rgb3 +0x24 = shade[w2.lo],
 *	      xy +0x28 = SXY0
 * Last tag +8.  Bucket Z: v0 + v2. */
u8 *prim_pack_hdr_g4(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                     const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 4, prim += 0x2c) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		u32 w1 = face[1];
		u32 w2 = face[2];

		PW(prim, 0x28) = gte_sxy0();
		st24(prim + 0x0c, shade[FACE_LO(w1)]);
		PW(prim, 0x20) = gte_sxy1();
		PW(prim, 0x1c) = shade[FACE_HI(w1)];
		PW(prim, 0x24) = shade[FACE_LO(w2)];
		PW(prim, 0x14) = shade[FACE_HI(w2)];
		PW(prim, 0x10) = gte_sxy2();
		PW(prim, 0x18) = sxy[FACE_V3(w0)];
		ot_insert(prim, 0x08, ot, zv[FACE_V0(w0)], zv[FACE_V2(w0)]);
	}
	return prim;
}

/* 0x8002ff4c prim_pack_hdr_f3 - 8-byte header + flat triangle, baked colour.
 * Face = 2 words; packet = 0x1c bytes: POLY_F3 at +8, xy +0x10/+0x14/+0x18 = SXY0/1/2.
 * Last tag +8.  Bucket Z: v0 + v1. */
u8 *prim_pack_hdr_f3(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                     const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 2, prim += 0x1c) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		PW(prim, 0x10) = gte_sxy0();
		PW(prim, 0x14) = gte_sxy1();
		PW(prim, 0x18) = gte_sxy2();
		ot_insert(prim, 0x08, ot, zv[FACE_V0(w0)], zv[FACE_V1(w0)]);
	}
	return prim;
}

/* 0x80030000 prim_pack_hdr_f4 - 8-byte header + flat quad, baked colour.
 * Face = 2 words; packet = 0x20 bytes: POLY_F4 at +8, xy +0x10 = SXY2, +0x14 = v3,
 * +0x18 = SXY1, +0x1c = SXY0.  Last tag +8.  Bucket Z: v0 + v2. */
u8 *prim_pack_hdr_f4(s32 count, u8 *prim, const u32 *face, const u32 *sxy,
                     const u32 *zv, const u32 *shade, u32 *ot)
{
	for (s32 i = 0; i < count; i++, face += 2, prim += 0x20) {
		u32 w0 = face[0];

		if (face_nclip(sxy, w0) <= 0)
			continue;

		PW(prim, 0x1c) = gte_sxy0();
		PW(prim, 0x18) = gte_sxy1();
		PW(prim, 0x10) = gte_sxy2();
		PW(prim, 0x14) = sxy[FACE_V3(w0)];
		ot_insert(prim, 0x08, ot, zv[FACE_V0(w0)], zv[FACE_V2(w0)]);
	}
	return prim;
}
