/*
 * c_80022958.h - declarations shared by the c_80022958_*.c files
 * (range 0x80022958-0x80029eb4): globals, the HUD sprite emitter and the
 * callees that live in other ranges.  Names for the callees follow
 * the decomp/symbols tables where one exists, else fn_<addr>.
 */
#ifndef C_80022958_H
#define C_80022958_H

#include "types.h"

/* ---- globals used by more than one file -------------------------------- */
#define prim_pool          (*(u32 * volatile *)(uintptr_t)0x80056d9c)	/* bump allocator for GPU packets (this frame's buffer); 32-bit pointer on the PS1 */
#define ot_head            (*(u32 * volatile *)(uintptr_t)0x8007753c)	/* pointer to the ordering-table slot the HUD/effects insert into */
#define language         MEM8(0x80061498)	/* u8 language 0..4 (E,F,G,I,S); indexes every per-language HUD table */
#define mode_index         MEMS32(0x800674ec)	/* current game mode */
#define mode_substate       MEMS32(0x800674f0)
#define mode_stage         MEMS32(0x800674f4)	/* 0 setup, 1 run, 2 teardown */
#define mode_step          MEMS32(0x800674f8)
#define beat_gate          MEM32(0x8006875c)
#define beat_counter       MEMS16(0x80068498)
#define beat_countdown     MEMS16(0x80068740)
#define beat_subtick       MEMS16(0x80068760)	/* ticks since the previous beat onset ("g2") */
#define moveset_index      ((volatile s32 *)(uintptr_t)0x80068770)	/* [2] */
#define score_word         ((volatile s32 *)(uintptr_t)0x80068798)	/* [2] */
#define score_word2        ((volatile s32 *)(uintptr_t)0x80068790)	/* [2] enthusiasm gauge, 8.8 fixed */
#define active_player      ((volatile s8 *)(uintptr_t)0x80068782)[0]
#define text_font      MEM8(0x80068458)
#define text_palette   MEM8(0x8006845a)

#define BG_TURN(gate)      (((gate) >> 2) & 3)	/* turn level: 0 free, 1 player 0, 2 player 1 (Timing.md) */

/* ---- text layer (b_8001be08_text.c) ---------------------------------------- */
extern void text_clear_all(void);							/* 0x8001e9dc */
extern void text_row_clear(s32 row);						/* 0x8001ea14 */
extern void text_put_string(s32 col, s32 row, const char *s);			/* 0x8001ea68 */
extern void text_put_number(s32 col, s32 row, s32 value);			/* 0x8001eb3c */
#define TEXT_ROW_X(row)    MEMS16(0x80067528u + (u32)(row) * 0x80u + 4u)
#define TEXT_ROW_Y(row)    MEMS16(0x80067528u + (u32)(row) * 0x80u + 6u)

/* ---- libgpu (i-range) ---------------------------------------------------------- */
extern void fn_8004fcc0(void *p);	/* SetSprt: tag len 4, code 0x64 */
extern void fn_8004fb60(void *p, s32 on);	/* SetSemiTrans */
extern void fn_8004fd40(void *p, s32 dfe, s32 dtd, s32 tpage);	/* SetDrawMode */
extern void fn_8004fb20(void *head, void *p);	/* AddPrim */
#define SetSprt        fn_8004fcc0
#define SetSemiTrans   fn_8004fb60
#define SetDrawMode    fn_8004fd40

/* ---- HUD sprite: DR_MODE (8 bytes) immediately followed by a SPRT (0x14) ------- */
typedef struct HudSprite {
	u32 mode_tag;	/* +0x00 DR_MODE tag */
	u32 mode_word;	/* +0x04 */
	SPRT sprt;	/* +0x08 tag; +0x0c rgb; +0x10 x; +0x12 y; +0x14 u,v; +0x16 clut; +0x18 w; +0x1a h */
} HudSprite;
_Static_assert(sizeof(HudSprite) == 0x1c, "HudSprite");

/* AddPrim, inlined exactly as the original does (link p after the OT slot). */
static inline void ot_add(u32 *ot, void *p)
{
	u32 *t = (u32 *)p;
	*t = (*t & 0xff000000u) | (*ot & 0x00ffffffu);
	*ot = (*ot & 0xff000000u) | ((u32)(uintptr_t)p & 0x00ffffffu);
}

/*
 * Allocate a HudSprite from the packet pool, fill it and link it into the OT:
 * the SPRT first, then the DR_MODE in front of it, so the GPU sees
 * DR_MODE -> SPRT.  `rgb` is the modulation (0x7f = neutral half-bright);
 * `semi` makes the sprite semi-transparent; `tpage` goes to the DR_MODE word
 * (dfe = dtd = 1).  The 24 call sites inline exactly this sequence.
 */
static inline HudSprite *hud_sprite(s16 x, s16 y, u8 u, u8 v, u16 w, u16 h, u16 clut, u16 tpage, s32 semi, u8 rgb)
{
	HudSprite *s = (HudSprite *)(uintptr_t)prim_pool;

	prim_pool = (u32 *)(uintptr_t)((u32)(uintptr_t)prim_pool + sizeof(HudSprite));
	SetSprt(&s->sprt);
	if (semi)
		SetSemiTrans(&s->sprt, 1);
	s->sprt.r0 = rgb;
	s->sprt.g0 = rgb;
	s->sprt.b0 = rgb;
	s->sprt.x0 = x;
	s->sprt.y0 = y;
	s->sprt.u0 = u;
	s->sprt.v0 = v;
	s->sprt.clut = clut;
	s->sprt.w = (s16)w;
	s->sprt.h = (s16)h;
	SetDrawMode(s, 1, 1, tpage);
	ot_add((u32 *)(uintptr_t)ot_head, &s->sprt);
	ot_add((u32 *)(uintptr_t)ot_head, s);
	return s;
}

#endif /* C_80022958_H */
