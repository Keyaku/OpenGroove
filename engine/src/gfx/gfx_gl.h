/* gfx_gl.h — the OpenGL 3.3 back end of the renderer.
 *
 * It draws the same primitives the software rasteriser does and follows the
 * same rules, so the two can be compared pixel for pixel:
 *
 *   - Vertices arrive in the framebuffer's pixel space (the projection
 *     already scaled them) and are drawn with a window-space transform that
 *     keeps them at integer positions, so the texturing stays affine: no
 *     perspective divide is applied, exactly as on the original's GPU.
 *   - Indexed textures stay indexed: the index plane is an integer texture
 *     and the palette a second one, looked up in the fragment shader, so the
 *     CLUT row can differ per primitive without a state change.
 *   - Textured fragments are texel * vertex_colour / 128, with the Gouraud
 *     colour rounded to 8 bits first; texels with no colour and no
 *     semi-transparency bit are discarded.
 *   - The five blend modes map onto fixed-function blending.
 *   - Depth is either left out (the primitives arrive sorted) or resolved by
 *     a depth buffer holding the same 16-bit depth the projection produces.
 *
 * The scene is drawn into an off-screen target of the framebuffer's size and
 * scaled into the window by `bust_gl_present`, which is where the display
 * choices (filtering) apply. The target is also what a screenshot
 * reads back.
 *
 * The caller owns the GL context and makes it current; the functions are
 * loaded through `getproc` (SDL_GL_GetProcAddress or equivalent).
 */
#ifndef BUST_GFX_GFX_GL_H
#define BUST_GFX_GFX_GL_H

#include "gfx.h"
#include "gpu_draw.h"
#include "texels.h"   /* BUST_TEXELS_* */

typedef struct bust_gl bust_gl;

/* Creates the back end for a framebuffer of width x height. Returns NULL
 * (with a message in `err`) when the context lacks what is needed. */
bust_gl *bust_gl_create(void *(*getproc)(char const *), int width, int height,
	char *err, size_t err_size);
void bust_gl_destroy(bust_gl *g);
void bust_gl_resize(bust_gl *g, int width, int height);
/* The frame being made and the textures' places: what gfx.c fills with the polygons, rectangles, layers and mesh faces,
 * between bust_gl_begin and bust_gl_end (gpu_draw.h). */
bust_gpu *bust_gl_base(bust_gl *g);
/* 15-bit colour and the GPU's dither, as `bust_gfx_set_ps1_colour`. */
void bust_gl_set_ps1_colour(bust_gl *g, bool on);
/* The dither under it, as `bust_gfx_set_dither` (on by default). */
void bust_gl_set_dither(bust_gl *g, bool on);

/* Mirrors a texture into GL; a NULL `t` frees it. */
void bust_gl_texture(bust_gl *g, u32 id, bust_texture const *t);
/* The atlas (gfx_gl.c) had no room for a texture while some of it is held by textures since freed or moved: the caller
 * clears it (bust_gl_atlas_clear) and uploads every live texture again, which packs them anew. */
/* The index texels of the rectangle (x, y, w, h) of texture `id` changed (a block copy or write): only they go up. */
void bust_gl_texture_rect(bust_gl *g, u32 id, bust_texture const *t, int x, int y, int w, int h);
/* As bust_gl_texture_rect in two halves: the rectangle's texel kinds now, and true when its upload may wait (the texture
 * held indexed at its size; else it went up whole); then bust_gl_texture_rect_upload, before the frame is drawn. A
 * frame's copies into one texture go up as one rectangle (gfx.c gl_rects). */
bool bust_gl_texture_rect_texels(bust_gl *g, u32 id, bust_texture const *t, int x, int y, int w, int h);
void bust_gl_texture_rect_upload(bust_gl const *g, u32 id, bust_texture const *t, int x, int y, int w, int h);
/* The palette rows alone of a texture held at this size with these rows (a palette row changed: its index plane is not
 * read). False where it is held otherwise: bust_gl_texture then. */
