/*
 * e_8002f628_frame_gfx.c - the graphics set-up of each frame and two HUD packet builders
 * (0x800336a0, 0x800348a8, 0x80034a18, 0x80035654, 0x80035678).
 *
 * Range 0x8002f628-0x80035678, slice "frame / gfx".  The display uses two buffers
 * (buf_index 0/1): each has an ordering table (4096 entries, built by ClearOTagR) and a
 * 0x8000-byte primitive pool.  Everything is addressed through the globals below.
 * Verified against the disassembly.
 */
#include "types.h"

/* ---- globals ---------------------------------------------------------------- */
#define buf_index          MEMS32(0x80067500)	/* double-buffer index 0/1, flipped by the vsync code */
#define ot_table(i)       MEM32(0x80077528u + 4u * (u32)(i))	/* u32[2]: ordering tables, 0x8006b528 and 0x80071528 */
#define ot_head            MEM32(0x8007753c)	/* current ordering table (u32 *) */
#define pending_ot(i)        MEM32(0x80067508u + 4u * (u32)(i))	/* u32[2]: address of the last OT word (ot + 0x3ffc) */
#define db_index_copy     MEMS32(0x80077544)	/* buf_index at the time of the frame start */
#define prim_pool         MEM32(0x80056d9c)	/* next free primitive address (bump allocator) */
#define gte_h             MEMS32(0x80077538)	/* value handed to SetGeomScreen each frame; 0x180 at init (the camera path rewrites it, .claude/docs/Rendering.md) */
#define frame_warmup      MEMS32(0x80077530)	/* frames since the display was enabled; saturates at -1 */
#define game_ticks        MEMS32(0x80077534)	/* running total of frame_dt (not advanced while paused) */
#define frame_dt          MEMS32(0x80077540)	/* ticks this frame lasts: 0 during warm-up, else frame_pace */
#define frame_pace        MEMS32(0x800615d0)	/* ticks per displayed frame (vblanks per frame) */
#define pause_flag        MEM8(0x800674fc)	/* nonzero = game clock frozen */
#define mode_index        MEMS32(0x800674ec)	/* current mode (index into 0x80051c48) */

#define PRIM_POOL_SIZE    0x8000u
#define PRIM_POOL_BASE    0x80087a28u	/* pool of buffer 0; buffer 1 follows */
#define OT_ENTRIES        0x1000

/* ---- callees in other ranges ------------------------------------------------- */
extern void set_geom_screen(u32 h);				/* 0x8004b3b0: ctc2 $26 (H) */
extern void set_geom_offset(s32 ofx, s32 ofy);			/* 0x8004b390: ctc2 $24/$25 = value << 16 */
extern void clear_otag_r(u32 *ot, u32 n);			/* 0x8004d318: ClearOTagR */
extern void set_disp_mask(s32 on);				/* 0x8004cd94 */
extern void set_tile(void *p);					/* 0x8004fd00: libgpu SetTile */
extern void set_poly_ft4(void *p);				/* 0x8004fc60: libgpu SetPolyFT4 */
extern void set_semi_trans(void *p, s32 on);			/* 0x8004fb60: libgpu SetSemiTrans */

/* 0x800348a8 set_geom_screen_rt - per-frame start: GTE screen distance, ordering table, pool, clock.
 * (The symbol name is historical; this is the frame-begin routine.)  Steps:
 *	1. SetGeomScreen(gte_h)
 *	2. ot_head = ot_table[buf_index]; ClearOTagR(ot_head, 0x1000); pending_ot[buf_index] = ot_head + 0x3ffc
 *	3. prim pool reset to buffer buf_index
 *	4. frame_dt = 0 while still in the warm-up frame, else frame_pace
 *	5. SetDispMask(1) once frame_warmup reaches 3 (modes 8, 0xe, 0x12, 0x16, 0x18) or 2 (others),
 *	   then count frames, saturating at -1
 *	6. game_ticks += frame_dt unless paused (then frame_dt = 0)
 */
void prim_pool_reset(void);

void set_geom_screen_rt(void)
{
	s32 limit;

	set_geom_screen((u32)gte_h);
	ot_head = ot_table(buf_index);
	db_index_copy = buf_index;
	clear_otag_r((u32 *)(uintptr_t)ot_head, OT_ENTRIES);
	pending_ot(buf_index) = ot_head + 0x3ffc;
	prim_pool_reset();
	frame_dt = (frame_warmup == 0) ? 0 : frame_pace;

	if (mode_index == 8 || mode_index == 0xe || mode_index == 0x12 ||
	    mode_index == 0x16 || mode_index == 0x18)
		limit = 3;
	else
		limit = 2;
	if (frame_warmup == limit)
		set_disp_mask(1);
	if (frame_warmup + 1 != 0)
		frame_warmup = frame_warmup + 1;

	if (pause_flag == 0)
		game_ticks += frame_dt;
	else
		frame_dt = 0;
}

#ifndef BUST_NTSC_U
/* 0x80034a18 gfx_state_init - reset the frame state: warm-up 0, clock 0, unpaused, the two
 * ordering tables (0x8006b528, 0x80071528), H = 0x180, display off (SetDispMask(0)) and
 * SetGeomOffset(0x100, 0x80), i.e. OFX = 256, OFY = 128.  The only SetGeomOffset caller.
 * (disasm: 0x80034a68 `addiu a0, zero, 0x100`). */
