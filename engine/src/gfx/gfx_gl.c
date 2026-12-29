/* gfx_gl.c — the OpenGL 3.3 core / OpenGL ES 3.0 / OpenGL ES 2.0 back end (which one is the context's: bust_gl_create
 * asks it). See gfx_gl.h for the rules it follows. */

#include "gfx_gl.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fx_lib_glsl.h"
#include "gl_api.h"
#include "gpu_draw.h"
#include "upscale.h"
#include "filter_glsl.h"
#include "mesh_glsl.h"

/* ── shaders ───────────────────────────────────────────────────────────────── */

/* GLSL 3.30 core on a desktop context, GLSL ES 3.00 on an ES one (a Raspberry Pi 4's V3D, any driver without
 * desktop 3.3): the same shaders, ES needing the precisions. The header is put in front at compile time. */
static char const *const glsl_header_es = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp usampler2D;\n";
static char const *const glsl_header_core = "#version 330 core\n#define BUST_FILTERS 1\n";

static char const *scene_vs =
	"layout(location = 0) in vec3 aPos;\n"     /* x, y in framebuffer pixels; z = depth 0..1 */
	"layout(location = 1) in vec2 aUV;\n"
	"layout(location = 2) in float aRow;\n"
	"layout(location = 3) in vec4 aCol;\n"
	"layout(location = 4) in float aW;\n"      /* the view distance for a perspective-correct polygon, else 0 */      /* a = 1 for a shaded primitive, 0 for a flat one */
	"layout(location = 5) in uvec4 aTex;\n"    /* the texture's place: x, y in its texture (the atlas, or 0, 0), w, h */
	"layout(location = 6) in uvec4 aPal;\n"    /* the palette's first row, its rows, the mode (0 flat, 1 indexed, 2 direct) */
	"uniform vec2 uSize;\n"                     /* the framebuffer's size */
	"uniform int uPass;\n"                      /* 0 all texels, 1 only STP-clear (opaque), 2 only STP-set (blended) */
	"out vec2 vUV;\n"
	"out vec3 vCol;\n"
	"flat out vec4 vTexF;\n"                    /* the texture's place in its plane (x, y) and its size (w, h) */
	"flat out vec4 vPalF;\n"                    /* 1 / w, 1 / h, the palette row's line in the palette texture, 1 shaded */
	"flat out vec2 vKill;\n"                    /* a texel is drawn with its alpha from the first to the second */
	"flat out float vScene;\n"                  /* the 3D scene's part (gfx.h bust_gfx_part), 0 off it: a shader effect's fx_part */
	"out float vLight;\n"                       /* the corner's light alone (gfx.h bust_poly.light): a shader effect's fx_light */
	"flat out float vMark;\n"                  /* the frame's alpha under a shade stage: the part's mark, 0.5 off the scene */
	/* a shader effect's vertex stage (bust_gl_set_effect splices its uniforms, the library and its code in at the marker) */
	"#ifdef FX_VERTEX\n"
	"float fx_part;\n"
	"#ifdef FX_VARY\n"
	"out vec4 vFx;\n"                          /* the vertex stage's own values: the shade stage's fx_v */
	"#define fx_v vFx\n"
	"#endif\n"
	"//@FX@\n"
	"#endif\n"
	"void main() {\n"
	/* Pixel y runs down; NDC y runs up. Vertices sit on integer pixel
	 * corners, so the rasteriser's pixel centres fall on +0.5 as in the
	 * software path. w stays 1: the interpolation is affine. */
	"\tvec3 ndc = vec3(aPos.x / uSize.x * 2.0 - 1.0, 1.0 - aPos.y / uSize.y * 2.0,\n"
	"\t\taPos.z * 2.0 - 1.0);\n"
	/* With a distance, the clip-space w is that distance and x, y, z are
	 * scaled by it: the divide gives the same screen position and depth, and
	 * the varyings (texture coordinates, colour) are interpolated
	 * perspective-correct. With none, w = 1 and the mapping is affine. */
	"\tfloat w = aW > 0.0 ? aW : 1.0;\n"
	/* A palette row its texture does not have draws nothing: every corner at one point outside the picture. */
	"\tint row = int(aRow + 0.5);\n"
	"\tgl_Position = aPal.z != 2u && row >= int(aPal.y) ? vec4(2.0, 2.0, 2.0, 1.0) : vec4(ndc * w, w);\n"
	"\tvCol = aCol.rgb;\n"
	/* What a polygon's fragments share is worked out here, once a corner, not once a pixel: the texture's place and
	 * size as floats, the size's reciprocal (the texel's wrap), the palette row's line, and the alphas this pass draws.
	 * The alpha carries the STP bit (0 transparent, 0.5 STP clear, 1 STP set): every texel but the transparent, the
	 * STP-clear ones alone, or the STP-set ones alone (an 8-bit alpha over 0.75 is over 191.5 / 255). */
	/* TEXTURE UPSCALING: an indexed texture held at s times its size has s - 1 in its width's bits 13 and 14
	 * (gpu_draw.h BUST_GPU_SCALE_SHIFT), and bit 15 where its method has a filter; its texels are then the scaled plane's */
	"\tuint scale = aPal.z == 1u ? ((aTex.z >> 13u) & 3u) + 1u : 1u;\n"
	/* its plane has a filter: twice its scale, and 16 more where the filter is CONTOUR's (the height's top bit) */
	"\tfloat filtered = aPal.z == 1u && aTex.z >= 0x8000u ? 2.0 * float(scale) + (aTex.w >= 0x8000u ? 16.0 : 0.0) : 0.0;\n"
	"\tuvec2 size = (aPal.z == 1u ? aTex.zw & uvec2(0x1fffu, 0x7fffu) : aTex.zw) * scale;\n"
	"\tvUV = aUV * float(scale);\n"
	"\tvTexF = vec4(vec2(aTex.xy), vec2(size));\n"
	"\tvPalF = vec4(1.0 / vec2(max(size, uvec2(1u))), float(int(aPal.x) + row), floor(aCol.a + 0.5) + filtered);\n"
	"\tvKill = uPass == 2 ? vec2(191.5 / 255.0, 2.0) : vec2(0.25, uPass == 1 ? 0.75 : 2.0);\n"
	"\tvScene = float(aPal.w & 255u);\n"
	"\tvLight = float(aPal.w >> 8u);\n"
	/* the alpha marks the scene's pixels and their part for a post stage's fx_scene and fx_part: (192 + 4 x part) / 255 on
	 * the scene's (over 0.75, as an STP-set texel's), 0.5 on the others' */
	"\tvMark = vScene != 0.0 ? (192.0 + 4.0 * vScene) * (1.0 / 255.0) : 0.5;\n"
	/* the vertex stage, on the 3D scene's corners: the Gouraud colour 0..255 and the light alone (-1 none), both of which it
	 * may change; the light then goes on as it is, the shade stage's fx_light */
	"#ifdef FX_VERTEX\n"
	"#ifdef FX_VARY\n"
	"\tvFx = vec4(0.0);\n"
	"#endif\n"
	"\tfloat light = vLight < 0.5 ? -1.0 : (vLight - 1.0) * (1.0 / 64.0);\n"
	"\tif (vScene != 0.0) {\n"
	"\t\tfx_part = vScene;\n"
	"\t\tvec3 shade = vCol * 255.0;\n"
	"\t\tfx_vertex(shade, light);\n"
	"\t\tvCol = clamp(shade, 0.0, 255.0) * (1.0 / 255.0);\n"
	"\t}\n"
	"\tvLight = light;\n"
	"#endif\n"
	"}\n";

/* The scene's fragment shader, compiled in four variants (the defines go in front, scene_defines): DIRECT 0 reads a
 * palette texture (the index plane, then the palette row), DIRECT 1 a direct-colour one; PS1 1 adds the console's 15-bit
 * colour and dither. A variant has no branch on the texture's kind: a GPU that runs both sides of a branch (the small
 * tile-based ones, a software GL) would read three textures a pixel. An untextured polygon draws through DIRECT 0 too,
 * reading the atlas's one neutral texel (atlas_reserve_flat: 128, the value the modulation leaves a colour at). */
static char const *scene_fs =
	"in vec2 vUV;\n"
	"in vec3 vCol;\n"
	"flat in vec4 vTexF;\n"
	"flat in vec4 vPalF;\n"
	"flat in vec2 vKill;\n"
	"#ifndef FX_SHADE\n"
	"flat in float vScene;\n"   /* under a shade stage, declared ahead of the effect's code (bust_gl_set_effect) */
	"#else\n"
	"flat in float vMark;\n"
	"#endif\n"
	"uniform int uDither;\n"
	"uniform vec2 uSize;\n"
	"uniform usampler2D uIndex;\n"
	"uniform sampler2D uPal;\n"
	"uniform sampler2D uDirect;\n"
	"out vec4 outColor;\n"
	"const float DITHER[16] = float[16](-4.0, 0.0, -3.0, 1.0, 2.0, -2.0, 3.0, -1.0, -3.0, 1.0, -4.0, 0.0, 3.0, -1.0, 2.0, -2.0);\n"
	"#ifdef BUST_FILTERS\n"
	"uniform int uFilter;\n"   /* upscale.h BUST_UPSCALE_FILTER_* */
	"uniform int uCover;\n"    /* a layer's draw over the picture: the lettering's share of each pixel goes out as the alpha (scene.frag COVER) */
	BUST_FILTER_GLSL
	"#endif\n"
	"void main() {\n"
	/* The Gouraud colour, rounded to 8 bits as the GPU does. */
	"\tvec3 sh = floor(vCol * 255.0 + 0.5);\n"
	/* The texel, wrapped into the texture: in floats (an integer modulo is a divide the small GPUs emulate), with the
	 * size's reciprocal from the vertex shader. The quotient is taken half a texel in: a whole texel over a whole size
	 * is then at least half a size's reciprocal from a whole number, far more than the reciprocal's rounding moves it,
	 * so its floor is the exact one and nothing is left to set right (two selects a pixel did that before: a fifth of
	 * the scene's fragment time on a tile-based phone GPU). No test for a texel already inside: a GPU that runs both
	 * sides of a branch pays the test and the wrap. Then the texel's place in its plane, one conversion to integers
	 * for the fetch. */
	"\tvec2 size = vTexF.zw;\n"
	"\tvec2 tf = floor(vUV);\n"
	"\ttf -= size * floor((tf + 0.5) * vPalF.xy);\n"
	"\tivec2 t = ivec2(tf + vTexF.xy);\n"
	"\tfloat ink = 1.0;\n"
	"\tbool letter = false;\n"
	"#if DIRECT\n"
	"\tvec4 tx = texelFetch(uDirect, t, 0);\n"
	"#else\n"
	"\tuint idx = texelFetch(uIndex, t, 0).r;\n"
	"\tvec4 tx = texelFetch(uPal, ivec2(int(idx), int(vPalF.z)), 0);\n"
	/* TEXTURE UPSCALING's filters (desktop OpenGL alone: link_program_vs puts their text ahead, vk/scene.frag's) */
	"#ifdef BUST_FILTERS\n"
	"\tif (uFilter != 0 && vPalF.w > 1.5) {\n"
	"\t\tvec2 dx = dFdx(vUV), dy = dFdy(vUV);\n"
	"\t\tfloat fs = floor(vPalF.w * 0.5);\n"   /* the plane's scale, + 8 under CONTOUR's filter */
	"\t\tletter = uCover != 0 && fs >= 8.0 && vKill.x < 0.5 && vKill.y > 1.0;\n"   /* not a blended batch's passes */
	"\t\tif (letter) {\n"
	"\t\t\ttx = up_letter(vUV, dx, dy, mod(fs, 8.0));\n"
	"\t\t\tink = tx.a;\n"
	"\t\t} else tx = uFilter == 1 ? up_smooth(vUV) : uFilter == 2 || fs >= 8.0 ? up_contour(vUV, dx, dy, mod(fs, 8.0)) : up_adaptive(vUV, fs);\n"
	"\t}\n"
	"#endif\n"
	"#endif\n"
	/* The alpha carries the STP bit; the range this pass draws is the vertex shader's. The solid list's variant (SOLID:
	 * every texel its polygons span is opaque) has no test: a tile-based GPU then shades the visible layer alone. */
	"#ifndef SOLID\n"
	"\tif (letter ? ink <= 0.0 : tx.a < vKill.x || tx.a > vKill.y) discard;\n"
	"#endif\n"
	/* Gouraud modulation: texel * vertex_colour / 128, truncated; over 255 the target's 8 bits (or the console's colour
	 * below) stop it. */
	"\tvec3 texel = floor(tx.rgb * 255.0 + 0.5);\n"
	"\tvec3 c = floor(texel * sh * (1.0 / 128.0));\n"
	/* a shader effect's shade stage (bust_gl_set_effect), on the 3D scene's polygons (aPal.w 1): the modulated colour, the
	 * Gouraud shade and the texel, each 0..255 (the colour past 255 where a bright shade lights a bright texel). What it
	 * returns is rounded and stopped at 0 and 255 by the target's 8 bits, or by the console's colour below */
	"#ifdef FX_SHADE\n"
	"\tif (vScene != 0.0) c = fx_shade(c, sh, texel);\n"
	"#endif\n"
	/* The console's colour: the dither by the pixel's place (row 0 on top),
	 * then 5 bits a channel expanded by bit replication. */
	"#if PS1\n"
	"#ifdef FX_SHADE\n"
	"\tc = floor(c + 0.5);\n"
	"#endif\n"
	"\tint px = int(gl_FragCoord.x);\n"
	"\tint py = int(uSize.y) - 1 - int(gl_FragCoord.y);\n"
	"\tfloat d = (mod(vPalF.w, 2.0) > 0.5 && uDither != 0) ? DITHER[(py & 3) * 4 + (px & 3)] : 0.0;\n"
	"\tvec3 c5 = floor(clamp(c + d, 0.0, 255.0) * 0.125);\n"
	"\tc = c5 * 8.0 + floor(c5 * 0.25);\n"
	"#endif\n"
	/* under a shade stage the alpha marks the scene's pixels and their part for the post stage's fx_scene and fx_part (the
	 * vertex shaders' vMark) */
	"#ifdef FX_SHADE\n"
	"\toutColor = vec4(c * (1.0 / 255.0), vMark);\n"
	"#else\n"
	"\toutColor = vec4(c * (1.0 / 255.0), ink);\n"
	"#endif\n"
	"}\n";

static char const *const scene_defines[2][2] = {   /* [direct][ps1] */
	{ "#define DIRECT 0\n#define PS1 0\n", "#define DIRECT 0\n#define PS1 1\n" },
	{ "#define DIRECT 1\n#define PS1 0\n", "#define DIRECT 1\n#define PS1 1\n" },
};

/* ── the OpenGL ES 2.0 shaders ─────────────────────────────────────────────── */

/* GLSL ES 1.00 has no integer textures, no texelFetch, no flat varyings, no integer attributes and no bit operations, so
 * the same picture is made with what it has: the index plane is a LUMINANCE texture read at a texel's centre, the palette
 * row a second read at the entry's centre, the polygon's constants (the texture's place, the palette) ordinary varyings
 * rounded back to their integers (every corner carries the same value), the dither's matrix arithmetic. The fragment
 * shader needs highp floats (an atlas texel's address, a pixel's place): a GPU without them is drawn by the lite pipeline
 * (lite_fs below). */
static char const *const glsl_header_es2 = "#version 100\nprecision highp float;\nprecision highp int;\n";

static char const *scene_vs_es2 =
	"attribute vec3 aPos;\n"
	"attribute vec2 aUV;\n"
	"attribute float aRow;\n"
	"attribute vec4 aCol;\n"
	"attribute float aW;\n"
	"attribute vec4 aTex;\n"
	"attribute vec4 aPal;\n"
	"uniform vec2 uSize;\n"
	"varying vec2 vUV;\n"
	"varying vec3 vCol;\n"
	"varying float vRow;\n"
	"varying float vShaded;\n"
	"varying vec4 vTex;\n"
	"varying vec4 vPal;\n"
	"void main() {\n"
	"\tvec3 ndc = vec3(aPos.x / uSize.x * 2.0 - 1.0, 1.0 - aPos.y / uSize.y * 2.0,\n"
	"\t\taPos.z * 2.0 - 1.0);\n"
	"\tfloat w = aW > 0.0 ? aW : 1.0;\n"
	"\tgl_Position = vec4(ndc * w, w);\n"
	"\tvCol = aCol.rgb;\n"
	"\tvRow = aRow;\n"
	"\tvShaded = aCol.a;\n"
	/* TEXTURE UPSCALING's scale in the width's top three bits, as scene_vs reads it */
	"\tfloat scale = aPal.z > 0.5 && aPal.z < 1.5 ? floor(aTex.z / 8192.0) + 1.0 : 1.0;\n"
	"\tvUV = aUV * scale;\n"
	"\tvTex = vec4(aTex.xy, (aTex.z - (scale - 1.0) * 8192.0) * scale, aTex.w * scale);\n"
	"\tvPal = aPal;\n"
	"}\n";

/* scene_fs in GLSL ES 1.00, the same steps in the same order. uIndexSize is the bound index texture's size (the atlas's,
 * or a texture's own), uPalH the bound palette texture's rows. */
static char const *scene_fs_es2 =
	"varying vec2 vUV;\n"
	"varying vec3 vCol;\n"
	"varying float vRow;\n"
	"varying float vShaded;\n"
	"varying vec4 vTex;\n"
	"varying vec4 vPal;\n"
	"uniform int uDither;\n"
	"uniform vec2 uSize;\n"
	"uniform int uPass;\n"
	"uniform sampler2D uIndex;\n"
	"uniform sampler2D uPal;\n"
	"uniform sampler2D uDirect;\n"
	"uniform vec2 uIndexSize;\n"
	"uniform float uPalH;\n"
	"void main() {\n"
	"\tvec3 sh = min(floor(vCol * 255.0 + 0.5), vec3(255.0));\n"
	"\tvec4 tex = floor(vTex + 0.5);\n"
	"\tvec4 pal = floor(vPal + 0.5);\n"
	"\tvec2 size = tex.zw;\n"
	"\tvec2 tf = floor(vUV);\n"
	"\tif (tf.x < 0.0 || tf.y < 0.0 || tf.x >= size.x || tf.y >= size.y) {\n"
	"\t\ttf -= size * floor(tf / size);\n"
	"\t\ttf -= size * step(size, tf);\n"
	"\t\ttf += size * (1.0 - step(0.0, tf));\n"
	"\t}\n"
	"#if DIRECT\n"
	"\tvec4 tx = texture2D(uDirect, (tf + 0.5) / size);\n"
	"#else\n"
	"\tfloat row = floor(vRow + 0.5);\n"
	"\tif (row >= pal.y) discard;\n"
	"\tfloat idx = floor(texture2D(uIndex, (tf + tex.xy + 0.5) / uIndexSize).r * 255.0 + 0.5);\n"
	"\tvec4 tx = texture2D(uPal, vec2((idx + 0.5) / 256.0, (pal.x + row + 0.5) / uPalH));\n"
	"#endif\n"
	"\tif (tx.a < 0.25) discard;\n"
	"\tbool stp = tx.a > 0.75;\n"
	"\tif ((uPass == 1 && stp) || (uPass == 2 && !stp)) discard;\n"
	"\tvec3 c = min(floor(floor(tx.rgb * 255.0 + 0.5) * sh / 128.0), vec3(255.0));\n"
	/* the dither's 4 x 4 matrix is the ordered one halved, less 4: its entry from the pixel's two low bits each way
	 * (2a + 3b - 4ab is the 2 x 2 matrix 0 2 / 3 1) */
	"#if PS1\n"
	"\tvec2 pp = vec2(floor(gl_FragCoord.x), uSize.y - 1.0 - floor(gl_FragCoord.y));\n"
	"\tvec2 lo = mod(pp, 2.0);\n"
	"\tvec2 hi = floor(mod(pp, 4.0) / 2.0);\n"
	"\tfloat m = 4.0 * (2.0 * lo.x + 3.0 * lo.y - 4.0 * lo.x * lo.y) + (2.0 * hi.x + 3.0 * hi.y - 4.0 * hi.x * hi.y);\n"
	"\tfloat d = (vShaded > 0.5 && uDither != 0) ? floor(m / 2.0) - 4.0 : 0.0;\n"
	"\tvec3 c5 = floor(clamp(c + d, 0.0, 255.0) / 8.0);\n"
	"\tc = c5 * 8.0 + floor(c5 / 4.0);\n"
	"#endif\n"
	"\tgl_FragColor = vec4(c / 255.0, 1.0);\n"
	"}\n";

/* the picture's blit: gl_VertexID is ES 3.0's, so the triangle's corners come from a buffer (tri_vbo) */
static char const *blit_vs_es2 =
	"attribute vec2 aPos;\n"
	"varying vec2 vUV;\n"
	"void main() {\n"
	"\tvUV = aPos;\n"
	"\tgl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

static char const *blit_fs_es2 =
	"varying vec2 vUV;\n"
	"uniform sampler2D uTex;\n"
	"uniform float uRectY;\n"
	"uniform float uRectH;\n"
	"uniform int uSoft;\n"
	"void main() {\n"
	"\tvec4 c = uSoft != 0 ? texture2D(uTex, vec2(vUV.x, 1.0 - vUV.y)).bgra : texture2D(uTex, vUV);\n"
	"\tgl_FragColor = vec4(c.rgb, 1.0);\n"
	"}\n";

/* ── the lite pipeline's shaders ───────────────────────────────────────────── */

/* For a GPU whose fragment shaders have no highp floats (GLSL ES 1.00 asks for mediump alone there: 10 bits of a float
 * and 11 of an integer, a 16-bit float in practice), where scene_fs_es2 cannot address an atlas texel or a palette row.
 * The fragment shader computes no texel's place at all: a texture is held resolved, a palette row a texture of 16-bit
 * texels (lite_view), read once at the coordinate the vertex shader divided, which a driver hands the texture unit as it
 * interpolated it. That coordinate is the texel's number times a power of two (uTexel: the scale, and the texel the
 * texture's first one is held at), never a division by the texture's size: a scale by a power of two commutes with every
 * rounding of the interpolation, so a pixel whose centre falls on the edge of two texels takes the one scene_fs_es2's
 * floor() takes. A texture whose sizes are powers of two wraps in the sampler (GL_REPEAT). Any other is held in a texture
 * of the next powers of two, a ring of its wrapped texels around it (lite_view), and twice each way once a polygon leaves
 * it, which a polygon that reads no further than its second period needs (BUST_GPU_NEAR: its texels are counted from the
 * period of its least corner); one that does is wrapped by fract() in the shader (WRAP: uPeriod the texture's size and
 * its first texel's place, uInv the scale), to the fraction's 10 bits. What the fragment shader does compute stays
 * within 11 bits: the modulation's product of two bytes is made of their halves, and a corner's colour comes as the
 * polygon's least one, the same at every corner (vLow, from aPal: gpu_draw.h row_keys), and what the corner adds to it
 * (vCol, in levels), so the interpolated part is as small as the polygon's shading is even and its rounding to a level
 * has the bits a whole colour would not leave it. The vertex shader keeps highp, which GLSL ES 1.00 guarantees it.
 *
 * STORE: the texture is the store's (gpu_draw.h bust_gpu_store: every view's texels in one image), the vertex shader adds
 * the view's origin (aTex, less its bias) to the texel, and an untextured polygon shares the batch (aPal's fourth 1). It
 * is linked only to be used where a varying carries a texel's place that far (lite_reach). */
static char const *const glsl_header_lite_fs = "#version 100\nprecision mediump float;\nprecision mediump int;\n";

/* [kind][ps1]: KIND 0 untextured, 1 a resolved view (5551: the console's own texel, colour 0 without the bit transparent),
 * 2 a direct texture or the last frame (RGBA8, the alpha's 0 / 128 / 255 as scene_fs reads it); WRAP the texel wrapped
 * in the shader. */
enum { LITE_FLAT, LITE_VIEW, LITE_VIEW_WRAP, LITE_DIRECT, LITE_DIRECT_WRAP, LITE_STORE, LITE_KINDS };
static char const *const lite_defines[LITE_KINDS][2] = {
	{ "#define KIND 0\n#define WRAP 0\n#define PS1 0\n", "#define KIND 0\n#define WRAP 0\n#define PS1 1\n" },
	{ "#define KIND 1\n#define WRAP 0\n#define PS1 0\n", "#define KIND 1\n#define WRAP 0\n#define PS1 1\n" },
	{ "#define KIND 1\n#define WRAP 1\n#define PS1 0\n", "#define KIND 1\n#define WRAP 1\n#define PS1 1\n" },
	{ "#define KIND 2\n#define WRAP 0\n#define PS1 0\n", "#define KIND 2\n#define WRAP 0\n#define PS1 1\n" },
	{ "#define KIND 2\n#define WRAP 1\n#define PS1 0\n", "#define KIND 2\n#define WRAP 1\n#define PS1 1\n" },
	{ "#define KIND 1\n#define WRAP 0\n#define STORE 1\n#define PS1 0\n", "#define KIND 1\n#define WRAP 0\n#define STORE 1\n#define PS1 1\n" },
};
static char const *const lite_store_define = "#define STORE 1\n";   /* the vertex shader's */

