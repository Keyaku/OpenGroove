/* gfx_vk.h — the Vulkan back end of the renderer (built with VULKAN=1: BUST_VULKAN).
 *
 * The same contract as the OpenGL back end (gfx_gl.h), so the two can be compared pixel for pixel: vertices arrive in the
 * framebuffer's pixel space and are drawn affine unless a view distance is given; indexed textures stay indexed (an
 * R8_UINT index plane in an atlas and an RGBA8 palette image, looked up in the fragment shader); a textured fragment is
 * texel * vertex_colour / 128 with the Gouraud colour rounded to 8 bits; the five blend modes are fixed-function blend
 * states; the console's 15-bit colour and dither, the mask bit (the stencil) and the dancers' depth as in GL.
 *
 * Vulkan 1.3 (dynamic rendering, dynamic depth and stencil state): one pipeline per texture kind, colour mode and blend.
 * The scene is drawn into an image of the framebuffer's size; bust_vk_present scales it into a window's swapchain, and
 * bust_vk_read reads it back. Every Vulkan function comes through the loader the caller hands over
 * (SDL_Vulkan_GetVkGetInstanceProcAddr, or libvulkan's own), so nothing links against Vulkan. The shaders are SPIR-V from
 * the GLSL in src/gfx/vk (tools/vk_spirv.sh writes src/gfx/vk/spirv.h). */
#ifndef BUST_GFX_GFX_VK_H
#define BUST_GFX_GFX_VK_H

#include "gfx.h"
#include "gpu_draw.h"
#include "texels.h"   /* BUST_TEXELS_* */

typedef struct bust_vk bust_vk;

/* The loader: vkGetInstanceProcAddr. */
typedef void (*bust_vk_void_fn)(void);
typedef bust_vk_void_fn (*bust_vk_getproc)(void *instance, char const *name);

/* Creates the instance (with `inst_exts`, the window system's surface extensions, or none for drawing off screen), picks a
 * device with a graphics queue and Vulkan 1.3 ($BUST_VK_DEVICE: its index, else the first discrete one, else the first)
 * and makes the target of width x height. NULL with a message in `err` when that cannot be done. */
bust_vk *bust_vk_create(bust_vk_getproc getproc, char const *const *inst_exts, unsigned n_exts, int width, int height,
	char *err, size_t err_size);
void bust_vk_destroy(bust_vk *v);
/* The GPU bust_vk_create would draw on, asked of the loader alone (an instance, no device): its name, its PCI ids and,
 * where the driver tells it (VK_EXT_pci_bus_info), its PCI address; `count` the GPUs the loader lists (a CPU's software
 * device not counted). False when there is no loader or no such device. The OpenGL window asks for the same GPU with it
 * (platform/sdl.c bust_platform_gl_gpu_pick). */
typedef struct {
	char name[256];
	u32 vendor, device;
	bool discrete, nvidia_driver, has_pci;
	u32 pci_domain, pci_bus, pci_dev, pci_fn;
	int count;
} bust_vk_gpu;
bool bust_vk_best_gpu(bust_vk_getproc getproc, bust_vk_gpu *out);
/* The instance (a VkInstance), for the window system to make its surface on. */
void *bust_vk_instance(bust_vk *v);
/* The device's name and the Vulkan version, for the log. */
char const *bust_vk_device_name(bust_vk const *v);
/* Whether the GPU is a tile-based one (a phone's, a tablet's): it offers lazily allocated memory, for attachments that live
 * in its tiles alone. */
bool bust_vk_tiled(bust_vk const *v);
/* The device's driver version, as the driver packs it (a number that changes with the driver). */
u32 bust_vk_driver_version(bust_vk const *v);

void bust_vk_resize(bust_vk *v, int width, int height);
/* The frame being made and the textures' places (as bust_gl_base). */
bust_gpu *bust_vk_base(bust_vk *v);
void bust_vk_set_ps1_colour(bust_vk *v, bool on);
void bust_vk_set_dither(bust_vk *v, bool on);
/* The frame in 16 bits: the colour target R5G6B5 in place of RGBA8, from the next frame's start, where the device draws
 * into such an image and no shader effect is on (its marks are the target's alpha). The colours are stored to the nearest
 * of 5, 6 and 5 bits; the read-back widens them as a sampler does. bust_vk_frame16: the target is such a one now. */
