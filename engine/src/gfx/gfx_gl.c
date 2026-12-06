/* gfx_gl.c — the OpenGL 3.3 core / OpenGL ES 3.0 / OpenGL ES 2.0 back end (which one is the context's: bust_gl_create
 * asks it). See gfx_gl.h for the rules it follows. */

#include "gfx_gl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gl_api.h"
#include "gpu_draw.h"
#include "mesh_glsl.h"

/* ── shaders ───────────────────────────────────────────────────────────────── */

/* GLSL 3.30 core on a desktop context, GLSL ES 3.00 on an ES one (a Raspberry Pi 4's V3D, any driver without
 * desktop 3.3): the same shaders, ES needing the precisions. The header is put in front at compile time. */
static char const *const glsl_header_es = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp usampler2D;\n";
static char const *const glsl_header_core = "#version 330 core\n";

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
	"flat out float vScene;\n"                  /* 1 on the 3D scene's polygons (a shader effect's shade stage) */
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
	"\tvUV = aUV;\n"
	"\tvCol = aCol.rgb;\n"
	/* What a polygon's fragments share is worked out here, once a corner, not once a pixel: the texture's place and
	 * size as floats, the size's reciprocal (the texel's wrap), the palette row's line, and the alphas this pass draws.
	 * The alpha carries the STP bit (0 transparent, 0.5 STP clear, 1 STP set): every texel but the transparent, the
	 * STP-clear ones alone, or the STP-set ones alone (an 8-bit alpha over 0.75 is over 191.5 / 255). */
	"\tvTexF = vec4(aTex);\n"
	"\tvPalF = vec4(1.0 / vec2(max(aTex.zw, uvec2(1u))), float(int(aPal.x) + row), aCol.a);\n"
	"\tvKill = uPass == 2 ? vec2(191.5 / 255.0, 2.0) : vec2(0.25, uPass == 1 ? 0.75 : 2.0);\n"
	"\tvScene = float(aPal.w);\n"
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
	"flat in float vScene;\n"
	"uniform int uDither;\n"
	"uniform vec2 uSize;\n"
	"uniform usampler2D uIndex;\n"
	"uniform sampler2D uPal;\n"
	"uniform sampler2D uDirect;\n"
	"out vec4 outColor;\n"
	"const float DITHER[16] = float[16](-4.0, 0.0, -3.0, 1.0, 2.0, -2.0, 3.0, -1.0, -3.0, 1.0, -4.0, 0.0, 3.0, -1.0, 2.0, -2.0);\n"
	"void main() {\n"
	/* The Gouraud colour, rounded to 8 bits as the GPU does. */
	"\tvec3 sh = floor(vCol * 255.0 + 0.5);\n"
	/* The texel, wrapped into the texture: in floats (an integer modulo is a divide the small GPUs emulate), with the
	 * size's reciprocal from the vertex shader; exact for these sizes, the two selects catching a quotient rounded
	 * across an integer. No test for a texel already inside: a GPU that runs both sides of a branch pays the test and
	 * the wrap. Then the texel's place in its plane, one conversion to integers for the fetch. */
	"\tvec2 size = vTexF.zw;\n"
	"\tvec2 tf = floor(vUV);\n"
	"\ttf -= size * floor(tf * vPalF.xy);\n"
	"\ttf -= size * step(size, tf);\n"
	"\ttf += size * (1.0 - step(0.0, tf));\n"
	"\tivec2 t = ivec2(tf + vTexF.xy);\n"
	"#if DIRECT\n"
	"\tvec4 tx = texelFetch(uDirect, t, 0);\n"
	"#else\n"
	"\tuint idx = texelFetch(uIndex, t, 0).r;\n"
	"\tvec4 tx = texelFetch(uPal, ivec2(int(idx), int(vPalF.z)), 0);\n"
	"#endif\n"
	/* The alpha carries the STP bit; the range this pass draws is the vertex shader's. The solid list's variant (SOLID:
	 * every texel its polygons span is opaque) has no test: a tile-based GPU then shades the visible layer alone. */
	"#ifndef SOLID\n"
	"\tif (tx.a < vKill.x || tx.a > vKill.y) discard;\n"
	"#endif\n"
	/* Gouraud modulation: texel * vertex_colour / 128, truncated; over 255 the target's 8 bits (or the console's colour
	 * below) stop it. */
	"\tvec3 c = floor(floor(tx.rgb * 255.0 + 0.5) * sh * (1.0 / 128.0));\n"
	/* a shader effect's shade stage (bust_gl_set_effect), on the 3D scene's polygons (aPal.w 1): the modulated colour, the
	 * Gouraud shade and the texel, each 0..255 */
	"#ifdef FX_SHADE\n"
	"\tc = min(c, vec3(255.0));\n"
	"\tif (vScene != 0.0) c = clamp(floor(fx_shade(c, sh, floor(tx.rgb * 255.0 + 0.5)) + 0.5), 0.0, 255.0);\n"
	"#endif\n"
	/* The console's colour: the dither by the pixel's place (row 0 on top),
	 * then 5 bits a channel expanded by bit replication. */
	"#if PS1\n"
	"\tint px = int(gl_FragCoord.x);\n"
	"\tint py = int(uSize.y) - 1 - int(gl_FragCoord.y);\n"
	"\tfloat d = (vPalF.w > 0.5 && uDither != 0) ? DITHER[(py & 3) * 4 + (px & 3)] : 0.0;\n"
	"\tvec3 c5 = floor(clamp(c + d, 0.0, 255.0) * 0.125);\n"
	"\tc = c5 * 8.0 + floor(c5 * 0.25);\n"
	"#endif\n"
	/* under a shade stage the alpha marks the scene's pixels for the post stage's fx_scene: 1 the scene's, 0.5 the others' */
	"#ifdef FX_SHADE\n"
	"\toutColor = vec4(c * (1.0 / 255.0), vScene != 0.0 ? 1.0 : 0.5);\n"
	"#else\n"
	"\toutColor = vec4(c * (1.0 / 255.0), 1.0);\n"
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
 * shader needs highp floats (an atlas texel's address, a pixel's place): a GPU without them does not get this back end. */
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
	"\tvUV = aUV;\n"
	"\tvCol = aCol.rgb;\n"
	"\tvRow = aRow;\n"
	"\tvShaded = aCol.a;\n"
	"\tvTex = aTex;\n"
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
	"float fx_scene(vec2 uv) { return uSoft != 0 ? 1.0 : step(0.75, texture(uTex, vec2(uv.x, 1.0 - uv.y)).a); }\n";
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
} gl_tex;

