/* ff_place.h — a corner's place on a chip's screen under the fixed-function pipeline (ff.h), for a driver whose chip
 * takes a place as a float: on the rasteriser's steps as the software path rounds it, so a frame the chip draws a pixel a
 * pixel has the software path's edges. .claude/docs/engine/ARCHITECTURE.md "The fixed-function pipeline", a corner's place.
 */
#ifndef BUST_GFX_FF_PLACE_H
#define BUST_GFX_FF_PLACE_H

#include "../util/bust_a_groove.h"

enum {
	BUST_FF_SUB = 16,              /* the rasteriser's steps a pixel (gfx.c GFX_SUB) */
	BUST_FF_PLACES_FROM = -256,    /* the whole pixels of a drawing space whose place is kept: these, each way */
	BUST_FF_PLACES = 1024
};

/* A coordinate of the frame on the screen: on the rasteriser's steps as the software path rounds it (gfx.c raster_tri),
 * then moved by whole steps (the frame's place). `scale`: steps a pixel of the frame; `off`: in steps. */
static inline f32 bust_ff_place(f32 const c, f32 const scale, s32 const off)
{
	f32 const f = c * scale + 0.5f;
	s32 i = (s32)f;
	i -= (f32)i > f;   /* the floor */
	return (f32)(i + off) * (1.0f / (f32)BUST_FF_SUB);
}

/* A drawing space's whole pixels (from BUST_FF_PLACES_FROM) on the screen, across and down (bust_ff_place of the pixel's
 * place in the frame), and what they were worked out for: the space's scale to the frame's pixels, the frame's to the
 * steps, its place. A mesh's corners are on such pixels (bust_ff_wvtx), a few hundred distinct ones a frame. */
typedef struct {
	f32 x[BUST_FF_PLACES], y[BUST_FF_PLACES];
	f32 wx, wy, sx, sy;
	s32 ox, oy;
	bool made;
} bust_ff_places;

/* The places for the drawing space's scale (wx, wy) and the frame's scale and place: made again when those change. */
static inline void bust_ff_places_for(bust_ff_places *const p, f32 const wx, f32 const wy, f32 const sx, f32 const sy, s32 const ox, s32 const oy)
{
	if (p->made && p->wx == wx && p->wy == wy && p->sx == sx && p->sy == sy && p->ox == ox && p->oy == oy) {
		return;
	}
	for (int i = 0; i < BUST_FF_PLACES; i++) {
		p->x[i] = bust_ff_place((f32)(i + BUST_FF_PLACES_FROM) * wx, sx, ox);
		p->y[i] = bust_ff_place((f32)(i + BUST_FF_PLACES_FROM) * wy, sy, oy);
	}
	p->wx = wx; p->wy = wy; p->sx = sx; p->sy = sy; p->ox = ox; p->oy = oy;
	p->made = true;
}

/* The whole pixel x of the space across the screen, and y down it: read where it is kept, worked out past that. */
static inline f32 bust_ff_places_x(bust_ff_places const *const p, s32 const x)
{
	u32 const i = (u32)(x - BUST_FF_PLACES_FROM);
	return i < BUST_FF_PLACES ? p->x[i] : bust_ff_place((f32)x * p->wx, p->sx, p->ox);
}

static inline f32 bust_ff_places_y(bust_ff_places const *const p, s32 const y)
{
	u32 const i = (u32)(y - BUST_FF_PLACES_FROM);
	return i < BUST_FF_PLACES ? p->y[i] : bust_ff_place((f32)y * p->wy, p->sy, p->oy);
}

#endif