void bust_vk_set_frame16(bust_vk *v, bool on);
bool bust_vk_frame16(bust_vk const *v);
/* The frames come later than the rate asked for (the machine is what paces them): the submissions' thread then takes
 * the driver's calls at any rate. */
void bust_vk_set_late(bust_vk *v, bool late);

/* Mirrors a texture; a NULL `t` frees it. The rectangle of an indexed texture's index texels that changed. */
void bust_vk_texture(bust_vk *v, u32 id, bust_texture const *t);
void bust_vk_texture_rect(bust_vk *v, u32 id, bust_texture const *t, int x, int y, int w, int h);
/* gfx_gl.h's bust_gl_texture_palette and bust_gl_texture_read. */
bool bust_vk_texture_palette(bust_vk *v, u32 id, bust_texture const *t);
bool bust_vk_texture_read(bust_vk *v, u32 id, u8 *out);
/* As bust_gl_atlas_clear. */
void bust_vk_atlas_clear(bust_vk *v);
/* The scaled planes' filter (upscale.h BUST_UPSCALE_FILTER_*), for the textures uploaded from here on (`letters`: for the lettering's alone): a constant of the
 * scene's pipelines, which a change makes again. */
void bust_vk_set_filter(bust_vk *v, int filter, bool letters);
/* The store on or off (gpu_draw.h bust_gpu_store: the palette textures' texels resolved, one read each): on where a texel
 * read is a pass of the texture unit worth saving (gfx.c: a tile-based GPU, or one that counts as weak), which pays for it
 * in the store's memory, 2 MB for a round's unscaled textures; the same pixels either way. $BUST_VK_STORE=1 or 0 says it whatever this says. */
void bust_vk_set_store(bust_vk *v, bool on);
bool bust_vk_store_on(bust_vk const *v);
void bust_vk_frame_used(bust_vk *v);
/* The draw calls and the vertices sent since the last call (BUST_TIMING_LOG), as bust_gl_take_stats. */
void bust_vk_take_stats(bust_vk *v, u32 *draws, u32 *vertices);
/* The draws since the last call made by a pipeline that does not wrap the texel (gpu_draw.h BUST_GPU_INSIDE): such a
 * pipeline is made behind the draws, which the wrapping one makes until then with the same pixels (bust_vk_warm_wait
 * waits for the one being made). */
u32 bust_vk_take_unwrapped(bust_vk *v);
/* The draws since the last call made by a pipeline that reads the store (gpu_draw.h bust_gpu_store), and the rectangles
 * resolved into it. And the store as it stands: its image's size (0 before the first is made), the texels its views
 * take and those of them left behind, and the views ready; false where the back end has no store. */
void bust_vk_take_stored(bust_vk *v, u32 *draws, u32 *resolved);
bool bust_vk_store_info(bust_vk const *v, int *w, int *h, long *used, long *lost, int *views);

void bust_vk_begin(bust_vk *v, u32 clear_color);
void bust_vk_end(bust_vk *v);
/* The rectangles issued after bust_vk_end drawn on top, and the frame submitted; the second call does nothing. */
void bust_vk_finish(bust_vk *v);

/* The finished frame as 0xAARRGGBB, top row first (width x height words); a rectangle of it (w x h words). */
void bust_vk_read(bust_vk *v, u32 *out);
/* The frame's size as the back end holds it (its target). */
void bust_vk_frame_size(bust_vk const *v, int *w, int *h);
void bust_vk_read_rect(bust_vk *v, int x, int y, int w, int h, u32 *out);

/* The screen layer and the flat layer are gfx_gl.h's, drawn by bust_vk_present. bust_vk_flat_bake draws the flat layer into
 * the frame as well, at the frame's resolution (a read-back then holds the whole picture), in the framebuffer's rectangle
 * x, y, w, h alone (w <= 0: the whole frame; a tile-based GPU loads and stores only that part). */