typedef struct { GLuint prog; GLint size, pass, index, pal, direct, dither, index_size, pal_h, ordered; GLint fx_time, fx[BUST_GL_FX_PARAMS]; int ordered_now; } scene_prog;
typedef struct { GLuint prog; GLint tex, soft, src_size, out_size, fx_time, fx[BUST_GL_FX_PARAMS]; } fx_post_prog;
typedef struct { GLuint prog; GLint tex, rect_y, rect_h, soft; } blit_prog;

struct bust_gl {
#define X(ret, name, params) ret (*name) params;
	BUST_GL_FUNCS(X)
	BUST_GL_OPTIONAL_FUNCS(X)
	BUST_GL_ES3_FUNCS(X)
#undef X
	bool es;                    /* an OpenGL ES context (GLSL ES, glClearDepthf) */
	bool es2;                   /* an OpenGL ES 2.0 one: GLSL ES 1.00, no vertex array object, LUMINANCE index planes, no shader effects */
	bool discard;               /* ES 2.0 with EXT_discard_framebuffer */
	bool idx32;                 /* 32-bit indices drawn as they are (always but on ES 2.0 without OES_element_index_uint) */
	u16 *idx16;                 /* else a draw's indices narrowed */
	int idx16_cap;
	bool idx_lost;              /* a draw past 65536 vertices was cut short (said once) */
	GLuint tri_vbo;             /* ES 2.0: the blit's triangle */
	GLuint stencil;             /* ES 2.0 without a packed depth and stencil: the stencil's own renderbuffer */
	u32 stat_draws, stat_vertices;   /* since the last bust_gl_take_stats */
	scene_prog scene[2][2];      /* the variants: [direct][ps1] (scene_defines) */
	scene_prog fx_scene[2][2];   /* the same with a shader effect's shade stage (fx_shade_on) */
	scene_prog solid[2][2];      /* the same without the transparency test (SOLID), for an ordered frame's solid list */
	fx_post_prog fx_post;        /* a shader effect's post stage (prog 0: none) */
	bool fx_shade_on;
	f32 fx_param[BUST_GL_FX_PARAMS], fx_time;
	int fx_params;
	fx_post_prog fx_screen;      /* a screen effect's stage (prog 0: none), with its own parameters */
	f32 sfx_param[BUST_GL_FX_PARAMS];
	int sfx_params;
	GLuint out_fbo, out_tex;     /* the picture as composed at the window's resolution, for a screen effect to read */
	int out_w, out_h;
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
	bool mesh_tried, mesh_ok;
	GLuint mesh_vs;              /* the compiled vertex shader, kept for a shader effect's programs */
	scene_prog mesh[2][2], fx_mesh[2][2], mesh_solid[2][2];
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

static GLuint compile(bust_gl const *g, GLenum const type, char const *const defines, char const *const pre, char const *src, char *err, size_t const err_size)
{
	GLuint s = g->glCreateShader(type);
	char const *const parts[4] = { g->es2 ? glsl_header_es2 : g->es ? glsl_header_es : glsl_header_core, defines, pre ? pre : "", src };
	g->glShaderSource(s, 4, parts, NULL);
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

/* `shared_vs`: a compiled vertex shader the caller keeps (0: `vs` is compiled for this program alone). */
static GLuint link_program_vs(bust_gl const *g, char const *const defines, char const *const pre, GLuint const shared_vs, char const *const vs, char const *const fs, char *err, size_t const err_size)
{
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
	return p;
}

static GLuint link_program(bust_gl const *const g, char const *const defines, char const *const pre, char const *const vs, char const *const fs, char *err, size_t const err_size)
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
		g->glDeleteRenderbuffers(1, &g->depth);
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
	if (!g->es2) {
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
	g->aux = on;
}

/* ── lifecycle ─────────────────────────────────────────────────────────────── */

static GLuint new_texture(bust_gl const *g, GLint internal, int w, int h, GLenum format, void const *data);
static void atlas_reserve_flat(bust_gl *g);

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

bust_gl *bust_gl_create(void *(*getproc)(char const *), int width, int height,
	char *err, size_t err_size)
{
	bust_gl *g = bust_calloc(1, sizeof(*g));
	if (!g) {
		return NULL;
	}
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
		bust_infof("gl: %s, %s\n", ver ? ver : "(no version)", ren ? ren : "(no renderer)");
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
		if (g->es ? !g->glClearDepthf : !g->glClearDepth) {
			snprintf(err, err_size, "missing GL function %s", g->es ? "glClearDepthf" : "glClearDepth");
			bust_free(g);
			return NULL;
		}
	}

	GLuint p = 0;
	for (int v = 0; v < 4; v++) {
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
	for (int v = 0; g->gpu.f.order_on && v < 4; v++) {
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

	p = link_program(g, "", NULL, g->es2 ? blit_vs_es2 : blit_vs, g->es2 ? blit_fs_es2 : blit_fs, err, err_size);
	if (!p) {
		bust_gl_destroy(g); return NULL;
	}
	g->blit.prog = p;
	g->blit.tex = g->glGetUniformLocation(p, "uTex");
	g->blit.rect_y = g->glGetUniformLocation(p, "uRectY");
	g->blit.rect_h = g->glGetUniformLocation(p, "uRectH");
	g->blit.soft = g->glGetUniformLocation(p, "uSoft");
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
	g->gpu.atlas.max_h = max_size >= 4096 ? 3072 : max_size >= 2048 ? 2048 : 1024;
	g->gpu.atlas.pal_max_h = max_size >= 2048 ? 2048 : 1024;
	g->gpu.atlas.h = 1024;
	g->gpu.atlas.pal_h = 512;
	g->atlas_index = new_texture(g, INDEX_INTERNAL(g), g->gpu.atlas.w, g->gpu.atlas.h, INDEX_FORMAT(g), NULL);
	g->atlas_pal = new_texture(g, RGBA_INTERNAL(g), 256, g->gpu.atlas.pal_h, GL_RGBA, NULL);
	atlas_reserve_flat(g);
	gl_errors_after(g, "the atlas");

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
		g->glDeleteRenderbuffers(1, &g->depth);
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
	if (g->fx_screen.prog) {
		g->glDeleteProgram(g->fx_screen.prog);
	}
	if (g->aux_fbo) {
		g->glDeleteFramebuffers(1, &g->aux_fbo);
	}
	if (g->aux_color) {
		g->glDeleteTextures(1, &g->aux_color);
	}
	if (g->aux_depth) {
		g->glDeleteRenderbuffers(1, &g->aux_depth);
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
/* The index plane and the palette rows written at the entry's place in the atlas. */
static void atlas_write(bust_gl const *const g, gl_tex const *const e, bust_texture const *const t, u8 const *const pal)
{
	g->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	g->glBindTexture(GL_TEXTURE_2D, g->atlas_index);
	g->glTexSubImage2D(GL_TEXTURE_2D, 0, e->at.ax, e->at.ay, e->at.w, e->at.h, INDEX_FORMAT(g), GL_UNSIGNED_BYTE, t->index);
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
	/* the same size again (a block copy, a palette row, the texel animation): rewritten in its place */
	if (t && bust_gpu_tex_in_place(&e->at, t)) {
		if (e->at.rows != (int)t->clut_count) {
			g->gpu.atlas.layout++;
		}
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
		if (bust_gpu_tex_same_rows(&e->at, t)) {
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
		g->gpu.atlas.lost += (long)e->at.w * e->at.h;
	}
	memset(e, 0, sizeof(*e));
	if (!t || t->w == 0 || t->h == 0) {
		return;
	}

	e->at.w = (int)t->w;
	e->at.h = (int)t->h;
	if (t->direct) {
		e->at.mode = 2;
		u8 *const px = bust_gpu_direct_rgba(t);
		if (!px) {
			e->at.mode = 0; return;
		}
		e->direct = new_texture(g, RGBA_INTERNAL(g), e->at.w, e->at.h, GL_RGBA, px);
		bust_free(px);
		texels_keep(g, e, t, 0, 0, e->at.w, e->at.h, false);
		return;
	}
	e->at.mode = 1;
	e->at.rows = (int)t->clut_count;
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
		e->index = new_texture(g, INDEX_INTERNAL(g), e->at.w, e->at.h, INDEX_FORMAT(g), t->index);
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
	if (e->at.mode != 1 && e->at.mode != 2) {
		return false;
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

/* The mesh programs of one set (plain, or a shader effect's): the shared vertex shader with each fragment variant. */
static bool mesh_programs(bust_gl const *g, scene_prog set[2][2], char const *const extra_defs, char const *const pre, char *err, size_t err_size)
{
	static char const *const block[3] = { "Nodes", "Lights", "Meshes" };
	for (int v = 0; v < 4; v++) {
		char defs[96];
		snprintf(defs, sizeof defs, "%s%s", scene_defines[v >> 1][v & 1], extra_defs);
		scene_prog *const sp = &set[v >> 1][v & 1];
		GLuint const p = link_program_vs(g, defs, pre, g->mesh_vs, NULL, scene_fs, err, err_size);
		if (!p) {
			return false;
		}
		sp->prog = p;
		scene_uniforms(g, sp);
		for (GLuint k = 0; k < 3; k++) {
			GLuint const bi = g->glGetUniformBlockIndex(p, block[k]);
			if (bi != GL_INVALID_INDEX) {
				g->glUniformBlockBinding(p, bi, k);
			}
		}
		g->glUseProgram(p);
		g->glUniform1i(g->glGetUniformLocation(p, "uFaces"), 3);
	}
	return true;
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
	if (!g->mesh_vs || !mesh_programs(g, g->mesh, "", NULL, err, sizeof err)
		|| (g->gpu.f.order_on && !mesh_programs(g, g->mesh_solid, "#define SOLID 1\n", NULL, err, sizeof err))) {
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
	/* a shader effect's shade stage needs its mesh programs too */
	return g && mesh_init(g) && (!g->fx_shade_on || g->fx_mesh[1][1].prog);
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

void bust_gl_mesh_frame(bust_gl *const g, s32 const (*node_m)[3][4], s32 const (*node_l)[3][4], s32 const (*mesh_i)[4][4], f32 const (*mesh_f)[2][4],
	bool const whole_pixels)
{
	if (!g || !g->mesh_ok) {
		return;
	}
	g->gpu.f.mesh_frame = true;
	g->gpu.f.mesh_whole = whole_pixels;
	/* the meshes' block: the integers, then the floats (mesh.vert Meshes) */
	u8 meshes[BUST_MESH_MAX * (64 + 32)];
	memcpy(meshes, mesh_i, BUST_MESH_MAX * 64);
	memcpy(meshes + BUST_MESH_MAX * 64, mesh_f, BUST_MESH_MAX * 32);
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

static void set_blend(bust_gl const *const g, int const blend)
{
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
	/* the two variants this draw can use (palette and direct textures, with the console's colour or not): each is set up
	 * when a batch first needs it */
	bool const fx = g->fx_shade_on && !g->drawing_screen;   /* the shader effects stay off the screen layer */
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
		int const direct = want_direct != 0;
		int const pv = b->src * 2 + direct;
		scene_prog *const sp = variant[pv];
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
		/* the ES 2.0 shaders address texels by fractions: the bound index texture's size and the palette texture's rows */
		int iw = 0, ih = 0, ph = 0;
		if (g->es2 && !direct) {
			gl_tex const *const own = b->tex != BUST_GPU_ATLAS && b->tex != BUST_GFX_FRAME_TEXTURE && b->tex <= g->gpu.tex_cap && !g->tex[b->tex - 1].at.atlas ? &g->tex[b->tex - 1] : NULL;
			iw = own ? own->at.w : g->gpu.atlas.w;
			ih = own ? own->at.h : g->gpu.atlas.h;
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
				if (g->fx_shade_on) {
					g->glUniform1f(sp->fx_time, g->fx_time);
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
		if (bl != last_blend) {
			set_blend(g, bl);
			last_blend = bl;
		}
		if (last_pass[pv] != 0) {
			g->glUniform1i(sp->pass, 0); last_pass[pv] = 0;
		}
		g->glDrawElements(GL_TRIANGLES, b->count, idx_type, (void const *)((size_t)b->first * idx_size)); g->stat_draws++; g->stat_vertices += (u32)b->count;
	}
	g->glDisable(GL_STENCIL_TEST);
	g->glDisable(GL_BLEND);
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
	g->glClearColor((f32)((g->gpu.f.clear_color >> 16) & 0xff) / 255.0f,
		(f32)((g->gpu.f.clear_color >> 8) & 0xff) / 255.0f,
		(f32)(g->gpu.f.clear_color & 0xff) / 255.0f, 1.0f);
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
	if (g->es2) {   /* ES 2.0's own call for it, where the driver has the extension */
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

/* The target a screen effect reads, w x h (the picture's size on the window), made again when that changes. */
static bool out_target(bust_gl *g, int const w, int const h)
{
	if (w <= 0 || h <= 0) {
		return false;
	}
	if (g->out_tex && g->out_w == w && g->out_h == h) {
		return true;
	}
	if (g->out_tex) {
		g->glDeleteTextures(1, &g->out_tex);
	}
	if (!g->out_fbo) {
		g->glGenFramebuffers(1, &g->out_fbo);
	}
	g->glGenTextures(1, &g->out_tex);
	g->glBindTexture(GL_TEXTURE_2D, g->out_tex);
	g->glTexImage2D(GL_TEXTURE_2D, 0, RGBA_INTERNAL(g), w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	g->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	g->glBindFramebuffer(GL_FRAMEBUFFER, g->out_fbo);
	g->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->out_tex, 0);
	bool const ok = g->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
	g->out_w = ok ? w : 0;
	g->out_h = ok ? h : 0;
	if (!ok) {
		g->glDeleteTextures(1, &g->out_tex); g->out_tex = 0;
	}
	return ok;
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
		fx_post_prog const *const fp = &g->fx_post;
		g->glUseProgram(fp->prog);
		g->glUniform1i(fp->tex, 0);
		g->glUniform1i(fp->soft, g->soft ? 1 : 0);
		g->glUniform2f(fp->src_size, (GLfloat)g->gpu.f.w, (GLfloat)g->gpu.f.h);
		g->glUniform2f(fp->out_size, (GLfloat)rw, (GLfloat)rh);
		g->glUniform1f(fp->fx_time, g->fx_time);
		for (int k = 0; k < g->fx_params; k++) {
			g->glUniform1f(fp->fx[k], g->fx_param[k]);
		}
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
		fx_post_prog const *const fp = &g->fx_screen;
		g->glBindFramebuffer(GL_FRAMEBUFFER, g->window_fbo);
		g->glViewport(rx, ry, rw, rh);
		g->glDisable(GL_DEPTH_TEST);
		g->glDisable(GL_BLEND);
		g->glUseProgram(fp->prog);
		g->glActiveTexture(GL_TEXTURE0);
		g->glBindTexture(GL_TEXTURE_2D, g->out_tex);
		g->glUniform1i(fp->tex, 0);
		g->glUniform2f(fp->src_size, (GLfloat)g->gpu.f.w, (GLfloat)g->gpu.f.h);
		g->glUniform2f(fp->out_size, (GLfloat)rw, (GLfloat)rh);
		g->glUniform1f(fp->fx_time, g->fx_time);
		for (int k = 0; k < g->sfx_params; k++) {
			g->glUniform1f(fp->fx[k], g->sfx_param[k]);
		}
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
	if (g->fx_post.prog) {
		g->glDeleteProgram(g->fx_post.prog);
	}
	memset(&g->fx_post, 0, sizeof g->fx_post);
	g->fx_shade_on = g->gpu.f.order_barred = false;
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
	if (!fx || (!fx->shade && !fx->post)) {
		return true;
	}
	if (g->es2) {
		snprintf(err, err_size, "shader effects need OpenGL 3.3 or OpenGL ES 3.0 (this is OpenGL ES 2.0)"); return false;
	}
	if (fx->params < 0 || fx->params > BUST_GL_FX_PARAMS) {
		snprintf(err, err_size, "too many parameters"); return false;
	}
	/* the effect's uniforms (fx_time, then fx_<name> per parameter) and its code, after the shader's own declarations */
	size_t n = 64 + strlen(fx->shade ? fx->shade : "") + strlen(fx->post ? fx->post : "");
	for (int k = 0; k < fx->params; k++) {
		n += 32 + strlen(fx->param_name[k]);
	}
	char *const uni = bust_alloc(n), *const pre = bust_alloc(n);
	if (!uni || !pre) {
		bust_free(uni); bust_free(pre); snprintf(err, err_size, "out of memory"); return false;
	}
	size_t u = (size_t)snprintf(uni, n, "uniform float fx_time;\n");
	for (int k = 0; k < fx->params; k++) {
		u += (size_t)snprintf(uni + u, n - u, "uniform float fx_%s;\n", fx->param_name[k]);
	}
	bool ok = true;
	if (fx->shade) {
		snprintf(pre, n, "%s%s\n", uni, fx->shade);
		for (int v = 0; v < 4; v++) {
			if (!ok) {
				break;
			}
			char defs[96];
			snprintf(defs, sizeof defs, "%s#define FX_SHADE 1\n", scene_defines[v >> 1][v & 1]);
			scene_prog *const sp = &g->fx_scene[v >> 1][v & 1];
			GLuint const p = link_program(g, defs, pre, scene_vs, scene_fs, err, err_size);
			if (!p) {
				ok = false; break;
			}
			sp->prog = p;
			sp->size = g->glGetUniformLocation(p, "uSize");
			sp->pass = g->glGetUniformLocation(p, "uPass");
			sp->index = g->glGetUniformLocation(p, "uIndex");
			sp->pal = g->glGetUniformLocation(p, "uPal");
			sp->direct = g->glGetUniformLocation(p, "uDirect");
			sp->dither = g->glGetUniformLocation(p, "uDither");
			sp->fx_time = g->glGetUniformLocation(p, "fx_time");
			for (int k = 0; k < fx->params; k++) {
				char nm[48];
				snprintf(nm, sizeof nm, "fx_%s", fx->param_name[k]);
				sp->fx[k] = g->glGetUniformLocation(p, nm);
			}
		}
		/* the same stage for the mesh faces (their vertex shader, these fragment shaders) */
		if (ok && mesh_init(g) && !mesh_programs(g, g->fx_mesh, "#define FX_SHADE 1\n", pre, err, err_size)) {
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
		} else if (ok && g->mesh_ok) {
			for (int v = 0; v < 4; v++) {
				scene_prog *const sp = &g->fx_mesh[v >> 1][v & 1];
				sp->fx_time = g->glGetUniformLocation(sp->prog, "fx_time");
				for (int k = 0; k < fx->params; k++) {
					char nm[48];
					snprintf(nm, sizeof nm, "fx_%s", fx->param_name[k]);
					sp->fx[k] = g->glGetUniformLocation(sp->prog, nm);
				}
			}
		}
		g->fx_shade_on = g->gpu.f.order_barred = ok;
	}
	if (ok && fx->post) {
		snprintf(pre, n, "%s%s\n", uni, fx->post);
		GLuint const p = link_program(g, fx_post_head, pre, blit_vs, fx_post_main, err, err_size);
		if (!p) {
			ok = false;
		} else {
			fx_post_prog *const fp = &g->fx_post;
			fp->prog = p;
			fp->tex = g->glGetUniformLocation(p, "uTex");
			fp->soft = g->glGetUniformLocation(p, "uSoft");
			fp->src_size = g->glGetUniformLocation(p, "fx_src_size");
			fp->out_size = g->glGetUniformLocation(p, "fx_out_size");
			fp->fx_time = g->glGetUniformLocation(p, "fx_time");
			for (int k = 0; k < fx->params; k++) {
				char nm[48];
				snprintf(nm, sizeof nm, "fx_%s", fx->param_name[k]);
				fp->fx[k] = g->glGetUniformLocation(p, nm);
			}
		}
	}
	bust_free(uni);
	bust_free(pre);
	if (!ok) {
		fx_free(g); return false;
	}
	g->fx_params = fx->params;
	for (int k = 0; k < fx->params; k++) {
		g->fx_param[k] = fx->param[k];
	}
	return true;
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
	size_t n = 64 + strlen(fx->screen);
	for (int k = 0; k < fx->params; k++) {
		n += 32 + strlen(fx->param_name[k]);
	}
	char *const pre = bust_alloc(n);
	if (!pre) {
		snprintf(err, err_size, "out of memory"); return false;
	}
	size_t u = (size_t)snprintf(pre, n, "uniform float fx_time;\n");
	for (int k = 0; k < fx->params; k++) {
		u += (size_t)snprintf(pre + u, n - u, "uniform float fx_%s;\n", fx->param_name[k]);
	}
	snprintf(pre + u, n - u, "%s\n", fx->screen);
	GLuint const p = link_program(g, fx_screen_head, pre, blit_vs, fx_screen_main, err, err_size);
	bust_free(pre);
	if (!p) {
		return false;
	}
	fx_post_prog *const fp = &g->fx_screen;
	fp->prog = p;
	fp->tex = g->glGetUniformLocation(p, "uTex");
	fp->src_size = g->glGetUniformLocation(p, "fx_src_size");
	fp->out_size = g->glGetUniformLocation(p, "fx_out_size");
	fp->fx_time = g->glGetUniformLocation(p, "fx_time");
	for (int k = 0; k < fx->params; k++) {
		char nm[48];
		snprintf(nm, sizeof nm, "fx_%s", fx->param_name[k]);
		fp->fx[k] = g->glGetUniformLocation(p, nm);
		g->sfx_param[k] = fx->param[k];
	}
	g->sfx_params = fx->params;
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

bool bust_gl_effect_on(bust_gl const *const g)
{
	return g && (g->fx_shade_on || g->fx_post.prog);
}
