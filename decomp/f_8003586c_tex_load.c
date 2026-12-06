/*
 * f_8003586c_tex_load.c - TIM picture-table loaders (0x80038438-0x80038e68).
 *
 * A picture table is an array of TexEntry (0x30 bytes, see types.h) whose
 * first word is the NAME of a TIM; an empty name ends the table.  Four loaders
 * walk a table, locate each TIM (in an already-loaded archive, or by reading a
 * file), and fill the derived half of the entry: CLUT id, texpage, (u, v, w, h)
 * in texels, the two VRAM rectangles and (register-only variants) the pixel
 * data pointers.  The upload variants also push the CLUT and the pixels into
 * VRAM (LoadImage / LoadTPage) and DrawSync.
 *
 * TIM header fields used (offsets from the TIM start):
 *   +4  flags: bits 0-2 pmode (0 = 4bpp, 1 = 8bpp, 2 = 16bpp), bit 3 = has CLUT
 *   +8  CLUT block size (bnum), +0xc CLUT rect (x,y,w,h as s16[4]), +0x14 CLUT data
 *   pixel block = +8 + bnum: its rect is at pix-8, its data at pix.
 *
 * Table override: TexEntry.clut_x/clut_y and img_x/img_y, when >= 0, replace
 * the TIM's own VRAM destination (the callers copy a per-layout rectangle list
 * into them before loading, e.g. 0x8005937c / 0x80059394).
 *
 * The four variants differ only in where the TIM comes from and whether the
 * pixels are uploaded:
 *   tex_table_load    0x80038438  archive sub-entry (+ optional BPE), uploads
 *   tex_table_load_hl 0x80038798  same, with the 86 080-byte scratch on the stack
 *   tex_table_attach  0x800387dc  archive sub-entry, NO upload (keeps pointers)
 *   tex_file_load     0x80038adc  file read by name (+ optional BPE), uploads
 *   tex_file_attach   0x80038e68  file read by name, NO upload (keeps pointers)
 *
 * Check: cc -std=c11 -fsyntax-only -Wall -Idecomp decomp/f_8003586c_tex_load.c
 */
#include <stddef.h>
#include "types.h"

/* ---- externs: other ranges --------------------------------------------- */
extern u32 archive_subentry(const u8 *base, s32 index, const u8 **data);	/* 0x8001e83c */
extern u8 *bpe_decode(const u8 *src, u8 *dst, const u8 **src_end);		/* 0x8001e454; returns end of output */
extern s32 cd_load_file_sync(const char *name, void *dest);			/* 0x8001e5f0; returns the file size */
/* libgpu leaves (0x8004cxxx / 0x8004fxxx).  Signatures from the PsyQ headers; confirmed on 0x8004fb00/0x8004fac0. */
extern s32 fn_8004d0d8(const RECT *rect, const void *data);	/* LoadImage(RECT *, u_long *): upload pixels */
extern s32 fn_8004ce2c(s32 mode);				/* DrawSync(0) */
extern u16 fn_8004fb00(s32 x, s32 y);				/* GetClut(x, y): (y << 6) | ((x >> 4) & 0x3f) */
extern u16 fn_8004fac0(s32 tp, s32 abr, s32 x, s32 y);		/* GetTPage(tp, abr, x, y) */
extern u16 fn_8004c810(const void *pix, s32 tp, s32 abr, s32 x, s32 y, s32 w, s32 h);	/* LoadTPage: upload + GetTPage */

enum {
	TIM_PMODE_MASK = 7,
	TIM_HAS_CLUT   = 8,
	TIM_PIX_SCRATCH = 86080	/* stack buffer of tex_table_load_hl; max decoded TIM size */
};

/* One decoded TIM located in memory. */
typedef struct TimView {
	u32 flags;		/* TIM flags word */
	u32 pmode;		/* flags & 7 */
	RECT clut_rect;		/* copy of the CLUT rectangle (valid when has_clut) */
	RECT img_rect;		/* copy of the pixel rectangle */
	const u8 *clut_data;	/* +0x14, or NULL without a CLUT */
	const u8 *pix_data;	/* pixel data pointer */
	int has_clut;
} TimView;

/* Parse a TIM at `tim` and apply the entry's rectangle overrides to the copies. */
static void tim_parse(TimView *t, const u8 *tim, const TexEntry *e)
{
	const s16 *h = (const s16 *)tim;

	t->flags = *(const u32 *)(tim + 4);
	t->pmode = t->flags & TIM_PMODE_MASK;
	t->has_clut = (t->flags & TIM_HAS_CLUT) != 0;
	if (!t->has_clut) {
		t->clut_data = NULL;
		t->pix_data = tim + 0x14;
	} else {
		t->clut_data = tim + 0x14;
		t->clut_rect.x = h[6];		/* +0xc */
		t->clut_rect.y = h[7];
		t->clut_rect.w = h[8];
		t->clut_rect.h = h[9];
		t->pix_data = t->clut_data + (*(const u32 *)(tim + 8) & ~3u);
	}
	t->img_rect = *(const RECT *)(t->pix_data - 8);
	if (e->clut_x >= 0 && t->has_clut) {
		t->clut_rect.x = e->clut_x;
		t->clut_rect.y = e->clut_y;
	}
	if (e->img_x >= 0) {
		t->img_rect.x = e->img_x;
		t->img_rect.y = e->img_y;
	}
}

