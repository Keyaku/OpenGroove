/* render_build.c — reconstructed C for the in-game dancer render-struct build
 * path of Bust a Groove (EU, SCES_013.13), recovered by static MIPS disasm.
 *
 * Provenance: hand-decompiled from radare2 disassembly (load 0x80010000).
 * This is the *render-structure builder*, NOT the geometry decoder. It consumes
 * already-decoded cel geometry: it memcpy's archive sub-entries into a work heap
 * and relocates/dispatches their display-list pointers. The {len,param,delta}
 * codec runs upstream at DFS/char-load (see .claude/docs/formats/Animations.md; its place in the original is not known).
 *
 * Field names and struct shapes are reconstructions; offsets are verbatim from
 * the binary. Types: u8/u16/u32 unsigned, s16/s32 signed, all little-endian.
 */

#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t  s16;
typedef int32_t  s32;

/* Per-cel work struct carved from the bump heap (0x120-byte stride per record).
 * Offsets above +0x1c are written by the callees (reloc_blocks / cel_dispatch),
 * viewing the same buffer as a RenderCmd. */
typedef struct WorkCel {
	u8   type;          /* +0x00  type tag (sb s7)                          */
	u8   cnt;           /* +0x01  node counter (linked-list walk result)    */
	u8   _pad2[2];
	u8  *src;           /* +0x04  copied source blob                        */
	u8   _pad8[4];
	u8  *data;          /* +0x0c  data area start                           */
	u8  *area0;         /* +0x10  after nrec*0x120                          */
	u8  *area1;         /* +0x14  + cnt<<5                                  */
	u8  *area2;         /* +0x18  + cnt<<4                                  */
	u8  *area3;         /* +0x1c  + cnt<<4                                  */
	/* ... gap ... */
	u8  *cmd;           /* +0xdc  render command ptr (cel_dispatch)         */
	u32  ptr[3];        /* +0xe0  relocated block ptrs (reloc_blocks)       */
	u32  _ec;           /* +0xec  next-node link (walked for cnt)           */
	u32  rtype;         /* +0xf0  dispatch type (cel_dispatch)              */
} WorkCel;

/* Default seeds copied verbatim from the EXE's rodata. */
#define DFLT_IDENTITY ((const void *)0x800594ec) /* 0x10 bytes -> area0      */
#define DFLT_MATRIX   ((const void *)0x800544c8) /* 0x18 bytes -> src+0x1c   */
#define DISPATCH_TBL  ((const u32 *)0x80010704)  /* cel_dispatch jump table  */

extern void *mips_memcpy_fallback(void *d, const void *s, u32 n); /* 0x80050230 */

/* 0x8001e83c — archive sub-entry getter.
 * Entries are an 8-byte-stride table; the fetch reads off=+8 / size=+0xc, i.e.
 * the fields straddle into the next slot (verbatim from the binary). */
static u32 arc_get(u8 *base, int idx, u8 **out)
{
	u8 *e = base + (idx << 3);
	*out = base + *(u32 *)(e + 8);   /* lw 8(a1) */
	return *(u32 *)(e + 0xc);        /* lw 0xc(a1) */
}

/* 0x8001e0ec — memcpy: word fast-path (both ptrs 4-aligned) then byte tail.
 * Performs NO transform; sub-entries are copied byte-for-byte. */
static void *raw_copy(void *dst, const void *src, u32 n)
{
	u8 *d = dst;
	const u8 *s = src;

	if (((u32)d & 3) || ((u32)s & 3))
		return mips_memcpy_fallback(dst, src, n);

	u32 words = n >> 2;
	const u32 *sw = src;
	u32 *dw = dst;
	while (words--)
		*dw++ = *sw++;
	d = (u8 *)dw;
	s = (const u8 *)sw;
	n &= 3;
	while (n--)
		*d++ = *s++;
	return d;
}

/* 0x800299ac — pointer fixup. Walks a block-index list and resolves each into
 * an absolute pointer at 0x100-byte granularity; negative index -> null. */
static void reloc_blocks(const s32 *list, u8 *base, WorkCel *cel)
{
	s32 count = *list++;
	u32 *slot = &cel->ptr[0];        /* cel+0xe0 */
	while (count-- > 0) {
		s32 idx = *list++;
		*slot++ = (idx < 0) ? 0u : (u32)(base + (idx << 8));
	}
}

/* 0x80029a74 — per-cel type dispatch (jump table 0x80010704, types 0..4). */
static void cel_dispatch(WorkCel *cel, s32 *desc, u8 *base)
{
	u32 type = (u32)desc[0];
	if (type >= 5)
		return;
	cel->rtype = type;               /* +0xf0 */
	switch (type) {                  /* DISPATCH_TBL[type] */
	/* case 0..4: wire cel->cmd (+0xdc) / call 0x800296f4. Not fully recovered. */
	default:
		break;
	}
}

/* 0x80039b74 — cel work-struct builder.
 *   type : a0  — cel kind; ==3 pulls an extra (3rd) sub-entry
 *   dst  : a1  — destination buffer for the first copied sub-entry
 *   arc  : a3  — archive base (indexed by arc_get)
 *   idx  : 0x50(sp) — starting sub-entry index
 * Returns the carved WorkCel. */
WorkCel *build_cel(int type, u8 *dst, void *a2, u8 *arc, int idx)
{
	u8 *src;
	u32 sz;
	u8 *heap;                        /* s1 — moving bump pointer */

	(void)a2;

	sz = arc_get(arc, idx++, &src);
	raw_copy(dst, src, sz);
	heap = (u8 *)(((u32)(dst + sz) + 3) & ~3u);

	sz = arc_get(arc, idx++, &src);
	raw_copy(heap, src, sz);
	heap = (u8 *)(((u32)(heap + sz) + 3) & ~3u);

	if (type == 3) {                 /* optional 3rd sub-entry */
		sz = arc_get(arc, idx++, &src);
		raw_copy(heap, src, sz);
		heap = (u8 *)(((u32)(heap + sz) + 3) & ~3u);
	}

	WorkCel *cel = (WorkCel *)heap;          /* s2 = header */
	heap = (u8 *)(((u32)heap + 0x7f) & ~3u); /* reserve ~0x80 header */

	cel->type = (u8)type;            /* +0x00 */
	cel->src  = dst;                 /* +0x04 */
	u32 nrec = *(u32 *)dst;          /* first word of copied blob */
	cel->data = heap;                /* +0x0c */
	heap += nrec * 0x120;            /* (nrec<<8)+(nrec<<5) */
	cel->area0 = heap;               /* +0x10 */

	reloc_blocks((s32 *)dst, dst, cel);      /* 0x800299ac */

	/* count linked nodes via +0xec */
	cel->cnt = 0;
	for (u8 *n = cel->data; n; n = (u8 *)*(u32 *)(n + 0xec))
		cel->cnt++;

	u32 c = cel->cnt;
	cel->area1 = heap; heap += c << 5;       /* +0x14 */
	cel->area2 = heap; heap += c << 4;       /* +0x18 */
	cel->area3 = heap; heap += c << 4;       /* +0x1c */

	if (cel->data) {
		for (u8 *n = cel->data; n; n = (u8 *)*(u32 *)(n + 0xec))
			cel_dispatch((WorkCel *)n, (s32 *)0, (u8 *)0); /* 0x80029a74 */
	}

	raw_copy(cel->area0, DFLT_IDENTITY, 0x10);
	raw_copy(dst + 0x1c, DFLT_MATRIX, 0x18);
	return cel;
}
