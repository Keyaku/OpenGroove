/*
 * overlay_stage_anim.c - the stage overlays' VRAM animation: the MoveImage copies of each stage's frame function (palette
 * rows and image cells), stage by stage.
 *
 * Every stage overlay is installed at 0x801e1828 (code from 0x801e182c), so the addresses below are overlay-local: the
 * `<CODE>@0x...` rows of decomp/symbols/overlay_stage.tsv. A stage's TIM descriptors (0x30 bytes each, the image rect at
 * +0x28: x, y in VRAM halfwords) are the array the EXE's 0x80058fec[stage] points at. See .claude/docs/decomp/overlay_stages.md
 * "Stage palette cycling" and the stage's own section.
 */
#include "psx.h"

typedef struct { s16 x, y, w, h; } RECT_;

#define game_ticks        MEM32(0x80077534)   /* += frame_dt a frame; cleared at a round's load (gfx_state_init 0x80034a18) */

extern void MoveImage(const RECT_ *src, s32 x, s32 y);   /* 0x8004d198 */

/* ---- STRI (stage 1) ------------------------------------------------------------------------------------------------- */

#define stri_tim1         0x8005817cu          /* STRI's TIM descriptor 1 (the array at 0x8005814c) */
#define stri_sign_cells   ((const u8 *)(uintptr_t)0x801e2aa0)   /* u8 x, y a cell: three cells, halfwords from the image's origin */
#define stri_sign_cell    MEM8(0x801e2b34)     /* the cell last copied; 0xff from the setup (0x801e28cc) */

extern void stri_floor(void);           /* 0x801e1a6c */
extern void stri_drops(void);           /* 0x801e1d74 */
extern void light_anim_update(void);    /* 0x8002a388 */

/* STRI@0x801e182c stri_sign_show — the sign shows cell `i`: the 16 x 24 halfword cell copied to (8, 64) of TIM 1's image,
 * unless it is the cell shown */
void stri_sign_show(u32 i)
{
	if (stri_sign_cell == i) return;
	const s16 x = MEMS16(stri_tim1 + 0x28), y = MEMS16(stri_tim1 + 0x2a);
	RECT_ r;
	r.x = (s16)(x + stri_sign_cells[2 * i]);
	r.y = (s16)(y + stri_sign_cells[2 * i + 1]);
	r.w = 16;
	r.h = 24;
	MoveImage(&r, x + 8, y + 0x40);
	stri_sign_cell = (u8)i;
}

/* STRI@0x801e2654 stri_frame — the frame function: the sign's cell from the clock (every 128 ticks, three cells), the
 * floor, the drops, then the light retargets when the score tier changed (.claude/docs/decomp/overlay_stages.md "Light writers
 * per stage": 0x801e26c0 for tier 1, 0x801e27e8 otherwise; not reconstructed here) and light_anim_update */
void stri_frame(void)
{
	const u32 t = game_ticks >> 7;
	stri_sign_show(t % 3);
	stri_floor();
	stri_drops();
	/* score_tier != score_tier_prev: the retarget copies (60 frames) */
	light_anim_update();
}

/* ---- KITY (stage 7) ------------------------------------------------------------------------------------------------- */

#define kity_tim2         0x8005898cu          /* KITY's TIM descriptor 2 (the array at 0x8005892c): CLUT x / y at +0x20 / +0x22 */
#define kity_clut_rows    ((const u8 *)(uintptr_t)0x801e4aec)   /* u8 a step: the CLUT row shown, from TIM 2's CLUT origin */
#define kity_clut_cur     MEM8(0x801e4c34)     /* the step last copied; 0xff from the setup (0x801e48b8) */

extern void kity_floor(void);           /* 0x801e1a58 */
extern void kity_lasers_init(void);     /* 0x801e1d5c */
extern s32 kity_setup_rest(void *arg);  /* 0x801e2cc0: not read */

/* KITY@0x801e182c kity_clut_show — TIM 2's live CLUT row 4 shows step `i`: the 16 x 1 rect at its CLUT origin plus
 * (0, rows[i]) copied to the CLUT origin plus (0, 4), unless it is the step shown */
