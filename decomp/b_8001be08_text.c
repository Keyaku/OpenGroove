/*
 * b_8001be08_text.c - range 0x8001be08-0x80022204, slice "text": the
 * debug/UI bitmap text system.
 *
 * A fixed array of 30 text rows (0x80067528, stride 0x80) holds up to 60
 * characters each.  Callers write strings/numbers into rows with
 * text_put_string / text_put_number; once per frame text_flush walks the
 * active rows and turns each printable glyph into a textured-rectangle GPU
 * primitive linked into the current frame's ordering table.  Four font
 * faces (glyph tables in the EXE, one 4bpp TIM page each) are selected per
 * character through the attribute byte.
 *
 * Layouts (from the disassembly of 0x8001ea14/ea68/ebe4/efb0):
 *   TextRow   (0x80 bytes, base 0x80067528)
 *     +0x00 u32  flags        bit 0 = row has text (set by text_put_string)
 *     +0x04 s16  x            pixel x of the row origin
 *     +0x06 s16  y            pixel y; text_row_clear sets row * 8
 *     +0x08 u8   ch[60]       ASCII, 0 = no glyph (advances 9 px)
 *     +0x44 u8   attr[60]     (font << 4) | palette
 *   FontFace  (8 bytes, base 0x80068438, indexed by font 0..3)
 *     +0 s16 u_base (= (x mod 64) * 4: 4bpp texels per 16-bit pixel)
 *     +2 s16 v_base (= y mod 256)
 *     +4 u16 tpage  (GetTPage(0,0, x - x mod 64, y - y mod 256))
 *     +6 u16 clut   (GetClut(clut_x, clut_y))
 *   Glyph table (one per font; pointer table at 0x80067510, tables at
 *   0x80054558 / 0x8005473c / 0x80054920 / 0x80054b04, stride 0x1e4)
 *     +0 char[2] magic "SF" (0x53 0x46)   (a font-file tag, inferred)
 *     +2 u8 height    (glyph cell height in pixels)
 *     +3 u8 pad
 *     +4 Glyph[ch - 0x20] : {u8 u, u8 v, u8 width}; u == 0xff = no glyph
 *   Sprite primitive written per glyph (0x14 bytes):
 *     +0 tag (0x04000000: 4 payload words, link filled by the add-prim call)
 *     +4 colour word (0x64rrggbb: textured rectangle, variable size)
 *     +8 s16 x, +0xa s16 y, +0xc u8 u, +0xd u8 v, +0xe u16 clut,
 *     +0x10 u16 w, +0x12 u16 h
 */
#include "types.h"

/* ---- globals ---- */
#define TEXT_ROWS_BASE      0x80067528u
#define TEXT_ROW_COUNT      30
#define TEXT_ROW_COLS       60
#define TEXT_COLOR_WORD     MEM32(0x80067520u)        /* GP0 colour word: low 24 bits rgb (0x7f7f7f), top byte forced to 0x64 each flush */
#define TEXT_GLYPH_TABLE(f) MEM32(0x80067510u + (u32)(f) * 4u)
#define TEXT_FONT       MEM8(0x80068458u)         /* font used for subsequent text_put_*, and for text_measure */
#define TEXT_PALETTE    MEM8(0x8006845au)         /* palette (CLUT row offset) for subsequent text_put_* */
#define BUF_INDEX     MEMS32(0x80067500u)       /* 0/1: the frame buffer being built */
#define TEXT_PRIM_BUFS      0x80068428u               /* u32[2]: start of each frame's primitive buffer */
#define TEXT_PRIM_PTR       MEM32(0x80068430u)        /* next free primitive byte */
#define TEXT_FONT_FACES     0x80068438u               /* FontFace[4] */
#define TEXT_PRIM_BUF_SIZE  MEM32(0x8006845cu)        /* total size; each frame owns half */
#define TEXT_OT_BASE        0x80068460u               /* two 3-entry ordering tables, 12 bytes each */