bool bust_gl_texture_palette(bust_gl *g, u32 id, bust_texture const *t);
/* A texture's plane back from the GPU, as it was given (gfx.c keeps no copy of a plane the GPU holds): w * h index bytes,
 * or w * h * 4 bytes of a direct one. Not under OpenGL ES 2.0 (bust_gl_reads_textures). */
bool bust_gl_reads_textures(bust_gl const *g);
bool bust_gl_texture_read(bust_gl *g, u32 id, u8 *out);
/* The lite pipeline (gfx_gl.c "the lite pipeline's shaders"): what an OpenGL ES 2.0 context is drawn by where a fragment
 * shader has no highp floats, and under BUST_GL_LITE=1. It holds no index plane and no palette: an indexed texture goes
 * up resolved, a texture of 16-bit texels for each palette row a frame draws it under, made and kept up to date from the
 * texture as the caller holds it, which bust_gl_set_texels_source names (`of`: the texture `id`, its index plane and
 * palette in memory; NULL when there is none). bust_gl_texture, _rect and _palette then only mark what was written.
 * bust_gl_lite_stats: the views held and their texels, and since the back end was made the views made and the texels
 * resolved. */
bool bust_gl_is_lite(bust_gl const *g);
void bust_gl_set_texels_source(bust_gl *g, bust_texture const *(*of)(void *user, u32 id), void *user);
void bust_gl_lite_stats(bust_gl const *g, int *views, long *texels, u32 *made, u32 *resolved);
/* The lite pipeline's store, where the GPU's varyings place a texel in a texture wider than a view's (`reach`: that width,
 * measured when the back end is made; 0, no store): the views' texels in one texture, which a frame's unblended polygons
 * inside their textures are drawn from in one batch with the untextured ones (gpu_draw.h bust_gpu_store). Its image's
 * size (0: none yet), the views ready in it, and the texels resolved into it since the back end was made. */
void bust_gl_lite_store(bust_gl const *g, int *reach, int *w, int *h, int *views, u32 *resolved);
/* Whether the context is an OpenGL ES one (the shaders are GLSL ES 3.00 then). */
bool bust_gl_is_es(bust_gl const *g);
/* An OpenGL ES 2.0 context (no shader effects there), and the context's kind by name for the log. */
bool bust_gl_is_es2(bust_gl const *g);
char const *bust_gl_name(bust_gl const *g);
/* The context's version and renderer strings (the driver's version and the GPU's name), as the log's `gl:` line. */
char const *bust_gl_driver(bust_gl const *g);
/* The draw calls and the vertices sent since the last call (BUST_TIMING_LOG). */
void bust_gl_take_stats(bust_gl *g, u32 *draws, u32 *vertices);
/* The atlas emptied for a repack (bust_gpu_atlas_repack_wanted): every texture is uploaded again, unchanged, until the
 * atlas's `repacking` is put back. */
void bust_gl_atlas_clear(bust_gl *g);
/* The scaled planes' filter (upscale.h BUST_UPSCALE_FILTER_*), for the textures uploaded from here on (`letters`: for the lettering's alone). Desktop OpenGL's
 * alone: OpenGL ES draws their planes unfiltered. */
void bust_gl_set_filter(bust_gl *g, int filter, bool letters);
/* Whether its shaders run the filters (desktop OpenGL). */
bool bust_gl_filters(bust_gl const *g);
/* A poly of this frame samples BUST_GFX_FRAME_TEXTURE (its u / v already in the target's pixels): the frame's colour
 * target is copied before the next frame clears it. */
void bust_gl_frame_used(bust_gl *g);

void bust_gl_begin(bust_gl *g, u32 clear_color);
void bust_gl_end(bust_gl *g);

/* Draws the rectangles issued after `bust_gl_end` (the HUD) on top. Called by
 * present and read-back; calling it twice draws nothing the second time. */
void bust_gl_finish(bust_gl *g);

/* The window's framebuffer object, which bust_gl_present draws into, and its colour renderbuffer, left bound for the swap:
 * 0 and 0 (the defaults) unless the window's GL target is a framebuffer object of its own and the swap presents the
 * bound renderbuffer. */
void bust_gl_set_window_framebuffer(bust_gl *g, unsigned fbo, unsigned rbo);