void kity_clut_show(u32 i)
{
	if (kity_clut_cur == (u8)i) return;
	const s16 x = MEMS16(kity_tim2 + 0x20), y = MEMS16(kity_tim2 + 0x22);
	RECT_ r;
	r.x = x;
	r.y = (s16)(y + kity_clut_rows[i]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, x, y + 4);
	kity_clut_cur = (u8)i;
}

/* KITY@0x801e303c kity_frame — the frame function's VRAM slice: after the floor, the palette step from the clock (the
 * divisions by 1200 and 300 are reciprocal multiplications, 0x1b4e81b5 with srl 7 / srl 5): in each 300-tick phase of a
 * 1200-tick period the phase's row for 271 ticks, then step 0 (the flash). Then the billboards, the two bands, the lasers,
 * the light retargets and light_anim_update (.claude/docs/decomp/overlay_stages.md "KITY"), not reconstructed here. */
void kity_frame(void)
{
	kity_floor();
	const u32 m = game_ticks % 1200, k = m / 300;
	kity_clut_show(m - 300 * k < 271 ? k + 1 : 0);
}

/* KITY@0x801e4874 kity_setup — the setup's VRAM slice: no step shown yet (the rest: the stage's lights, 0x801e2cc0, whose
 * result it returns, and the lasers' state cleared) */
s32 kity_setup(void *arg)
{
	const s32 v = kity_setup_rest(arg);
	kity_clut_cur = 0xff;
	kity_lasers_init();
	return v;
}

/* ---- HIRO (stage 8) ------------------------------------------------------------------------------------------------- */

#define hiro_tims         0x80058b0cu          /* HIRO's TIM descriptors (0x80058fec[8]) */
#define HIRO_CLUT_X(k)    MEMS16(hiro_tims + 0x30u * (k) + 0x20)
#define HIRO_CLUT_Y(k)    MEMS16(hiro_tims + 0x30u * (k) + 0x22)
#define hiro_flash_rows   ((const u8 *)(uintptr_t)0x801e46a4)   /* u8[4]: TIM 0's source row by step (step 0 the flash) */
#define hiro_band_rows    ((const u8 *)(uintptr_t)0x801e46a8)   /* u8[7]: TIM 3's source row by band index */
#define hiro_flash_last   MEM8(0x801e472f)     /* the flash step last copied; 0xff from the setup */
#define hiro_band_last    ((volatile u8 *)(uintptr_t)0x801e4730)   /* u8[2]: the band indices last copied; 0xff */

/* HIRO@0x801e3fc0 hiro_palettes — (inline in hiro_frame, after the floor's draw and the screen) three CLUT rows chosen by
 * the clock, each copied only when its choice differs from the last one copied */
static void hiro_palettes(void)
{
	RECT_ r;
	const u32 m = game_ticks % 900;
	const u32 i = m % 300 < 271 ? m / 300 + 1 : 0;
	if (hiro_flash_last != (u8)i) {
		r.x = HIRO_CLUT_X(0);
		r.y = (s16)(HIRO_CLUT_Y(0) + hiro_flash_rows[i]);
		r.w = 16;
		r.h = 1;
		MoveImage(&r, HIRO_CLUT_X(0), HIRO_CLUT_Y(0) + 5);
		hiro_flash_last = (u8)i;
	}
	const u32 k = (game_ticks >> 5) % 6;
	for (u32 j = 0; j < 2; j++) {
		if (hiro_band_last[j] == (u8)(k + j)) continue;
		r.x = HIRO_CLUT_X(3);
		r.y = (s16)(HIRO_CLUT_Y(3) + hiro_band_rows[k + j]);
		r.w = 16;
		r.h = 1;
		MoveImage(&r, HIRO_CLUT_X(1), HIRO_CLUT_Y(1) + 14 + (s32)j);
		hiro_band_last[j] = (u8)(k + j);
	}
}