static char const *lite_vs =
	"#ifndef STORE\n"
	"#define STORE 0\n"
	"#endif\n"
	"attribute vec3 aPos;\n"
	"attribute vec2 aUV;\n"
	"attribute vec4 aCol;\n"
	"attribute float aW;\n"
	"attribute vec4 aTex;\n"
	"attribute vec4 aPal;\n"
	"uniform vec2 uSize;\n"
	"uniform vec3 uTexel;\n"
	"varying vec2 vST;\n"
	"varying vec3 vCol;\n"
	"#if STORE\n"
	"varying vec4 vLow;\n"
	"#else\n"
	"varying vec3 vLow;\n"
	"#endif\n"
	"varying float vShaded;\n"
	"void main() {\n"
	"\tvec3 ndc = vec3(aPos.x / uSize.x * 2.0 - 1.0, 1.0 - aPos.y / uSize.y * 2.0,\n"
	"\t\taPos.z * 2.0 - 1.0);\n"
	"\tfloat w = aW > 0.0 ? aW : 1.0;\n"
	"\tgl_Position = vec4(ndc * w, w);\n"
	"\tvCol = aCol.rgb * 255.0 - aPal.rgb;\n"
	"\tvShaded = aCol.a;\n"
	"#if STORE\n"
	"\tvLow = aPal;\n"
	"\tvST = (aUV + aTex.xy - 4096.0) * uTexel.xy;\n"
	"#else\n"
	"\tvLow = aPal.rgb;\n"
	"\tvST = (aUV + uTexel.z) * uTexel.xy;\n"
	"#endif\n"
	"}\n";
_Static_assert(BUST_GPU_STORE_BIAS == 4096, "lite_vs takes the bias off a view's origin");

/* scene_fs_es2's steps on what a 16-bit float holds exactly. uFlip is the picture's last row's number's two low bits: the
 * dither's row counts from the top, and gl_FragCoord past 1024 has no half left to floor (a picture wider or taller than
 * that dithers by a pattern of its own there). */
static char const *lite_fs =
	"#ifndef STORE\n"
	"#define STORE 0\n"
	"#endif\n"
	"varying vec2 vST;\n"
	"varying vec3 vCol;\n"
	"#if STORE\n"
	"varying vec4 vLow;\n"
	"#else\n"
	"varying vec3 vLow;\n"
	"#endif\n"
	"varying float vShaded;\n"
	"uniform sampler2D uTex;\n"
	"uniform int uPass;\n"
	"uniform int uDither;\n"
	"uniform float uFlip;\n"
	"uniform vec3 uPeriod;\n"
	"uniform vec2 uInv;\n"
	"void main() {\n"
	"#if STORE\n"
	"\tvec4 low = floor(vLow + 0.5);\n"
	"\tvec3 sh = min(low.rgb + floor(vCol + 0.5), vec3(255.0));\n"
	"#else\n"
	"\tvec3 sh = min(floor(vLow + 0.5) + floor(vCol + 0.5), vec3(255.0));\n"
	"#endif\n"
	"#if KIND == 0\n"
	"\tvec3 c = sh;\n"
	"#else\n"
	"#if WRAP\n"
	"\tvec4 tx = texture2D(uTex, (fract(vST) * uPeriod.xy + uPeriod.z) * uInv);\n"
	"#else\n"
	"\tvec4 tx = texture2D(uTex, vST);\n"
	"#endif\n"
	"\tbool stp = tx.a > 0.75;\n"
	"#if STORE\n"
	/* low.a: 1 on an untextured polygon, whose texel is then no texel's: never transparent, and the level that leaves the
	 * shade as it is */
	"\tvec3 c5 = floor(tx.rgb * 31.0 + 0.5);\n"
	"\tif (!stp && c5.r + c5.g + c5.b + low.a < 0.5) discard;\n"
	"\tvec3 t8 = c5 * 8.0 + floor(c5 / 4.0);\n"
	"\tt8 += low.a * (128.0 - t8);\n"
	"#elif KIND == 1\n"
	"\tvec3 c5 = floor(tx.rgb * 31.0 + 0.5);\n"
	"\tif (!stp && c5.r + c5.g + c5.b < 0.5) discard;\n"
	"\tvec3 t8 = c5 * 8.0 + floor(c5 / 4.0);\n"
	"#else\n"
	"\tif (tx.a < 0.25) discard;\n"
	"\tvec3 t8 = floor(tx.rgb * 255.0 + 0.5);\n"
	"#endif\n"
	"\tif ((uPass == 1 && stp) || (uPass == 2 && !stp)) discard;\n"
	/* floor(t8 * sh / 128) from the bytes' halves: (16 a + b)(16 e + d) / 128 = 2 a e + (a d + b e + b d / 16) / 8 */
	"\tvec3 a = floor(t8 / 16.0);\n"
	"\tvec3 b = t8 - a * 16.0;\n"
	"\tvec3 e = floor(sh / 16.0);\n"
	"\tvec3 d = sh - e * 16.0;\n"
	"\tvec3 c = min(2.0 * a * e + floor((a * d + b * e + floor(b * d / 16.0)) / 8.0), vec3(255.0));\n"
	"#endif\n"
	"#if PS1\n"
	"\tvec2 pp = floor(gl_FragCoord.xy);\n"
	"\tvec2 q = vec2(mod(pp.x, 4.0), mod(uFlip - pp.y, 4.0));\n"
	"\tvec2 lo = mod(q, 2.0);\n"
	"\tvec2 hi = floor(q / 2.0);\n"
	"\tfloat m = 4.0 * (2.0 * lo.x + 3.0 * lo.y - 4.0 * lo.x * lo.y) + (2.0 * hi.x + 3.0 * hi.y - 4.0 * hi.x * hi.y);\n"
	"\tfloat dm = (vShaded > 0.5 && uDither != 0) ? floor(m / 2.0) - 4.0 : 0.0;\n"
	"\tvec3 o5 = floor(clamp(c + dm, 0.0, 255.0) / 8.0);\n"
	"\tc = o5 * 8.0 + floor(o5 / 4.0);\n"
	"#endif\n"
	"\tgl_FragColor = vec4(c / 255.0, 1.0);\n"
	"}\n";

static char const *blit_vs =
	"out vec2 vUV;\n"
	"void main() {\n"
	"\tvec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
	"\tvUV = p;\n"
	"\tgl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
	"}\n";

static char const *blit_fs =
	"in vec2 vUV;\n"
	"uniform sampler2D uTex;\n"
	"uniform float uRectY;\n"
	"uniform float uRectH;\n"
	"uniform int uSoft;\n"                      /* a software frame (bust_gl_upload_frame): top row first, bytes B G R A */
	"out vec4 outColor;\n"
	"void main() {\n"
	"\tvec4 c = uSoft != 0 ? texture(uTex, vec2(vUV.x, 1.0 - vUV.y)).bgra : texture(uTex, vUV);\n"
	"\toutColor = vec4(c.rgb, 1.0);\n"
	"}\n";

/* A shader effect's post stage (bust_gl_set_effect): the picture's pixel at the present, fx_post(uv) with uv 0..1 from the
 * picture's top left; fx_src(uv) samples the frame (a software frame's bytes too), fx_src_size its pixels, fx_out_size the
 * picture's on the window. The effect's own uniforms and code go between this head and the main. */
static char const *fx_post_head =
	"in vec2 vUV;\n"
	"uniform sampler2D uTex;\n"
	"uniform int uSoft;\n"
	"uniform vec2 fx_src_size;\n"
	"uniform vec2 fx_out_size;\n"
	"out vec4 outColor;\n"
	"vec3 fx_src(vec2 uv) { return uSoft != 0 ? texture(uTex, uv).bgra.rgb : texture(uTex, vec2(uv.x, 1.0 - uv.y)).rgb; }\n"
	"float fx_scene(vec2 uv) { return uSoft != 0 ? 1.0 : step(0.75, texture(uTex, vec2(uv.x, 1.0 - uv.y)).a); }\n"
	/* the scene's part at uv (gfx.h bust_gfx_part), from the frame's pixel there unfiltered: 0 off the scene, the
	 * stage's on a software frame */
	"float fx_part(vec2 uv) {\n"
	"\tif (uSoft != 0) return 1.0;\n"
	"\tfloat a = texelFetch(uTex, ivec2(clamp(vec2(uv.x, 1.0 - uv.y) * fx_src_size, vec2(0.0), fx_src_size - 1.0)), 0).a;\n"
	"\treturn max(floor(a * 63.75 - 47.5), 0.0);\n"   /* (192 + 4 part) / 255; 0 under 192, in floats */
	"}\n"
	/* the distance from the eye at uv (world units), from the frame's depth there unfiltered: half of 1 - 192 / distance
	 * on the scene's faces under the scene's depth (gfx.h BUST_DEPTH_SCENE); 0 where none was written and under any
	 * other depth */
	/* highp: GLSL ES gives a sampler low precision by default, which reads the depth in 16 bits on some drivers (one pixel's
	 * change of the depth is lost in it) */
	"uniform highp sampler2D uDepth;\n"
	"uniform int uDepthOn;\n"
	"uniform vec4 fx_view_;\n"   /* the frame's projection: focal x, y, centre x, y in the frame's pixels (bust_gl_set_fx_view) */
	"float fx_depth(vec2 uv) {\n"
	"\tif (uDepthOn == 0) return 0.0;\n"
	"\tfloat z = texelFetch(uDepth, ivec2(clamp(vec2(uv.x, 1.0 - uv.y) * fx_src_size, vec2(0.0), fx_src_size - 1.0)), 0).r;\n"
	"\treturn z < 0.4999 ? 192.0 / (1.0 - 2.0 * z) : 0.0;\n"
	"}\n";
/* A buffer's pass (bust_gl_effect.buffers): its stage's head, its fx_buffer drawn into its target as the stages are. */
static char const *fx_buffer_main =
	"void main() { outColor = vec4(clamp(fx_buffer(vec2(vUV.x, 1.0 - vUV.y)), 0.0, 1.0), 1.0); }\n";
static char const *fx_post_main =
	"void main() { outColor = vec4(clamp(fx_post(vec2(vUV.x, 1.0 - vUV.y)), 0.0, 1.0), 1.0); }\n";

/* A screen effect's stage (bust_gl_set_screen_effect): fx_screen(uv) per pixel of the whole picture on the window, the
 * flat layer in it; fx_src(uv) samples that picture as composed at the window's resolution, fx_src_size is the 3D frame's
 * pixels (a scanline's pitch), fx_out_size the picture's on the window. */
static char const *fx_screen_head =
	"in vec2 vUV;\n"
	"uniform sampler2D uTex;\n"
	"uniform vec2 fx_src_size;\n"
	"uniform vec2 fx_out_size;\n"
	"out vec4 outColor;\n"
	"vec3 fx_src(vec2 uv) { return texture(uTex, vec2(uv.x, 1.0 - uv.y)).rgb; }\n"
	"float fx_scene(vec2 uv) { return 1.0; }\n";
static char const *fx_screen_main =
	"void main() { outColor = vec4(clamp(fx_screen(vec2(vUV.x, 1.0 - vUV.y)), 0.0, 1.0), 1.0); }\n";

/* ── state ─────────────────────────────────────────────────────────────────── */

/* An ordered frame's second and third lists (draw_ordered); the first is the frame's own idx and batches. */

typedef struct {
	bust_gpu_tex at;   /* its size, mode and place in the atlas; first (bust_gpu_tex_of) */
	GLuint index, pal, direct;   /* its own textures (0 in the atlas) */
	int view;          /* the lite pipeline: the first of its views, a number from 1 (0: none) */
	bool repeat;       /* and a direct one whose sampler wraps it (its sizes powers of two) */
	u32 *row_sum;      /* and with a store, its palette rows' hashes as the store was last told of them (lite_store_rows) */
	int row_sums;
} gl_tex;

/* The lite pipeline's texture of one indexed texture under one palette row: its texels resolved, 16 bits each
 * (GL_UNSIGNED_SHORT_5_5_5_1), made and brought up to date where a batch draws it (lite_view_ready). */
typedef struct {
	u32 id;            /* its texture; 0: a free record */
	int row, next;     /* its palette row; the texture's next view (a number from 1, 0 the last) */
	GLuint tex;
	int w, h;
	bool repeat;       /* the sampler wraps it: both sizes powers of two, its texture w x h */
	bool tiled;        /* else, once a polygon left it: held twice each way, the second period's texels the first's */
	int pw, ph;        /* else its texture's size: the next powers of two past its periods and a ring, its first texel at 1, 1 */
	bool stale;        /* texels x0..x1, y0..y1 (the ends past the last) were written since it was resolved, or its row's entries */
	int x0, y0, x1, y1;
	u32 sum;           /* its row's 256 entries as resolved, hashed: a palette written with the same ones leaves it */
	u32 used;          /* the frame that last drew it */
} lite_view;

typedef struct { GLuint prog; GLint size, tex, pass, dither, flip, texel, period, inv; } lite_prog;

typedef struct { GLuint prog; GLint size, pass, index, pal, direct, dither, index_size, pal_h, filter, cover, ordered; GLint fx_time, fx_state, fx[BUST_GL_FX_PARAMS]; int ordered_now; } scene_prog;
typedef struct { GLuint prog; GLint tex, soft, src_size, out_size, fx_time, fx_state, fx_view, depth, depth_on, fx[BUST_GL_FX_PARAMS], buf[BUST_GL_FX_BUFFERS]; } fx_post_prog;
/* An effect's buffer (bust_gl_effect.buffers): its pass, and its two targets, the one last drawn (front) and the other */
typedef struct { fx_post_prog p; GLuint tex[2], fbo[2]; int w, h, front; f32 scale; int when; /* bust_gl_effect.buf_when - 1 */ } gl_fxbuf;
static void fx_buffers_free(bust_gl *g, int kind);
static void fx_buffers_draw(bust_gl *g, int kind, GLuint src, int src_w, int src_h);
static void fx_prog_set(bust_gl const *g, fx_post_prog const *fp, int kind, int out_w, int out_h);

typedef struct { GLuint prog; GLint tex, rect_y, rect_h, soft; } blit_prog;

struct bust_gl {
#define X(ret, name, params) ret (*name) params;
	BUST_GL_FUNCS(X)
	BUST_GL_OPTIONAL_FUNCS(X)
	BUST_GL_ES3_FUNCS(X)
#undef X
	bool es;                    /* an OpenGL ES context (GLSL ES, glClearDepthf) */
	bool es2;                   /* an OpenGL ES 2.0 one: GLSL ES 1.00, no vertex array object, LUMINANCE index planes, no shader effects */
	bool lite;                  /* an ES 2.0 one drawn by the lite pipeline (lite_fs): no atlas, each texture and palette row a texture of its own */
	lite_prog lite_scene[LITE_KINDS][2];
	lite_view *views;
	int view_count, view_cap;
	u16 *view_px;               /* a view's texels on their way up */
	size_t view_px_cap;
	u32 view_frame;             /* counts the frames drawn (lite_view.used) */
	u32 stat_views, stat_view_texels;   /* views made and texels resolved since the back end was made (bust_gl_lite_stats) */
	int lite_reach;             /* the widest texture a varying places a texel of for the sampler (lite_reach); 0: none past a view's, no store */
	GLuint lite_store;          /* the store's image (gpu.store): the views' texels, one texture for a frame's unblended polygons */
	u32 stat_store_texels;      /* texels resolved into it since the back end was made (bust_gl_lite_store) */
	bust_texture const *(*texels_of)(void *user, u32 id);   /* the texture `id` as gfx.c holds it (bust_gl_set_texels_source) */
	void *texels_user;
	bool discard;               /* ES 2.0 with EXT_discard_framebuffer */
	bool idx32;                 /* 32-bit indices drawn as they are (always but on ES 2.0 without OES_element_index_uint) */
	u16 *idx16;                 /* else a draw's indices narrowed */
	int idx16_cap;
	bool idx_lost;              /* a draw past 65536 vertices was cut short (said once) */
	GLuint tri_vbo;             /* ES 2.0: the blit's triangle */
	GLuint stencil;             /* ES 2.0 without a packed depth and stencil: the stencil's own renderbuffer */
	u32 stat_draws, stat_vertices;   /* since the last bust_gl_take_stats */
	scene_prog scene[2][2];      /* the variants: [direct][ps1] (scene_defines) */
	scene_prog fx_scene[2][2];   /* the same with a shader effect's shade or vertex stage (fx_scene_on) */
	scene_prog solid[2][2];      /* the same without the transparency test (SOLID), for an ordered frame's solid list */
	fx_post_prog fx_post;        /* a shader effect's post stage (prog 0: none) */
	/* a post stage that reads the depth (fx_depth): the target's depth and stencil are a texture it samples, kept after the
	 * scene, in place of the renderbuffer */
	bool fx_depth;
	bool depth_tex, aux_depth_tex;   /* depth / aux_depth name a texture */
	bool fx_shade_on;            /* the effect has a shade stage: the frame's alpha marks the parts, a blended draw leaves it */
	bool fx_scene_on;            /* the effect has a shade or a vertex stage: fx_scene and fx_mesh are its programs */
	bool fx_has_outline;         /* the effect has outline code (fx_hull when the meshes are on the GPU) */
	f32 fx_param[BUST_GL_FX_PARAMS], fx_time;
	f32 fx_state[BUST_GL_FX_STATE];   /* the game's state for the effects (bust_gl_set_fx_state) */
	f32 fx_view[4];                   /* the frame's projection for a post stage (bust_gl_set_fx_view) */
	int fx_params;
	fx_post_prog fx_screen;      /* a screen effect's stage (prog 0: none), with its own parameters */
	gl_fxbuf fxb[2][BUST_GL_FX_BUFFERS];   /* the buffers of the scene effect's post stage [0] and of the screen effect [1] */
	int fxb_n[2];
	f32 sfx_param[BUST_GL_FX_PARAMS];
	int sfx_params;
	GLuint out_fbo, out_tex;     /* the picture as composed at the window's resolution, for a screen effect to read */
	int out_w, out_h;
	GLuint off_fbo, off_tex;     /* bust_gl_present_offscreen's window, kept while its size stays */
	int off_w, off_h;
	blit_prog blit;
	GLuint vao, vbo, ebo;
	GLuint fbo, color, depth;
	GLuint read_fbo;            /* bust_gl_texture_read's: a texture attached for the read */
	/* the second colour target (bust_gl_use_aux), swapped with fbo / color / depth while it is in use */
	GLuint aux_fbo, aux_color, aux_depth;
	int aux_w, aux_h;
	bool aux;
	GLuint window_fbo;          /* the window's framebuffer: 0, but a window's own when its GL target is a framebuffer object (bust_gl_set_window_framebuffer) */
	GLuint window_rbo;          /* the window's colour renderbuffer, bound again after the present (the swap presents the bound one) */
	bool presented;             /* the first present's state was logged */
	bust_gpu gpu;                /* the frame being made, the atlas's bookkeeping (atlas_index, atlas_pal) and the textures (gpu_draw.h) */
	bool ps1_colour;
	bool no_dither;

	gl_tex *tex;
	gl_tex frame;               /* BUST_GFX_FRAME_TEXTURE: the last frame's colour target, swapped with the target */
	bool frame_used, frame_want;
	int frame_idle;   /* the frames drawn since one last showed the last frame (FRAME_IDLE_FREE) */

	GLuint atlas_index, atlas_pal;
	int frame_max;   /* the largest side of a render target (bust_gl_max_frame) */

	bool drawing_screen;        /* bust_gl_present is drawing the screen layer */

	/* the GPU meshes (gfx.h): their vertex shader with the scene's fragment shaders, their corners in a buffer of their
	 * own, the frame's nodes and meshes in three uniform blocks */
	char driver[256];            /* bust_gl_driver */
	/* program binaries (below): the context gives them; this back end is a prebuild's (it links an effect's programs and
	 * keeps their binaries, and makes none of its own); its programs come from the kept binaries; how many did, and how
	 * many were linked from their text, since bust_gl_use_binaries */
	bool bin_ok, prebuild, prebuild_meshes, bin_record, bin_use;   /* prebuild_meshes: BUST_GL_BASE_MESHES asked */
	int bin_loaded, bin_linked;
	bool mesh_tried, mesh_ok;
	GLuint mesh_vs;              /* the compiled vertex shader, kept for a shader effect's programs */
	scene_prog mesh[2][2], fx_mesh[2][2], mesh_solid[2][2];
	scene_prog hull, fx_hull;    /* an outline's hull (gfx.h bust_gfx_set_outline): made at its first use; the effect's own with outline code */
	bool hull_tried;
	GLuint mesh_vao, mesh_ubo[3];
	GLuint mesh_faces;           /* the faces' records: an integer texture 128 faces wide (mesh.vert uFaces, unit 3) */
	int mesh_rows;               /* its height */
	GLuint mesh_obuf;            /* an ordered frame's corner depths (morder; mesh.vert aOrder, attribute 0) */
	int mesh_obuf_cap;

	/* bust_gl_upload_frame: the software frames' pixel buffers, used in turn, and whether the colour target holds one */
	GLuint frame_pbo[2];
	int frame_pbo_next;
	bool soft;
};

/* ── helpers ───────────────────────────────────────────────────────────────── */

/* ── program binaries ──────────────────────────────────────────────────────────
 * Linking a program is the driver's compiler at work on the thread that calls: an effect's dozen programs take half a
 * second where the driver has no copy of them yet. An effect chosen in play is therefore linked beforehand on another
 * context and thread (bust_gl_prebuild_effect, app/shaders.c), which keeps each program's binary here by the hash of its
 * shaders' text; the game's back end then makes its programs from them (bust_gl_use_binaries: a millisecond or two
 * each) through the same code that would link them, and links what it does not find. One prebuild at a time, and the
 * game's back end reads the binaries only once that thread is done: no lock. */
enum { BIN_MAX = 32 };
static struct { u64 key; GLenum format; GLsizei len; u8 *data; } g_bins[BIN_MAX];

static u64 hash_text(u64 h, char const *s, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		h = (h ^ (u8)s[i]) * 0x100000001b3u;   /* FNV-1a */
	}
	return h;
}

/* A program's key: its vertex shader's text (`shared_vs`'s as the context holds it, else the parts compile() would
 * give), then its fragment shader's parts. 0: none (no key, no binary). */
static u64 program_key(bust_gl const *const g, GLuint const shared_vs, char const *const vs, char const *const defines, char const *const pre,
	char const *const fs)
{
	char const *const head = g->es2 ? glsl_header_es2 : g->es ? glsl_header_es : glsl_header_core;
	u64 h = 0xcbf29ce484222325u;
	if (shared_vs) {
		GLint len = 0;
		g->glGetShaderiv(shared_vs, GL_SHADER_SOURCE_LENGTH, &len);
		char *const text = len > 0 ? bust_alloc((size_t)len) : NULL;
		if (!text) {
			return 0;
		}
		GLsizei got = 0;
		g->glGetShaderSource(shared_vs, len, &got, text);
		h = hash_text(h, text, (size_t)got);
		bust_free(text);
	} else {
		h = hash_text(hash_text(h, head, strlen(head)), vs, strlen(vs));
	}
	h = hash_text(h, "\1", 1);
	char const *const parts[4] = { head, defines, pre ? pre : "", fs };
	for (int k = 0; k < 4; k++) {
		h = hash_text(h, parts[k], strlen(parts[k]));
	}
	return h ? h : 1;
}

/* The program kept under `key`, made from its binary and taken out of the store; 0 when none is kept or the context
 * refuses it. */
static GLuint bin_load(bust_gl *const g, u64 const key)
{
	for (int i = 0; i < BIN_MAX; i++) {
		if (g_bins[i].key != key || !g_bins[i].data) {
			continue;
		}
		GLuint p = g->glCreateProgram();
		g->glProgramBinary(p, g_bins[i].format, g_bins[i].data, g_bins[i].len);
		GLint ok = 0;
		g->glGetProgramiv(p, GL_LINK_STATUS, &ok);
		bust_free(g_bins[i].data);
		memset(&g_bins[i], 0, sizeof g_bins[i]);
		if (!ok) {
			g->glDeleteProgram(p);
			p = 0;
		}
		return p;
	}
	return 0;
}

static void bin_keep(bust_gl const *const g, u64 const key, GLuint const p)
{
	GLint len = 0;
	g->glGetProgramiv(p, GL_PROGRAM_BINARY_LENGTH, &len);
	for (int i = 0; len > 0 && i < BIN_MAX; i++) {
		if (g_bins[i].data && g_bins[i].key != key) {
			continue;
		}
		bust_free(g_bins[i].data);
		memset(&g_bins[i], 0, sizeof g_bins[i]);
		u8 *const data = bust_alloc((size_t)len);
		GLsizei got = 0;
		if (data) {
			g->glGetProgramBinary(p, len, &got, &g_bins[i].format, data);
		}
		if (got > 0) {
			g_bins[i].key = key; g_bins[i].len = got; g_bins[i].data = data;
		} else {
			bust_free(data);
		}
		return;
	}
}

void bust_gl_binaries_drop(void)
{
	for (int i = 0; i < BIN_MAX; i++) {
		bust_free(g_bins[i].data);
	}
	memset(g_bins, 0, sizeof g_bins);
}

bool bust_gl_binaries(bust_gl const *const g) { return g && g->bin_ok; }

void bust_gl_use_binaries(bust_gl *const g, bool const on)
{
	if (g) {
		g->bin_use = on && g->bin_ok;
		g->bin_loaded = g->bin_linked = 0;
	}
}

void bust_gl_binaries_used(bust_gl const *const g, int *const loaded, int *const linked)
{
	*loaded = g ? g->bin_loaded : 0;
	*linked = g ? g->bin_linked : 0;
}

static GLuint compile_parts(bust_gl const *const g, GLenum const type, char const *const *const parts, GLint const *const lens, GLsizei const count, char *err, size_t const err_size)
{
	GLuint s = g->glCreateShader(type);
	g->glShaderSource(s, count, parts, lens);
	g->glCompileShader(s);
	GLint ok = 0;
	g->glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512] = "";
		g->glGetShaderInfoLog(s, (GLsizei)sizeof(log), NULL, log);
		snprintf(err, err_size, "shader compile: %s", log);
		g->glDeleteShader(s);
		return 0;
	}
	return s;
}