/* The sprite primitive the flush builds (layout above). */
typedef struct TextSprite {
	u32 tag;     /* +0x00 */
	u32 color;   /* +0x04 */
	s16 x;       /* +0x08 */
	s16 y;       /* +0x0a */
	u8  u;       /* +0x0c */
	u8  v;       /* +0x0d */
	u16 clut;    /* +0x0e */
	u16 w;       /* +0x10 */
	u16 h;       /* +0x12 */
} TextSprite;

typedef struct TextRow {
	u32 flags;                    /* +0x00 */
	s16 x;                        /* +0x04 */
	s16 y;                        /* +0x06 */
	u8  ch[TEXT_ROW_COLS];        /* +0x08 */
	u8  attr[TEXT_ROW_COLS];      /* +0x44 */
} TextRow;

typedef struct FontFace {
	s16 u_base;   /* +0 */
	s16 v_base;   /* +2 */
	u16 tpage;    /* +4 */
	u16 clut;     /* +6 */
} FontFace;

#define TEXT_ROW(r)  ((volatile TextRow *)(uintptr_t)(TEXT_ROWS_BASE + (u32)(r) * 0x80u))
#define FONT_FACE(f) ((volatile FontFace *)(uintptr_t)(TEXT_FONT_FACES + (u32)(f) * 8u))

/* ---- callees outside this slice ---- */
extern s32  fn_80050220(const char *s);                 /* BIOS A0 0x1b strlen thunk */
extern void fn_8004d250(void *ot, s32 n);               /* init an n-entry ordering table (ClearOTagR) */
extern void fn_8004fb20(u32 ot_slot, void *prim);       /* AddPrim: link prim at the head of the OT slot */
extern void fn_8004d420(u32 ot);                        /* DrawOTag of the OT */
extern u16  fn_8004fb00(s32 x, s32 y);                  /* GetClut(x, y) */
extern u16  fn_8004fac0(s32 mode, s32 abr, s32 x, s32 y); /* GetTPage(mode, abr, x, y) */

/* Accent-like characters that are drawn over/under the previous glyph and do not advance the pen. */
static int is_overlay_char(u32 c)
{
	return c == 0x5e || c == 0x7e || c == 0x60 || c == 0x7d || c == 0x7b; /* ^ ~ ` } { : drawn above */
}

/* 0x8001ea14 text_row_clear - empty row r: flags = 0, x = 0, y = r * 8, 60 chars and attrs = 0. */
void text_row_clear(s32 row)
{
	volatile TextRow *r = TEXT_ROW(row);

	r->flags = 0;
	r->x = 0;
	r->y = (s16)(row << 3);
	for (int i = 0; i < TEXT_ROW_COLS; i++) {
		r->ch[i] = 0;
		r->attr[i] = 0;
	}
}

/* 0x8001e9dc text_clear_all - clear all 30 rows. */
void text_clear_all(void)
{
	for (s32 row = 0; row < TEXT_ROW_COUNT; row++)
		text_row_clear(row);
}

/* 0x8001ea68 text_put_string - write a string into row `row` starting at column `col`.
 * Rows >= 30 are ignored (the test is signed, so a negative row is NOT
 * rejected - the original has no lower bound).  The copy stops at column 60
 * (end clamped), no terminator is written and the row's old tail stays, and
 * attr = ((current font & 0xf) << 4) + (current palette & 0xf) per character.
 * Row flag bit 0 is set so the next flush draws it.
 */
void text_put_string(s32 col, s32 row, const char *str)
{
	s32 end;
	volatile TextRow *r;

	if (row >= TEXT_ROW_COUNT)
		return;
	end = fn_80050220(str) + col;
	if (end > TEXT_ROW_COLS)
		end = TEXT_ROW_COLS;
	r = TEXT_ROW(row);
	for (; col < end; col++) {
		r->ch[col] = (u8)*str++;
		r->attr[col] = (u8)(((TEXT_FONT & 0xf) << 4) + (TEXT_PALETTE & 0xf));
	}
	r->flags |= 1;
}

/* 0x8001eb3c text_put_number - decimal print `value` (with '-') at (col, row).
 * Builds the digits right to left in a local buffer (at most 10, the loop
 * counter is 10), divides with the signed truncating /10, then calls
 * text_put_string with the buffer start.  (The decompiler listing lost the
 * argument registers of this call; the disassembly passes a0/a1 through
 * unchanged and a2 = the start of the digits.)
 */