/* HIRO@0x801e3bcc hiro_frame — the frame function's VRAM slice: the stage's matrices, the floor pattern, the cone (tier
 * 2), the glints, the ball, the floor's draw and the screen come first ("HIRO's per-frame"; none writes VRAM), then the
 * palettes, then the lens flare */
void hiro_frame(void)
{
	hiro_palettes();
}

/* HIRO@0x801e43a8 hiro_setup — the setup's VRAM slice: the three choices to none (then the floor build, the screen, the
 * floor pattern, the light matrix into the dancer blocks, the screen's corners) */
void hiro_setup(void)
{
	hiro_flash_last = 0xff;
	hiro_band_last[0] = 0xff;
	hiro_band_last[1] = 0xff;
}

/* ---- KAPO (stage 10) ------------------------------------------------------------------------------------------------ */

#define kapo_tim1         0x80058d1cu          /* KAPO's TIM descriptor 1 (the array at 0x80058cec): CLUT x / y at +0x20 / +0x22 */
#define kapo_bank_rows    ((const u8 *)(uintptr_t)0x801e4694)   /* u8 a state: the CLUT row shown, 0 open, 1 shut */
#define kapo_door_angle   MEMS16(0x801e4748)   /* the doors' swing, 0 .. 0x320; 0 from the setup */
#define kapo_bank_shown   MEM8(0x801e474c)     /* the state last copied; 0xff from the setup (0x801e444c) */

extern void kapo_panels_swing(s32 speed);   /* 0x801e2d68 ("KAPO's panels") */

/* KAPO@0x801e2cc4 kapo_bank_show — TIM 1's row 1 shows state `i`: the 16 x 1 rect at its CLUT origin plus (0, rows[i])
 * copied to the CLUT origin plus (0, 1), unless it is the state shown */
void kapo_bank_show(u32 i)
{
	if (kapo_bank_shown == i) return;
	const s16 x = MEMS16(kapo_tim1 + 0x20), y = MEMS16(kapo_tim1 + 0x22);
	RECT_ r;
	r.x = x;
	r.y = (s16)(y + kapo_bank_rows[i]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, x, y + 1);
	kapo_bank_shown = (u8)i;
}

/* KAPO@0x801e2f34 kapo_frame — the frame function's VRAM slice (no argument): the doors swing (speed 8 on the frame the
 * tier changes to 2, with the light set and the sky picked by the beat count), the sky is drawn while they are open, then
 * the row shows whether they are; then 0x801e2858, the beams, light_anim_update and the clear word */
void kapo_frame(void)
{
	/* score_tier changed to 2: kapo_panels_swing(8) and the retarget copies; else kapo_panels_swing(0) */
	/* kapo_door_angle != 0: the sky behind the doors ("KAPO's sky behind the doors") */
	kapo_bank_show(kapo_door_angle == 0 ? 1 : 0);
}

/* ---- ROBO (stage 11) ------------------------------------------------------------------------------------------------ */

#define robo_tims         0x80058e3cu          /* ROBO's TIM descriptors (0x80058fec[11]) */
#define ROBO_TIM(n)       (robo_tims + 0x30u * (u32)(n))
#define robo_row0_src     ((const u8 *)(uintptr_t)0x801e5b54)   /* u8[4]: TIM 1's source row by step */
#define robo_row0_cur     MEM8(0x801e5ef4)     /* the step last copied; 0xff from the setup */
#define robo_bot_pal      ((volatile u8 *)(uintptr_t)0x801e5f04)   /* u8[12] by palette row: the state last copied; 0xff */

/* ROBO@0x801e1860 robo_row0_show — TIM 1's row 0 shows step `i`: the 16 x 1 rect at its CLUT origin plus (0, rows[i])
 * copied to the CLUT origin, unless it is the step shown */
void robo_row0_show(u32 i)
{
	if (robo_row0_cur == i) return;
	const u32 d = ROBO_TIM(1);
	RECT_ r;
	r.x = MEMS16(d + 0x20);
	r.y = (s16)(MEMS16(d + 0x22) + robo_row0_src[i]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, MEMS16(d + 0x20), MEMS16(d + 0x22));
	robo_row0_cur = (u8)i;
}