static GLuint compile(bust_gl const *g, GLenum const type, char const *const defines, char const *const pre, char const *src, char *err, size_t const err_size)
{
	char const *const head = g->lite && type == GL_FRAGMENT_SHADER ? glsl_header_lite_fs : g->es2 ? glsl_header_es2 : g->es ? glsl_header_es : glsl_header_core;
	char const *const parts[4] = { head, defines, pre ? pre : "", src };
	return compile_parts(g, type, parts, NULL, 4, err, err_size);
}

/* A vertex shader with a shader effect's text (its uniforms, the library and its code: bust_gl_set_effect) spliced in at the
 * source's marker line (`@FX@` after the comment slashes), the defines ahead of it all. */
static GLuint compile_at(bust_gl const *const g, char const *const defines, char const *const text, char const *const src, char *err, size_t const err_size)
{
	char const *const mark = strstr(src, "//@FX@");
	if (!mark) {
		snprintf(err, err_size, "shader compile: no marker for the effect's code"); return 0;
	}
	char const *const parts[5] = { g->es2 ? glsl_header_es2 : g->es ? glsl_header_es : glsl_header_core, defines, src, text, mark + 6 };
	GLint const lens[5] = { -1, -1, (GLint)(mark - src), -1, -1 };
	return compile_parts(g, GL_VERTEX_SHADER, parts, lens, 5, err, err_size);
}

/* `shared_vs`: a compiled vertex shader the caller keeps (0: `vs` is compiled for this program alone). */
static GLuint link_program_vs(bust_gl *g, char const *const defines, char const *const pre, GLuint const shared_vs, char const *const vs, char const *const fs, char *err, size_t const err_size)
{
	u64 const key = g->bin_use || g->bin_record ? program_key(g, shared_vs, vs, defines, pre, fs) : 0;
	if (key && g->bin_use) {
		GLuint const kept = bin_load(g, key);
		if (kept) {
			g->bin_loaded++;
			return kept;
		}
	}
	g->bin_linked++;
	GLuint v = shared_vs ? shared_vs : compile(g, GL_VERTEX_SHADER, "", NULL, vs, err, err_size);
	if (!v) {
		return 0;
	}
	GLuint f = compile(g, GL_FRAGMENT_SHADER, defines, pre, fs, err, err_size);
	if (!f) {
		if (!shared_vs) {
			g->glDeleteShader(v);
		}
		return 0;
	}
	GLuint p = g->glCreateProgram();
	g->glAttachShader(p, v);
	g->glAttachShader(p, f);
	if (g->es2) {   /* GLSL ES 1.00 has no layout qualifier: the scene's attributes by name (the blit's aPos is 0 too) */
		static char const *const attr[7] = { "aPos", "aUV", "aRow", "aCol", "aW", "aTex", "aPal" };
		for (GLuint i = 0; i < 7; i++) {
			g->glBindAttribLocation(p, i, attr[i]);
		}
	}
	g->glLinkProgram(p);
	if (!shared_vs) {
		g->glDeleteShader(v);
	}
	g->glDeleteShader(f);
	GLint ok = 0;
	g->glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512] = "";
		g->glGetProgramInfoLog(p, (GLsizei)sizeof(log), NULL, log);
		snprintf(err, err_size, "program link: %s", log);
		g->glDeleteProgram(p);
		return 0;
	}
	if (key && g->bin_record) {
		bin_keep(g, key, p);
	}
	return p;
}

static GLuint link_program(bust_gl *const g, char const *const defines, char const *const pre, char const *const vs, char const *const fs, char *err, size_t const err_size)
{
	return link_program_vs(g, defines, pre, 0, vs, fs, err, err_size);
}

/* A scene program's uniforms (the plain ones; a shader effect's are looked up by its builder). */
static void scene_uniforms(bust_gl const *const g, scene_prog *const sp)
{
	GLuint const p = sp->prog;
	sp->index_size = g->glGetUniformLocation(p, "uIndexSize");   /* the ES 2.0 shaders' (-1 in the others) */
	sp->pal_h = g->glGetUniformLocation(p, "uPalH");
	sp->size = g->glGetUniformLocation(p, "uSize");
	sp->pass = g->glGetUniformLocation(p, "uPass");
	sp->index = g->glGetUniformLocation(p, "uIndex");
	sp->pal = g->glGetUniformLocation(p, "uPal");
	sp->direct = g->glGetUniformLocation(p, "uDirect");
	sp->dither = g->glGetUniformLocation(p, "uDither");
	sp->filter = g->glGetUniformLocation(p, "uFilter");   /* desktop OpenGL's (-1 in the others) */
	sp->cover = g->glGetUniformLocation(p, "uCover");
	if (sp->filter >= 0) {
		g->glUseProgram(p);
		g->glUniform1i(sp->filter, g->gpu.filter);
	}
	sp->ordered = g->glGetUniformLocation(p, "uOrdered");   /* the mesh programs' (mesh.vert ORDERED) */
	sp->ordered_now = 0;
}

/* The formats ES 2.0 names otherwise: an unsized RGBA, and a LUMINANCE index plane where the others hold integers. */
#define RGBA_INTERNAL(g) ((g)->es2 ? GL_RGBA : GL_RGBA8)
#define INDEX_INTERNAL(g) ((g)->es2 ? GL_LUMINANCE : GL_R8UI)
#define INDEX_FORMAT(g) ((g)->es2 ? GL_LUMINANCE : GL_RED_INTEGER)

static bool make_target(bust_gl *const g, int const w, int const h)
{
	if (g->frame_max > 0 && (w > g->frame_max || h > g->frame_max)) {
		return false;   /* the target that is stays */
	}
	if (g->frame.direct) {
		g->glDeleteTextures(1, &g->frame.direct); g->frame.direct = 0; g->frame.at.mode = 0;
	}
	if (g->color) {
		g->glDeleteTextures(1, &g->color);
	}
	if (g->depth) {
		if (g->depth_tex) {
			g->glDeleteTextures(1, &g->depth);
		} else {
			g->glDeleteRenderbuffers(1, &g->depth);
		}
		g->depth = 0;
	}
	if (!g->fbo) {
		g->glGenFramebuffers(1, &g->fbo);
	}
	g->glGenTextures(1, &g->color);
	g->glBindTexture(GL_TEXTURE_2D, g->color);
	g->glTexImage2D(GL_TEXTURE_2D, 0, RGBA_INTERNAL(g), w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	g->glGenRenderbuffers(1, &g->depth);
	g->glBindRenderbuffer(GL_RENDERBUFFER, g->depth);
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->color, 0);
	GLenum st;
	g->depth_tex = g->fx_depth && !g->es2;
	if (g->depth_tex) {
		g->glDeleteRenderbuffers(1, &g->depth);
		g->glGenTextures(1, &g->depth);
		g->glBindTexture(GL_TEXTURE_2D, g->depth);
		g->glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, g->depth, 0);
		st = g->glCheckFramebufferStatus(GL_FRAMEBUFFER);
	} else if (!g->es2) {
		g->glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
		g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g->depth);
		st = g->glCheckFramebufferStatus(GL_FRAMEBUFFER);
	} else {
		/* ES 2.0 has no depth-and-stencil attachment point: the packed renderbuffer (OES_packed_depth_stencil) at both
		 * points; where the driver has none, 16 bits of depth and a stencil of its own; and the depth alone where that
		 * pair is refused (the mask bit then masks nothing) */
		if (g->stencil) {
			g->glDeleteRenderbuffers(1, &g->stencil); g->stencil = 0;
		}
		while (g->glGetError() != GL_NO_ERROR) {
			/* drain the error queue */
		}
		g->glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
		bool const packed = g->glGetError() == GL_NO_ERROR;
		if (packed) {
			g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g->depth);
			g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g->depth);
		}
		st = packed ? g->glCheckFramebufferStatus(GL_FRAMEBUFFER) : 0;
		if (st != GL_FRAMEBUFFER_COMPLETE) {
			g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
			g->glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
			g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g->depth);
			g->glGenRenderbuffers(1, &g->stencil);
			g->glBindRenderbuffer(GL_RENDERBUFFER, g->stencil);
			g->glRenderbufferStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, w, h);
			g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g->stencil);
			st = g->glCheckFramebufferStatus(GL_FRAMEBUFFER);
			if (st != GL_FRAMEBUFFER_COMPLETE) {
				g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
				g->glDeleteRenderbuffers(1, &g->stencil);
				g->stencil = 0;
				st = g->glCheckFramebufferStatus(GL_FRAMEBUFFER);
				bust_warnf("gl: no stencil with the depth on this OpenGL ES 2.0 driver: the mask bit is not drawn\n");
			}
		}
		while (g->glGetError() != GL_NO_ERROR) {
			/* drain the error queue */
		}
	}
	g->gpu.f.w = w;
	g->gpu.f.h = h;
	return st == GL_FRAMEBUFFER_COMPLETE;
}

/* The second target, w x h: its own colour texture and depth, nothing else touched. */
static bool make_aux(bust_gl *const g, int const w, int const h)
{
	if (g->aux_color) {
		g->glDeleteTextures(1, &g->aux_color);
	}
	if (g->aux_depth) {
		g->glDeleteRenderbuffers(1, &g->aux_depth);
	}
	if (!g->aux_fbo) {
		g->glGenFramebuffers(1, &g->aux_fbo);
	}
	g->glGenTextures(1, &g->aux_color);
	g->glBindTexture(GL_TEXTURE_2D, g->aux_color);
	g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	g->glGenRenderbuffers(1, &g->aux_depth);
	g->glBindRenderbuffer(GL_RENDERBUFFER, g->aux_depth);
	g->glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->aux_fbo);
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->aux_color, 0);
	g->glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g->aux_depth);
	g->aux_w = w;
	g->aux_h = h;
	return g->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void bust_gl_use_aux(bust_gl *const g, bool const on)
{
	if (!g || on == g->aux) {
		return;
	}
	if (on && (!g->aux_fbo || g->aux_w != g->gpu.f.w || g->aux_h != g->gpu.f.h) && !make_aux(g, g->gpu.f.w, g->gpu.f.h)) {
		return;
	}
	GLuint t;
	t = g->fbo; g->fbo = g->aux_fbo; g->aux_fbo = t;
	t = g->color; g->color = g->aux_color; g->aux_color = t;
	t = g->depth; g->depth = g->aux_depth; g->aux_depth = t;
	bool const dt = g->depth_tex; g->depth_tex = g->aux_depth_tex; g->aux_depth_tex = dt;
	g->aux = on;
}

/* ── lifecycle ─────────────────────────────────────────────────────────────── */

static GLuint new_texture(bust_gl const *g, GLint internal, int w, int h, GLenum format, void const *data);
static void atlas_reserve_flat(bust_gl *g);
static int lite_reach(bust_gl *g, int max_size);

/* Every pending GL error, logged with the stage it was found after (glGetError holds one flag per kind until read): the
 * creation's stages and the first frame, so an error is pinned to its step on a driver the desktop does not show. */
static void gl_errors_after(bust_gl const *g, char const *const stage)
{
	for (int i = 0; i < 8; i++) {
		GLenum const e = g->glGetError();
		if (e == GL_NO_ERROR) {
			return;
		}
		bust_errorf("gl: error 0x%x after %s\n", (unsigned)e, stage);
	}
}

/* The scene's vertex layout on the bound array buffer (g->vbo): the vertex array object's on every context but ES 2.0,
 * which has none and gets it set before each draw. ES 2.0 has no integer attributes: aTex and aPal reach its shaders as
 * floats (exact: 16 bits). */
static void scene_layout(bust_gl const *g)
{
	for (GLuint i = 0; i < 7; i++) {
		g->glEnableVertexAttribArray(i);
	}
	g->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(bust_gpu_vtx), (void const *)0);
	g->glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(bust_gpu_vtx), (void const *)12);
	g->glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(bust_gpu_vtx), (void const *)20);
	g->glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(bust_gpu_vtx), (void const *)24);
	g->glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, sizeof(bust_gpu_vtx), (void const *)28);
	if (g->es2) {
		g->glVertexAttribPointer(5, 4, GL_UNSIGNED_SHORT, GL_FALSE, sizeof(bust_gpu_vtx), (void const *)32);
		g->glVertexAttribPointer(6, 4, GL_UNSIGNED_SHORT, GL_FALSE, sizeof(bust_gpu_vtx), (void const *)40);
	} else {
		g->glVertexAttribIPointer(5, 4, GL_UNSIGNED_SHORT, sizeof(bust_gpu_vtx), (void const *)32);
		g->glVertexAttribIPointer(6, 4, GL_UNSIGNED_SHORT, sizeof(bust_gpu_vtx), (void const *)40);
	}
}

/* The triangle that covers the bound viewport, through the bound program (the blit's, an effect's). */
static void draw_cover(bust_gl const *g)
{
	if (!g->es2) {
		g->glBindVertexArray(g->vao);
		g->glDrawArrays(GL_TRIANGLES, 0, 3);
		return;
	}
	g->glBindBuffer(GL_ARRAY_BUFFER, g->tri_vbo);
	for (GLuint i = 1; i < 7; i++) {
		g->glDisableVertexAttribArray(i);
	}
	g->glEnableVertexAttribArray(0);
	g->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void const *)0);
	g->glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* `prebuild`: a back end that only links an effect's programs for their binaries (bust_gl_prebuild_effect): none of its
 * own programs, which nothing would draw with. */
static bust_gl *gl_create(void *(*getproc)(char const *), int width, int height, bool const prebuild, char *err, size_t err_size)
{
	bust_gl *g = bust_calloc(1, sizeof(*g));
	if (!g) {
		return NULL;
	}
	g->prebuild = prebuild;
	g->gpu.f.frame_up = true;
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}

#define X(ret, name, params) \
	g->name = (ret (*) params)getproc(#name); \
	if (!g->name) { snprintf(err, err_size, "missing GL function %s", #name); bust_free(g); return NULL; }
	BUST_GL_FUNCS(X)
#undef X
#define X(ret, name, params) g->name = (ret (*) params)getproc(#name);
	BUST_GL_OPTIONAL_FUNCS(X)
	BUST_GL_ES3_FUNCS(X)
#undef X
	{
		char const *const ver = (char const *)g->glGetString(GL_VERSION), *const ren = (char const *)g->glGetString(GL_RENDERER);
		if (!prebuild) {
			bust_infof("gl: %s, %s\n", ver ? ver : "(no version)", ren ? ren : "(no renderer)");
		}
		snprintf(g->driver, sizeof g->driver, "%s, %s", ver ? ver : "", ren ? ren : "");
		gl_errors_after(g, "the context's creation (before the back end's first call)");
		g->es = ver && !strncmp(ver, "OpenGL ES", 9);
#ifdef BUST_GLES
		g->es = true;
#endif
		/* OpenGL ES 2.0: the context's version, or BUST_GLES=2 on a context that can do more (a driver gives the highest
		 * version it has for an ES 2.0 request, so the path is tried on a desktop that way) */
		char const *const force = getenv("BUST_GLES");
		g->es2 = (ver && !strncmp(ver, "OpenGL ES 2", 11)) || (force && force[0] == '2');
		if (g->es2) {
			g->es = true;
		}
		if (!g->es2) {
#define X(ret, name, params) if (!g->name) { snprintf(err, err_size, "missing GL function %s", #name); bust_free(g); return NULL; }
			BUST_GL_ES3_FUNCS(X)
#undef X
		}
		char const *const ext = g->es2 ? (char const *)g->glGetString(GL_EXTENSIONS) : NULL;
		g->idx32 = !g->es2 || (ext && strstr(ext, "GL_OES_element_index_uint"));
		g->discard = g->es2 && g->glDiscardFramebufferEXT && ext && strstr(ext, "GL_EXT_discard_framebuffer");
		if (g->es2) {
			/* the lite pipeline where a fragment shader has no highp floats (the format's precision is then 0); BUST_GL_LITE=1
			 * / =0 sets it whatever the GPU (on one that has them the two pipelines draw the same picture) */
			GLint range[2] = { 0, 0 }, bits = 0;
			if (g->glGetShaderPrecisionFormat) {
				g->glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, range, &bits);
			}
			char const *const o = getenv("BUST_GL_LITE");
			g->lite = o && *o ? o[0] == '1' : g->glGetShaderPrecisionFormat && bits == 0;
			g->gpu.f.row_keys = g->lite;
			if (g->lite) {
				bust_log("gl: the lite pipeline (%s)", bits ? "asked for" : "no highp floats in a fragment shader");
			}
		}
		if (g->es ? !g->glClearDepthf : !g->glClearDepth) {
			snprintf(err, err_size, "missing GL function %s", g->es ? "glClearDepthf" : "glClearDepth");
			bust_free(g);
			return NULL;
		}
	}

	{
		GLint formats = 0;
		if (!g->es2 && g->glGetProgramBinary && g->glProgramBinary && g->glGetShaderSource) {
			g->glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
		}
		g->bin_ok = formats > 0;
		gl_errors_after(g, "the program binaries' formats");
	}
	GLuint p = 0;
	GLuint const store_vs = !prebuild && g->lite ? compile(g, GL_VERTEX_SHADER, lite_store_define, NULL, lite_vs, err, err_size) : 0;
	for (int v = 0; !prebuild && g->lite && v < LITE_KINDS * 2; v++) {
		lite_prog *const lp = &g->lite_scene[v >> 1][v & 1];
		p = v >> 1 != LITE_STORE ? link_program(g, lite_defines[v >> 1][v & 1], NULL, lite_vs, lite_fs, err, err_size)
			: store_vs ? link_program_vs(g, lite_defines[v >> 1][v & 1], NULL, store_vs, lite_vs, lite_fs, err, err_size) : 0;
		if (!p) {
			if (store_vs) {
				g->glDeleteShader(store_vs);
			}
			bust_gl_destroy(g); return NULL;
		}
		lp->prog = p;
		lp->size = g->glGetUniformLocation(p, "uSize");
		lp->tex = g->glGetUniformLocation(p, "uTex");
		lp->pass = g->glGetUniformLocation(p, "uPass");
		lp->dither = g->glGetUniformLocation(p, "uDither");
		lp->flip = g->glGetUniformLocation(p, "uFlip");
		lp->texel = g->glGetUniformLocation(p, "uTexel");
		lp->period = g->glGetUniformLocation(p, "uPeriod");
		lp->inv = g->glGetUniformLocation(p, "uInv");
	}
	if (store_vs) {
		g->glDeleteShader(store_vs);
	}
	for (int v = 0; !prebuild && !g->lite && v < 4; v++) {
		scene_prog *const sp = &g->scene[v >> 1][v & 1];
		p = link_program(g, scene_defines[v >> 1][v & 1], NULL, g->es2 ? scene_vs_es2 : scene_vs, g->es2 ? scene_fs_es2 : scene_fs, err, err_size);
		if (!p) {
			bust_gl_destroy(g); return NULL;
		}
		sp->prog = p;
		scene_uniforms(g, sp);
	}
	{   /* OpenGL ES alone by default: its GPUs are the tile-based ones, where the depth stays on chip and the solid list
	     * hides what lies behind it; a desktop GPU pays the depth's traffic (one stage 12 % slower, the others within 7 %,
	     * on an integrated one at 4096 x 2048). BUST_GL_ORDER=1 orders under any OpenGL, 0 under none. */
		char const *const o = getenv("BUST_GL_ORDER");
		g->gpu.f.order_on = !g->es2 && g->glBufferSubData && (o && *o ? o[0] == '1' : g->es);
	}
	for (int v = 0; !prebuild && g->gpu.f.order_on && v < 4; v++) {
		char defs[96];
		snprintf(defs, sizeof defs, "%s#define SOLID 1\n", scene_defines[v >> 1][v & 1]);
		scene_prog *const sp = &g->solid[v >> 1][v & 1];
		p = link_program(g, defs, NULL, scene_vs, scene_fs, err, err_size);
		if (!p) {
			bust_gl_destroy(g); return NULL;
		}
		sp->prog = p;
		scene_uniforms(g, sp);
	}

	if (!prebuild) {
		p = link_program(g, "", NULL, g->es2 ? blit_vs_es2 : blit_vs, g->es2 ? blit_fs_es2 : blit_fs, err, err_size);
		if (!p) {
			bust_gl_destroy(g); return NULL;
		}
		g->blit.prog = p;
		g->blit.tex = g->glGetUniformLocation(p, "uTex");
		g->blit.rect_y = g->glGetUniformLocation(p, "uRectY");
		g->blit.rect_h = g->glGetUniformLocation(p, "uRectH");
		g->blit.soft = g->glGetUniformLocation(p, "uSoft");
	}
	gl_errors_after(g, "the programs");

	if (!g->es2) {
		g->glGenVertexArrays(1, &g->vao);
		g->glBindVertexArray(g->vao);
	}
	g->glGenBuffers(1, &g->vbo);
	g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	g->glGenBuffers(1, &g->ebo);
	g->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ebo);   /* the vertex array's own binding */
	scene_layout(g);
	if (g->es2) {
		static GLfloat const tri[6] = { 0, 0, 2, 0, 0, 2 };
		g->glGenBuffers(1, &g->tri_vbo);
		g->glBindBuffer(GL_ARRAY_BUFFER, g->tri_vbo);
		g->glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof tri, tri, GL_STATIC_DRAW);
	}
	gl_errors_after(g, "the vertex layout");

	/* the atlas: 4096 x 3072 index texels (12 MB; a battle with the menus' art loaded holds about 6.2 M, which its shelves
	 * pack to about 8 M: 4096 x 2048 ran short) and 2048 palette rows (about 540 held), smaller when the GL's limit is */
	GLint max_size = 0;
	g->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
	{
		GLint max_rb = 0;
		g->glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &max_rb);
		g->frame_max = max_rb > 0 && max_rb < max_size ? max_rb : max_size;
	}
	g->gpu.atlas.w = max_size >= 4096 ? 4096 : max_size >= 2048 ? 2048 : 1024;
	g->gpu.atlas.max_h = max_size >= 8192 ? 8192 : max_size >= 4096 ? 4096 : max_size >= 2048 ? 2048 : 1024;
	g->gpu.atlas.pal_max_h = max_size >= 2048 ? 2048 : 1024;
	g->gpu.atlas.h = 1024;
	g->gpu.atlas.pal_h = 512;
	if (!g->lite) {   /* the lite pipeline holds no plane and no palette */
		g->atlas_index = new_texture(g, INDEX_INTERNAL(g), g->gpu.atlas.w, g->gpu.atlas.h, INDEX_FORMAT(g), NULL);
		g->atlas_pal = new_texture(g, RGBA_INTERNAL(g), 256, g->gpu.atlas.pal_h, GL_RGBA, NULL);
		atlas_reserve_flat(g);
	}
	gl_errors_after(g, "the atlas");
	if (g->lite && !prebuild) {
		g->lite_reach = lite_reach(g, max_size);
		if (g->lite_reach) {
			bust_gpu_store *const st = &g->gpu.store;
			st->on = st->any_plane = true;
			st->max_w = g->lite_reach;
			st->max_h = 1024;
			st->reset = st->fresh = true;
			st->reset_at = st->frame + BUST_GPU_STORE_QUIET;
			g->gpu.f.store = st;
		}
		bust_log("gl: the lite pipeline's store: %s (a texel's place reaches the sampler in %d texels)", g->lite_reach ? "on" : "none", g->lite_reach);
		gl_errors_after(g, "the lite pipeline's reach");
	}

	if (!make_target(g, width, height)) {
		if (g->frame_max > 0 && (width > g->frame_max || height > g->frame_max)) {
			snprintf(err, err_size, "a frame of %d x %d is past the device's largest (%d a side)", width, height, g->frame_max);
		} else {
			snprintf(err, err_size, "framebuffer incomplete");
		}
		bust_gl_destroy(g);
		return NULL;
	}
	gl_errors_after(g, "the render target");
	return g;
}

bust_gl *bust_gl_create(void *(*getproc)(char const *), int width, int height, char *err, size_t err_size)
{
	return gl_create(getproc, width, height, false, err, err_size);
}