/* Fill the CLUT-related fields of the entry; `upload` pushes the CLUT to VRAM. */
static void entry_set_clut(TexEntry *e, const TimView *t, int upload)
{
	if (!t->has_clut) {
		e->clut = 0xffff;
		e->clut_rect.x = 0; e->clut_rect.y = 0; e->clut_rect.w = 0; e->clut_rect.h = 0;
		return;
	}
	if (upload)
		fn_8004d0d8(&t->clut_rect, t->clut_data);
	e->clut = fn_8004fb00(t->clut_rect.x, t->clut_rect.y);
	e->clut_rect = t->clut_rect;
}

/* Fill u/v/w/h/img_rect and the texpage.  Widths in the TIM are in 16-bit
 * VRAM pixels: texels = width << (2 - pmode). */
static void entry_set_image(TexEntry *e, const TimView *t, int upload)
{
	u32 shift = 2 - t->pmode;

	if (upload)
		e->tpage = fn_8004c810(t->pix_data, t->pmode, 0, t->img_rect.x, t->img_rect.y,
				       t->img_rect.w << shift, t->img_rect.h);
	else
		e->tpage = fn_8004fac0(t->pmode, 0, t->img_rect.x, t->img_rect.y);
	e->u = (u8)(t->img_rect.x << shift) & (u8)(0xff >> t->pmode);
	e->v = (u8)t->img_rect.y;
	e->w = (u16)(t->img_rect.w << shift);
	e->h = (u16)t->img_rect.h;
	e->img_rect = t->img_rect;
}

static int entry_valid(const TexEntry *e)
{
	return *(const s8 *)(uintptr_t)e->name != 0;
}

/*
 * 0x80038438 tex_table_load - load one picture table from sub-entries of an
 * archive starting at index `idx`; uploads CLUTs and pixels.  `scratch` receives the
 * BPE-decoded TIM for entries with compressed == 1.  Returns the next sub-entry index.
 */
s32 tex_table_load(TexEntry *table, u8 *scratch, const u8 *archive, s32 idx)
{
	TexEntry *e;

	for (e = table; entry_valid(e); e++, idx++) {
		const u8 *data;
		const u8 *src_end;
		TimView t;

		archive_subentry(archive, idx, &data);
		if (e->compressed == 1) {
			bpe_decode(data, scratch, &src_end);
			data = scratch;
		}
		tim_parse(&t, data, e);
		e->clut_data = 0;
		e->pix_data = 0;
		entry_set_clut(e, &t, 1);
		entry_set_image(e, &t, 1);
		fn_8004ce2c(0);
	}
	return idx;
}

/* 0x80038798 tex_table_load_hl - tex_table_load with an 86 080-byte stack scratch buffer. (Return value propagated: the
 * original's callee leaves it in v0, the decompiler prints void.) */
s32 tex_table_load_hl(TexEntry *table, const u8 *archive, s32 idx)
{
	u8 scratch[TIM_PIX_SCRATCH];

	return tex_table_load(table, scratch, archive, idx);
}

/*
 * 0x800387dc tex_table_attach - like tex_table_load but registers only: no
 * decompression, no VRAM upload (the data is expected to reach VRAM another
 * way).  The entry keeps pointers to the CLUT and pixel data.  Returns the
 * next sub-entry index.
 */
s32 tex_table_attach(TexEntry *table, const u8 *archive, s32 idx)
{
	TexEntry *e;

	for (e = table; entry_valid(e); e++, idx++) {
		const u8 *data;
		TimView t;

		archive_subentry(archive, idx, &data);
		tim_parse(&t, data, e);
		e->clut_data = (u32)(uintptr_t)t.clut_data;
		e->pix_data = (u32)(uintptr_t)t.pix_data;
		entry_set_clut(e, &t, 0);
		entry_set_image(e, &t, 0);
	}
	return idx;
}

/*
 * 0x80038adc tex_file_load - as tex_table_load but each TIM is read from its
 * own file (TexEntry.name) into `buf` (reused every entry); a BPE-compressed
 * file is decoded to the next 4-byte boundary after it.  Uploads.
 */
void tex_file_load(TexEntry *table, u8 *buf)
{
	TexEntry *e;

	for (e = table; entry_valid(e); e++) {
		const u8 *src_end;
		u8 *next;
		const u8 *data = buf;
		s32 size = cd_load_file_sync((const char *)(uintptr_t)e->name, buf);

		next = buf + ((size + 3) & ~3);
		if (e->compressed == 1) {
			bpe_decode(buf, next, &src_end);
			data = next;
		}
		{
			TimView t;

			tim_parse(&t, data, e);
			e->clut_data = 0;
			e->pix_data = 0;
			entry_set_clut(e, &t, 1);
			entry_set_image(e, &t, 1);
			fn_8004ce2c(0);
		}
	}
}

/*
 * 0x80038e68 tex_file_attach - registers each file's TIM without uploading;
 * the files are laid out back to back in `buf` (each advanced to a 4-byte
 * boundary) so the entries keep valid data pointers.  A compressed file is first
 * read into `raw` and decoded into `buf`.
 */
void tex_file_attach(TexEntry *table, u8 *buf, u8 *raw)
{
	TexEntry *e;

	for (e = table; entry_valid(e); e++) {
		const u8 *src_end;
		s32 size;
		TimView t;

		if (e->compressed == 1) {
			u8 *end;

			cd_load_file_sync((const char *)(uintptr_t)e->name, raw);
			end = bpe_decode(raw, buf, &src_end);
			size = (s32)(end - buf);
		} else {
			size = cd_load_file_sync((const char *)(uintptr_t)e->name, buf);
		}
		tim_parse(&t, buf, e);
		e->clut_data = (u32)(uintptr_t)t.clut_data;
		e->pix_data = (u32)(uintptr_t)t.pix_data;
		entry_set_clut(e, &t, 0);
		entry_set_image(e, &t, 0);
		buf += (size + 3) & ~3;
	}
}