void text_put_number(s32 col, s32 row, s32 value)
{
	char buf[12];
	char *p = buf + 10;
	int negative = 0;
	int budget = 10;

	if (value < 0) {
		negative = 1;
		value = (s32)(0u - (u32)value); /* INT_MIN stays negative, as in the original */
	}
	buf[11] = 0;
	for (;;) {
		s32 quot = value / 10;

		*p = (char)(value - quot * 10 + '0');
		value = quot;
		if (value <= 0) {
			if (negative) {
				p--;
				*p = '-';
			}
			text_put_string(col, row, p);
			return;
		}
		if (--budget <= 0)
			return; /* 10 digits consumed, still going: print nothing */
		p--;
	}
}

/* 0x8001ebe4 text_flush - emit this frame's text as GPU sprites and kick the other frame's OT.
 *
 * - Selects the frame buffer's primitive buffer (TEXT_PRIM_BUFS[BUF_INDEX])
 *   and re-initialises its 3-entry OT.
 * - Forces the colour-word command byte to 0x64.
 * - For every row with flags bit 0: walks 60 columns.  A column with
 *   ch == 0, ch outside 0x21..0x7f, or a glyph whose u == 0xff only moves the pen
 *   by 9 px (the pen does not change the "previous width").  Otherwise one
 *   TextSprite is built:
 *     normal glyph : x = row.x + pen, y = row.y; pen += 1 + width.
 *     ^ ~ ` } {    : centred over the previous glyph, one cell above:
 *                    x = row.x + pen - 1 - prev_w + (prev_w - w) / 2, y = row.y - cell_h;
 *                    the pen is not advanced.
 *     |            : same centring but below: y = row.y + cell_h - 1, linked into OT slot 2
 *                    (all other glyphs use slot 1).
 *   prev_w is set to the glyph's width after EVERY emitted sprite (also overlay ones).
 *   u/v = glyph + FontFace u/v base; clut = FontFace.clut + palette * 64
 *   (palette selects a CLUT row, y field << 6); w = glyph width; h = cell height.
 * - If the next sprite would not fit in the half buffer (ptr + 0x14 >= buf + size/2),
 *   the rest of that row is skipped.
 * - Finally appends a draw-mode packet (0x01000000, 0xe1000400 | font0.tpage & 0x1f)
 *   in OT slot 0 and calls DrawOTag on the OTHER frame buffer's OT ((idx + 1) % 2).
 */