void bust_gl_destroy(bust_gl *const g)
{
	if (!g) {
		return;
	}
	for (int v = 0; v < 4; v++) {
		if (g->mesh[v >> 1][v & 1].prog) {
			g->glDeleteProgram(g->mesh[v >> 1][v & 1].prog);
		}
		if (g->fx_mesh[v >> 1][v & 1].prog) {
			g->glDeleteProgram(g->fx_mesh[v >> 1][v & 1].prog);
		}
	}
	if (g->hull.prog) {
		g->glDeleteProgram(g->hull.prog);
	}
	if (g->mesh_vs) {
		g->glDeleteShader(g->mesh_vs);
	}
	if (g->mesh_vao) {
		g->glDeleteVertexArrays(1, &g->mesh_vao);
	}
	if (g->mesh_faces) {
		g->glDeleteTextures(1, &g->mesh_faces);
	}
	for (int k = 0; k < 3; k++) {
		if (g->mesh_ubo[k]) {
			g->glDeleteBuffers(1, &g->mesh_ubo[k]);
		}
	}
	for (u32 i = 0; i < g->gpu.tex_cap; i++) {
		bust_gl_texture(g, i + 1, NULL);
	}
	if (g->color) {
		g->glDeleteTextures(1, &g->color);
	}
	if (g->frame.direct) {
		g->glDeleteTextures(1, &g->frame.direct);
	}
	if (g->atlas_index) {
		g->glDeleteTextures(1, &g->atlas_index);
	}
	if (g->atlas_pal) {
		g->glDeleteTextures(1, &g->atlas_pal);
	}
	bust_free(g->gpu.atlas.packer.shelf);
	if (g->depth) {
		if (g->depth_tex) {
			g->glDeleteTextures(1, &g->depth);
		} else {
			g->glDeleteRenderbuffers(1, &g->depth);
		}
	}
	if (g->fbo) {
		g->glDeleteFramebuffers(1, &g->fbo);
	}
	if (g->out_fbo) {
		g->glDeleteFramebuffers(1, &g->out_fbo);
	}
	if (g->out_tex) {
		g->glDeleteTextures(1, &g->out_tex);
	}
	if (g->off_fbo) {
		g->glDeleteFramebuffers(1, &g->off_fbo);
	}
	if (g->off_tex) {
		g->glDeleteTextures(1, &g->off_tex);
	}
	if (g->fx_screen.prog) {
		g->glDeleteProgram(g->fx_screen.prog);
	}
	fx_buffers_free(g, 0);
	fx_buffers_free(g, 1);
	if (g->aux_fbo) {
		g->glDeleteFramebuffers(1, &g->aux_fbo);
	}
	if (g->aux_color) {
		g->glDeleteTextures(1, &g->aux_color);
	}
	if (g->aux_depth) {
		if (g->aux_depth_tex) {
			g->glDeleteTextures(1, &g->aux_depth);
		} else {
			g->glDeleteRenderbuffers(1, &g->aux_depth);
		}
	}
	if (g->vbo) {
		g->glDeleteBuffers(1, &g->vbo);
	}
	if (g->ebo) {
		g->glDeleteBuffers(1, &g->ebo);
	}
	if (g->frame_pbo[0]) {
		g->glDeleteBuffers(2, g->frame_pbo);
	}
	if (g->vao) {
		g->glDeleteVertexArrays(1, &g->vao);
	}
	if (g->tri_vbo) {
		g->glDeleteBuffers(1, &g->tri_vbo);
	}
	if (g->stencil) {
		g->glDeleteRenderbuffers(1, &g->stencil);
	}
	bust_free(g->idx16);
	for (int i = 0; i < g->view_count; i++) {
		if (g->views[i].tex) {
			g->glDeleteTextures(1, &g->views[i].tex);
		}
	}
	bust_free(g->views);
	bust_free(g->view_px);
	if (g->lite_store) {
		g->glDeleteTextures(1, &g->lite_store);
	}
	for (u32 i = 0; i < g->gpu.tex_cap; i++) {
		bust_free(g->tex[i].row_sum);
	}
	bust_gpu_store_free(&g->gpu.store);
	for (int v = 0; v < LITE_KINDS * 2; v++) {
		if (g->lite_scene[v >> 1][v & 1].prog) {
			g->glDeleteProgram(g->lite_scene[v >> 1][v & 1].prog);
		}
	}
	for (int v = 0; v < 4; v++) {
		if (g->scene[v >> 1][v & 1].prog) {
			g->glDeleteProgram(g->scene[v >> 1][v & 1].prog);
		}
	}
	for (int v = 0; v < 4; v++) {
		if (g->solid[v >> 1][v & 1].prog) {
			g->glDeleteProgram(g->solid[v >> 1][v & 1].prog);
		}
	}
	for (int v = 0; v < 4; v++) {
		if (g->mesh_solid[v >> 1][v & 1].prog) {
			g->glDeleteProgram(g->mesh_solid[v >> 1][v & 1].prog);
		}
	}
	if (g->mesh_obuf) {
		g->glDeleteBuffers(1, &g->mesh_obuf);
	}
	for (u32 i = 0; i < g->gpu.tex_cap; i++) {
		bust_texels_free(&g->tex[i].at.tk);
	}
	bust_gl_set_effect(g, NULL, NULL, 0);
	if (g->blit.prog) {
		g->glDeleteProgram(g->blit.prog);
	}
	bust_gpu_frame_free(&g->gpu.f);
	bust_free(g->tex);
	bust_free(g);
}

void bust_gl_resize(bust_gl *const g, int width, int height)
{
	if (!g) {
		return;
	}
	if (width < 1) {
		width = 1;
	}
	if (height < 1) {
		height = 1;
	}
	if (width == g->gpu.f.w && height == g->gpu.f.h) {
		return;
	}
	make_target(g, width, height);
}

void bust_gl_set_dither(bust_gl *const g, bool const on)
{
	if (g) {
		g->no_dither = !on;
	}
}

void bust_gl_set_ps1_colour(bust_gl *g, bool const on)
{
	if (g) {
		g->ps1_colour = on;
	}
}

/* ── textures ──────────────────────────────────────────────────────────────── */

static GLuint new_texture(bust_gl const *g, GLint const internal, int const w, int const h, GLenum const format, void const *const data)
{
	GLuint t = 0;
	g->glGenTextures(1, &t);
	g->glBindTexture(GL_TEXTURE_2D, t);
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, format, GL_UNSIGNED_BYTE, data);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return t;
}
/* The index plane (scaled where the texture is: bust_gpu_plane) and the palette rows written at the entry's place in the
 * atlas. */
static void atlas_write(bust_gl const *const g, gl_tex const *const e, bust_texture const *const t, u8 const *const pal)
{
	bool owned;
	u8 const *const plane = bust_gpu_plane(&e->at, t, &owned);
	int const s = e->at.scale > 1 ? e->at.scale : 1;
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glBindTexture(GL_TEXTURE_2D, g->atlas_index);
	if (plane) {
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, e->at.ax, e->at.ay, e->at.w * s, e->at.h * s, INDEX_FORMAT(g), GL_UNSIGNED_BYTE, plane);
	}
	if (owned) {
		bust_free((void *)plane);
	}
	if (e->at.rows > 0 && pal) {
		g->glBindTexture(GL_TEXTURE_2D, g->atlas_pal);
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, e->at.pbase, 256, e->at.rows, GL_RGBA, GL_UNSIGNED_BYTE, pal);
	}
}

static void atlas_reserve_flat(bust_gl *const g)
{
	static u8 const zero = 0;
	u8 row[256 * 4];
	if (!bust_gpu_frame_flat_place(&g->gpu.f, &g->gpu.atlas, row)) {
		return;
	}
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glBindTexture(GL_TEXTURE_2D, g->atlas_index);
	g->glTexSubImage2D(GL_TEXTURE_2D, 0, g->gpu.f.flat_tex[0], g->gpu.f.flat_tex[1], 1, 1, INDEX_FORMAT(g), GL_UNSIGNED_BYTE, &zero);
	g->glBindTexture(GL_TEXTURE_2D, g->atlas_pal);
	g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, g->gpu.f.flat_pal[0], 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
}

/* The kinds of texel the texels x, y, w, h hold (texels.h), and with `palette` its rows' entries, where a frame can be
 * ordered (gpu_draw.c order_frame). */
static void texels_keep(bust_gl *const g, gl_tex *const e, bust_texture const *const t, int const x, int const y, int const w, int const h, bool const palette)
{
	if (g->gpu.f.order_on) {
		bust_gpu_tex_keep(&g->gpu.atlas, &e->at, t, x, y, w, h, palette);
	}
}

/* ── the lite pipeline's views ── */

static bool pow2(int const n) { return n > 0 && !(n & (n - 1)); }

/* A palette row's 256 entries hashed (FNV-1a). */
static u32 lite_row_sum(u16 const *const row)
{
	u32 h = 0x811c9dc5u;
	for (int i = 0; i < 256; i++) {
		h = (h ^ row[i]) * 0x01000193u;
	}
	return h;
}

static void lite_view_free(bust_gl const *const g, lite_view *const v)
{
	if (v->tex) {
		g->glDeleteTextures(1, &v->tex);
	}
	memset(v, 0, sizeof *v);
}

/* A texture's views given up. */
static void lite_views_free(bust_gl const *const g, gl_tex *const e)
{
	for (int n = e->view; n; ) {
		lite_view *const v = &g->views[n - 1];
		n = v->next;
		lite_view_free(g, v);
	}
	e->view = 0;
}

/* The texels x0..x1, y0..y1 of a view no longer are what it holds. */
static void lite_view_stale(lite_view *const v, int const x0, int const y0, int const x1, int const y1)
{
	if (!v->stale) {
		v->x0 = x0; v->y0 = y0; v->x1 = x1; v->y1 = y1;
		v->stale = true;
		return;
	}
	v->x0 = x0 < v->x0 ? x0 : v->x0;
	v->y0 = y0 < v->y0 ? y0 : v->y0;
	v->x1 = x1 > v->x1 ? x1 : v->x1;
	v->y1 = y1 > v->y1 ? y1 : v->y1;
}

/* The texels x, y, w, h of a texture were written. */
static void lite_views_written(bust_gl const *const g, gl_tex const *const e, int const x, int const y, int const w, int const h)
{
	for (int n = e->view; n; n = g->views[n - 1].next) {
		lite_view_stale(&g->views[n - 1], x, y, x + w, y + h);
	}
}

/* A texture's palette was written: the views whose row's entries changed. */
static void lite_views_palette(bust_gl const *const g, gl_tex const *const e, bust_texture const *const t)
{
	for (int n = e->view; n; n = g->views[n - 1].next) {
		lite_view *const v = &g->views[n - 1];
		if (v->row < (int)t->clut_count && lite_row_sum(t->clut + (size_t)v->row * 256) != v->sum) {
			lite_view_stale(v, 0, 0, v->w, v->h);
		}
	}
}

/* The view of texture `id` (e) under palette row `row`, a new record where it has none; NULL out of memory. */
static lite_view *lite_view_of(bust_gl *const g, u32 const id, gl_tex *const e, int const row)
{
	for (int n = e->view; n; n = g->views[n - 1].next) {
		if (g->views[n - 1].row == row) {
			return &g->views[n - 1];
		}
	}
	int at = 0;
	while (at < g->view_count && g->views[at].id) {
		at++;
	}
	if (at == g->view_cap) {
		int const cap = g->view_cap ? g->view_cap * 2 : 64;
		lite_view *const n = bust_realloc(g->views, (size_t)cap * sizeof *n);
		if (!n) {
			return NULL;
		}
		g->views = n;
		g->view_cap = cap;
	}
	if (at == g->view_count) {
		g->view_count++;
	}
	lite_view *const v = &g->views[at];
	memset(v, 0, sizeof *v);
	v->id = id;
	v->row = row;
	v->next = e->view;
	v->w = e->at.w;
	v->h = e->at.h;
	v->repeat = pow2(v->w) && pow2(v->h);
	lite_view_stale(v, 0, 0, v->w, v->h);
	e->view = at + 1;
	return v;
}

/* The console's texel as GL_UNSIGNED_SHORT_5_5_5_1 holds it: red in the top five bits, the STP bit the alpha. Colour 0
 * without the bit, the transparent texel, stays 0. */
static inline u16 lite_texel(u16 const c) { return (u16)((c & 0x1f) << 11 | (c >> 5 & 0x1f) << 6 | (c >> 10 & 0x1f) << 1 | c >> 15); }

static int pow2_ceil(int const n)
{
	int p = 1;
	while (p < n) {
		p *= 2;
	}
	return p;
}

/* A view's texture with its texels as they stand, resolved here from the texture as gfx.c holds it (*bound, the texture
 * bound to the unit, is then the view's). One the sampler wraps takes all of them the first time, then the rectangle
 * written since; any other goes up whole each time, its periods and the ring. `twice`: a polygon that leaves the
 * texture is drawn with it, and a view the sampler does not wrap is made again with two periods each way. False when
 * there is nothing to draw it from. */
static bool lite_view_ready(bust_gl *const g, lite_view *const v, GLuint *const bound, bool const twice)
{
	v->used = g->view_frame;
	if (twice && !v->repeat && !v->tiled) {
		if (v->tex) {
			g->glDeleteTextures(1, &v->tex);
			*bound = *bound == v->tex ? 0 : *bound;
			v->tex = 0;
		}
		v->tiled = true;
	}
	if (v->tex && !v->stale) {
		return true;
	}
	bust_texture const *const t = g->texels_of ? g->texels_of(g->texels_user, v->id) : NULL;
	if (!t || t->direct || !t->index || !t->clut || (int)t->w != v->w || (int)t->h != v->h || v->row >= (int)t->clut_count) {
		return false;
	}
	bool const whole = !v->tex || !v->repeat;
	int const n = v->tiled ? 2 : 1, ring = v->repeat ? 0 : 1;
	/* the texels sent: the rectangle written, or the periods with the ring */
	int const x0 = whole ? -ring : v->x0 < 0 ? 0 : v->x0, y0 = whole ? -ring : v->y0 < 0 ? 0 : v->y0;
	int const x1 = whole ? v->w * n + ring : v->x1 > v->w ? v->w : v->x1, y1 = whole ? v->h * n + ring : v->y1 > v->h ? v->h : v->y1;
	int const w = x1 - x0, h = y1 - y0;
	u16 const *const row = t->clut + (size_t)v->row * 256;
	if (w > 0 && h > 0) {
		size_t const count = (size_t)w * (size_t)h;
		if (count > g->view_px_cap) {
			u16 *const px = bust_realloc(g->view_px, count * sizeof *px);
			if (!px) {
				return false;
			}
			g->view_px = px;
			g->view_px_cap = count;
		}
		u16 lut[256];
		for (int i = 0; i < 256; i++) {
			lut[i] = lite_texel(row[i]);
		}
		u16 *o = g->view_px;
		for (int y = y0; y < y1; y++) {
			u8 const *const in = t->index + (size_t)((y + v->h) % v->h) * t->w;
			if (ring) {
				for (int x = x0; x < x1; x++) {
					*o++ = lut[in[(x + v->w) % v->w]];
				}
			} else {
				for (int x = x0; x < x1; x++) {
					*o++ = lut[in[x]];
				}
			}
		}
	}
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	if (!v->tex) {
		v->pw = v->repeat ? v->w : pow2_ceil(v->w * n + 2);
		v->ph = v->repeat ? v->h : pow2_ceil(v->h * n + 2);
		g->glGenTextures(1, &v->tex);
		g->glBindTexture(GL_TEXTURE_2D, v->tex);
		g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, v->pw, v->ph, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, NULL);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, v->repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, v->repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
		g->stat_views++;
	} else {
		g->glBindTexture(GL_TEXTURE_2D, v->tex);
	}
	if (w > 0 && h > 0) {
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, x0 + ring, y0 + ring, w, h, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, g->view_px);
		g->stat_view_texels += (u32)(w * h);
	}
	*bound = v->tex;
	v->sum = lite_row_sum(row);
	v->stale = false;
	return true;
}

/* The views no frame drew for LITE_VIEW_IDLE frames are given up: a round's textures stay loaded through the next one's
 * menus, and a row drawn once (a flash, a costume) would hold its plane for as long. */
enum { LITE_VIEW_IDLE = 600 };
static void lite_views_sweep(bust_gl *const g)
{
	for (u32 i = 0; i < g->gpu.tex_cap; i++) {
		int *link = &g->tex[i].view;
		while (*link) {
			lite_view *const v = &g->views[*link - 1];
			if (g->view_frame - v->used >= LITE_VIEW_IDLE) {
				int const next = v->next;
				lite_view_free(g, v);
				*link = next;
			} else {
				link = &v->next;
			}
		}
	}
}

void bust_gl_set_texels_source(bust_gl *const g, bust_texture const *(*const of)(void *user, u32 id), void *const user)
{
	if (g) {
		g->texels_of = of;
		g->texels_user = user;
	}
}

bool bust_gl_is_lite(bust_gl const *const g) { return g && g->lite; }

void bust_gl_lite_stats(bust_gl const *const g, int *const views, long *const texels, u32 *const made, u32 *const resolved)
{
	int n = 0;
	long tx = 0;
	for (int i = 0; g && i < g->view_count; i++) {
		if (g->views[i].id && g->views[i].tex) {
			n++;
			tx += (long)g->views[i].pw * g->views[i].ph;
		}
	}
	*views = n;
	*texels = tx;
	*made = g ? g->stat_views : 0;
	*resolved = g ? g->stat_view_texels : 0;
}

/* ── the lite pipeline's store ── */

/* Whether a texel's place in a texture `size` texels across (down, with `down`) reaches the sampler through a varying to
 * within a sixteenth of a texel: its last eight texels drawn eight pixels each, a pixel's centre an odd sixteenth of a
 * texel from the texel's edge, each texel holding its own number. A view's texture asks no more of a varying than a
 * 16-bit float holds (256 texels to an eighth of one); the store is one texture for every view. */
static bool lite_reaches(bust_gl *const g, int const size, bool const down)
{
	enum { SPAN = 8, EACH = 8, LONG = SPAN * EACH, SHORT = 4 };
	u16 *const px = bust_alloc((size_t)size * sizeof *px);
	if (!px) {
		return false;
	}
	for (int i = 0; i < size; i++) {
		px[i] = (u16)((i & 31) << 11 | (i >> 5 & 31) << 6 | (i >> 10 & 31) << 1 | 1);
	}
	int const tw = down ? 1 : size, th = down ? size : 1, w = down ? SHORT : LONG, h = down ? LONG : SHORT;
	GLuint tex = 0, target = 0, fbo = 0;
	GLint bound = 0;
	g->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
	g->glActiveTexture(GL_TEXTURE0);
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glGenTextures(1, &target);
	g->glBindTexture(GL_TEXTURE_2D, target);
	g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	g->glGenTextures(1, &tex);
	g->glBindTexture(GL_TEXTURE_2D, tex);
	g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, px);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	bust_free(px);
	g->glGenFramebuffers(1, &fbo);
	g->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
	bool ok = g->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	if (ok) {
		/* the quad's corners: the texture's last SPAN texels along the long side, the middle of its one texel across; the
		 * shade 128, which leaves a texel's level as it is */
		f32 const t0 = (f32)(size - SPAN), t1 = (f32)size;
		bust_gpu_vtx v[6];
		memset(v, 0, sizeof v);
		static int const corner[6][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		for (int i = 0; i < 6; i++) {
			int const a = corner[i][0], b = corner[i][1], far = down ? b : a;
			v[i].x = (f32)(a * w);
			v[i].y = (f32)(b * h);
			v[i].u = down ? 0.5f : far ? t1 : t0;
			v[i].v = down ? (far ? t1 : t0) : 0.5f;
			v[i].r = v[i].g = v[i].b = 128;
		}
		lite_prog const *const lp = &g->lite_scene[LITE_VIEW][0];
		g->glViewport(0, 0, w, h);
		g->glDisable(GL_SCISSOR_TEST);
		g->glDisable(GL_CULL_FACE);
		g->glDisable(GL_DEPTH_TEST);
		g->glDisable(GL_STENCIL_TEST);
		g->glDisable(GL_BLEND);
		g->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		g->glUseProgram(lp->prog);
		g->glUniform2f(lp->size, (GLfloat)w, (GLfloat)h);
		g->glUniform1i(lp->tex, 0);
		g->glUniform1i(lp->pass, 0);
		g->glUniform1i(lp->dither, 0);
		g->glUniform1f(lp->flip, 0.0f);
		g->glUniform3f(lp->texel, 1.0f / (GLfloat)tw, 1.0f / (GLfloat)th, 0.0f);
		g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
		g->glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof v, v, GL_STREAM_DRAW);
		scene_layout(g);
		g->glDrawArrays(GL_TRIANGLES, 0, 6);
		u8 out[LONG * SHORT * 4];
		memset(out, 0, sizeof out);
		g->glPixelStorei(GL_PACK_ALIGNMENT, 1);
		g->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out);
		for (int y = 0; y < h; y++) {   /* the picture's rows are the framebuffer's from its last */
			for (int x = 0; x < w; x++) {
				u8 const *const o = out + ((size_t)y * (size_t)w + (size_t)x) * 4;
				int const along = down ? h - 1 - y : x;
				ok = ok && (o[0] >> 3 | (o[1] >> 3) << 5 | (o[2] >> 3) << 10) == size - SPAN + along / EACH;
			}
		}
	}
	g->glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)bound);
	g->glDeleteFramebuffers(1, &fbo);
	g->glDeleteTextures(1, &tex);
	g->glDeleteTextures(1, &target);
	return ok;
}

/* The widest of the store's sizes a varying places a texel in for the sampler, across and down (0: none, and the views
 * alone are drawn): a GPU that hands the sampler what it interpolated has the bits, one that cuts a varying to a 16-bit
 * float has not. BUST_GL_LITE_STORE in the environment sets it: 0, or a width. */
static int lite_reach(bust_gl *const g, int const max_size)
{
	char const *const o = getenv("BUST_GL_LITE_STORE");
	if (o && *o) {
		int const n = atoi(o);
		return n >= 1024 && n <= max_size ? (n >= 4096 ? 4096 : n >= 2048 ? 2048 : 1024) : 0;
	}
	if (max_size < 1024 || !lite_reaches(g, 1024, true)) {
		return 0;
	}
	for (int size = 4096; size >= 1024; size /= 2) {
		if (size <= max_size && lite_reaches(g, size, false)) {
			return size;
		}
	}
	return 0;
}

/* e's palette rows as gfx.c holds them now: the store is told those whose entries changed since the last time
 * (bust_gpu_store_row), by a hash kept of each; the views of its other rows stay as they are. */
static void lite_store_rows(bust_gl *const g, gl_tex *const e, u32 const id, bust_texture const *const t)
{
	if (!g->gpu.store.on || !t->clut || e->at.rows <= 0 || e->at.rows > (int)t->clut_count) {
		return;
	}
	if (e->row_sums != e->at.rows) {
		u32 *const n = bust_realloc(e->row_sum, (size_t)e->at.rows * sizeof *n);
		if (!n) {
			e->row_sums = 0;
			bust_gpu_store_written(&g->gpu.store, id);
			return;
		}
		e->row_sum = n;
		e->row_sums = 0;
	}
	for (int r = 0; r < e->at.rows; r++) {
		u32 const h = lite_row_sum(t->clut + (size_t)r * 256);
		if (r >= e->row_sums || h != e->row_sum[r]) {
			e->row_sum[r] = h;
			bust_gpu_store_row(&g->gpu.store, id, r);
		}
	}
	e->row_sums = e->at.rows;
}

/* A rectangle of the store resolved into its bound image (gpu_draw.h bust_gpu_store_job): each texel its texture's under
 * the job's palette row, a texel past the texture's edge the one a wrap gives there (a view's ring). */
static void lite_store_resolve(bust_gl *const g, bust_gpu_store_job const *const j)
{
	bust_texture const *const t = g->texels_of ? g->texels_of(g->texels_user, j->tex) : NULL;
	if (!t || t->direct || !t->index || !t->clut || j->row < 0 || j->row >= (int)t->clut_count || j->w <= 0 || j->h <= 0 || !t->w || !t->h) {
		return;
	}
	size_t const count = (size_t)j->w * (size_t)j->h;
	if (count > g->view_px_cap) {
		u16 *const px = bust_realloc(g->view_px, count * sizeof *px);
		if (!px) {
			return;
		}
		g->view_px = px;
		g->view_px_cap = count;
	}
	u16 const *const row = t->clut + (size_t)j->row * 256;
	u16 lut[256];
	for (int i = 0; i < 256; i++) {
		lut[i] = lite_texel(row[i]);
	}
	int const tw = (int)t->w, th = (int)t->h;
	int const x0 = (j->tx % tw + tw) % tw;
	u16 *o = g->view_px;
	for (int y = 0; y < j->h; y++) {
		u8 const *const in = t->index + (size_t)(((j->ty + y) % th + th) % th) * t->w;
		for (int x = 0, at = x0; x < j->w; x++) {
			*o++ = lut[in[at]];
			at = at + 1 == tw ? 0 : at + 1;
		}
	}
	g->glTexSubImage2D(GL_TEXTURE_2D, 0, j->x, j->y, j->w, j->h, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, g->view_px);
	g->stat_store_texels += (u32)count;
}

/* The store's step for the frame (bust_gpu_store_frame), after its last polygon and before its draws: the image made
 * anew where the step asks, and the step's rectangles resolved. */
static void lite_store_step(bust_gl *const g)
{
	bust_gpu_store *const s = &g->gpu.store;
	if (!s->on) {
		return;
	}
	bool remake, changed;
	int const n = bust_gpu_store_frame(s, &g->gpu, false, &remake, &changed);
	if (!n && !remake) {
		return;
	}
	g->glActiveTexture(GL_TEXTURE0);
	if (remake) {
		if (g->lite_store) {
			g->glDeleteTextures(1, &g->lite_store);
		}
		g->glGenTextures(1, &g->lite_store);
		g->glBindTexture(GL_TEXTURE_2D, g->lite_store);
		g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s->w, s->h, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, NULL);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	} else {
		g->glBindTexture(GL_TEXTURE_2D, g->lite_store);
	}
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	for (int i = 0; i < n; i++) {
		lite_store_resolve(g, &s->job[i]);
	}
}

void bust_gl_lite_store(bust_gl const *const g, int *const reach, int *const w, int *const h, int *const views, u32 *const resolved)
{
	int n = 0;
	for (int i = 0; g && i < g->gpu.store.view_count; i++) {
		n += g->gpu.store.view[i].tex && g->gpu.store.view[i].ready;
	}
	*reach = g ? g->lite_reach : 0;
	*w = g && g->lite_store ? g->gpu.store.w : 0;
	*h = g && g->lite_store ? g->gpu.store.h : 0;
	*views = n;
	*resolved = g ? g->stat_store_texels : 0;
}