/* The screen layer (bust_gpu_frame screen_st): polygons drawn by bust_gl_present after the picture, over the whole window at its own pixels (none of
 * the render resolution, the render aspect, the fit, the console's colour or the filter applies), in submission order.
 * Their coordinates are in a space su_w x su_h over the window. bust_gl_begin empties the layer, so a present without a
 * new frame shows the last one's.
 *
 * The flat layer (flat_st; gfx.h bust_gfx_flat_begin): polygons and rectangles drawn by bust_gl_present over the picture's
 * rectangle at the window's own pixels, in the order given, in the drawing space fu_w x fu_h; neither the
 * render resolution, the console's colour nor the filter applies. bust_gl_begin empties it. bust_gl_flat_bake draws it
 * into the frame as well, at the frame's resolution (a read-back then holds the whole picture). */
void bust_gl_flat_bake(bust_gl *g);
/* Draws into a second colour target of the same size (on) or the main one again (off): bust_gl_end and bust_gl_present
 * then use it. The last frame's copy (BUST_GFX_FRAME_TEXTURE) is the main target's alone. A phone's touch controller,
 * drawn while the main target holds the picture an external display shows. */
void bust_gl_use_aux(bust_gl *g, bool on);
/* Scales the finished frame into the window's drawable of win_w x win_h, into the picture's rectangle (rx, ry, rw, rh; y
 * from the top: the platform's fit, sdl.h) and black around it; rw or rh <= 0 fills the window. */
void bust_gl_present(bust_gl *g, int win_w, int win_h, bool linear,
	int rx, int ry, int rw, int rh);
/* The same into a target of win_w x win_h the back end keeps, filling it, in place of the window: a present's work with
 * no window (a shader effect's cost, main.c shader_cost). False when the target cannot be made. */
bool bust_gl_present_offscreen(bust_gl *g, int win_w, int win_h, bool linear);

/* Reads the finished frame back as 0xAARRGGBB, top row first. `out` holds
 * width*height words. */
void bust_gl_read(bust_gl *g, u32 *out);
/* A rectangle (at most 64 wide) of the finished frame, as bust_gl_read's pixels, top row first. */
void bust_gl_read_rect(bust_gl *g, int x, int y, int w, int h, u32 *out);

/* A software frame (0xAARRGGBB, top row first) into the colour target, for bust_gl_present to show: the software
 * renderer's present through GL (main.c), with the copy to the GPU asynchronous. A GL that draws (bust_gl_end) must not
 * be given one. */
void bust_gl_upload_frame(bust_gl *g, u32 const *px, int w, int h);
/* Frees the storage of bust_gl_upload_frame's pixel buffers; the next upload makes it again. */
void bust_gl_release_readback(bust_gl *g);

/* ── Shader effects (.claude/docs/engine/SHADERS.md) ──────────────────────────────── */

enum { BUST_GL_FX_PARAMS = 8, BUST_GL_FX_BUFFERS = 4 };
/* The game's state every stage is given (the library's fx_beat, fx_round, ...: src/gfx/vk/fx_lib.glsl), as floats in this
 * order: the beat (the song's beats passed, the way to the next as the fraction), in a round (1), Fever Time (1), who leads
 * (-1..1, player 1 ahead over 0), the chart's section (1 the first; 0 off a round), the turn (0 free, 1 / 2 a player's), the
 * seconds since each player's last scored move (two), since each one's last miss (two). OpenGL's uniform float fx_state_[],
 * Vulkan's push constants (gfx_vk.c push_consts.fx_state). */
enum { BUST_FX_BEAT, BUST_FX_ROUND, BUST_FX_FEVER, BUST_FX_LEAD, BUST_FX_SECTION, BUST_FX_TURN, BUST_FX_HIT1, BUST_FX_HIT2,
	BUST_FX_MISS1, BUST_FX_MISS2, BUST_GL_FX_STATE };