/* ROBO@0x801e18ec robo_bot_palette — TIM 3's (the robots' page) row `row` takes the same row of TIM 7 - state (the
 * CLUT-only TIMs: 7 for state 0, 6 for state 1), unless that row holds `state` already: the state is kept by row, so
 * robots 0 and 1 (both on row 0) share one */
void robo_bot_palette(u32 row, u32 state)
{
	if (robo_bot_pal[row] == state) return;
	const u32 s = ROBO_TIM(7 - state), d = ROBO_TIM(3);
	RECT_ r;
	r.x = MEMS16(s + 0x20);
	r.y = (s16)(MEMS16(s + 0x22) + (s32)row);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, MEMS16(d + 0x20), MEMS16(d + 0x22) + (s32)row);
	robo_bot_pal[row] = (u8)state;
}

/* ROBO@0x801e4cfc robo_frame — the frame function's VRAM slice: row 0's step from two bits of the clock (game_ticks bit 4,
 * and bit 9 for the second pair of rows), unconditionally; the robots' rows are copied from the robots' code ("ROBO's
 * robots": state 0 at a spawn, 1 when a kind-1 robot starts to spin) */
void robo_frame(void)
{
	const u32 a = game_ticks >> 4;
	robo_row0_show((a & 0x20) ? ((a & 1) | 2) : (a & 1));
}

/* ROBO@0x801e58e8 robo_setup — the setup's VRAM slice: row 0's step and the twelve rows' states to none */
void robo_setup(void)
{
	robo_row0_cur = 0xff;
	for (u32 i = 0; i < 12; i++) robo_bot_pal[i] = 0xff;
}

/* ---- SYOW (stage 5) ------------------------------------------------------------------------------------------------- */

#define pause_flag        MEM8(0x800674fc)
#define beat_gate         MEM32(0x8006875c)    /* bit 0 the beat edge, bit 0x40 free play */
#define frame_dt          MEMS32(0x80077540)

#define syow_tim0         0x800585fcu          /* SYOW's TIM descriptors 0, 1 and 10 (the array 0x80058fec[5]) */
#define syow_tim1         0x8005862cu
#define syow_tim10        0x800587dcu          /* CLUT only */
#define SYOW_CLUT_X(d)    MEMS16((d) + 0x20)
#define SYOW_CLUT_Y(d)    MEMS16((d) + 0x22)

#define syow_neon_a_rows  ((const u8 *)(uintptr_t)0x801e4e70)   /* u8[2]: TIM 10's row for state 0, 1 */
#define syow_neon_b_rows  ((const u8 *)(uintptr_t)0x801e4e74)   /* u8[2]: TIM 0's row for state 0, 1 */
#define syow_neon_bits    ((const u8 *)(uintptr_t)0x801e4e84)   /* u8[16]: the pattern's steps, one bit a row */
#define syow_neon_a_last  MEM8(0x801e5024)     /* the state last copied; 0xff from the setup */
#define syow_neon_b_last  MEM8(0x801e5025)
#define syow_neon_row_last ((volatile u8 *)(uintptr_t)0x801e5028) /* u8[4]; 0xff from the setup (the loop at 0x801e4cd8) */
#define syow_beats        MEMS32(0x801e5ce4)   /* beat edges seen; 0 from the show's init */
#define syow_neon_a       MEM8(0x801e5cf0)     /* 0 from the show's init */
#define syow_neon_b       MEM8(0x801e5cf1)     /* 1 from the show's init (0x801e2050) */
#define syow_neon_step    MEM16(0x801e5cf2)    /* 0; incremented before use, so the first step shown is 1 */
#define syow_neon_a_t     MEMS32(0x801e5cf4)   /* the countdowns, 0 from the show's init */
#define syow_neon_b_t     MEMS32(0x801e5cf8)
#define syow_neon_step_t  MEMS32(0x801e5cfc)