void bust_gl_texture(bust_gl *const g, u32 const id, bust_texture const *const t)
{
	if (!g || id == 0) {
		return;
	}
	if (id > g->gpu.tex_cap) {
		if (!t) {
			return;
		}
		u32 cap = g->gpu.tex_cap ? g->gpu.tex_cap : 16;
		while (cap < id) {
			cap *= 2;
		}
		gl_tex *n = bust_realloc(g->tex, cap * sizeof(gl_tex));
		if (!n) {
			return;
		}
		memset(n + g->gpu.tex_cap, 0, (cap - g->gpu.tex_cap) * sizeof(gl_tex));
		g->tex = n;
		g->gpu.tex = n;
		g->gpu.tex_size = sizeof(gl_tex);
		g->gpu.tex_cap = cap;
	}
	gl_tex *const e = &g->tex[id - 1];
	/* the lite pipeline holds no plane: the same size again leaves its views to be resolved again where they are drawn */
	if (g->lite && t && e->at.mode == 1 && !t->direct && e->at.w == (int)t->w && e->at.h == (int)t->h) {
		e->at.rows = (int)t->clut_count;
		lite_views_written(g, e, 0, 0, e->at.w, e->at.h);
		lite_store_rows(g, e, id, t);
		bust_gpu_store_written(&g->gpu.store, id);
		return;
	}
	/* the same size again (a block copy, a palette row, the texel animation): rewritten in its place */
	if (t && bust_gpu_tex_in_place(&e->at, t)) {
		int const filter = bust_gpu_filtered(&g->gpu, t);
		if (e->at.rows != (int)t->clut_count || e->at.filter != filter) {
			g->gpu.atlas.layout++;
		}
		e->at.filter = filter;
		e->at.rows = (int)t->clut_count;
		u8 *const pal = e->at.rows > 0 ? bust_gpu_palette_rgba(t) : NULL;
		atlas_write(g, e, t, pal);
		bust_free(pal);
		texels_keep(g, e, t, 0, 0, e->at.w, e->at.h, true);
		return;
	}
	/* a repack brings the texture as it is: a direct one stays where it is, and an indexed one keeps what is known of
	 * its texels */
	bust_texels kept;
	bool keep = false;
	if (g->gpu.atlas.repacking && t && e->at.mode && bust_gpu_tex_same_size(&e->at, t)) {
		if (e->at.mode == 2 && t->direct) {
			return;
		}
		/* a scaled one's: kept while they are its own texels' and its stand-in is what comes again; its plane's kinds are
		 * read from the plane, whose cells the back end did not all hold yet */
		if (bust_gpu_tex_same_rows(&e->at, t) && !e->at.tk.scaled && !(bust_gpu_scale_of(t) > 1 && t->real)) {
			kept = e->at.tk; memset(&e->at.tk, 0, sizeof e->at.tk); keep = true;
		}
	}
	g->gpu.atlas.layout++;   /* its place, its palette or its kind changes */
	bust_texels_free(&e->at.tk);
	if (e->index) {
		g->glDeleteTextures(1, &e->index);
	}
	if (e->pal) {
		g->glDeleteTextures(1, &e->pal);
	}
	if (e->direct) {
		g->glDeleteTextures(1, &e->direct);
	}
	if (e->at.atlas) {
		g->gpu.atlas.lost += (long)e->at.w * e->at.h * (e->at.scale > 1 ? e->at.scale * e->at.scale : 1);
	}
	lite_views_free(g, e);
	bust_gpu_store_drop(&g->gpu.store, id);
	bust_free(e->row_sum);
	memset(e, 0, sizeof(*e));
	if (!t || t->w == 0 || t->h == 0) {
		return;
	}

	e->at.w = (int)t->w;
	e->at.h = (int)t->h;
	e->at.scale = 1;
	if (t->direct) {
		e->at.mode = 2;
		u8 *const px = bust_gpu_direct_rgba(t);
		if (!px) {
			e->at.mode = 0; return;
		}
		e->direct = new_texture(g, RGBA_INTERNAL(g), e->at.w, e->at.h, GL_RGBA, px);
		bust_free(px);
		if (g->lite && pow2(e->at.w) && pow2(e->at.h)) {   /* the sampler's wrap, where ES 2.0 has one */
			g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
			g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
			e->repeat = true;
		}
		texels_keep(g, e, t, 0, 0, e->at.w, e->at.h, false);
		return;
	}
	e->at.mode = 1;
	e->at.rows = (int)t->clut_count;
	if (g->lite) {   /* no plane and no palette go up: a view of it is resolved where a batch first draws it (lite_view_ready) */
		if (keep) {
			bust_texels_free(&kept);
		}
		lite_store_rows(g, e, id, t);
		bust_gpu_store_written(&g->gpu.store, id);
		return;
	}
	e->at.scale = bust_gpu_scale_of(t);
	e->at.filter = bust_gpu_filtered(&g->gpu, t);
	u8 *const pal = e->at.rows > 0 ? bust_gpu_palette_rgba(t) : NULL;
	if (e->at.rows > 0 && !pal) {
		e->at.mode = 0;
		if (keep) {
			bust_texels_free(&kept);
		}
		return;
	}
	if (bust_gpu_atlas_put(&g->gpu.atlas, &e->at)) {
		atlas_write(g, e, t, pal);
	} else {
		/* no room: a texture of its own (drawn in batches of its own) until a repack */
		bool owned;
		u8 const *const plane = bust_gpu_plane(&e->at, t, &owned);
		int const s = e->at.scale;
		if (plane) {
			e->index = new_texture(g, INDEX_INTERNAL(g), e->at.w * s, e->at.h * s, INDEX_FORMAT(g), plane);
		}
		if (owned) {
			bust_free((void *)plane);
		}
		if (pal) {
			e->pal = new_texture(g, RGBA_INTERNAL(g), 256, e->at.rows, GL_RGBA, pal);
		}
	}
	bust_free(pal);
	if (keep) {
		e->at.tk = kept;
	} else {
		texels_keep(g, e, t, 0, 0, e->at.w, e->at.h, true);
	}
}

bool bust_gl_frame_ordered(bust_gl const *const g) { return g && g->gpu.f.order_state == 1; }

bool bust_gl_texture_palette(bust_gl *const g, u32 const id, bust_texture const *const t)
{
	if (!g || !t || id == 0 || id > g->gpu.tex_cap) {
		return false;
	}
	gl_tex *const e = &g->tex[id - 1];
	if (!bust_gpu_tex_same_rows(&e->at, t) || e->at.rows <= 0) {
		return false;
	}
	if (g->lite) {
		lite_views_palette(g, e, t);
		lite_store_rows(g, e, id, t);
		return true;
	}
	if (!e->at.atlas && !e->pal) {
		return false;
	}
	/* entries that change kind need the plane again, which the whole upload has (the caller's next step) */
	if (g->gpu.f.order_on && !bust_texels_palette_keeps(&e->at.tk, t, e->at.rows)) {
		return false;
	}
	u8 *const pal = bust_gpu_palette_rgba(t);
	if (!pal) {
		return false;
	}
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glBindTexture(GL_TEXTURE_2D, e->at.atlas ? g->atlas_pal : e->pal);
	g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, e->at.atlas ? e->at.pbase : 0, 256, e->at.rows, GL_RGBA, GL_UNSIGNED_BYTE, pal);
	bust_free(pal);
	if (g->gpu.f.order_on) {
		bust_texels_palette(&e->at.tk, t, e->at.rows, &g->gpu.atlas.texels_count);
	}
	return true;
}

bool bust_gl_reads_textures(bust_gl const *g) { return g && !g->es2; }

bool bust_gl_texture_read(bust_gl *g, u32 const id, u8 *const out)
{
	if (!g || !out || g->es2 || id == 0 || id > g->gpu.tex_cap) {
		return false;
	}
	gl_tex const *const e = &g->tex[id - 1];
	if ((e->at.mode != 1 && e->at.mode != 2) || e->at.scale > 1) {
		return false;   /* a scaled plane is not the texture's (gfx.c keeps those in memory) */
	}
	GLuint const tex = e->at.mode == 2 ? e->direct : e->at.atlas ? g->atlas_index : e->index;
	int const x = e->at.mode == 1 && e->at.atlas ? e->at.ax : 0, y = e->at.mode == 1 && e->at.atlas ? e->at.ay : 0;
	if (!tex) {
		return false;
	}
	GLint bound = 0;
	g->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
	if (!g->read_fbo) {
		g->glGenFramebuffers(1, &g->read_fbo);
	}
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->read_fbo);
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	bool ok = g->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	size_t const n = (size_t)e->at.w * e->at.h;
	g->glPixelStorei(GL_PACK_ALIGNMENT, 1);
	while (g->glGetError() != GL_NO_ERROR) {
		/* drain the error queue */
	}
	if (ok && e->at.mode == 2) {
		g->glReadPixels(0, 0, e->at.w, e->at.h, GL_RGBA, GL_UNSIGNED_BYTE, out);
		bust_gpu_direct_alpha_back(out, n);
	} else if (ok && !g->es) {
		g->glReadPixels(x, y, e->at.w, e->at.h, GL_RED_INTEGER, GL_UNSIGNED_BYTE, out);
	} else if (ok) {   /* OpenGL ES 3.0 reads an unsigned integer buffer as four 32-bit values a pixel, whatever it holds */
		u32 *const px = bust_alloc(n * 4 * sizeof(u32));
		ok = px != NULL;
		if (ok) {
			g->glReadPixels(x, y, e->at.w, e->at.h, GL_RGBA_INTEGER, GL_UNSIGNED_INT, px);
			for (size_t i = 0; i < n; i++) {
				out[i] = (u8)px[i * 4];
			}
		}
		bust_free(px);
	}
	if (ok && g->glGetError() != GL_NO_ERROR) {
		ok = false;
	}
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
	g->glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)bound);
	return ok;
}

bool bust_gl_texture_rect_texels(bust_gl *const g, u32 const id, bust_texture const *const t, int const x, int const y, int const w, int const h)
{
	if (!g || !t || id == 0 || id > g->gpu.tex_cap || w <= 0 || h <= 0) {
		return false;
	}
	gl_tex *const e = &g->tex[id - 1];
	if (!bust_gpu_tex_rect_ok(&e->at, t, x, y, w, h)) {
		bust_gl_texture(g, id, t);   /* not an indexed texture held at this size: the whole of it */
		return false;
	}
	texels_keep(g, e, t, x, y, w, h, false);
	if (g->lite) {
		lite_views_written(g, e, x, y, w, h);
		bust_gpu_store_rect(&g->gpu.store, &e->at, id, x, y, w, h);
		return false;   /* nothing to send: the views take the texels where they are drawn */
	}
	return true;
}

void bust_gl_texture_rect_upload(bust_gl const *g, u32 const id, bust_texture const *const t, int const x, int const y, int const w, int const h)
{
	if (!g || !t || id == 0 || id > g->gpu.tex_cap || w <= 0 || h <= 0) {
		return;
	}
	gl_tex const *const e = &g->tex[id - 1];
	if (!t->index || !bust_gpu_tex_rect_ok(&e->at, t, x, y, w, h)) {
		return;
	}
	/* only the rectangle's index texels, from the plane's rows (its stride the texture's width) */
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glBindTexture(GL_TEXTURE_2D, e->at.atlas ? g->atlas_index : e->index);
	if (e->at.scale > 1) {   /* the rectangle of the scaled plane, in one packed block */
		int const s = e->at.scale;
		int rx = x, ry = y, rw = w, rh = h, stride;
		bool owned;
		u8 const *const part = bust_gpu_scaled_part(t, s, rx, ry, rw, rh, &stride, &owned);
		int const px = (e->at.atlas ? e->at.ax : 0) + rx * s, py = (e->at.atlas ? e->at.ay : 0) + ry * s;
		if (part && (g->es2 || stride != rw * s)) {   /* rows of a wider plane: one at a time where ES 2.0 has no row length */
			if (g->es2) {
				for (int r = 0; r < rh * s; r++) {
					g->glTexSubImage2D(GL_TEXTURE_2D, 0, px, py + r, rw * s, 1, INDEX_FORMAT(g), GL_UNSIGNED_BYTE, part + (size_t)r * stride);
				}
			} else {
				g->glPixelStorei(GL_UNPACK_ROW_LENGTH, stride);
				g->glTexSubImage2D(GL_TEXTURE_2D, 0, px, py, rw * s, rh * s, INDEX_FORMAT(g), GL_UNSIGNED_BYTE, part);
				g->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
			}
		} else if (part) {
			g->glTexSubImage2D(GL_TEXTURE_2D, 0, px, py, rw * s, rh * s, INDEX_FORMAT(g), GL_UNSIGNED_BYTE, part);
		}
		if (owned) {
			bust_free((void *)part);
		}
		return;
	}
	if (g->es2) {   /* no GL_UNPACK_ROW_LENGTH there: a row at a time */
		for (int r = 0; r < h; r++) {
			g->glTexSubImage2D(GL_TEXTURE_2D, 0, (e->at.atlas ? e->at.ax : 0) + x, (e->at.atlas ? e->at.ay : 0) + y + r, w, 1, INDEX_FORMAT(g), GL_UNSIGNED_BYTE,
				t->index + (size_t)(y + r) * t->w + (size_t)x);
		}
		return;
	}
	g->glPixelStorei(GL_UNPACK_ROW_LENGTH, e->at.w);
	g->glTexSubImage2D(GL_TEXTURE_2D, 0, (e->at.atlas ? e->at.ax : 0) + x, (e->at.atlas ? e->at.ay : 0) + y, w, h, INDEX_FORMAT(g), GL_UNSIGNED_BYTE,
		t->index + (size_t)y * t->w + (size_t)x);
	g->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void bust_gl_texture_rect(bust_gl *g, u32 const id, bust_texture const *const t, int const x, int const y, int const w, int const h)
{
	if (bust_gl_texture_rect_texels(g, id, t, x, y, w, h)) {
		bust_gl_texture_rect_upload(g, id, t, x, y, w, h);
	}
}

bool bust_gl_filters(bust_gl const *const g) { return g && !g->es; }

void bust_gl_set_filter(bust_gl *const g, int const filter, bool const letters)
{
	if (!g || g->es || (g->gpu.filter == filter && g->gpu.letters == letters)) {
		return;
	}
	g->gpu.filter = filter;
	g->gpu.letters = letters;
	scene_prog (*const sets[])[2] = { g->scene, g->fx_scene, g->solid, g->mesh, g->fx_mesh, g->mesh_solid };
	for (size_t k = 0; k < BUST_ARRAY_LEN(sets); k++) {
		for (int v = 0; v < 4; v++) {
			scene_prog const *const sp = &sets[k][v >> 1][v & 1];
			if (sp->prog && sp->filter >= 0) {
				g->glUseProgram(sp->prog);
				g->glUniform1i(sp->filter, filter);
			}
		}
	}
}

void bust_gl_atlas_clear(bust_gl *g)
{
	if (!g) {
		return;
	}
	if (g->gpu.atlas.grow) {   /* more rows: a larger texture in the old one's place */
		g->gpu.atlas.h = bust_gpu_atlas_next_h(&g->gpu.atlas);
		g->glDeleteTextures(1, &g->atlas_index);
		g->atlas_index = new_texture(g, INDEX_INTERNAL(g), g->gpu.atlas.w, g->gpu.atlas.h, INDEX_FORMAT(g), NULL);
	}
	if (g->gpu.atlas.pal_grow) {
		g->gpu.atlas.pal_h = bust_gpu_atlas_next_pal_h(&g->gpu.atlas);
		g->glDeleteTextures(1, &g->atlas_pal);
		g->atlas_pal = new_texture(g, RGBA_INTERNAL(g), 256, g->gpu.atlas.pal_h, GL_RGBA, NULL);
	}
	bust_gpu_atlas_empty(&g->gpu.atlas);
	for (u32 i = 0; i < g->gpu.tex_cap; i++) {
		g->tex[i].at.atlas = false;   /* their places are free; the caller uploads them again */
	}
	atlas_reserve_flat(g);
}

/* ── frame ─────────────────────────────────────────────────────────────────── */

bust_gpu *bust_gl_base(bust_gl *g) { return &g->gpu; }

void bust_gl_begin(bust_gl *g, u32 const clear_color)
{
	if (!g) {
		return;
	}
	bust_gpu_frame_begin(&g->gpu.f, clear_color);
	if (g->lite && !(++g->view_frame & 0xff)) {
		lite_views_sweep(g);
	}
}

void bust_gl_frame_used(bust_gl *g)
{
	if (g) {
		g->frame_want = true;
	}
}

/* ── the GPU meshes ────────────────────────────────────────────────────────── */

_Static_assert(sizeof(bust_mesh_rec) == 128, "mesh.vert's FACE: eight texels of four words");
enum { MESH_ROW_FACES = 128 };

/* A mesh program's uniform blocks and its faces' texture unit. */
static void mesh_bind(bust_gl const *const g, scene_prog *const sp)
{
	static char const *const block[3] = { "Nodes", "Lights", "Meshes" };
	scene_uniforms(g, sp);
	for (GLuint k = 0; k < 3; k++) {
		GLuint const bi = g->glGetUniformBlockIndex(sp->prog, block[k]);
		if (bi != GL_INVALID_INDEX) {
			g->glUniformBlockBinding(sp->prog, bi, k);
		}
	}
	g->glUseProgram(sp->prog);
	g->glUniform1i(g->glGetUniformLocation(sp->prog, "uFaces"), 3);
}

/* The mesh programs of one set (plain, or a shader effect's): the vertex shader `vs` (the shared one, or an effect's with its
 * vertex stage) with each fragment variant. */
static bool mesh_programs(bust_gl *g, scene_prog set[2][2], GLuint const vs, char const *const extra_defs, char const *const pre, char *err, size_t err_size)
{
	for (int v = 0; v < 4; v++) {
		char defs[96];
		snprintf(defs, sizeof defs, "%s%s", scene_defines[v >> 1][v & 1], extra_defs);
		scene_prog *const sp = &set[v >> 1][v & 1];
		GLuint const p = link_program_vs(g, defs, pre, vs, NULL, scene_fs, err, err_size);
		if (!p) {
			return false;
		}
		sp->prog = p;
		mesh_bind(g, sp);
	}
	return true;
}

/* The hull's fragment shader (vk/hull.frag): the line's colour, and in the alpha its part's mark. No texel, no test. */
static char const *const hull_fs =
	"in vec3 vCol;\n"
	"flat in float vMark;\n"
	"out vec4 outColor;\n"
	"void main() { outColor = vec4(vCol, vMark); }\n";

/* An outline's hull program: the meshes' vertex shader `vs` built as the hull (HULL, and an effect's outline code). */
static bool hull_make(bust_gl *const g, scene_prog *const sp, GLuint const vs, char *err, size_t const err_size)
{
	GLuint const p = link_program_vs(g, "", NULL, vs, NULL, hull_fs, err, err_size);
	if (!p) {
		return false;
	}
	sp->prog = p;
	mesh_bind(g, sp);
	return true;
}

/* The back end's own hull program, made at the first call. */
static void hull_own(bust_gl *const g)
{
	if (!g->hull.prog && !g->hull_tried && g->mesh_ok) {
		char err[600] = "";
		g->hull_tried = true;
		GLuint const vs = compile(g, GL_VERTEX_SHADER, "#define HULL 1\n", NULL, bust_mesh_vs_glsl, err, sizeof err);
		if (!vs || !hull_make(g, &g->hull, vs, err, sizeof err)) {
			bust_warnf("gl: no outlines: %s\n", err);
		}
		if (vs) {
			g->glDeleteShader(vs);
		}
	}
}

/* The hull program the outlines are drawn with: the effect's own, else the back end's. */
static scene_prog *hull_program(bust_gl *const g)
{
	if (g->fx_hull.prog) {
		return &g->fx_hull;
	}
	hull_own(g);
	return g->hull.prog ? &g->hull : NULL;
}

/* The meshes' shader, buffers and blocks, made at the first call; whether the context has them. */
static bool mesh_init(bust_gl *g)
{
	if (g->es2) {
		return false;
	}
	if (g->mesh_tried) {
		return g->mesh_ok;
	}
	g->mesh_tried = true;
	if (!g->glBindBufferBase || !g->glGetUniformBlockIndex || !g->glUniformBlockBinding || !g->glBufferSubData) {
		return false;
	}
	GLint block = 0;
	g->glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &block);
	if (block < BUST_MESH_NODES_MAX * 48) {
		bust_infof("gl: no GPU meshes (uniform blocks of %d bytes)\n", (int)block); return false;
	}
	char err[600] = "";
	g->mesh_vs = compile(g, GL_VERTEX_SHADER, "", NULL, bust_mesh_vs_glsl, err, sizeof err);
	/* a prebuild's: the vertex shader, which an effect's mesh programs are linked with, and the meshes' own programs only
	 * where the game's back end has yet to make them (bust_gl_prebuild_effect `meshes`) */
	if (!g->mesh_vs || ((!g->prebuild || g->prebuild_meshes) && (!mesh_programs(g, g->mesh, g->mesh_vs, "", NULL, err, sizeof err)
		|| (g->gpu.f.order_on && !mesh_programs(g, g->mesh_solid, g->mesh_vs, "#define SOLID 1\n", NULL, err, sizeof err))))) {
		bust_warnf("gl: no GPU meshes: %s\n", err);
		return false;
	}
	g->glGenVertexArrays(1, &g->mesh_vao);
	g->glBindVertexArray(g->mesh_vao);
	g->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ebo);   /* the frame's indices address both kinds of vertex */
	/* a corner's one attribute, aOrder, from its own buffer: on in an ordered frame's draw alone (draw_ordered), else the
	 * constant 0; the rest is its face's record */
	g->glGenBuffers(1, &g->mesh_obuf);
	g->glBindBuffer(GL_ARRAY_BUFFER, g->mesh_obuf);
	g->glVertexAttribPointer(0, 1, GL_FLOAT, GL_FALSE, (GLsizei)sizeof(f32), (void const *)0);
	g->glDisableVertexAttribArray(0);
	g->glBindVertexArray(g->vao);
	g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	g->glGenBuffers(3, g->mesh_ubo);
	gl_errors_after(g, "the meshes' setup");
	g->mesh_ok = true;
	return true;
}

int bust_gl_max_frame(bust_gl const *const g) { return g ? g->frame_max : 0; }

bool bust_gl_mesh_capable(bust_gl *const g)
{
	/* a shader effect's shade or vertex stage needs its mesh programs too */
	return g && mesh_init(g) && (!g->fx_scene_on || g->fx_mesh[1][1].prog);
}

void bust_gl_mesh_records(bust_gl *const g, bust_mesh_rec const *v, int first, int count, int const total)
{
	if (!g || !g->mesh_ok || !v || total <= 0 || count <= 0) {
		return;
	}
	int const rows = (total + MESH_ROW_FACES - 1) / MESH_ROW_FACES;
	if (!g->mesh_faces) {
		g->glGenTextures(1, &g->mesh_faces);
	}
	g->glBindTexture(GL_TEXTURE_2D, g->mesh_faces);
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	if (rows > g->mesh_rows) {   /* a taller texture: every face again */
		int cap = g->mesh_rows ? g->mesh_rows : 8;
		while (cap < rows) {
			cap *= 2;
		}
		g->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32I, MESH_ROW_FACES * 8, cap, 0, GL_RGBA_INTEGER, GL_INT, NULL);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		g->mesh_rows = cap;
		first = 0;
		count = total;
	}
	/* the rows the faces are in: the whole ones at once, then the last one's faces when it is not full */
	int const r0 = first / MESH_ROW_FACES, r1 = (first + count - 1) / MESH_ROW_FACES, whole = total / MESH_ROW_FACES;
	int const full = r1 < whole ? r1 + 1 : whole;
	if (full > r0) {
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, r0, MESH_ROW_FACES * 8, full - r0, GL_RGBA_INTEGER, GL_INT, v + (size_t)r0 * MESH_ROW_FACES);
	}
	if (r1 >= whole) {
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, whole, (total - whole * MESH_ROW_FACES) * 8, 1, GL_RGBA_INTEGER, GL_INT,
			v + (size_t)whole * MESH_ROW_FACES);
	}
}

void bust_gl_mesh_frame(bust_gl *const g, s32 const (*node_m)[3][4], s32 const (*node_l)[3][4], s32 const (*mesh_i)[4][4], f32 const (*mesh_f)[3][4],
	bool const whole_pixels)
{
	if (!g || !g->mesh_ok) {
		return;
	}
	g->gpu.f.mesh_frame = true;
	g->gpu.f.mesh_whole = whole_pixels;
	/* the meshes' block: the integers, then the floats (mesh.vert Meshes) */
	u8 meshes[BUST_MESH_MAX * (64 + 48)];
	memcpy(meshes, mesh_i, BUST_MESH_MAX * 64);
	memcpy(meshes + BUST_MESH_MAX * 64, mesh_f, BUST_MESH_MAX * 48);
	void const *const data[3] = { node_m, node_l, meshes };
	size_t const size[3] = { BUST_MESH_NODES_MAX * 48, BUST_MESH_NODES_MAX * 48, sizeof meshes };
	for (int k = 0; k < 3; k++) {
		g->glBindBuffer(GL_UNIFORM_BUFFER, g->mesh_ubo[k]);
		g->glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)size[k], data[k], GL_STREAM_DRAW);
	}
}

static void draw_batches(bust_gl *g, int depth_test, int w, int h, bool ps1);

void bust_gl_flat_bake(bust_gl *const g)
{
	if (!g || !g->gpu.f.flat_st.vtx_count || g->gpu.f.fu_w <= 0 || g->gpu.f.fu_h <= 0) {
		return;
	}
	bust_gl_finish(g);
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
	g->glViewport(0, 0, g->gpu.f.w, g->gpu.f.h);
	bust_gpu_stream_swap(&g->gpu.f.st, &g->gpu.f.flat_st);
	draw_batches(g, false, g->gpu.f.fu_w, g->gpu.f.fu_h, g->ps1_colour);
	bust_gpu_stream_swap(&g->gpu.f.st, &g->gpu.f.flat_st);
}

/* A layer drawn over the finished picture blends its lettering (BUST_GPU_LETTER) by its share of each pixel. */
static bool layer_covers(bust_gl const *const g) { return g->drawing_screen && g->gpu.filter != 0; }

