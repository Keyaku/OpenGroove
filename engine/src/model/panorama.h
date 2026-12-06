/* panorama.h — the stage overlays' horizon panorama (.claude/docs/decomp/overlay_stages.md, "The horizon panorama").
 *
 * HEAT, SYOW, HAM, KITY, ROBO and FRIE lay a band of screen-space quads along the horizon (the `panorama` behaviour). The
 * band's basis comes from the camera matrix (0x80061440): three far points projected, their screen directions normalised,
 * the yaw scrolling the band sideways. The band repeats in halves; content is placed in band units (0x100 = one half's
 * width or height) and alternates between an "A" half and a "B" half. The content is a stage script's (its panorama hook,
 * script/stage_script.h; scripts/stages/horizon/).
 */
#ifndef BUST_MODEL_PANORAMA_H
#define BUST_MODEL_PANORAMA_H

#include <stdbool.h>

#include "../util/bust_a_groove.h"
#include "../util/math.h"

enum {
	BUST_PANO_SLOTS = 6,       /* halves i = -4 .. 1 */
	BUST_PANO_MAX_QUADS = 48,
};

typedef struct {
	f32 ox, oy;    /* the half's origin (band (0, 0)) */
	f32 bx, by;    /* the band's x axis: one half's width */
	f32 cx, cy;    /* the band's y axis */
	s32 ydiv;      /* band y units across it: 0x100, ROBO's 0xf0 (0x801e4c28) */
} bust_pano_half;

typedef struct {
	bust_pano_half half[BUST_PANO_SLOTS];
	int first;     /* the index i of half[0] (-4) */
	s32 gate;      /* -((yaw + 0x600) & 0xfff): HAM's per-half cull */
} bust_pano_band;

/* One quad of content (a stage script's panorama hook): band corners (0 1 / 2 3 = top-left, top-right, bottom-left, bottom-right in the overlay's order),
 * the texture slot (bust_pano.tex), the CLUT row and the uvs; tex < 0 is the gouraud backdrop (rgb per corner). */
typedef struct {
	s16 bx[4], by[4];
	f32 bx_frac;     /* the band x's fraction past bx (a scroll drawn between ticks), 0 for the original's whole texels */
	f32 cx[4], cy[4];   /* each corner's own band x / y fraction past bx / by (a list drawn between its last two), 0 else */
	int tex, clut_row;
	u8 u[4], v[4];
	u8 rgb[4][3];
	s16 screen_dy;   /* added to the screen y after the band mapping (KITY's near band) */
	u8 blend;        /* bust_blend: 0 opaque (KAPO's semi-transparent strips: BUST_BLEND_AVG) */
} bust_pano_quad;

/* The band from the camera matrix's rotation rows (4096 units) and translation. `project` maps a camera-space point to
 * screen (the overlay's H = 256 projection). */
typedef void (*bust_pano_project)(s32 const cam_point[3], f32 *sx, f32 *sy, void *user);
/* The band's form: `tall` 0 the y axis is (d2.x / 10, d2.y / 16) with points' y over 0x100 (HEAT, SYOW, KITY); else
 * (d2.x * 8 / 5 * tall >> 12, d2.y * tall >> 12) with points' y over `tall` (ROBO's 0xf0 0x801e4cfc, FRIE's 0xfa
 * 0x801e3584). The yaw scrolls the band by -((yaw + 0x600) & 0xfff) / scroll_div & scroll_mask (2, 0x1ff; KAPO's early
 * sky 4, 0x3ff, the frame function 0x801e2f34). */
typedef struct { s32 tall; int scroll_div; s32 scroll_mask; } bust_pano_form;
#define BUST_PANO_FORM_DEFAULT ((bust_pano_form){ 0, 2, 0x1ff })
void bust_pano_band_build(s16 const rot[3][3], s32 const trans[3], int dist, bust_pano_form form, bust_pano_project project,
	void *user, bust_pano_band *out);

/* The TIM slots a stage's content uses: `clut_tim` gives the palette (a CLUT-only TIM draws the pixels of the TIM that holds
 * its VRAM place); -1 - n a custom stage's image n (script/custom_stage.h). */
typedef struct { int clut_tim; } bust_pano_tex;

/* A stage's panorama (data/stages [module] name = panorama): its bands far to near (`dist` the far points' multiple of the unit forward, 4 and 3 without the
 * parameter; `band` each layer's form's `tall`, 0 the standard form); the texture slots; drawn only once the video wall has a lit tile (`after_wall`);
 * the yaw window that culls halves ({ step, base, span }). */
typedef struct {
	int layers, dist[2];
	bust_pano_form form[2];
	bust_pano_tex tex[8];
	int ntex;
	bool wait_lit;
	bool by_index;   /* the content is asked per half index & 3 (KAPO), not per parity */
	bool yaw_window;
	s32 yaw_step, yaw_base, yaw_span;
} bust_pano_def;

/* The stage's panorama; false when it has none. */
bool bust_pano_def_for(char const *code, bust_pano_def *out);

/* Whether half `k` (0..5) of the band is drawn: always, except inside a yaw window. */
bool bust_pano_half_visible(bust_pano_def const *d, bust_pano_band const *band, int k);

/* A band point: half `h`, band coordinates (x, y), truncated as the overlay's 0x801e3a24 / 0x801e3558. */
void bust_pano_point(bust_pano_half const *h, s32 x, s32 y, f32 *sx, f32 *sy);

/* The frame counter the panorama's content and the dancers' dangling pieces read (0x80077534). */
typedef struct {
	u32 ticks;
} bust_pano_state;

#endif