/* SYOW@0x801e1844 syow_neon_a_show — toggle A: TIM 10's row a_rows[s] over TIM 0's row 10, unless s is the state copied */
void syow_neon_a_show(u32 s)
{
	if (syow_neon_a_last == s) return;
	RECT_ r;
	r.x = SYOW_CLUT_X(syow_tim10);
	r.y = (s16)(SYOW_CLUT_Y(syow_tim10) + syow_neon_a_rows[s]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, SYOW_CLUT_X(syow_tim0), SYOW_CLUT_Y(syow_tim0) + 10);
	syow_neon_a_last = (u8)s;
}

/* SYOW@0x801e18d0 syow_neon_b_show — toggle B: TIM 0's row b_rows[s] over its own row 9 */
void syow_neon_b_show(u32 s)
{
	if (syow_neon_b_last == s) return;
	RECT_ r;
	r.x = SYOW_CLUT_X(syow_tim0);
	r.y = (s16)(SYOW_CLUT_Y(syow_tim0) + syow_neon_b_rows[s]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, SYOW_CLUT_X(syow_tim0), SYOW_CLUT_Y(syow_tim0) + 9);
	syow_neon_b_last = (u8)s;
}

/* SYOW@0x801e1960 syow_neon_row_show — pattern row i (0..3): TIM 10's row i (on) or i + 4 (off) over TIM 1's row i + 2 */
void syow_neon_row_show(u32 i, u32 on)
{
	if (syow_neon_row_last[i] == on) return;
	RECT_ r;
	r.x = SYOW_CLUT_X(syow_tim10);
	r.y = (s16)(SYOW_CLUT_Y(syow_tim10) + (s32)(i + ((on ^ 1) << 2)));
	r.w = 16;
	r.h = 1;
	MoveImage(&r, SYOW_CLUT_X(syow_tim1), SYOW_CLUT_Y(syow_tim1) + (s32)i + 2);
	syow_neon_row_last[i] = (u8)on;
}

static void syow_neon_step_rows(void)
{
	syow_neon_step = (u16)((syow_neon_step + 1) & 0xf);
	for (u32 i = 0; i < 4; i++) syow_neon_row_show(i, (syow_neon_bits[syow_neon_step] >> i) & 1);
}

/* SYOW@0x801e20d0 syow_show — the show's per-frame, the neon's part (the swing, the bursts, the confetti, the sparks and
 * the puppet are "SYOW's show"): the beat counted first; nothing while paused or frame_dt is 0; before the first beat and
 * in free play the toggles flip on 20-tick countdowns and the pattern steps on a 10-tick one, else every beat edge flips
 * both and steps the pattern, the countdowns left alone */
void syow_show(void)
{
	const u32 g = beat_gate;
	if (g & 1) syow_beats++;
	if (pause_flag || !frame_dt) return;
	if ((g & 0x40) || syow_beats == 0) {
		if ((syow_neon_a_t -= frame_dt) <= 0) { syow_neon_a ^= 1; syow_neon_a_show(syow_neon_a); syow_neon_a_t = 0x14; }
		if ((syow_neon_b_t -= frame_dt) <= 0) { syow_neon_b ^= 1; syow_neon_b_show(syow_neon_b); syow_neon_b_t = 0x14; }
		if ((syow_neon_step_t -= frame_dt) <= 0) { syow_neon_step_rows(); syow_neon_step_t = 10; }
	} else if (g & 1) {
		syow_neon_a ^= 1; syow_neon_a_show(syow_neon_a);
		syow_neon_b ^= 1; syow_neon_b_show(syow_neon_b);
		syow_neon_step_rows();
	}
}

/* ---- KERY (stage 4) ------------------------------------------------------------------------------------------------- */