/* `blend` a bust_blend, or LETTER_BLEND: the lettering's opaque draw in a layer over the picture. */
enum { LETTER_BLEND = 0x100 };
static void set_blend(bust_gl const *const g, int const blend)
{
	/* under a shade stage a blended draw of the frame leaves its alpha, the scene's part (fx_part), as it is */
	if (g->fx_shade_on && !g->drawing_screen) {
		GLboolean const a = blend == BUST_BLEND_OPAQUE ? GL_TRUE : GL_FALSE;
		g->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, a);
	}
	switch (blend) {
	case BUST_BLEND_ADDITIVE:
		g->glEnable(GL_BLEND);
		g->glBlendEquation(GL_FUNC_ADD);
		g->glBlendFunc(GL_ONE, GL_ONE);
		break;
	case BUST_BLEND_SUBTRACTIVE:
		g->glEnable(GL_BLEND);
		g->glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);   /* dst - src */
		g->glBlendFunc(GL_ONE, GL_ONE);
		break;
	case BUST_BLEND_AVG:
		/* 0.5 * src + 0.5 * dst through the constant colour. */
		g->glEnable(GL_BLEND);
		g->glBlendEquation(GL_FUNC_ADD);
		g->glBlendColor(0.5f, 0.5f, 0.5f, 0.5f);
		g->glBlendFunc(GL_CONSTANT_COLOR, GL_CONSTANT_COLOR);
		break;
	case BUST_BLEND_QUARTER:
		/* B + F / 4 through the constant colour. */
		g->glEnable(GL_BLEND);
		g->glBlendEquation(GL_FUNC_ADD);
		g->glBlendColor(0.25f, 0.25f, 0.25f, 0.25f);
		g->glBlendFunc(GL_CONSTANT_COLOR, GL_ONE);
		break;
	case LETTER_BLEND:   /* by the shader's alpha: 1 but on the lettering's edges */
		g->glEnable(GL_BLEND);
		g->glBlendEquation(GL_FUNC_ADD);
		g->glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		break;
	default:
		g->glDisable(GL_BLEND);
		break;
	}
}

/* The window depths the next draws write: from `near` to 1 (0: as they come; 1: the far plane alone). */
static void depth_range(bust_gl const *const g, f32 const near)
{
	if (g->es) {
		if (g->glDepthRangef) {
			g->glDepthRangef(near, 1.0f);
		}
	} else if (g->glDepthRange) {
		g->glDepthRange((double)near, 1.0);
	}
}

/* The batches into the bound target: `w` x `h` the vertices' space, `ps1` the console's colour variant. */
static GLenum compare_func(bust_gpu_compare const c) { return c == BUST_GPU_ALWAYS ? GL_ALWAYS : c == BUST_GPU_LEQUAL ? GL_LEQUAL : GL_LESS; }

/* The textures a batch's vertices address: the atlas's index plane and palettes, one texture's own, or a direct one (the last
 * frame: the target is bottom-up, v was flipped); 0 the ones it does not use. False when the texture is gone. */
static bool batch_textures(bust_gl const *const g, bust_gpu_batch const *const b, GLuint *const index, GLuint *const pal, GLuint *direct)
{
	*index = *pal = *direct = 0;
	if (b->tex != BUST_GPU_ATLAS) {
		gl_tex const *const t = b->tex == BUST_GFX_FRAME_TEXTURE ? &g->frame : (b->tex && b->tex <= g->gpu.tex_cap) ? &g->tex[b->tex - 1] : NULL;
		if (!t || !t->at.mode) {
			return false;
		}
		if (t->at.mode == 2) {
			*direct = t->direct; return *direct != 0;
		}
		if (!t->at.atlas) {
			*index = t->index; *pal = t->pal; return true;
		}
	}
	*index = g->atlas_index;
	*pal = g->atlas_pal;
	return true;
}

/* draw_batches' loop for the lite pipeline, the stream's vertices and indices bound: the same depth, mask and blend states
 * and the same two passes; a batch's texture is its view's (resolved here when it is new or was written), a direct
 * texture's or the last frame's, and its program wraps the texel only where the sampler cannot and a polygon leaves
 * its texture. */
static void draw_lite(bust_gl *const g, int const depth_test, int const w, int const h, bool const ps1, GLenum const idx_type, size_t const idx_size)
{
	bool ready[LITE_KINDS] = { false };
	int cur = -1, last_pass[LITE_KINDS];
	GLuint last_tex[LITE_KINDS];   /* the texture a program's uniforms place the texels of, and its storage's width */
	int last_pw[LITE_KINDS];
	for (int k = 0; k < LITE_KINDS; k++) {
		last_pass[k] = -1;
		last_tex[k] = 0;
		last_pw[k] = 0;
	}
	bust_gpu_compare last_compare = depth_test == 1 ? BUST_GPU_LEQUAL : BUST_GPU_LESS;
	if (depth_test) {
		g->glEnable(GL_DEPTH_TEST);
		g->glDepthFunc(compare_func(last_compare));
		g->glDepthMask(GL_TRUE);
	} else {
		g->glDisable(GL_DEPTH_TEST);
	}
	int last_blend = -1, last_mask = -1, last_far = depth_test == 2 ? -1 : 0, last_write = 1;
	GLuint bound = 0;
	g->glActiveTexture(GL_TEXTURE0);
	for (int i = 0; i < g->gpu.f.st.batch_count; i++) {
		bust_gpu_batch const *const b = &g->gpu.f.st.batches[i];
		int const bl = b->blend & 0xff;
		int const mask = (b->blend & 0x100) != 0;
		bool const inside = (b->blend & BUST_GPU_INSIDE) != 0, near = (b->blend & BUST_GPU_NEAR) != 0;
		GLuint tex = 0;
		int kind = LITE_FLAT;
		int tw = 1, th = 1, pw = 1, ph = 1, off = 0;   /* the texture's size, its storage's, and its first texel's place there */
		bool const stored = b->tex == BUST_GPU_ATLAS && (b->blend & BUST_GPU_STORED);
		if (b->tex == BUST_GFX_FRAME_TEXTURE) {
			tex = g->frame.at.mode ? g->frame.direct : 0;
			kind = LITE_DIRECT;
			tw = pw = g->gpu.f.w; th = ph = g->gpu.f.h;
		} else if (stored) {   /* the store's: every view's texels in one texture, the untextured polygons among them */
			tex = g->lite_store;
			kind = LITE_STORE;
			tw = pw = g->gpu.store.w; th = ph = g->gpu.store.h;
		} else if (b->tex != BUST_GPU_ATLAS) {
			u32 const id = bust_gpu_key_tex(b->tex);
			gl_tex *const e = id && id <= g->gpu.tex_cap ? &g->tex[id - 1] : NULL;
			if (e && e->at.mode == 2) {
				tex = e->direct;
				kind = inside || e->repeat ? LITE_DIRECT : LITE_DIRECT_WRAP;
				tw = pw = e->at.w; th = ph = e->at.h;
			} else if (e && e->at.mode == 1) {
				lite_view *const v = lite_view_of(g, id, e, bust_gpu_key_row(b->tex));
				if (v && lite_view_ready(g, v, &bound, !inside)) {
					tex = v->tex;
					kind = inside || near || v->repeat ? LITE_VIEW : LITE_VIEW_WRAP;
					tw = v->w; th = v->h; pw = v->pw; ph = v->ph; off = v->repeat ? 0 : 1;
				}
			}
		}
		if (b->tex != BUST_GPU_ATLAS || stored ? !tex : b->mode != 0) {
			continue;   /* a texture that is gone, or one with nothing to resolve it from */
		}
		bust_gpu_depth const d = bust_gpu_batch_depth(depth_test, b->blend);
		if (d.compare != last_compare) {
			g->glDepthFunc(compare_func(d.compare)); last_compare = d.compare;
		}
		if (d.write != last_write) {
			g->glDepthMask(d.write ? GL_TRUE : GL_FALSE); last_write = d.write;
		}
		if (d.far_plane != last_far) {
			depth_range(g, d.far_plane ? 1.0f : 0.0f); last_far = d.far_plane;
		}
		if (mask != last_mask) {
			if (mask) {
				g->glEnable(GL_STENCIL_TEST);
				g->glStencilFunc(GL_NOTEQUAL, 1, 0xff);   /* pass where unmarked; REPLACE writes the ref */
				g->glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
			} else {
				g->glDisable(GL_STENCIL_TEST);
			}
			last_mask = mask;
		}
		lite_prog const *const lp = &g->lite_scene[kind][ps1 ? 1 : 0];
		if (cur != kind) {
			g->glUseProgram(lp->prog);
			cur = kind;
			if (!ready[kind]) {
				g->glUniform2f(lp->size, (GLfloat)w, (GLfloat)h);
				g->glUniform1i(lp->tex, 0);
				g->glUniform1i(lp->dither, g->no_dither ? 0 : 1);
				g->glUniform1f(lp->flip, (GLfloat)((h - 1) & 3));
				ready[kind] = true;
				last_tex[kind] = 0;
			}
		}
		if (tex && (tex != last_tex[kind] || pw != last_pw[kind])) {   /* a view made again may take its old name */
			if (kind == LITE_VIEW_WRAP || kind == LITE_DIRECT_WRAP) {   /* the fraction of a period, then the texel's place */
				g->glUniform3f(lp->texel, 1.0f / (GLfloat)tw, 1.0f / (GLfloat)th, 0.0f);
				g->glUniform3f(lp->period, (GLfloat)tw, (GLfloat)th, (GLfloat)off);
				g->glUniform2f(lp->inv, 1.0f / (GLfloat)pw, 1.0f / (GLfloat)ph);
			} else {
				g->glUniform3f(lp->texel, 1.0f / (GLfloat)pw, 1.0f / (GLfloat)ph, (GLfloat)off);
			}
			last_tex[kind] = tex;
			last_pw[kind] = pw;
		}
		if (tex && tex != bound) {
			g->glBindTexture(GL_TEXTURE_2D, tex); bound = tex;
		}
		void const *const at = (void const *)((size_t)b->first * idx_size);
		if (b->mode && bl != BUST_BLEND_OPAQUE) {   /* the STP-clear texels opaque, then the STP-set ones blended */
			if (last_blend != BUST_BLEND_OPAQUE) {
				g->glDisable(GL_BLEND);
			}
			g->glUniform1i(lp->pass, 1);
			bool const zpass = depth_test == 3 && (b->blend & 0x200);   /* the scene's depth: its opaque texels write theirs */
			if (zpass) {
				g->glDepthMask(GL_TRUE);
			}
			g->glDrawElements(GL_TRIANGLES, b->count, idx_type, at); g->stat_draws++; g->stat_vertices += (u32)b->count;
			if (zpass) {
				g->glDepthMask(GL_FALSE);
			}
			set_blend(g, bl);
			last_blend = bl;
			g->glUniform1i(lp->pass, 2);
			last_pass[kind] = 2;
			g->glDrawElements(GL_TRIANGLES, b->count, idx_type, at); g->stat_draws++; g->stat_vertices += (u32)b->count;
			continue;
		}
		if (bl != last_blend) {
			set_blend(g, bl);
			last_blend = bl;
		}
		if (last_pass[kind] != 0) {
			g->glUniform1i(lp->pass, 0); last_pass[kind] = 0;
		}
		g->glDrawElements(GL_TRIANGLES, b->count, idx_type, at); g->stat_draws++; g->stat_vertices += (u32)b->count;
	}
	g->glDisable(GL_STENCIL_TEST);
	g->glDisable(GL_BLEND);
	g->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	if (last_far == 1) {
		depth_range(g, 0.0f);
	}
	if (depth_test) {
		g->glDepthMask(GL_TRUE);
	}
}

static void draw_batches(bust_gl *const g, int const depth_test, int const w, int const h, bool ps1)
{
	if (g->gpu.f.st.idx_count == 0) {
		return;
	}
	if (!g->es2) {
		g->glBindVertexArray(g->vao);
	}
	g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	g->glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx)),
		g->gpu.f.st.vtx, GL_STREAM_DRAW);
	g->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ebo);
	if (g->es2) {
		scene_layout(g);
	}
	/* the indices as they are, or narrowed to 16 bits where the driver draws no others (ES 2.0 without
	 * OES_element_index_uint): a triangle with a corner past the 65536th vertex is then left out */
	GLenum const idx_type = g->idx32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
	size_t const idx_size = g->idx32 ? sizeof(u32) : sizeof(u16);
	if (g->idx32) {
		g->glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->gpu.f.st.idx_count * sizeof(u32)), g->gpu.f.st.idx, GL_STREAM_DRAW);
	} else {
		if (g->gpu.f.st.idx_count > g->idx16_cap) {
			u16 *n = bust_realloc(g->idx16, (size_t)g->gpu.f.st.idx_count * sizeof(u16));
			if (!n) {
				return;
			}
			g->idx16 = n;
			g->idx16_cap = g->gpu.f.st.idx_count;
		}
		for (int i = 0; i + 2 < g->gpu.f.st.idx_count; i += 3) {
			bool const fits = g->gpu.f.st.idx[i] < 65536 && g->gpu.f.st.idx[i + 1] < 65536 && g->gpu.f.st.idx[i + 2] < 65536;
			for (int k = 0; k < 3; k++) {
				g->idx16[i + k] = fits ? (u16)g->gpu.f.st.idx[i + k] : 0;   /* three corners at vertex 0: no area */
			}
			if (!fits && !g->idx_lost) {
				g->idx_lost = true; bust_warnf("gl: more than 65536 vertices in a draw on a driver with 16-bit indices: the rest is left out\n");
			}
		}
		g->glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->gpu.f.st.idx_count * sizeof(u16)), g->idx16, GL_STREAM_DRAW);
	}
	if (g->lite) {
		draw_lite(g, depth_test, w, h, ps1, idx_type, idx_size);
		return;
	}
	/* the two variants this draw can use (palette and direct textures, with the console's colour or not): each is set up
	 * when a batch first needs it */
	bool const fx = g->fx_scene_on && !g->drawing_screen;   /* the shader effects stay off the screen layer */
	scene_prog (*const set)[2] = fx ? g->fx_scene : g->scene;
	scene_prog (*const mset)[2] = fx ? g->fx_mesh : g->mesh;   /* the mesh faces' (the same fragment shaders) */
	scene_prog *const variant[4] = { &set[0][ps1 ? 1 : 0], &set[1][ps1 ? 1 : 0], &mset[0][ps1 ? 1 : 0], &mset[1][ps1 ? 1 : 0] };   /* [src * 2 + direct] */
	bool ready[4] = { false, false, false, false };
	int cur = -1, cur_src = 0, last_pass[4] = { -1, -1, -1, -1 };
	bust_gpu_compare last_compare = depth_test == 1 ? BUST_GPU_LEQUAL : BUST_GPU_LESS;
	if (depth_test) {
		g->glEnable(GL_DEPTH_TEST);
		g->glDepthFunc(compare_func(last_compare));
		g->glDepthMask(GL_TRUE);
	} else {
		g->glDisable(GL_DEPTH_TEST);
	}
	/* the scene's depth: the zgroup faces' steps for the corners this frame draws (mesh.vert aOrder, ORDERED 2) */
	bool const steps = depth_test == 3 && g->mesh_ok && g->gpu.f.morder_hi > g->gpu.f.morder_lo;
	if (steps) {
		g->glBindVertexArray(g->mesh_vao);
		g->glBindBuffer(GL_ARRAY_BUFFER, g->mesh_obuf);
		if (g->mesh_obuf_cap < g->gpu.f.morder_cap) {
			g->glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->gpu.f.morder_cap * sizeof(f32)), NULL, GL_STREAM_DRAW);
			g->mesh_obuf_cap = g->gpu.f.morder_cap;
		}
		g->glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)((size_t)g->gpu.f.morder_lo * sizeof(f32)), (GLsizeiptr)((size_t)(g->gpu.f.morder_hi - g->gpu.f.morder_lo) * sizeof(f32)),
			g->gpu.f.morder + g->gpu.f.morder_lo);
		g->glEnableVertexAttribArray(0);
		g->glBindVertexArray(g->vao);
		g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	}
	int const want_ordered = depth_test == 3 ? 2 : 0;
	/* the state the batches change, set only when it differs from the last batch's (a call into the driver each) */
	int last_blend = -1, last_mask = -1, last_far = depth_test == 2 ? -1 : 0, last_write = 1, last_iw = -1, last_ih = -1, last_ph = -1;
	GLuint bound_index = 0, bound_pal = 0, bound_direct = 0;
	bool hull_ready = false;
	for (int i = 0; i < g->gpu.f.st.batch_count; i++) {
		bust_gpu_batch const *b = &g->gpu.f.st.batches[i];
		int const bl = b->blend & 0xff;
		int const mask = (b->blend & 0x100) != 0;
		bust_gpu_depth const d = bust_gpu_batch_depth(depth_test, b->blend);
		if (d.compare != last_compare) {
			g->glDepthFunc(compare_func(d.compare)); last_compare = d.compare;
		}
		if (d.write != last_write) {
			g->glDepthMask(d.write ? GL_TRUE : GL_FALSE); last_write = d.write;
		}
		if (d.far_plane != last_far) {
			depth_range(g, d.far_plane ? 1.0f : 0.0f); last_far = d.far_plane;
		}
		if (mask != last_mask) {
			if (mask) {
				g->glEnable(GL_STENCIL_TEST);
				g->glStencilFunc(GL_NOTEQUAL, 1, 0xff);   /* pass where unmarked; REPLACE writes the ref */
				g->glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
			} else {
				g->glDisable(GL_STENCIL_TEST);
			}
			last_mask = mask;
		}
		GLuint want_index, want_pal, want_direct;
		if (!batch_textures(g, b, &want_index, &want_pal, &want_direct)) {
			continue;
		}
		bool const hull = (b->blend & BUST_GPU_HULL) != 0;   /* an outline's hull: mesh faces by the hull's shaders, no texture */
		scene_prog *const hp = hull ? hull_program(g) : NULL;
		if (hull && !hp) {
			continue;
		}
		int const direct = want_direct != 0;
		int const pv = b->src * 2 + direct;
		scene_prog *const sp = hull ? hp : variant[pv];
		if (b->src && !sp->prog) {
			continue;   /* no mesh program (a shader effect's did not build): gfx.c draws no mesh then */
		}
		if (b->src != cur_src) {   /* the vertices the indices address: the frame's polygons, or the meshes' own */
			cur_src = b->src;
			g->glBindVertexArray(cur_src ? g->mesh_vao : g->vao);
			if (cur_src) {
				for (GLuint k = 0; k < 3; k++) {
					g->glBindBufferBase(GL_UNIFORM_BUFFER, k, g->mesh_ubo[k]);
				}
				g->glActiveTexture(GL_TEXTURE3);
				g->glBindTexture(GL_TEXTURE_2D, g->mesh_faces);
			}
		}
		if (hull) {
			if (cur != 4) {
				g->glUseProgram(hp->prog);
				cur = 4;
				if (!hull_ready) {
					g->glUniform2f(hp->size, (GLfloat)w, (GLfloat)h);
					if (hp == &g->fx_hull) {
						g->glUniform1f(hp->fx_time, g->fx_time);
						g->glUniform1fv(hp->fx_state, BUST_GL_FX_STATE, g->fx_state);
						for (int k = 0; k < g->fx_params; k++) {
							g->glUniform1f(hp->fx[k], g->fx_param[k]);
						}
					}
					if (hp->ordered >= 0 && hp->ordered_now != want_ordered) {
						g->glUniform1i(hp->ordered, want_ordered); hp->ordered_now = want_ordered;
					}
					hull_ready = true;
				}
			}
			if (last_blend != BUST_BLEND_OPAQUE) {
				set_blend(g, BUST_BLEND_OPAQUE);
				last_blend = BUST_BLEND_OPAQUE;
			}
			g->glDrawElements(GL_TRIANGLES, b->count, idx_type, (void const *)((size_t)b->first * idx_size)); g->stat_draws++; g->stat_vertices += (u32)b->count;
			continue;
		}
		/* the ES 2.0 shaders address texels by fractions: the bound index texture's size and the palette texture's rows */
		int iw = 0, ih = 0, ph = 0;
		if (g->es2 && !direct) {
			gl_tex const *const own = b->tex != BUST_GPU_ATLAS && b->tex != BUST_GFX_FRAME_TEXTURE && b->tex <= g->gpu.tex_cap && !g->tex[b->tex - 1].at.atlas ? &g->tex[b->tex - 1] : NULL;
			iw = own ? own->at.w * (own->at.scale > 1 ? own->at.scale : 1) : g->gpu.atlas.w;
			ih = own ? own->at.h * (own->at.scale > 1 ? own->at.scale : 1) : g->gpu.atlas.h;
			ph = own ? (own->at.rows > 0 ? own->at.rows : 1) : g->gpu.atlas.pal_h;
		}
		if (cur != pv) {
			g->glUseProgram(sp->prog);
			cur = pv;
			if (!ready[pv]) {
				g->glUniform2f(sp->size, (GLfloat)w, (GLfloat)h);
				g->glUniform1i(sp->index, 0);
				g->glUniform1i(sp->pal, 1);
				g->glUniform1i(sp->direct, 2);
				g->glUniform1i(sp->dither, g->no_dither ? 0 : 1);
				if (sp->cover >= 0) {
					g->glUniform1i(sp->cover, layer_covers(g) ? 1 : 0);
				}
				if (g->fx_scene_on) {
					g->glUniform1f(sp->fx_time, g->fx_time);
					g->glUniform1fv(sp->fx_state, BUST_GL_FX_STATE, g->fx_state);
					for (int k = 0; k < g->fx_params; k++) {
						g->glUniform1f(sp->fx[k], g->fx_param[k]);
					}
				}
				if (sp->ordered >= 0 && sp->ordered_now != want_ordered) {
					g->glUniform1i(sp->ordered, want_ordered); sp->ordered_now = want_ordered;
				}
				ready[pv] = true;
			}
		}
		if (g->es2 && !direct && (iw != last_iw || ih != last_ih || ph != last_ph)) {
			g->glUniform2f(sp->index_size, (GLfloat)iw, (GLfloat)ih);
			g->glUniform1f(sp->pal_h, (GLfloat)ph);
			last_iw = iw; last_ih = ih; last_ph = ph;
		}
		if (want_index && want_index != bound_index) {
			g->glActiveTexture(GL_TEXTURE0); g->glBindTexture(GL_TEXTURE_2D, want_index); bound_index = want_index;
		}
		if (want_pal && want_pal != bound_pal) {
			g->glActiveTexture(GL_TEXTURE1); g->glBindTexture(GL_TEXTURE_2D, want_pal); bound_pal = want_pal;
		}
		if (want_direct && want_direct != bound_direct) {
			g->glActiveTexture(GL_TEXTURE2); g->glBindTexture(GL_TEXTURE_2D, want_direct); bound_direct = want_direct;
		}
		/* A textured semi-transparent batch takes two passes: the STP-clear
		 * texels opaque, then the STP-set ones blended. The depth test and
		 * write are the same in both; the texels of the two passes are disjoint. */
		if (b->mode && bl != BUST_BLEND_OPAQUE) {
			if (last_blend != BUST_BLEND_OPAQUE) {
				g->glDisable(GL_BLEND);
			}
			g->glUniform1i(sp->pass, 1);
			bool const zpass = depth_test == 3 && (b->blend & 0x200);   /* the scene's depth: its opaque texels write theirs */
			if (zpass) {
				g->glDepthMask(GL_TRUE);
			}
			g->glDrawElements(GL_TRIANGLES, b->count, idx_type, (void const *)((size_t)b->first * idx_size)); g->stat_draws++; g->stat_vertices += (u32)b->count;
			if (zpass) {
				g->glDepthMask(GL_FALSE);
			}
			set_blend(g, bl);
			last_blend = bl;
			g->glUniform1i(sp->pass, 2);
			last_pass[pv] = 2;
			g->glDrawElements(GL_TRIANGLES, b->count, idx_type, (void const *)((size_t)b->first * idx_size)); g->stat_draws++; g->stat_vertices += (u32)b->count;
			continue;
		}
		int const want_blend = bl == BUST_BLEND_OPAQUE && (b->blend & BUST_GPU_LETTER) && layer_covers(g) ? LETTER_BLEND : bl;
		if (want_blend != last_blend) {
			set_blend(g, want_blend);
			last_blend = want_blend;
		}
		if (last_pass[pv] != 0) {
			g->glUniform1i(sp->pass, 0); last_pass[pv] = 0;
		}
		g->glDrawElements(GL_TRIANGLES, b->count, idx_type, (void const *)((size_t)b->first * idx_size)); g->stat_draws++; g->stat_vertices += (u32)b->count;
	}
	g->glDisable(GL_STENCIL_TEST);
	g->glDisable(GL_BLEND);
	g->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	if (last_far == 1) {
		depth_range(g, 0.0f);
	}
	if (depth_test) {
		g->glDepthMask(GL_TRUE);
	}
	if (steps) {
		g->glBindVertexArray(g->mesh_vao);
		g->glDisableVertexAttribArray(0);
		g->glBindVertexArray(g->vao);
	} else if (cur_src) {
		g->glBindVertexArray(g->vao);
	}
}
/* An ordered frame's draws (gpu_draw.c order_frame), as gfx_vk.c's draw_ordered: the solid polygons with the depth test and write by
 * the programs without the transparency test (first: on a tile-based GPU what they cover is then not shaded at all), the
 * ones with a transparent texel the same way with the test, then the blended ones in the painter's order against that
 * depth without writing it. The first two lists are drawn nearest first (turned round here, their batches walked from
 * the last). Among the unblended draws the first one wins (LESS), a blended one passes over its own opaque texels
 * (LEQUAL); a masked polygon marks its pixels where a nearer one hides it too (the stencil's depth-fail operation). The
 * index buffer holds the three lists one after the other. */