void bust_vk_flat_bake(bust_vk *v, int x, int y, int w, int h);
/* The same, drawn as the first rendering of the next frame's command buffer (bust_vk_end), for the polygons of that frame
 * that show this one: nothing is submitted or waited for at the call. A read of the frame before then draws it first. */
void bust_vk_flat_bake_later(bust_vk *v, int x, int y, int w, int h);

/* A window's surface (a VkSurfaceKHR the caller made on bust_vk_instance; the back end destroys it): the swapchain is made
 * for it at the next present. NULL detaches it. */
bool bust_vk_set_surface(bust_vk *v, void *surface, char *err, size_t err_size);
/* Scales the finished frame into the window's drawable of win_w x win_h, into the picture's rectangle (rx, ry, rw, rh; y
 * from the top) and black around it, and presents it (vsync: waits for the display, else as soon as possible). */
void bust_vk_present(bust_vk *v, int win_w, int win_h, bool linear, bool vsync, int rx, int ry, int rw, int rh);
/* The same picture drawn into an image of win_w x win_h and read back (0xAARRGGBB, top row first), with no window: what
 * a present shows, the stages and the layers in it (a test's read; a shot of the frame alone has neither a post stage nor
 * a screen shader). */
bool bust_vk_present_read(bust_vk *v, int win_w, int win_h, bool linear, int rx, int ry, int rw, int rh, u32 *out);
/* The same as a swapchain whose images lie on their side would show it (`turns` quarter turns, the surface's current
 * transform; the image drawn turned as bust_vk_present draws it), read back upright: what tests compare with the above. */
bool bust_vk_present_read_turned(bust_vk *v, int turns, int win_w, int win_h, bool linear, int rx, int ry, int rw, int rh, u32 *out);
/* The same picture drawn into an image of win_w x win_h the back end keeps, filling it, and nothing read back: a present's
 * work with no window (a shader effect's cost, main.c shader_cost). Returns once the GPU is done. */
bool bust_vk_present_offscreen(bust_vk *v, int win_w, int win_h, bool linear);

/* Shader effects (.claude/docs/engine/SHADERS.md "Under Vulkan"), as gfx_gl.h's and from the same GLSL: the back end
 * compiles each stage to SPIR-V itself when the effect is set (vk_fx.h, the engine's compiler shc.h), the parameters the
 * pipelines' constants in the effect's order. A scene shader has a shade stage (the scene pipelines' fragment shader
 * while it is on, for the polygons under the frame's poly_scene) and / or a post stage (in place of the present's blit);
 * a screen shader its one stage over the composed picture. NULL turns one off. False (and `err`, the compiler's error
 * with the stage and its line) when a stage does not compile: the plain shaders stay in force. */
enum { BUST_VK_FX_PARAMS = 8, BUST_VK_FX_STATE = 10, BUST_VK_FX_BUFFERS = 4 };   /* the state: gfx_gl.h BUST_GL_FX_STATE */
typedef struct {
	char const *shade, *post, *screen;  /* the stages' GLSL (gfx_gl.h bust_gl_effect's), or NULL */
	int params;
	char const *param_name[BUST_VK_FX_PARAMS];   /* fx_<name> in the code */
	f32 param[BUST_VK_FX_PARAMS];
	bool depth;                         /* the post stage reads fx_depth: the depth image is kept for it */
	/* the buffers' passes of the post or the screen stage (gfx_gl.h bust_gl_effect.buffers): their ids, code and scales */
	int buffers;
	char const *buf_id[BUST_VK_FX_BUFFERS];
	char const *buf_code[BUST_VK_FX_BUFFERS];
	f32 buf_scale[BUST_VK_FX_BUFFERS];
	int buf_when[BUST_VK_FX_BUFFERS];   /* gfx_gl.h bust_gl_effect.buf_when */
	/* a vertex stage (built into the polygons' vertex shader and the meshes'; the shade stage is then the build that
	 * reads its values) and an outline's code in the meshes' hull (gfx_gl.h bust_gl_effect.vertex, .outline) */
	char const *vertex, *outline;
} bust_vk_effect;
bool bust_vk_set_effect(bust_vk *v, bust_vk_effect const *fx, char *err, size_t err_size);
void bust_vk_set_effect_params(bust_vk *v, f32 const *p, int n);
/* The same as bust_vk_set_effect (`screen`: bust_vk_set_screen_effect) from builds made ahead, on any thread
 * (vk_fx.h bust_vk_fx_build_all): nothing is compiled here, the modules are made from the builds' words. */