#define kery_tim1         0x8005853cu          /* KERY's TIM descriptor 1 (the array at 0x8005850c): the TIM swapped over */
#define kery_swap_shown   MEM8(0x801e3aa0)     /* the source last copied; 0xff from the setup (0x801e3620) */
#define kery_spin_rate    MEM16(0x801e3aa4)    /* 0 from the setup (0x801e3618) */
#define kery_score_tier   (*(volatile s8 *)(uintptr_t)0x8006876c)

/* KERY@0x801e182c kery_tim_swap — TIM 1 shows source n (TIM descriptor n + 2): its image's first 0x40 x 0xc0 halfwords,
 * the 0x20 x 0x40 below them and CLUT rows 0..13 copied over TIM 1's, unless n is the source shown */
void kery_tim_swap(u32 n)
{
	if (kery_swap_shown == n) return;
	const u32 src = kery_tim1 + 0x30 + n * 0x30;
	const s16 dx = MEMS16(kery_tim1 + 0x28), dy = MEMS16(kery_tim1 + 0x2a);
	RECT_ r;
	r.x = MEMS16(src + 0x28);
	r.y = MEMS16(src + 0x2a);
	r.w = 0x40;
	r.h = 0xc0;
	MoveImage(&r, dx, dy);
	r.x = MEMS16(src + 0x28);
	r.y = (s16)(MEMS16(src + 0x2a) + 0xc0);
	r.w = 0x20;
	r.h = 0x40;
	MoveImage(&r, dx, dy + 0xc0);
	r.x = MEMS16(src + 0x20);
	r.y = MEMS16(src + 0x22);
	r.w = 0x10;
	r.h = 0xe;
	MoveImage(&r, MEMS16(kery_tim1 + 0x20), MEMS16(kery_tim1 + 0x22));
	kery_swap_shown = (u8)n;
}

/* KERY@0x801e2298 kery_frame — the frame function's VRAM slice: at tier 2 or above the spin's rate climbs one a frame to
 * 0x800 (never reset), then the swap by it; then the spin of the lights and the ring of six, the floor, the bottle, the
 * light retargets and light_anim_update ("KERY's carousel", "Light writers per stage") */
void kery_frame(void)
{
	if (kery_score_tier >= 2 && kery_spin_rate < 0x800) kery_spin_rate++;
	kery_tim_swap(kery_spin_rate >= 0x80);
}

/* ---- GAS (stage 9) -------------------------------------------------------------------------------------------------- */

#define gas_tim(k)        (0x80058c2cu + 0x30u * (k))   /* GAS's TIM descriptors (0x80058fec[9]) */
#define gas_beat_counter  MEMS16(0x80068498)
#define gas_pictures      ((const u8 *)(uintptr_t)0x801e54b4)   /* u8 x, y a picture, five: halfwords from TIM 2's image origin */
#define gas_picture_rows  ((const u8 *)(uintptr_t)0x801e54c0)   /* u8 TIM 2's CLUT row a picture */
#define gas_row4_rows     ((const u8 *)(uintptr_t)0x801e5554)   /* u8[5] TIM 1's rows shown in its row 4 */
#define gas_row5_rows     ((const u8 *)(uintptr_t)0x801e555c)   /* u8[2] TIM 1's rows shown in its row 5 */
#define gas_row4_cur      MEM8(0x801e55d0)
#define gas_row4_shown    MEM8(0x801e55d1)     /* 0xff from the setup */
#define gas_row5_cur      MEM8(0x801e55d2)
#define gas_row5_shown    MEM8(0x801e55d3)     /* 0xff from the setup */
#define gas_panel_count   MEM8(0x801e55d4)     /* the picture; 0 from the setup (0x801e4634) */
#define gas_panel_mode    MEM8(0x801e55d5)
#define gas_panel_shown   MEM8(0x801e55d6)     /* 0xff from the setup */

/* GAS@0x801e1880 gas_panel_show — the panel shows picture k: TIM 2's 10 x 52 halfword block at its image origin plus the
 * picture's (x, y) onto TIM 0's image at (0x35, 0x74), then TIM 2's CLUT row rows[k] over TIM 0's row 3; nothing when k
 * is the picture shown */