static void draw_ordered(bust_gl *const g, bool ps1)
{
	bust_gpu_triangles_reverse(g->gpu.f.st.idx, g->gpu.f.st.idx_count);
	bust_gpu_triangles_reverse(g->gpu.f.cut.idx, g->gpu.f.cut.idx_count);
	int const total = g->gpu.f.st.idx_count + g->gpu.f.cut.idx_count + g->gpu.f.blended.idx_count;
	if (!total) {
		return;
	}
	g->glBindVertexArray(g->vao);
	g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	g->glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx)), g->gpu.f.st.vtx, GL_STREAM_DRAW);
	g->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->ebo);
	g->glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)total * sizeof(u32)), NULL, GL_STREAM_DRAW);
	g->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t)g->gpu.f.st.idx_count * sizeof(u32)), g->gpu.f.st.idx);
	g->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, (GLintptr)((size_t)g->gpu.f.st.idx_count * sizeof(u32)), (GLsizeiptr)((size_t)g->gpu.f.cut.idx_count * sizeof(u32)), g->gpu.f.cut.idx);
	g->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, (GLintptr)((size_t)(g->gpu.f.st.idx_count + g->gpu.f.cut.idx_count) * sizeof(u32)),
		(GLsizeiptr)((size_t)g->gpu.f.blended.idx_count * sizeof(u32)), g->gpu.f.blended.idx);
	bool const meshes = g->mesh_ok && g->gpu.f.morder_hi > g->gpu.f.morder_lo;
	if (meshes) {   /* the faces' places, for the corners this frame draws */
		g->glBindVertexArray(g->mesh_vao);
		g->glBindBuffer(GL_ARRAY_BUFFER, g->mesh_obuf);
		if (g->mesh_obuf_cap < g->gpu.f.morder_cap) {
			g->glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)g->gpu.f.morder_cap * sizeof(f32)), NULL, GL_STREAM_DRAW);
			g->mesh_obuf_cap = g->gpu.f.morder_cap;
		}
		g->glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)((size_t)g->gpu.f.morder_lo * sizeof(f32)), (GLsizeiptr)((size_t)(g->gpu.f.morder_hi - g->gpu.f.morder_lo) * sizeof(f32)),
			g->gpu.f.morder + g->gpu.f.morder_lo);
		g->glEnableVertexAttribArray(0);
		g->glBindVertexArray(g->vao);
		g->glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
	}
	g->glEnable(GL_DEPTH_TEST);
	g->glDepthFunc(GL_LESS);
	g->glDepthMask(GL_TRUE);
	g->glDisable(GL_BLEND);
	g->glStencilFunc(GL_NOTEQUAL, 1, 0xff);
	g->glStencilOp(GL_KEEP, GL_REPLACE, GL_REPLACE);
	bust_gpu_list const main_list = { g->gpu.f.st.idx, g->gpu.f.st.idx_count, g->gpu.f.st.idx_cap, g->gpu.f.st.batches, g->gpu.f.st.batch_count, g->gpu.f.st.batch_cap };
	bust_gpu_list const *const lists[3] = { &main_list, &g->gpu.f.cut, &g->gpu.f.blended };
	bool ready[2][2][2][2] = { { { { false } } } };   /* [solid][src][direct][ps1 alone in use] */
	scene_prog const *cur = NULL;
	int cur_src = 0, last_mask = 0, last_blend = BUST_BLEND_OPAQUE, first0 = 0;
	GLuint bound_index = 0, bound_pal = 0, bound_direct = 0;
	for (int k = 0; k < 3; k++) {
		bust_gpu_list const *const l = lists[k];
		if (k == 2) {
			g->glDepthMask(GL_FALSE); g->glDepthFunc(GL_LEQUAL);
		}
		for (int n = 0; n < l->batch_count; n++) {
			bust_gpu_batch const *b = &l->batches[k < 2 ? l->batch_count - 1 - n : n];
			int const first = k < 2 ? l->idx_count - b->first - b->count : b->first;
			int const bl = b->blend & 0xff, mask = (b->blend & 0x100) != 0;
			GLuint want_index, want_pal, want_direct;
			if (!batch_textures(g, b, &want_index, &want_pal, &want_direct)) {
				continue;
			}
			int const direct = want_direct != 0;
			scene_prog *sp = k == 0 ? (b->src ? &g->mesh_solid[direct][ps1] : &g->solid[direct][ps1]) : (b->src ? &g->mesh[direct][ps1] : &g->scene[direct][ps1]);
			if (!sp->prog || (b->src && !meshes)) {
				continue;
			}
			if (b->src != cur_src) {
				cur_src = b->src;
				g->glBindVertexArray(cur_src ? g->mesh_vao : g->vao);
				if (cur_src) {
					for (GLuint u = 0; u < 3; u++) {
						g->glBindBufferBase(GL_UNIFORM_BUFFER, u, g->mesh_ubo[u]);
					}
					g->glActiveTexture(GL_TEXTURE3);
					g->glBindTexture(GL_TEXTURE_2D, g->mesh_faces);
				}
			}
			if (sp != cur) {
				g->glUseProgram(sp->prog);
				cur = sp;
				bool *rd = &ready[k == 0][b->src ? 1 : 0][direct][ps1 ? 1 : 0];
				if (!*rd) {
					g->glUniform2f(sp->size, (GLfloat)g->gpu.f.w, (GLfloat)g->gpu.f.h);
					g->glUniform1i(sp->index, 0);
					g->glUniform1i(sp->pal, 1);
					g->glUniform1i(sp->direct, 2);
					g->glUniform1i(sp->dither, g->no_dither ? 0 : 1);
					if (sp->ordered >= 0 && sp->ordered_now != 1) {
						g->glUniform1i(sp->ordered, 1); sp->ordered_now = 1;
					}
					*rd = true;
				}
			}
			if (mask != last_mask) {
				if (mask) {
					g->glEnable(GL_STENCIL_TEST);
				} else {
					g->glDisable(GL_STENCIL_TEST);
				}
				last_mask = mask;
			}
			if (want_index && want_index != bound_index) {
				g->glActiveTexture(GL_TEXTURE0); g->glBindTexture(GL_TEXTURE_2D, want_index); bound_index = want_index;
			}
			if (want_pal && want_pal != bound_pal) {
				g->glActiveTexture(GL_TEXTURE1); g->glBindTexture(GL_TEXTURE_2D, want_pal); bound_pal = want_pal;
			}
			if (want_direct && want_direct != bound_direct) {
				g->glActiveTexture(GL_TEXTURE2); g->glBindTexture(GL_TEXTURE_2D, want_direct); bound_direct = want_direct;
			}
			int p0, p1;
			bust_gpu_order_passes(b, k, &p0, &p1);
			for (int pass = p0; pass <= p1; pass++) {
				int const pb = k < 2 || pass == 1 ? BUST_BLEND_OPAQUE : bl;
				if (pb != last_blend) {
					set_blend(g, pb); last_blend = pb;
				}
				g->glUniform1i(sp->pass, pass);
				g->glDrawElements(GL_TRIANGLES, b->count, GL_UNSIGNED_INT, (void const *)((size_t)(first0 + first) * sizeof(u32)));
				g->stat_draws++;
				g->stat_vertices += (u32)b->count;
			}
		}
		first0 += l->idx_count;
	}
	g->glDisable(GL_STENCIL_TEST);
	g->glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
	g->glDisable(GL_BLEND);
	g->glDepthMask(GL_TRUE);
	if (meshes) {
		g->glBindVertexArray(g->mesh_vao); g->glDisableVertexAttribArray(0);
	}
	g->glBindVertexArray(g->vao);
}

/* The last frame's texture, unused this long (frames), is given up: made again at the next frame that shows the last
 * frame, which the colour target then holds (gfx_vk.c's own). */
enum { FRAME_IDLE_FREE = 120 };

void bust_gl_end(bust_gl *const g)
{
	if (!g) {
		return;
	}
	g->gpu.f.ended = true;
	g->soft = false;   /* the colour target holds a drawn frame again, not one bust_gl_upload_frame put there */
	if (!g->presented) {
		gl_errors_after(g, "the first frame's uploads and setup");
	}

	g->glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
	g->glViewport(0, 0, g->gpu.f.w, g->gpu.f.h);
	g->glDisable(GL_SCISSOR_TEST);
	g->glDisable(GL_CULL_FACE);   /* the culling is done before submission */
	g->glDepthMask(GL_TRUE);
	/* under a shade stage the alpha is the scene's mark (0.5 off the scene: fx_scene and fx_part 0 where nothing is drawn) */
	g->glClearColor((f32)((g->gpu.f.clear_color >> 16) & 0xff) / 255.0f,
		(f32)((g->gpu.f.clear_color >> 8) & 0xff) / 255.0f,
		(f32)(g->gpu.f.clear_color & 0xff) / 255.0f, g->fx_shade_on ? 0.5f : 1.0f);
	if (g->es) {
		g->glClearDepthf(1.0f);
	} else {
		g->glClearDepth(1.0);
	}
	if (!g->aux && (g->frame_used || g->frame_want)) {
		/* the last frame, for this frame's polys that show it (BUST_GFX_FRAME_TEXTURE); the second target's frames are
		 * no game frames. The colour target, which holds it, becomes that texture, and the texture the target (cleared
		 * below): nothing is copied (gfx_vk.c's swap; a copy of the whole target took 3.5 ms at 2560 x 1440). */
		if (!g->frame.direct) {
			g->glGenTextures(1, &g->frame.direct);
			g->glBindTexture(GL_TEXTURE_2D, g->frame.direct);
			g->glTexImage2D(GL_TEXTURE_2D, 0, RGBA_INTERNAL(g), g->gpu.f.w, g->gpu.f.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
			g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);   /* ES 2.0 samples a texture of any size only so */
			g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			g->frame.at.w = g->gpu.f.w; g->frame.at.h = g->gpu.f.h; g->frame.at.mode = 2;
		}
		GLuint const t = g->color;
		g->color = g->frame.direct;
		g->frame.direct = t;
		g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->color, 0);
		g->frame_idle = 0;
	} else if (!g->aux && g->frame.direct) {
		g->frame_idle++;
		if (g->frame_idle >= FRAME_IDLE_FREE) {
			g->glDeleteTextures(1, &g->frame.direct);
			g->frame.direct = 0;
			g->frame.at.mode = 0;
		}
	}
	if (!g->aux) {
		g->frame_used = g->frame_want;
		g->frame_want = false;
	}
	g->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	if (g->lite) {
		lite_store_step(g);
	}

	/* The rectangles issued before the end sit under the primitives, as the
	 * software path writes them straight into the colour buffer. They go in
	 * a batch list of their own, ahead of the polygon batches. */
	int const poly_vtx = g->gpu.f.st.vtx_count, poly_idx = g->gpu.f.st.idx_count, poly_batches = g->gpu.f.st.batch_count;
	bust_gpu_batch *saved = NULL;
	if (poly_batches) {
		saved = bust_alloc((size_t)poly_batches * sizeof(bust_gpu_batch));
		if (saved) {
			memcpy(saved, g->gpu.f.st.batches, (size_t)poly_batches * sizeof(bust_gpu_batch));
		}
	}
	if (g->gpu.f.pre_count && (saved || !poly_batches)) {
		g->gpu.f.st.batch_count = 0;
		for (int i = 0; i < g->gpu.f.pre_count; i++) {
			bust_gpu_frame_quad(&g->gpu.f, g->gpu.f.pre[i].x, g->gpu.f.pre[i].y, g->gpu.f.pre[i].w, g->gpu.f.pre[i].h, g->gpu.f.pre[i].color);
		}
		draw_batches(g, false, g->gpu.f.w, g->gpu.f.h, g->ps1_colour);
		g->gpu.f.st.vtx_count = poly_vtx;
		g->gpu.f.st.idx_count = poly_idx;
		if (saved) {
			memcpy(g->gpu.f.st.batches, saved, (size_t)poly_batches * sizeof(bust_gpu_batch));
		}
		g->gpu.f.st.batch_count = poly_batches;
	}
	bust_free(saved);
	if (g->gpu.f.order_state == 1) {
		draw_ordered(g, g->ps1_colour);
	} else {
		draw_batches(g, g->gpu.f.depth_buffer, g->gpu.f.w, g->gpu.f.h, g->ps1_colour);
	}
	if (!g->presented) {
		gl_errors_after(g, "the first frame's batches");
	}
	/* nothing reads the depth and the stencil after the scene (the rectangles of bust_gl_finish draw without them): told
	 * so, a tile-based GPU (V3D, Mali, Adreno) does not write them back to memory at the end of the pass */
	if (g->depth_tex) {
		/* a post stage reads the depth (fx_depth) */
	} else if (g->es2) {   /* ES 2.0's own call for it, where the driver has the extension */
		static GLenum const gone[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
		if (g->discard) {
			g->glDiscardFramebufferEXT(GL_FRAMEBUFFER, 2, gone);
		}
	} else if (g->glInvalidateFramebuffer) {
		/* the two attachments by name: some OpenGL ES drivers answer GL_DEPTH_STENCIL_ATTACHMENT here with
		 * GL_INVALID_ENUM, though ES 3.0 allows it */
		static GLenum const gone[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
		g->glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, gone);
		if (!g->presented) {
			gl_errors_after(g, "the depth and stencil's invalidation");
		}
	}
}

void bust_gl_finish(bust_gl *const g)
{
	if (!g || !g->gpu.f.ended || g->gpu.f.post_count == 0) {
		return;
	}
	g->gpu.f.st.vtx_count = 0;
	g->gpu.f.st.idx_count = 0;
	g->gpu.f.st.batch_count = 0;
	for (int i = 0; i < g->gpu.f.post_count; i++) {
		bust_gpu_frame_quad(&g->gpu.f, g->gpu.f.post[i].x, g->gpu.f.post[i].y, g->gpu.f.post[i].w, g->gpu.f.post[i].h, g->gpu.f.post[i].color);
	}
	g->gpu.f.post_count = 0;
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
	g->glViewport(0, 0, g->gpu.f.w, g->gpu.f.h);
	draw_batches(g, false, g->gpu.f.w, g->gpu.f.h, g->ps1_colour);
	g->gpu.f.st.vtx_count = 0;
	g->gpu.f.st.idx_count = 0;
	g->gpu.f.st.batch_count = 0;
}

void bust_gl_upload_frame(bust_gl *const g, u32 const *const px, int const w, int const h)
{
	if (!g || !px || w < 1 || h < 1) {
		return;
	}
	if (w != g->gpu.f.w || h != g->gpu.f.h) {
		bust_gl_resize(g, w, h);
	}
	/* through a pixel buffer, two in turn and each orphaned before it is written: the copy into the texture is the GPU's,
	 * after the call returns, not a copy the driver makes while the caller waits (SDL_UpdateTexture of a 2x frame is the
	 * frame's largest cost on slow GPUs) */
	size_t const n = (size_t)w * h * 4;
	if (g->es2) {   /* no pixel buffers there: the driver's own copy */
		g->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		g->glBindTexture(GL_TEXTURE_2D, g->color);
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
		g->soft = true;
		return;
	}
	if (!g->frame_pbo[0]) {
		g->glGenBuffers(2, g->frame_pbo);
	}
	GLuint const pbo = g->frame_pbo[g->frame_pbo_next];
	g->frame_pbo_next ^= 1;
	g->glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
	g->glBufferData(GL_PIXEL_UNPACK_BUFFER, (GLsizeiptr)n, NULL, GL_STREAM_DRAW);
	void *const dst = g->glMapBufferRange(GL_PIXEL_UNPACK_BUFFER, 0, (GLsizeiptr)n, GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
	if (dst) {
		memcpy(dst, px, n);
		g->glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER);
		g->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		g->glBindTexture(GL_TEXTURE_2D, g->color);
		g->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, (void const *)0);
	}
	g->glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
	g->soft = true;
}

void bust_gl_release_readback(bust_gl *const g)
{
	if (!g) {
		return;
	}
	bust_gpu_frame_trim(&g->gpu.f);
	if (g->frame_pbo[0]) {
		g->glDeleteBuffers(2, g->frame_pbo);
		g->frame_pbo[0] = g->frame_pbo[1] = 0;
	}
}

void bust_gl_set_window_framebuffer(bust_gl *const g, unsigned const fbo, unsigned const rbo)
{
	if (g) {
		g->window_fbo = (GLuint)fbo; g->window_rbo = (GLuint)rbo;
	}
}

/* A colour target of w x h (a texture on a framebuffer object), made again when the size changes; left bound. */
static bool colour_target(bust_gl const *const g, GLuint *const fbo, GLuint *const tex, int *const tw, int *const th, int const w, int const h)
{
	if (w <= 0 || h <= 0) {
		return false;
	}
	if (*tex && *tw == w && *th == h) {
		return true;
	}
	if (*tex) {
		g->glDeleteTextures(1, tex);
	}
	if (!*fbo) {
		g->glGenFramebuffers(1, fbo);
	}
	g->glGenTextures(1, tex);
	g->glBindTexture(GL_TEXTURE_2D, *tex);
	g->glTexImage2D(GL_TEXTURE_2D, 0, RGBA_INTERNAL(g), w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	g->glBindFramebuffer(GL_FRAMEBUFFER, *fbo);
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
	bool const ok = g->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	*tw = ok ? w : 0;
	*th = ok ? h : 0;
	if (!ok) {
		g->glDeleteTextures(1, tex); *tex = 0;
	}
	return ok;
}

/* The target a screen effect reads, w x h (the picture's size on the window), made again when that changes. */
static bool out_target(bust_gl *g, int const w, int const h) { return colour_target(g, &g->out_fbo, &g->out_tex, &g->out_w, &g->out_h, w, h); }

bool bust_gl_present_offscreen(bust_gl *const g, int const win_w, int const win_h, bool const linear)
{
	if (!g || !colour_target(g, &g->off_fbo, &g->off_tex, &g->off_w, &g->off_h, win_w, win_h)) {
		return false;
	}
	GLuint const fbo = g->window_fbo, rbo = g->window_rbo;
	bool const presented = g->presented;
	g->window_fbo = g->off_fbo; g->window_rbo = 0;
	g->presented = true;   /* the first present's report is the window's */
	bust_gl_present(g, win_w, win_h, linear, 0, 0, 0, 0);
	g->window_fbo = fbo; g->window_rbo = rbo;
	g->presented = presented;
	g->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	return true;
}

void bust_gl_present(bust_gl *g, int const win_w, int const win_h, bool const linear,
	int rx, int ry, int rw, int rh)
{
	if (!g) {
		return;
	}
	bust_gl_finish(g);
	if (!g->presented) {
		gl_errors_after(g, "the first frame's scene");
	}
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->window_fbo);
	g->glViewport(0, 0, win_w, win_h);
	g->glClearColor(0, 0, 0, 1);
	g->glClear(GL_COLOR_BUFFER_BIT);
	if (rw <= 0 || rh <= 0) {
		rx = ry = 0; rw = win_w; rh = win_h;
	}
	ry = win_h - ry - rh;   /* GL's rows count from the bottom */
	/* a screen effect reads the whole picture: the frame and the flat layer are composed at the window's resolution into
	 * a target of the picture's size first, and the effect draws that to the window */
	bool const composed = g->fx_screen.prog && out_target(g, rw, rh);
	if (composed) {
		g->glBindFramebuffer(GL_FRAMEBUFFER, g->out_fbo);
		g->glViewport(0, 0, rw, rh);
	} else {
		g->glBindFramebuffer(GL_FRAMEBUFFER, g->window_fbo);   /* out_target may have bound its own */
		g->glViewport(rx, ry, rw, rh);
	}
	g->glDisable(GL_DEPTH_TEST);
	g->glDisable(GL_BLEND);
	g->glActiveTexture(GL_TEXTURE0);
	g->glBindTexture(GL_TEXTURE_2D, g->color);
	GLint const f = linear ? GL_LINEAR : GL_NEAREST;
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
	if (g->fx_post.prog) {   /* a scene effect's post stage in place of the plain blit: the 3D frame alone */
		if (g->fxb_n[0]) {   /* its buffers first, then the picture's target again */
			fx_buffers_draw(g, 0, g->color, g->gpu.f.w, g->gpu.f.h);
			g->glBindFramebuffer(GL_FRAMEBUFFER, composed ? g->out_fbo : g->window_fbo);
			g->glViewport(composed ? 0 : rx, composed ? 0 : ry, rw, rh);
		}
		fx_prog_set(g, &g->fx_post, 0, rw, rh);
	} else {
		g->glUseProgram(g->blit.prog);
		g->glUniform1i(g->blit.tex, 0);
		g->glUniform1f(g->blit.rect_y, (GLfloat)(composed ? 0 : ry));
		g->glUniform1f(g->blit.rect_h, (GLfloat)rh);
		g->glUniform1i(g->blit.soft, g->soft ? 1 : 0);
	}
	draw_cover(g);
	if (g->gpu.f.flat_st.vtx_count && g->gpu.f.fu_w > 0 && g->gpu.f.fu_h > 0 && !g->soft) {   /* the flat layer over the picture, at the window's pixels (an uploaded picture holds it) */
		bust_gpu_stream_swap(&g->gpu.f.st, &g->gpu.f.flat_st);
		g->drawing_screen = true;   /* a scene effect's shade stage is not the layer's */
		draw_batches(g, false, g->gpu.f.fu_w, g->gpu.f.fu_h, false);
		g->drawing_screen = false;
		bust_gpu_stream_swap(&g->gpu.f.st, &g->gpu.f.flat_st);
	}
	if (composed) {
		g->glDisable(GL_DEPTH_TEST);
		g->glDisable(GL_BLEND);
		g->glActiveTexture(GL_TEXTURE0);
		g->glBindTexture(GL_TEXTURE_2D, g->out_tex);
		fx_buffers_draw(g, 1, g->out_tex, rw, rh);   /* the screen effect's buffers first */
		g->glBindFramebuffer(GL_FRAMEBUFFER, g->window_fbo);
		g->glViewport(rx, ry, rw, rh);
		fx_prog_set(g, &g->fx_screen, 1, rw, rh);
		draw_cover(g);
	}
	if (g->gpu.f.screen_st.vtx_count && g->gpu.f.su_w > 0 && g->gpu.f.su_h > 0) {   /* the screen layer over the whole window, at its own pixels */
		g->glViewport(0, 0, win_w, win_h);
		bust_gpu_stream_swap(&g->gpu.f.st, &g->gpu.f.screen_st);
		g->drawing_screen = true;
		draw_batches(g, false, g->gpu.f.su_w, g->gpu.f.su_h, false);
		g->drawing_screen = false;
		bust_gpu_stream_swap(&g->gpu.f.st, &g->gpu.f.screen_st);
	}
	/* a swap that presents a renderbuffer presents the one bound at the time, and make_target leaves the depth
	 * renderbuffer bound: the window's is bound again */
	if (g->window_rbo) {
		g->glBindRenderbuffer(GL_RENDERBUFFER, g->window_rbo);
	}
	if (!g->presented) {   /* once: the window framebuffer as GL sees it */
		g->presented = true;
		GLint bound = -1;
		g->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
		bust_errorf("gl: first present: window framebuffer %u (bound %d), renderbuffer %u, status 0x%x, error 0x%x, %d x %d, picture %d,%d %d x %d\n",
			(unsigned)g->window_fbo, (int)bound, (unsigned)g->window_rbo, (unsigned)g->glCheckFramebufferStatus(GL_FRAMEBUFFER), (unsigned)g->glGetError(),
			win_w, win_h, rx, ry, rw, rh);
	}
}

/* A pixel read from the colour target as 0xAARRGGBB: a drawn frame's bytes are R G B A (and its rows bottom-up), an
 * uploaded one's (g->soft, bust_gl_upload_frame: the freeze's still) B G R A (and top row first). */
static u32 target_pixel(bust_gl const *const g, u8 const *const p)
{
	return 0xff000000u | ((u32)p[g->soft ? 2 : 0] << 16) | ((u32)p[1] << 8) | p[g->soft ? 0 : 2];
}