/* A shader effect: GLSL (3.30 core / ES 3.00, the context's) for one or both stages, and its parameters as uniforms
 * `float fx_<name>` beside `float fx_time` (seconds, bust_gl_set_time).
 *   shade: defines `vec3 fx_shade(vec3 c, vec3 shade, vec3 texel)`, run per pixel on the 3D scene's polygons (gfx.h
 *          bust_gfx_set_scene): c the colour so far (the texel modulated by the shade), shade the Gouraud colour, texel the
 *          texture's colour (the neutral 128 untextured), each 0..255; it returns the colour (0..255), before the
 *          console's 15-bit colour when that is on.
 *   post:  defines `vec3 fx_post(vec2 uv)`, run per pixel of the picture on the window: uv 0..1 from the picture's top
 *          left, `vec3 fx_src(vec2 uv)` the frame's colour (0..1), `vec2 fx_src_size` the frame's pixels, `vec2
 *          fx_out_size` the picture's, `float fx_scene(vec2 uv)` 1 on the 3D scene's pixels (with a shade stage; 1 everywhere
 *          without one, and on a software frame); it returns the colour (0..1). It replaces the plain blit and its scanlines.
 *          With a shade stage, the frame copy a polygon samples (BUST_GFX_FRAME_TEXTURE) holds 0.5 alpha (STP clear) off the scene. */
typedef struct {
	char const *shade, *post;    /* NULL: the stage is not used */
	int params;
	char const *param_name[BUST_GL_FX_PARAMS];   /* letters, digits and _ */
	f32 param[BUST_GL_FX_PARAMS];
	char const *screen;          /* a screen effect's stage (bust_gl_set_screen_effect) */
	/* Buffers: passes run in order before the post stage (bust_gl_set_effect) or the screen stage
	 * (bust_gl_set_screen_effect), each `buf_code` defining `vec3 fx_buffer(vec2 uv)`, drawn into its own target of
	 * buf_scale x the stage's source (the frame; the composed picture). Every pass and the stage read buffer k as
	 * `vec3 fx_<buf_id[k]>(vec2 uv)`: an earlier buffer this frame's result, itself or a later one the last frame's. */
	int buffers;
	char const *buf_id[BUST_GL_FX_BUFFERS];
	char const *buf_code[BUST_GL_FX_BUFFERS];
	f32 buf_scale[BUST_GL_FX_BUFFERS];
	int buf_when[BUST_GL_FX_BUFFERS];   /* 1 + the parameter whose value 0 leaves the pass out (its target keeps what it held); 0: always run */
	/* a scene shader's vertex stage, `vec4 fx_vertex(inout vec3 shade)`: once a corner of the scene's polygons, ahead of
	 * the shade stage, which reads what it returns as fx_v (interpolated); and its outline's own code, `vec4
	 * fx_outline(vec4 line)`, once a corner of the hull (gfx.h bust_gfx_set_outline). NULL: none */
	char const *vertex, *outline;
} bust_gl_effect;

/* Compiles and switches to the effect (NULL: none, the plain shaders). False with err set when its GLSL does not compile or
 * link: the plain shaders stay in force. */
bool bust_gl_set_effect(bust_gl *g, bust_gl_effect const *fx, char *err, size_t err_size);
/* The effects' library (src/gfx/vk/fx_lib.glsl): GLSL put in front of every stage's code, after its uniforms, with
 * FX_IN_SHADE, FX_IN_POST or FX_IN_SCREEN defined; the same text the Vulkan back end builds its stages with (vk_fx.h). */
char const *bust_gl_fx_lib(void);
/* The meshes' vertex shader (src/gfx/vk/mesh.vert, its version line left out): the text both GPU back ends compile. */
char const *bust_gl_mesh_glsl(void);
void bust_gl_set_fx_state(bust_gl *g, f32 const *st);   /* BUST_GL_FX_STATE floats */
/* The frame's projection a post stage turns the depth into view positions with (the library's fx_view_pos, fx_normal): the
 * focal lengths x, y and the centre x, y in the frame's pixels (gfx.c fx_view; all 0 without a scene). */
void bust_gl_set_fx_view(bust_gl *g, f32 const *v);
/* Whether a post stage's code reads the scene's depth (names fx_depth or a library helper that reads it): the back ends
 * keep the depth for it then. */