void gas_panel_show(u32 k)
{
	if (gas_panel_shown == k) return;
	RECT_ r;
	r.x = (s16)(MEMS16(gas_tim(2) + 0x28) + gas_pictures[2 * k]);
	r.y = (s16)(MEMS16(gas_tim(2) + 0x2a) + gas_pictures[2 * k + 1]);
	r.w = 10;
	r.h = 0x34;
	MoveImage(&r, MEMS16(gas_tim(0) + 0x28) + 0x35, MEMS16(gas_tim(0) + 0x2a) + 0x74);
	r.x = MEMS16(gas_tim(2) + 0x20);
	r.y = (s16)(MEMS16(gas_tim(2) + 0x22) + gas_picture_rows[k]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, MEMS16(gas_tim(0) + 0x20), MEMS16(gas_tim(0) + 0x22) + 3);
	gas_panel_shown = (u8)k;
}

/* GAS@0x801e1f90 gas_row4_show — TIM 1's row row4_rows[row4_cur] over its row 4, unless that index is the one copied */
void gas_row4_show(void)
{
	if (gas_row4_shown == gas_row4_cur) return;
	RECT_ r;
	r.x = MEMS16(gas_tim(1) + 0x20);
	r.y = (s16)(MEMS16(gas_tim(1) + 0x22) + gas_row4_rows[gas_row4_cur]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, MEMS16(gas_tim(1) + 0x20), MEMS16(gas_tim(1) + 0x22) + 4);
	gas_row4_shown = gas_row4_cur;
}

/* GAS@0x801e2034 gas_row5_show — the same for row 5 from row5_rows[row5_cur] */
void gas_row5_show(void)
{
	if (gas_row5_shown == gas_row5_cur) return;
	RECT_ r;
	r.x = MEMS16(gas_tim(1) + 0x20);
	r.y = (s16)(MEMS16(gas_tim(1) + 0x22) + gas_row5_rows[gas_row5_cur]);
	r.w = 16;
	r.h = 1;
	MoveImage(&r, MEMS16(gas_tim(1) + 0x20), MEMS16(gas_tim(1) + 0x22) + 5);
	gas_row5_shown = gas_row5_cur;
}

/* GAS@0x801e2340 gas_frame — the frame function's VRAM slice: the panel by the beats passed modulo 16 (C's truncated
 * remainder: a negative one is not below 7), then after the beams, the container show and the floor, TIM 1's rows by the
 * clock; the steam last ("GAS's spotlight", "GAS's container show", "GAS's steam") */
void gas_frame(void)
{
	const s32 b = gas_beat_counter % 16;
	gas_panel_mode = (u32)b < 7 ? 0 : (b == 7 || b == 15) ? 2 : 1;
	if (gas_panel_mode == 2) {
		gas_panel_count = (u8)(gas_panel_count + 1);
		if (gas_panel_count >= 5) gas_panel_count = 2;
	} else {
		gas_panel_count = gas_panel_mode;
	}
	gas_panel_show(gas_panel_count);
	const u32 t = game_ticks >> 6;
	gas_row5_cur = (u8)(t & 1);
	gas_row4_cur = (u8)(t % 5);
	gas_row4_show();
	gas_row5_show();
}

/* ---- HAM (stage 3) -------------------------------------------------------------------------------------------------- */

#define ham_tim0          0x800582fcu          /* HAM's TIM descriptors 0, 1 and 6 (the array 0x80058fec[3]) */
#define ham_tim1          0x8005832cu
#define ham_tim6          0x8005841cu          /* CLUT only */
#define ham_digit_want    ((volatile u8 *)(uintptr_t)0x801e46dc)   /* u8[2][4] the digits wanted; 0 from the setup */
#define ham_digit_shown   ((volatile u8 *)(uintptr_t)0x801e46e4)   /* u8[2][4] the digits in the texture; 0 from the setup */
#define ham_lamp_want     ((volatile u8 *)(uintptr_t)0x801e46ec)   /* u8[4] row i lit; 0 from the setup */
#define ham_lamp_shown    ((volatile u8 *)(uintptr_t)0x801e46f0)   /* u8[4] row i as copied; 0 from the setup */
#define ham_digit_patterns ((const u8 *)(uintptr_t)0x801e3f90)    /* u8[4][4] the fixed patterns */
#define ham_digit_fixed   MEM32(0x801e3fa0)    /* 1 once this window's patterns are drawn; the setup does not write it */
#define game_ticks_lo     MEM8(0x80077534)     /* game_ticks' low byte (lbu) */