void bust_gl_read_rect(bust_gl *const g, int x, int y, int const w, int const h, u32 *const out)
{
	if (!g || !out || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > g->gpu.f.w || y + h > g->gpu.f.h) {
		return;
	}
	bust_gl_finish(g);
	u8 px[64 * 4];
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
	for (int row = 0; row < h; row++) {   /* a row at a time (at most 64 wide): the target is bottom-up */
		int const n = w < 64 ? w : 64;
		g->glReadPixels(x, g->soft ? y + row : g->gpu.f.h - 1 - (y + row), n, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
		for (int i = 0; i < n; i++) {
			out[row * w + i] = target_pixel(g, px + i * 4);
		}
	}
}

void bust_gl_read(bust_gl *const g, u32 *const out)
{
	if (!g || !out) {
		return;
	}
	bust_gl_finish(g);
	size_t n = (size_t)g->gpu.f.w * g->gpu.f.h;
	u8 *const px = bust_alloc(n * 4);
	if (!px) {
		return;
	}
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
	g->glReadPixels(0, 0, g->gpu.f.w, g->gpu.f.h, GL_RGBA, GL_UNSIGNED_BYTE, px);
	for (int y = 0; y < g->gpu.f.h; y++) {
		u8 const *const src = px + (size_t)(g->soft ? y : g->gpu.f.h - 1 - y) * g->gpu.f.w * 4;
		for (int x = 0; x < g->gpu.f.w; x++) {
			out[(size_t)y * g->gpu.f.w + x] = target_pixel(g, src + x * 4);
		}
	}
	bust_free(px);
}

bool bust_gl_is_es(bust_gl const *const g) { return g && g->es; }
bool bust_gl_is_es2(bust_gl const *const g) { return g && g->es2; }
char const *bust_gl_driver(bust_gl const *const g) { return g ? g->driver : ""; }
char const *bust_gl_name(bust_gl const *const g) { return !g ? "" : g->es2 ? "OpenGL ES 2.0" : g->es ? "OpenGL ES 3.0" : "OpenGL 3.3"; }

void bust_gl_take_stats(bust_gl *const g, u32 *const draws, u32 *const vertices)
{
	*draws = g ? g->stat_draws : 0;
	*vertices = g ? g->stat_vertices : 0;
	if (g) {
		g->stat_draws = g->stat_vertices = 0;
	}
}

/* ── shader effects ────────────────────────────────────────────────────────── */

/* An effect stage's uniforms' places: a post or screen stage or a buffer's pass (the names a stage lacks are -1). */
static void fx_prog_locate(bust_gl const *const g, fx_post_prog *const fp, GLuint const p, bust_gl_effect const *const fx)
{
	fp->prog = p;
	fp->tex = g->glGetUniformLocation(p, "uTex");
	fp->soft = g->glGetUniformLocation(p, "uSoft");
	fp->src_size = g->glGetUniformLocation(p, "fx_src_size");
	fp->out_size = g->glGetUniformLocation(p, "fx_out_size");
	fp->fx_time = g->glGetUniformLocation(p, "fx_time");
	fp->fx_state = g->glGetUniformLocation(p, "fx_state_");
	fp->fx_view = g->glGetUniformLocation(p, "fx_view_");
	fp->depth = g->glGetUniformLocation(p, "uDepth");
	fp->depth_on = g->glGetUniformLocation(p, "uDepthOn");
	for (int k = 0; k < BUST_GL_FX_PARAMS; k++) {
		char nm[48];
		snprintf(nm, sizeof nm, "fx_%s", k < fx->params ? fx->param_name[k] : "");
		fp->fx[k] = k < fx->params ? g->glGetUniformLocation(p, nm) : -1;
	}
	for (int k = 0; k < BUST_GL_FX_BUFFERS; k++) {
		char nm[16];
		snprintf(nm, sizeof nm, "fx_b%d_", k);
		fp->buf[k] = k < fx->buffers ? g->glGetUniformLocation(p, nm) : -1;
	}
}

/* The buffers' readers every post or screen stage and pass of an effect is given: buffer k's sampler (unit 2 + k) and
 * vec3 fx_<id>(vec2 uv), its rows as the frame's (bottom up). */
static void buf_decls(bust_gl_effect const *const fx, char *const out, size_t const n)
{
	size_t u = 0;
	out[0] = 0;
	for (int k = 0; k < fx->buffers && u < n; k++) {
		u += (size_t)snprintf(out + u, n - u, "uniform sampler2D fx_b%d_;\nvec3 fx_%s(vec2 uv) { return texture(fx_b%d_, vec2(uv.x, 1.0 - uv.y)).rgb; }\n",
			k, fx->buf_id[k], k);
	}
}

/* A post or screen stage's program, or a buffer's pass: the stage's head, its define, the effect's uniforms, the library, the
 * buffers' readers, then its code from line 1. */
static GLuint fx_stage_prog(bust_gl *const g, char const *const head, char const *const define, char const *const uni, char const *const decls,
	char const *const code, char const *const main_fn, char *err, size_t err_size)
{
	size_t const n = strlen(define) + strlen(uni) + strlen(bust_fx_lib_glsl) + strlen(decls) + strlen(code) + 32;
	char *const pre = bust_alloc(n);
	if (!pre) {
		snprintf(err, err_size, "out of memory"); return 0;
	}
	snprintf(pre, n, "%s%s%s%s#line 1\n%s\n", define, uni, bust_fx_lib_glsl, decls, code);
	GLuint const p = link_program(g, head, pre, blit_vs, main_fn, err, err_size);
	bust_free(pre);
	return p;
}

static void fx_buffers_free(bust_gl *const g, int const kind)
{
	for (int k = 0; k < BUST_GL_FX_BUFFERS; k++) {
		gl_fxbuf *const b = &g->fxb[kind][k];
		if (b->p.prog) {
			g->glDeleteProgram(b->p.prog);
		}
		if (b->tex[0]) {
			g->glDeleteTextures(2, b->tex);
		}
		if (b->fbo[0]) {
			g->glDeleteFramebuffers(2, b->fbo);
		}
		memset(b, 0, sizeof *b);
	}
	g->fxb_n[kind] = 0;
}

/* An effect's buffers' passes for its post stage (kind 0) or its screen stage (1). */
static bool fx_buffers_make(bust_gl *const g, int const kind, bust_gl_effect const *const fx, char const *const uni, char const *const decls,
	char *err, size_t err_size)
{
	fx_buffers_free(g, kind);
	if (fx->buffers < 0 || fx->buffers > BUST_GL_FX_BUFFERS) {
		snprintf(err, err_size, "too many buffers"); return false;
	}
	for (int k = 0; k < fx->buffers; k++) {
		gl_fxbuf *const b = &g->fxb[kind][k];
		char e[512] = "";
		GLuint const p = fx_stage_prog(g, kind ? fx_screen_head : fx_post_head, kind ? "#define FX_IN_SCREEN 1\n" : "#define FX_IN_POST 1\n",
			uni, decls, fx->buf_code[k] ? fx->buf_code[k] : "", fx_buffer_main, e, sizeof e);
		if (!p) {
			snprintf(err, err_size, "buffer %s: %s", fx->buf_id[k], e);
			fx_buffers_free(g, kind);
			return false;
		}
		fx_prog_locate(g, &b->p, p, fx);
		f32 const s = fx->buf_scale[k];
		b->scale = s <= 0.0f ? 1.0f : s < 0.05f ? 0.05f : s > 1.0f ? 1.0f : s;
		b->when = fx->buf_when[k] - 1;
	}
	g->fxb_n[kind] = fx->buffers;
	return true;
}

/* A buffer's two targets at w x h, made again (black) when its size changes. */
static bool fx_buffer_target(bust_gl const *const g, gl_fxbuf *const b, int const w, int const h)
{
	if (b->tex[0] && b->w == w && b->h == h) {
		return true;
	}
	if (!b->tex[0]) {
		g->glGenTextures(2, b->tex);
		g->glGenFramebuffers(2, b->fbo);
	}
	bool ok = true;
	for (int i = 0; i < 2; i++) {
		g->glBindTexture(GL_TEXTURE_2D, b->tex[i]);
		g->glTexImage2D(GL_TEXTURE_2D, 0, RGBA_INTERNAL(g), w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		g->glBindFramebuffer(GL_FRAMEBUFFER, b->fbo[i]);
		g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, b->tex[i], 0);
		ok = ok && g->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
		g->glViewport(0, 0, w, h);
		g->glClearColor(0, 0, 0, 1);
		g->glClear(GL_COLOR_BUFFER_BIT);
	}
	b->w = ok ? w : 0;
	b->h = ok ? h : 0;
	b->front = 0;
	return ok;
}

/* A post or screen stage's or a buffer pass's uniforms and textures for a draw out_w x out_h: the source on unit 0 (bound
 * by the caller), under a post stage the depth on unit 1, buffer k's last drawn target on unit 2 + k. */
static void fx_prog_set(bust_gl const *const g, fx_post_prog const *const fp, int const kind, int const out_w, int const out_h)
{
	g->glUseProgram(fp->prog);
	g->glUniform1i(fp->tex, 0);
	g->glUniform1i(fp->soft, kind == 0 && g->soft ? 1 : 0);
	g->glUniform2f(fp->src_size, (GLfloat)g->gpu.f.w, (GLfloat)g->gpu.f.h);
	g->glUniform2f(fp->out_size, (GLfloat)out_w, (GLfloat)out_h);
	g->glUniform1f(fp->fx_time, g->fx_time);
	g->glUniform1fv(fp->fx_state, BUST_GL_FX_STATE, g->fx_state);
	int const np = kind ? g->sfx_params : g->fx_params;
	f32 const *const pv = kind ? g->sfx_param : g->fx_param;
	for (int k = 0; k < np; k++) {
		g->glUniform1f(fp->fx[k], pv[k]);
	}
	if (kind == 0) {
		g->glUniform4f(fp->fx_view, g->fx_view[0], g->fx_view[1], g->fx_view[2], g->fx_view[3]);
		bool const depth_on = g->depth_tex && !g->aux && !g->soft && g->gpu.f.depth_buffer == BUST_DEPTH_SCENE;
		if (fp->depth >= 0) {
			g->glActiveTexture(GL_TEXTURE1);
			g->glBindTexture(GL_TEXTURE_2D, g->depth_tex ? g->depth : 0);
			g->glUniform1i(fp->depth, 1);
		}
		g->glUniform1i(fp->depth_on, depth_on ? 1 : 0);
	}
	for (int k = 0; k < g->fxb_n[kind]; k++) {
		gl_fxbuf const *const b = &g->fxb[kind][k];
		g->glActiveTexture((GLenum)(GL_TEXTURE2 + k));
		g->glBindTexture(GL_TEXTURE_2D, b->tex[b->front]);
		g->glUniform1i(fp->buf[k], 2 + k);
	}
	g->glActiveTexture(GL_TEXTURE0);
}

/* The buffers' passes of the post stage (kind 0) or the screen stage (1), in order, the source `src` on unit 0 (src_w x
 * src_h, the size their scale applies to): each drawn into its other target, which becomes its last drawn. The caller
 * binds its own framebuffer again after. */
static void fx_buffers_draw(bust_gl *const g, int const kind, GLuint const src, int const src_w, int const src_h)
{
	f32 const *const pv = kind ? g->sfx_param : g->fx_param;
	for (int k = 0; k < g->fxb_n[kind]; k++) {
		gl_fxbuf *const b = &g->fxb[kind][k];
		if (b->when >= 0 && b->when < BUST_GL_FX_PARAMS && pv[b->when] == 0.0f) {
			continue;   /* the parameter that switches the pass is 0: its target keeps what it held */
		}
		int const w = (int)((f32)src_w * b->scale + 0.5f), h = (int)((f32)src_h * b->scale + 0.5f);
		bool const ok = fx_buffer_target(g, b, w > 1 ? w : 1, h > 1 ? h : 1);
		g->glActiveTexture(GL_TEXTURE0);
		g->glBindTexture(GL_TEXTURE_2D, src);   /* the target's making bound its own */
		if (!ok) {
			continue;
		}
		g->glBindFramebuffer(GL_FRAMEBUFFER, b->fbo[b->front ^ 1]);
		g->glViewport(0, 0, b->w, b->h);
		fx_prog_set(g, &b->p, kind, b->w, b->h);
		draw_cover(g);
		b->front ^= 1;
	}
}

/* A scene or hull program's effect uniforms' places: the time, the game's state, each parameter (-1: the program lacks it). */
static void fx_scene_locate(bust_gl const *const g, scene_prog *const sp, bust_gl_effect const *const fx)
{
	sp->fx_time = g->glGetUniformLocation(sp->prog, "fx_time");
	sp->fx_state = g->glGetUniformLocation(sp->prog, "fx_state_");
	for (int k = 0; k < BUST_GL_FX_PARAMS; k++) {
		char nm[48];
		snprintf(nm, sizeof nm, "fx_%s", k < fx->params ? fx->param_name[k] : "");
		sp->fx[k] = k < fx->params ? g->glGetUniformLocation(sp->prog, nm) : -1;
	}
}

/* Whether `w` is a word of the code `s` (not part of a longer name). */
static bool has_word(char const *const s, char const *const w)
{
	size_t const n = strlen(w);
	for (char const *p = s ? strstr(s, w) : NULL; p; p = strstr(p + n, w)) {
		bool const before = p == s || !(isalnum((unsigned char)p[-1]) || p[-1] == '_');
		bool const after = !(isalnum((unsigned char)p[n]) || p[n] == '_');
		if (before && after) {
			return true;
		}
	}
	return false;
}

static void fx_free(bust_gl *const g)
{
	for (int v = 0; v < 4; v++) {
		scene_prog *sp = &g->fx_scene[v >> 1][v & 1];
		if (sp->prog) {
			g->glDeleteProgram(sp->prog);
		}
		memset(sp, 0, sizeof *sp);
		sp = &g->fx_mesh[v >> 1][v & 1];
		if (sp->prog) {
			g->glDeleteProgram(sp->prog);
		}
		memset(sp, 0, sizeof *sp);
	}
	if (g->fx_hull.prog) {
		g->glDeleteProgram(g->fx_hull.prog);
	}
	memset(&g->fx_hull, 0, sizeof g->fx_hull);
	if (g->fx_post.prog) {
		g->glDeleteProgram(g->fx_post.prog);
	}
	memset(&g->fx_post, 0, sizeof g->fx_post);
	fx_buffers_free(g, 0);
	g->fx_shade_on = g->fx_scene_on = g->fx_has_outline = g->gpu.f.order_barred = false;
	g->fx_params = 0;
}

bool bust_gl_set_effect(bust_gl *const g, bust_gl_effect const *const fx, char *err, size_t err_size)
{
	char dummy[8];
	if (!err) {
		err = dummy; err_size = sizeof dummy;
	}
	err[0] = 0;
	if (!g) {
		return false;
	}
	fx_free(g);
	/* a post stage that reads the depth has the target's depth made a texture: the target is made again for it, and
	 * again without it */
	bool want = fx && !g->es2 && bust_gl_fx_uses_depth(fx->post);
	for (int k = 0; fx && fx->post && k < fx->buffers && k < BUST_GL_FX_BUFFERS; k++) {
		want = want || (!g->es2 && bust_gl_fx_uses_depth(fx->buf_code[k]));
	}
	if (want != g->fx_depth) {
		g->fx_depth = want;
		if (!g->aux && g->gpu.f.w > 0 && g->gpu.f.h > 0) {
			make_target(g, g->gpu.f.w, g->gpu.f.h);
		}
	}
	if (!fx || (!fx->shade && !fx->post && !fx->vertex && !fx->outline)) {
		return true;
	}
	if (g->es2) {
		snprintf(err, err_size, "shader effects need OpenGL 3.3 or OpenGL ES 3.0 (this is OpenGL ES 2.0)"); return false;
	}
	if (fx->params < 0 || fx->params > BUST_GL_FX_PARAMS) {
		snprintf(err, err_size, "too many parameters"); return false;
	}
	/* the effect's uniforms (fx_time, then fx_<name> per parameter), the effects' library and its code, after the shader's
	 * own declarations; its lines numbered from its first */
	char const *const code[4] = { fx->shade, fx->post, fx->vertex, fx->outline };
	size_t n = 512 + 4 * strlen(bust_fx_lib_glsl);
	for (int k = 0; k < 4; k++) {
		n += code[k] ? strlen(code[k]) : 0;
	}
	for (int k = 0; k < fx->params; k++) {
		n += 32 + strlen(fx->param_name[k]);
	}
	char *const uni = bust_alloc(n), *const pre = bust_alloc(n), *const vtext = bust_alloc(n), *const otext = bust_alloc(n);
	if (!uni || !pre || !vtext || !otext) {
		bust_free(uni); bust_free(pre); bust_free(vtext); bust_free(otext); snprintf(err, err_size, "out of memory"); return false;
	}
	size_t u = (size_t)snprintf(uni, n, "uniform float fx_time;\nuniform float fx_state_[%d];\n", BUST_GL_FX_STATE);
	for (int k = 0; k < fx->params; k++) {
		u += (size_t)snprintf(uni + u, n - u, "uniform float fx_%s;\n", fx->param_name[k]);
	}
	bool ok = true;
	if (fx->shade || fx->vertex) {
		/* with a vertex stage the shade stage takes the light as that stage left it (a plain strength); fx_v, the vertex
		 * stage's own four values, is handed on only when either stage names it */
		bool const vary = fx->vertex && (has_word(fx->vertex, "fx_v") || has_word(fx->shade, "fx_v"));
		char vdefs[64] = "";
		if (fx->vertex) {
			snprintf(vdefs, sizeof vdefs, "#define FX_VERTEX 1\n%s", vary ? "#define FX_VARY 1\n" : "");
			snprintf(vtext, n, "%s#define FX_IN_VERTEX 1\n%s#line 1\n%s\n", uni, bust_fx_lib_glsl, fx->vertex);
		}
		char const *const shade_defs = fx->shade ? "#define FX_SHADE 1\n" : "";
		if (fx->shade) {
			/* the polygon's scene part, declared ahead of the effect's code as its fx_part */
			snprintf(pre, n, "flat in float vScene;\nin float vLight;\n%s%s#define fx_part vScene\n#define fx_light %s\n#define FX_IN_SHADE 1\n%s%s#line 1\n%s\n",
				vdefs, vary ? "in vec4 vFx;\n#define fx_v vFx\n" : "", fx->vertex ? "vLight" : "(vLight < 0.5 ? -1.0 : (vLight - 1.0) * (1.0 / 64.0))",
				uni, bust_fx_lib_glsl, fx->shade);
		}
		char const *const fpre = fx->shade ? pre : NULL;
		GLuint const svs = fx->vertex ? compile_at(g, vdefs, vtext, scene_vs, err, err_size) : 0;
		ok = !fx->vertex || svs;
		for (int v = 0; v < 4; v++) {
			if (!ok) {
				break;
			}
			char defs[96];
			snprintf(defs, sizeof defs, "%s%s", scene_defines[v >> 1][v & 1], shade_defs);
			scene_prog *const sp = &g->fx_scene[v >> 1][v & 1];
			GLuint const p = link_program_vs(g, defs, fpre, svs, scene_vs, scene_fs, err, err_size);
			if (!p) {
				ok = false; break;
			}
			sp->prog = p;
			scene_uniforms(g, sp);
			fx_scene_locate(g, sp, fx);
		}
		if (svs) {
			g->glDeleteShader(svs);
		}
		/* the same stages for the mesh faces (their vertex shader, these fragment shaders) */
		if (ok && mesh_init(g)) {
			GLuint const mvs = fx->vertex ? compile_at(g, vdefs, vtext, bust_mesh_vs_glsl, err, err_size) : g->mesh_vs;
			if (!mvs || !mesh_programs(g, g->fx_mesh, mvs, shade_defs, fpre, err, err_size)) {
				/* the effect runs on polygons alone: gfx.c projects the meshes itself while it is on (bust_gl_mesh_capable) */
				bust_warnf("gl: the shader effect's mesh programs: %s\n", err);
				err[0] = 0;
				for (int v = 0; v < 4; v++) {
					scene_prog *const sp = &g->fx_mesh[v >> 1][v & 1];
					if (sp->prog) {
						g->glDeleteProgram(sp->prog);
					}
					memset(sp, 0, sizeof *sp);
				}
			} else {
				for (int v = 0; v < 4; v++) {
					fx_scene_locate(g, &g->fx_mesh[v >> 1][v & 1], fx);
				}
			}
			if (fx->vertex && mvs) {
				g->glDeleteShader(mvs);
			}
		}
		g->fx_scene_on = g->gpu.f.order_barred = ok;
		g->fx_shade_on = ok && fx->shade;
	}
	if (ok && fx->outline) {
		/* its own hull: the meshes' vertex shader built as the hull, with the effect's code for the line */
		g->fx_has_outline = true;
		if (mesh_init(g)) {
			snprintf(otext, n, "%s#define FX_IN_VERTEX 1\n%s#line 1\n%s\n", uni, bust_fx_lib_glsl, fx->outline);
			GLuint const hvs = compile_at(g, "#define HULL 1\n#define FX_OUTLINE 1\n", otext, bust_mesh_vs_glsl, err, err_size);
			ok = hvs && hull_make(g, &g->fx_hull, hvs, err, err_size);
			if (hvs) {
				g->glDeleteShader(hvs);
			}
			if (ok) {
				fx_scene_locate(g, &g->fx_hull, fx);
			}
		}
	}
	if (ok && fx->post) {
		/* the post stage and its buffers' passes, each with the buffers' readers */
		char decls[BUST_GL_FX_BUFFERS * 160];
		buf_decls(fx, decls, sizeof decls);
		GLuint const p = fx_stage_prog(g, fx_post_head, "#define FX_IN_POST 1\n", uni, decls, fx->post, fx_post_main, err, err_size);
		if (!p) {
			ok = false;
		} else {
			fx_prog_locate(g, &g->fx_post, p, fx);
			ok = fx_buffers_make(g, 0, fx, uni, decls, err, err_size);
		}
	} else if (ok && fx->buffers > 0) {
		snprintf(err, err_size, "buffers need a post stage"); ok = false;
	}
	bust_free(uni);
	bust_free(pre);
	bust_free(vtext);
	bust_free(otext);
	if (!ok) {
		fx_free(g); return false;
	}
	g->fx_params = fx->params;
	for (int k = 0; k < fx->params; k++) {
		g->fx_param[k] = fx->param[k];
	}
	return true;
}

int bust_gl_base_missing(bust_gl const *const g)
{
	return !g ? 0 : (g->mesh_tried ? 0 : BUST_GL_BASE_MESHES) | (g->hull_tried || g->hull.prog ? 0 : BUST_GL_BASE_HULL);
}

void bust_gl_hull_prepare(bust_gl *const g)
{
	if (g && mesh_init(g)) {
		hull_own(g);
	}
}

bool bust_gl_prebuild_effect(void *(*getproc)(char const *), bust_gl_effect const *const fx, bool const screen, int const base, char *const err,
	size_t const err_size)
{
	bust_gl *const g = gl_create(getproc, 16, 16, true, err, err_size);
	if (!g) {
		return false;
	}
	bool ok = g->bin_ok;
	if (!ok) {
		snprintf(err, err_size, "no program binaries");
	} else {
		g->bin_record = true;
		g->prebuild_meshes = (base & BUST_GL_BASE_MESHES) != 0;
		ok = screen ? bust_gl_set_screen_effect(g, fx, err, err_size) : bust_gl_set_effect(g, fx, err, err_size);
		if (ok && (base & BUST_GL_BASE_HULL)) {
			bust_gl_hull_prepare(g);
		}
	}
	bust_gl_destroy(g);
	return ok;
}

char const *bust_gl_fx_lib(void) { return bust_fx_lib_glsl; }
char const *bust_gl_mesh_glsl(void) { return bust_mesh_vs_glsl; }

void bust_gl_set_fx_view(bust_gl *const g, f32 const *const v)
{
	if (g && v) {
		memcpy(g->fx_view, v, sizeof g->fx_view);
	}
}

void bust_gl_set_fx_state(bust_gl *const g, f32 const *const st)
{
	if (g && st) {
		memcpy(g->fx_state, st, sizeof g->fx_state);
	}
}

bool bust_gl_fx_uses_depth(char const *const post)
{
	/* fx_depth itself, and the library's helpers that read it (fx_lib.glsl) */
	static char const *const names[] = { "fx_depth", "fx_inv_depth", "fx_lines", "fx_outline", "fx_view_pos", "fx_normal" };
	for (size_t k = 0; post && k < sizeof names / sizeof names[0]; k++) {
		if (strstr(post, names[k])) {
			return true;
		}
	}
	return false;
}

void bust_gl_set_effect_params(bust_gl *const g, f32 const *const v, int n)
{
	if (!g || !v) {
		return;
	}
	for (int k = 0; k < n && k < g->fx_params; k++) {
		g->fx_param[k] = v[k];
	}
}

bool bust_gl_set_screen_effect(bust_gl *const g, bust_gl_effect const *const fx, char *err, size_t err_size)
{
	char dummy[8];
	if (!err) {
		err = dummy; err_size = sizeof dummy;
	}
	err[0] = 0;
	if (!g) {
		return false;
	}
	if (g->fx_screen.prog) {
		g->glDeleteProgram(g->fx_screen.prog);
	}
	memset(&g->fx_screen, 0, sizeof g->fx_screen);
	fx_buffers_free(g, 1);
	g->sfx_params = 0;
	if (!fx || !fx->screen) {
		return true;
	}
	if (g->es2) {
		snprintf(err, err_size, "shader effects need OpenGL 3.3 or OpenGL ES 3.0 (this is OpenGL ES 2.0)"); return false;
	}
	if (fx->params < 0 || fx->params > BUST_GL_FX_PARAMS) {
		snprintf(err, err_size, "too many parameters"); return false;
	}
	/* the effect's uniforms (fx_time, the state, then fx_<name> per parameter); the stage and its buffers' passes, each
	 * with the buffers' readers */
	char uni[BUST_GL_FX_PARAMS * 64 + 96];
	size_t u = (size_t)snprintf(uni, sizeof uni, "uniform float fx_time;\nuniform float fx_state_[%d];\n", BUST_GL_FX_STATE);
	for (int k = 0; k < fx->params && u < sizeof uni; k++) {
		u += (size_t)snprintf(uni + u, sizeof uni - u, "uniform float fx_%.40s;\n", fx->param_name[k]);
	}
	char decls[BUST_GL_FX_BUFFERS * 160];
	buf_decls(fx, decls, sizeof decls);
	GLuint const p = fx_stage_prog(g, fx_screen_head, "#define FX_IN_SCREEN 1\n", uni, decls, fx->screen, fx_screen_main, err, err_size);
	if (!p) {
		return false;
	}
	fx_prog_locate(g, &g->fx_screen, p, fx);
	for (int k = 0; k < fx->params; k++) {
		g->sfx_param[k] = fx->param[k];
	}
	g->sfx_params = fx->params;
	if (!fx_buffers_make(g, 1, fx, uni, decls, err, err_size)) {
		g->glDeleteProgram(g->fx_screen.prog);
		memset(&g->fx_screen, 0, sizeof g->fx_screen);
		g->sfx_params = 0;
		return false;
	}
	return true;
}

void bust_gl_set_screen_effect_params(bust_gl *const g, f32 const *const v, int const n)
{
	if (!g || !v) {
		return;
	}
	for (int k = 0; k < n && k < g->sfx_params; k++) {
		g->sfx_param[k] = v[k];
	}
}

bool bust_gl_screen_effect_on(bust_gl const *const g) { return g && g->fx_screen.prog; }

void bust_gl_set_time(bust_gl *const g, f32 const seconds)
{
	if (g) {
		g->fx_time = seconds;
	}
}

void bust_gl_set_outline(bust_gl *const g, bool const on)
{
	/* the hull's program now, not in the first frame of a round that draws an outline (a compile of the meshes' vertex
	 * shader: tens of milliseconds) */
	if (g && on && !g->es2 && mesh_init(g)) {
		(void)hull_program(g);
	}
}

bool bust_gl_effect_on(bust_gl const *const g)
{
	return g && (g->fx_scene_on || g->fx_post.prog || g->fx_has_outline);
}
