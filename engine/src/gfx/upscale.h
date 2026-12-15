/* upscale.h — TEXTURE UPSCALING: an indexed texture's plane at 2, 3 or 4 times its size, by one of several methods
 * (ADAPTIVE; the others for the debug console's `upscale method`). .claude/docs/engine/SETTINGS.md "Texture upscaling".
 *
 * Every method gives palette indices again: each new texel takes one of the original indices, so the palette rows still
 * cycle and swap and a transparent or STP texel stays one. EDGE, SCALE and MMPX blend no colour: the GPU reads their plane
 * as it reads the original (one texel, one palette entry). ADAPTIVE, SMOOTH and CONTOUR have a filter besides, which the
 * scene's fragment shader runs on the plane at the screen's own resolution, in the draw's palette row (vk/scene.frag
 * FILTER).
 * - ADAPTIVE: one treatment for each kind of picture a texture holds, told apart texel by texel. Between unlike colours,
 *   EDGE's corner cuts (line art, lettering, flat shapes: a stair becomes a line). Between like colours no cut: the filter
 *   runs them into one another (shading, gradients, glows, fur: no posterised bands). A speck among specks (a piece of
 *   a few texels with others close by: the lights of a skyline, noise, small print) and a texel of a dither of two near
 *   colours are left whole, drawn as they are or run into whatever is around them (bust_upscale_detail_blend); the
 *   shapes beside them are cut as anywhere. An edge the art drew smoothed, a texel or two of the mix of two flat colours
 *   between them, is drawn hard through those texels (a rim), where the smoothing put it; a wider run is shading. Two
 *   indices are compared under the palette rows the texture's part is drawn with (bust_texture.row_cells) when those are
 *   known.
 * - EDGE: each texel's corners cut along the edges its neighbourhood draws (the edge-direction rules of the xBR family of
 *   pixel-art scalers), the cut taking the nearer of the two indices across the edge.
 * - SCALE: the EPX rules (Scale2x and Scale3x); 4X is 2X twice.
 * - MMPX: EPX's corner rule guarded so that thin diagonal lines and lone texels stay, and the corners of 2:1 steps
 *   filled, after the ideas of MMPX (McGuire and Gagiu, 2021); 2X, 4X as 2X twice, 3X the 4X plane sampled at 3X.
 * - SMOOTH: EDGE's plane, the filter blending the four new texels around a pixel.
 * - CONTOUR: each new texel takes the class of like colours that weighs most around it, by weights drawn out along the
 *   direction the colours' edges run there (their structure tensor), so that a stepped line is averaged along itself. The
 *   filter draws the new texels' outlines as curves, a pixel's width of them blended, and the original texels' colours
 *   run into one another where they are alike.
 * These are the engine's own implementations of those techniques, not the reference ones.
 *
 * Without row_cells two indices are compared by their colours in every palette row of the texture (the farthest of them),
 * so an edge holds under every row. Texels past an edge wrap, as the shaders wrap them. */
#ifndef BUST_GFX_UPSCALE_H
#define BUST_GFX_UPSCALE_H

#include "../format/texture.h"
#include "../util/bust_a_groove.h"

enum { BUST_UPSCALE_MAX = 4 };

/* The methods. ADAPTIVE is the one TEXTURE UPSCALING uses; the others are the debug console's (`upscale method`), for
 * comparing. */
enum {
	BUST_UPSCALE_ADAPTIVE = 0,
	BUST_UPSCALE_EDGE,
	BUST_UPSCALE_SCALE,
	BUST_UPSCALE_MMPX,
	BUST_UPSCALE_SMOOTH,
	BUST_UPSCALE_CONTOUR,
	BUST_UPSCALE_METHODS
};

/* A method's name ("ADAPTIVE"); NULL for none. */
char const *bust_upscale_name(int method);

/* ADAPTIVE's plane where the texture is `classed` (4-bit art under a back end with the filter): a new texel's index in the
 * low four bits and, above them, how the filter blends it with the original texels around it. */