struct bust_vk_fx_built;
/* Whether a scene shader can be set now without waiting: not while a round's load is making the meshes' pipelines on
 * its thread (bust_vk_warm_begin), which setting it would wait for. Then the thread is told to stop after the pipeline
 * it is making, and false: ask again at the next pass; bust_vk_set_effect_built begins the warm again, with the
 * effect's pipelines. */
bool bust_vk_effect_settable(bust_vk *v);
bool bust_vk_set_effect_built(bust_vk *v, bust_vk_effect const *fx, bool screen, struct bust_vk_fx_built const *built, char *err, size_t err_size);
bool bust_vk_set_screen_effect(bust_vk *v, bust_vk_effect const *fx, char *err, size_t err_size);
void bust_vk_set_screen_effect_params(bust_vk *v, f32 const *p, int n);
/* Whether outlines are drawn (gfx.h bust_gfx_set_outline): their hull's pipeline is then made with a round's load. */
void bust_vk_set_outline(bust_vk *v, bool on);
bool bust_vk_effect_on(bust_vk const *v);
bool bust_vk_screen_effect_on(bust_vk const *v);
void bust_vk_set_time(bust_vk *v, f32 seconds);
void bust_vk_set_fx_state(bust_vk *v, f32 const *st);
void bust_vk_set_fx_view(bust_vk *v, f32 const *view);   /* gfx_gl.h bust_gl_set_fx_view's four floats */   /* BUST_VK_FX_STATE floats, gfx_gl.h BUST_GL_FX_STATE's order */

/* A picture made on the CPU (0xAARRGGBB, top row first) into the colour target, for bust_vk_present to show: the debug
 * freeze's still and the console over it (main.c), as bust_gl_upload_frame. It holds the whole picture, so a present
 * of it leaves the last frame's flat layer out (the layer is in the picture already). */
void bust_vk_upload_frame(bust_vk *v, u32 const *px, int w, int h);
/* Frees the read-back's buffer and both frames' staging buffers (grown to a whole picture by bust_vk_upload_frame); each is
 * made again by its next use. */
void bust_vk_release_readback(bust_vk *v);
/* Logs every image and buffer the back end holds, by name, with its size (BUST_MEM_LOG). */
void bust_vk_memory_report(bust_vk *v);

/* The meshes' pipelines made as part of a round's load: begun when the load begins (on a thread: the loading page goes on
 * drawing), done before the round's first frame (bust_vk_warm_done polled, or bust_vk_warm_wait). */
void bust_vk_warm_begin(bust_vk *v);
bool bust_vk_warm_done(bust_vk *v);
void bust_vk_warm_wait(bust_vk *v);

/* The GPU meshes (gfx.h), as gfx_gl.h's bust_gl_mesh_* functions. */
bool bust_vk_mesh_capable(bust_vk const *v);
/* The largest side of an image on the device (maxImageDimension2D). */
int bust_vk_max_frame(bust_vk const *v);
/* A NULL `rec`: the meshes are gone, and what waited for the frame's end (the records, the frame's blocks: this back end
 * copies them there) is dropped. */
void bust_vk_mesh_records(bust_vk *v, bust_mesh_rec const *rec, int first, int count, int total);
void bust_vk_mesh_frame(bust_vk *v, s32 const (*node_m)[3][4], s32 const (*node_l)[3][4], s32 const (*mesh_i)[4][4], f32 const (*mesh_f)[3][4],
	bool whole_pixels);

#endif