extern s32 rand_(void);                 /* 0x80050250 */

/* HAM@0x801e1f30 ham_digits_show — every digit whose wanted value differs from the shown one: the 2 x 10 halfword glyph at
 * (0x1a + 2 d, 0x10) of TIM 1's image copied to (0x1c + 2 column + 0xc row, 3) of it */
void ham_digits_show(void)
{
	for (u32 r = 0; r < 2; r++)
		for (u32 c = 0; c < 4; c++) {
			const u32 k = 4 * r + c;
			if (ham_digit_shown[k] == ham_digit_want[k]) continue;
			const s16 x = MEMS16(ham_tim1 + 0x28), y = MEMS16(ham_tim1 + 0x2a);
			RECT_ src;
			src.x = (s16)(x + 0x1a + 2 * ham_digit_want[k]);
			src.y = (s16)(y + 0x10);
			src.w = 2;
			src.h = 10;
			MoveImage(&src, x + 0x1c + 2 * (s32)c + 0xc * (s32)r, y + 3);
			ham_digit_shown[k] = ham_digit_want[k];
		}
}

/* HAM@0x801e2058 ham_lamps_show — every CLUT row i (0..3) of TIM 0 whose lit state changed: row 7 + i takes TIM 6's row i
 * when lit, TIM 0's own row 11 + i when not */
void ham_lamps_show(void)
{
	for (u32 i = 0; i < 4; i++) {
		if (ham_lamp_shown[i] == ham_lamp_want[i]) continue;
		RECT_ src;
		if (ham_lamp_want[i] == 0) {
			src.x = MEMS16(ham_tim0 + 0x20);
			src.y = (s16)(MEMS16(ham_tim0 + 0x22) + 0xb + (s32)i);
		} else {
			src.x = MEMS16(ham_tim6 + 0x20);
			src.y = (s16)(MEMS16(ham_tim6 + 0x22) + (s32)i);
		}
		src.w = 16;
		src.h = 1;
		MoveImage(&src, MEMS16(ham_tim0 + 0x20), MEMS16(ham_tim0 + 0x22) + 7 + (s32)i);
		ham_lamp_shown[i] = ham_lamp_want[i];
	}
}

/* HAM@0x801e21dc ham_frame — the frame function's VRAM slice: after the figure ("HAM's per-frame"), the counter's wanted
 * digits (a fixed pattern a row once in each 256 ticks' first 64, else rand() % 10 every frame) and their copies; after
 * the arms and the stand's billboards, one lamp row lit a 64-tick quarter and the lamps' copies; then the floor, the sky
 * bands, the stack at tier 2 and light_anim_update */
void ham_frame(void)
{
	if ((game_ticks_lo >> 6) == 0) {
		if (!ham_digit_fixed) {
			for (u32 r = 0; r < 2; r++) {
				const u32 pat = (u32)rand_() & 3;
				for (u32 c = 0; c < 4; c++) ham_digit_want[4 * r + c] = ham_digit_patterns[4 * pat + c];
			}
		}
		ham_digit_fixed = 1;
	} else {
		for (u32 k = 0; k < 8; k++) {
			ham_digit_want[k] = (u8)(rand_() % 10);
			if (k == 6) ham_digit_fixed = 0;   /* stored between the 7th and 8th draws */
		}
	}
	ham_digits_show();
	const u32 q = game_ticks_lo >> 6;
	for (u32 i = 0; i < 4; i++) ham_lamp_want[i] = (u8)(q == i);
	ham_lamps_show();
}