bool bust_gl_fx_uses_depth(char const *post);
void bust_gl_set_effect_params(bust_gl *g, f32 const *v, int n);
/* The screen effect, beside the scene effect above and with its own parameters: `screen` defines `vec3 fx_screen(vec2 uv)`,
 * run per pixel of the whole picture on the window, the flat layer's HUD and menus in it (the frame, a scene effect's
 * post stage applied, and the layer are composed at the window's resolution first). Given as a post stage's: fx_src the
 * composed picture, fx_src_size the 3D frame's pixels, fx_out_size the picture's on the window, fx_scene 1. NULL, or no
 * `screen`: none. False with err set when its GLSL does not compile: no screen effect then. */
bool bust_gl_set_screen_effect(bust_gl *g, bust_gl_effect const *fx, char *err, size_t err_size);
/* An effect's programs linked ahead of bust_gl_set_effect / bust_gl_set_screen_effect, off the thread that draws
 * (gfx_gl.c "program binaries"). bust_gl_prebuild_effect runs on a thread whose current context is another one of the
 * game's kind: it links the effect's programs there and keeps their binaries (false with the reason when the effect does
 * not build or the context gives no binaries); `base`: the back end's own programs to link with it, those the game's
 * back end has yet to make (bust_gl_base_missing): the meshes', which a scene effect's set makes, and the outlines' hull,
 * made at the first outline drawn (bust_gl_hull_prepare makes it at once, for an effect that draws outlines). Once that
 * thread is done, the game's back end makes its programs from them
 * between bust_gl_use_binaries(g, true) and (g, false), linking any it does not find; bust_gl_binaries_used then tells
 * how many came each way, and bust_gl_binaries_drop frees what was not taken. bust_gl_binaries: the back end's context
 * gives binaries at all. One prebuild at a time; the game's back end sets no effect while one runs. */
bool bust_gl_binaries(bust_gl const *g);
enum { BUST_GL_BASE_MESHES = 1, BUST_GL_BASE_HULL = 2 };
int bust_gl_base_missing(bust_gl const *g);
void bust_gl_hull_prepare(bust_gl *g);
bool bust_gl_prebuild_effect(void *(*getproc)(char const *), bust_gl_effect const *fx, bool screen, int base, char *err, size_t err_size);
void bust_gl_use_binaries(bust_gl *g, bool on);
void bust_gl_binaries_used(bust_gl const *g, int *loaded, int *linked);
void bust_gl_binaries_drop(void);
void bust_gl_set_screen_effect_params(bust_gl *g, f32 const *v, int n);
bool bust_gl_screen_effect_on(bust_gl const *g);
void bust_gl_set_time(bust_gl *g, f32 seconds);
/* Whether outlines are drawn (gfx.h bust_gfx_set_outline): their hull's program is then made at once, not at the first
 * frame that draws one. */
void bust_gl_set_outline(bust_gl *g, bool on);
bool bust_gl_effect_on(bust_gl const *g);

/* ── GPU meshes (gfx.h; gfx.c keeps the meshes and calls these) ───────────── */

/* Whether this context draws meshes itself: OpenGL 3.3 or ES 3.0 with uniform blocks of 16 KB, the shader built. */
bool bust_gl_mesh_capable(bust_gl *g);
/* The largest side of a render target here: the smaller of the largest texture and the largest renderbuffer. */
int bust_gl_max_frame(bust_gl const *g);
/* The faces [first, first + count) of the `total` in `v` changed (or are new). */
void bust_gl_mesh_records(bust_gl *g, bust_mesh_rec const *v, int first, int count, int total);
/* The frame's nodes and meshes (gfx.c mesh_pool's blocks, whole), before the frame's faces and polygons; whole_pixels:
 * every face is on whole pixels (the original's projection: nothing for the GPU to cut). */
void bust_gl_mesh_frame(bust_gl *g, s32 const (*node_m)[3][4], s32 const (*node_l)[3][4], s32 const (*mesh_i)[4][4], f32 const (*mesh_f)[3][4],
	bool whole_pixels);
/* Whether the last frame was drawn in the painter's order through the depth buffer (gfx_gl.c draw_ordered). */
bool bust_gl_frame_ordered(bust_gl const *g);

#endif