void text_flush(void)
{
	s32 idx = BUF_INDEX;
	u32 buf_limit;

	TEXT_PRIM_PTR = MEM32(TEXT_PRIM_BUFS + (u32)idx * 4u);
	fn_8004d250((void *)(uintptr_t)(TEXT_OT_BASE + (u32)idx * 12u), 3);
	TEXT_COLOR_WORD = (TEXT_COLOR_WORD & 0x00ffffffu) | 0x64000000u;
	buf_limit = MEM32(TEXT_PRIM_BUFS + (u32)idx * 4u) + (TEXT_PRIM_BUF_SIZE >> 1);

	for (s32 row = 0; row < TEXT_ROW_COUNT; row++) {
		volatile TextRow *r = TEXT_ROW(row);
		s32 pen = 0;
		u32 prev_w = 0;

		if ((r->flags & 1) == 0)
			continue;
		for (s32 col = 0; col < TEXT_ROW_COLS; col++) {
			u32 c = r->ch[col];
			u8 attr = r->attr[col];
			u32 font = attr >> 4;
			u32 table = TEXT_GLYPH_TABLE(font);
			u32 cell_h, glyph_w, ot_slot;
			const u8 *glyph;
			volatile FontFace *face;
			TextSprite *sp;
			s32 x, y;

			if (c == 0 || c - 0x21 >= 0x5f) {
				pen += 9;
				continue;
			}
			cell_h = MEM8(table + 2);
			glyph = (const u8 *)(uintptr_t)(table + (c - 0x20) * 3 + 4);
			glyph_w = glyph[2];
			if (glyph[0] == 0xff) {
				pen += 9;
				continue;
			}
			if (TEXT_PRIM_PTR + 0x14 >= buf_limit)
				break; /* buffer full: skip the rest of this row */

			sp = (TextSprite *)(uintptr_t)TEXT_PRIM_PTR;
			sp->tag = 0x04000000u;
			sp->color = TEXT_COLOR_WORD;
			ot_slot = 1;
			if (is_overlay_char(c)) {
				x = r->x + pen - 1 - (s32)prev_w + ((s32)prev_w - (s32)glyph_w) / 2;
				y = r->y - (s32)cell_h;
			} else if (c == 0x7c) {
				x = r->x + pen - 1 - (s32)prev_w + ((s32)prev_w - (s32)glyph_w) / 2;
				y = r->y + (s32)cell_h - 1;
				ot_slot = 2;
			} else {
				x = r->x + pen;
				y = r->y;
				pen += 1 + (s32)glyph_w;
			}
			sp->x = (s16)x;
			sp->y = (s16)y;
			face = FONT_FACE(font);
			sp->u = (u8)(glyph[0] + (u8)face->u_base);
			sp->v = (u8)(glyph[1] + (u8)face->v_base);
			sp->w = (u16)glyph_w;
			sp->h = (u16)cell_h;
			sp->clut = (u16)(face->clut + (attr & 0xf) * 0x40);
			fn_8004fb20(TEXT_OT_BASE + (u32)idx * 12u + ot_slot * 4u, sp);
			prev_w = glyph_w;
			TEXT_PRIM_PTR += 0x14;
		}
	}

	/* terminator: GP0 E1 draw-mode packet (font 0's texture page, drawing in display area allowed) */
	{
		u32 *pkt = (u32 *)(uintptr_t)TEXT_PRIM_PTR;

		pkt[0] = 0x01000000u;
		pkt[1] = (FONT_FACE(0)->tpage & 0x1fu) | 0xe1000400u;
		fn_8004fb20(TEXT_OT_BASE + (u32)idx * 12u, pkt);
		TEXT_PRIM_PTR += 8;
		fn_8004d420(TEXT_OT_BASE + (u32)((idx + 1) % 2) * 12u);
	}
}

/* 0x8001efb0 text_font_setup - register font face `font` (0..3).
 * (x, y): the font page's top-left in VRAM (16-bit-pixel coordinates);
 * (clut_x, clut_y): where its CLUT sits.  clut_y is the 5th argument, on the
 * caller's stack.  Stores FontFace {u_base = (x mod 64) * 4, v_base = y mod 256,
 * tpage = GetTPage(0, 0, x - x mod 64, y - y mod 256), clut = GetClut(clut_x, clut_y)}.
 * x mod / y mod use C remainder semantics (negative values round toward zero). */
void text_font_setup(s32 font, s32 x, s32 y, s16 clut_x, s16 clut_y)
{
	volatile FontFace *face = FONT_FACE(font);
	s32 xs = (s16)x, ys = (s16)y;
	s32 xm = xs % 64;
	s32 ym = ys % 256;

	face->clut = fn_8004fb00(clut_x, clut_y);
	face->u_base = (s16)(xm * 4);
	face->v_base = (s16)ym;
	face->tpage = fn_8004fac0(0, 0, (s16)(x - xm), (s16)(y - ym));
}

/* 0x8001f084 text_measure - pixel width of a string in the CURRENT font:
 * glyph width + 1 for printable glyphs; 9 for spaces / unprintable / missing
 * glyphs; overlay characters (^ ~ ` } { |) count 0.  Stops at NUL. */
s32 text_measure(const u8 *s)
{
	s32 width = 0;

	for (u32 c = *s; c != 0; c = *++s) {
		const u8 *glyph;

		if (c - 0x21 < 0x5f) {
			glyph = (const u8 *)(uintptr_t)(TEXT_GLYPH_TABLE(TEXT_FONT) + (c - 0x20) * 3 + 4);
			if (glyph[0] != 0xff) {
				if (!is_overlay_char(c) && c != 0x7c)
					width += 1 + glyph[2];
				continue;
			}
		}
		width += 9;
	}
	return width;
}