enum { BUST_UPSCALE_BLEND_SHIFT = 4, BUST_UPSCALE_INDEX_MASK = 15 };
enum {
	BUST_UPSCALE_BLEND_ALIKE = 0,   /* with the colours alike its own: shading and gradients run smooth, an edge stays one */
	BUST_UPSCALE_BLEND_NONE,        /* with none: the texel as it is */
	BUST_UPSCALE_BLEND_ALL          /* with every one of its kind, and they with it: plain bilinear on both sides */
};
/* The most ADAPTIVE scales a dancer's texture by, whatever the scale of the rest (the console's `upscale dancers N`): the
 * setting's own scale unless told less. Under ADAPTIVE the dancers' sheets are scaled and filtered by CONTOUR. */
enum { BUST_UPSCALE_DANCERS = BUST_UPSCALE_MAX };
/* How ADAPTIVE's detail (specks and dither: lights, noise, small print) is drawn: BUST_UPSCALE_BLEND_NONE or _ALL. */
extern int bust_upscale_detail_blend;

/* The fragment shader's filter for a method's plane: none, SMOOTH's or CONTOUR's. */
enum { BUST_UPSCALE_FILTER_NONE = 0, BUST_UPSCALE_FILTER_SMOOTH, BUST_UPSCALE_FILTER_CONTOUR, BUST_UPSCALE_FILTER_ADAPTIVE };
static inline int bust_upscale_filter(int const method)
{
	return method == BUST_UPSCALE_SMOOTH ? BUST_UPSCALE_FILTER_SMOOTH : method == BUST_UPSCALE_CONTOUR ? BUST_UPSCALE_FILTER_CONTOUR
		: method == BUST_UPSCALE_ADAPTIVE ? BUST_UPSCALE_FILTER_ADAPTIVE : BUST_UPSCALE_FILTER_NONE;
}

/* How far (in texels) a change of the plane reaches into the scaled one: a texel's new texels depend on the texels this
 * far around it. EDGE's and CONTOUR's; SCALE and MMPX scale the whole plane again for a rectangle. */
static inline int bust_upscale_reach(int const method) { return method == BUST_UPSCALE_CONTOUR ? 4 : method == BUST_UPSCALE_ADAPTIVE ? 8 : 2; }
/* A texture's: a letter sheet's plane is rounded after CONTOUR, a texel further. */
static inline int bust_upscale_reach_of(bust_texture const *const t) { return bust_upscale_reach(t->method) + (t->scene == BUST_SCENE_TEXT && t->method == BUST_UPSCALE_CONTOUR); }

/* TEXTURE UPSCALING's AUTO: the scale for a 3D frame of w x h, by its shorter side, so that a scaled texel still covers
 * about 1.5 to 2 of its pixels: OFF under 720 lines, 2X under 1080, 3X under 1440, 4X from there; never past `cap` (gfx.h
 * bust_gfx_upscale_cap). */
static inline int bust_upscale_auto(int const w, int const h, int const cap)
{
	int const lines = w < h ? w : h;
	int const s = lines < 720 ? 1 : lines < 1080 ? 2 : lines < 1440 ? 3 : 4;
	return s < cap ? s : cap < 1 ? 1 : cap;
}

/* The texels x, y, w, h of t's index plane (inside it) at scale s (2..BUST_UPSCALE_MAX) by `method`, into out: w * s x h * s
 * indices, rows `stride` bytes apart. False when t is not an indexed texture with a
 * plane, s or the method is out of range, or out of memory. */
bool bust_upscale_rect(bust_texture const *t, int method, int s, int x, int y, int w, int h, u8 *out, size_t stride);

/* ADAPTIVE's new texels of live texels (bust_texture.row_cells BUST_TEX_CELL_LIVE): the texels x, y, w, h each repeated
 * s x s times into out, blended with the colours alike as the filter blends any (BUST_UPSCALE_BLEND_ALIKE). What
 * bust_upscale_rect gives for them, without the scaler. */
void bust_upscale_live(bust_texture const *t, int s, int x, int y, int w, int h, u8 *out, size_t stride);

/* The whole plane at scale s: (w * s) x (h * s) texels, the caller's to free; NULL as bust_upscale_rect fails. */
u8 *bust_upscale_plane(bust_texture const *t, int method, int s);

#endif