#else
/* 0x80034a18 gfx_state_init - reset the frame state: warm-up 0, clock 0, unpaused, the two
 * ordering tables (0x8006b528, 0x80071528), H = 0x180, display off (SetDispMask(0)) and
 * SetGeomOffset(0x100, 0x78), i.e. OFX = 256, OFY = 120 (NTSC; PAL 0x80, 128: the centre of
 * 240 lines, not 256).  The only SetGeomOffset caller.
 * (disasm: 0x80034a68 `addiu a0, zero, 0x100`). */
#endif
void gfx_state_init(void)
{
	frame_warmup = 0;
	game_ticks = 0;
	pause_flag = 0;
	ot_table(0) = 0x8006b528u;
	ot_table(1) = 0x80071528u;
	gte_h = 0x180;
	set_disp_mask(0);
#ifndef BUST_NTSC_U
	set_geom_offset(0x100, 0x80);
#else
	set_geom_offset(0x100, 0x78);	/* NTSC: PAL 0x80 */
#endif
}

/* 0x80035654 prim_pool_reset - the primitive bump pointer restarts at this buffer's pool
 * (0x80087a28 + buf_index * 0x8000). */
void prim_pool_reset(void)
{
	prim_pool = PRIM_POOL_BASE + (u32)buf_index * PRIM_POOL_SIZE;
}

/* AddPrim at OT bucket 0 of 'ot' (bucket 0 is drawn last after ClearOTagR). */
static inline void ot_add_prim(u32 *ot, void *prim)
{
	u32 *p = prim;

	*p = (*p & 0xff000000u) | (*ot & 0xffffffu);
	*ot = (*ot & 0xff000000u) | ((u32)(uintptr_t)prim & 0xffffffu);
}

/* 0x800336a0 tile_add - flat rectangle (TILE, 0x10 bytes) at OT bucket 0 of the current table.
 * x, y, w, h in pixels; r, g, b colour. */
void tile_add(u16 x, u16 y, u16 w, u16 h, u8 r, u8 g, u8 b)
{
	TILE *t = (TILE *)(uintptr_t)prim_pool;

	prim_pool += sizeof(TILE);
	set_tile(t);
	t->r0 = r;
	t->g0 = g;
	t->b0 = b;
	t->x0 = (s16)x;
	t->y0 = (s16)y;
	t->w = (s16)w;
	t->h = (s16)h;
	ot_add_prim((u32 *)(uintptr_t)ot_head, t);
}

/* 0x80035678 sprite_quad_add - textured quad (POLY_FT4, 0x28 bytes) centred on (x, y), scaled.
 *	r, g, b   vertex colour (0x80 = neutral)
 *	x, y      centre in pixels (rounded toward the origin when halving)
 *	u, v      top-left texel; tw, th = size in texels (also the unscaled size in pixels)
 *	clut, tpage
 *	scale     fixed point, 0x1000 = 1.0: drawn size = size * scale >> 12
 *	semi      0 = opaque; m >= 1 = semi-transparent with blend mode m - 1 (tpage bits 5-6)
 *	ot        ordering table whose bucket 0 receives the packet
 * Corner order in the packet: TL, TR, BL, BR.  The argument order is the
 * stack order of the original (a0-a3 then 10 words on the stack). */
void sprite_quad_add(u8 r, u8 g, u8 b, s16 x, s16 y, s8 u, s8 v, u16 clut, s16 tw, s16 th,
                     u16 tpage, s32 scale, s32 semi, u32 *ot)
{
	POLY_FT4 *p = (POLY_FT4 *)(uintptr_t)prim_pool;
	s32 dw = (scale * tw) >> 12;
	s32 dh = (scale * th) >> 12;
	s16 x0, y0, x1, y1;
	u16 tp = tpage;

	prim_pool += 10 * 4;
	x0 = (s16)(x - ((dw - ((scale * tw) >> 31)) >> 1));
	x1 = (s16)(x0 + dw);
	y0 = (s16)(y - ((dh - ((scale * th) >> 31)) >> 1));
	y1 = (s16)(y0 + dh);
	set_poly_ft4(p);
	if (semi != 0) {
		set_semi_trans(p, 1);
		tp = (u16)(tpage | (((s16)semi - 1) * 0x20));
	}
	p->r0 = r;
	p->g0 = g;
	p->b0 = b;
	p->x0 = x0;  p->y0 = y0;  p->u0 = (u8)u;  p->v0 = (u8)v;  p->clut = clut;
	p->x1 = x1;  p->y1 = y0;  p->u1 = (u8)(u + tw);  p->v1 = (u8)v;  p->tpage = tp;
	p->x2 = x0;  p->y2 = y1;  p->u2 = (u8)u;  p->v2 = (u8)(v + th);
	p->x3 = x1;  p->y3 = y1;  p->u3 = (u8)(u + tw);  p->v3 = (u8)(v + th);
	ot_add_prim(ot, p);
}
