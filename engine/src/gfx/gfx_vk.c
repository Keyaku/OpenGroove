/* gfx_vk.c — the Vulkan back end (gfx_vk.h). Built with VULKAN=1 (BUST_VULKAN); otherwise empty.
 *
 * Its logic is gfx_gl.c's, item for item, so the two draw the same pixels: the atlas of index planes and palette rows,
 * the neutral texel of the untextured polygons, the vertices and their triangle indices, the batches (one texture, one
 * blend), a semi-transparent textured batch in two passes (the STP-clear texels opaque, then the STP-set ones blended),
 * the rectangles under the polygons and over them, the copy of the last frame. What differs is Vulkan's:
 *   - every image but the swapchain's and the depth target's stays in VK_IMAGE_LAYOUT_GENERAL, the work between two
 *     uses ordered by a full memory barrier (barrier()); the depth target stays in its attachment layout;
 *   - a frame is recorded and submitted at bust_vk_end, and two may be with the GPU at once: what a frame writes for
 *     the GPU (its command buffers, buffers, fences) exists twice, and the frame before last is waited for when the
 *     next one begins (frame_next);
 *   - the driver's submit and present calls are made by a thread of their own (sub_work), the frame's thread going
 *     on to the next frame meanwhile;
 *   - texture uploads go through a staging buffer and a command buffer of their own, waited for at once. */
#ifdef BUST_VULKAN

#define VK_NO_PROTOTYPES
#include "gfx_vk.h"

#include <stddef.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <pthread.h>

#include <vulkan/vulkan.h>

#include "gpu_draw.h"
#include "vk/spirv.h"
#include "shc.h"
#include "upscale.h"
#include "vk_fx.h"

/* ── the functions, loaded through the caller's vkGetInstanceProcAddr ───────────────────────────────────────── */

#define VK_GLOBAL_FUNCS(X) \
	X(vkCreateInstance) \
	X(vkEnumerateInstanceVersion)

#define VK_INSTANCE_FUNCS(X) \
	X(vkDestroyInstance) \
	X(vkEnumeratePhysicalDevices) \
	X(vkGetPhysicalDeviceProperties) \
	X(vkGetPhysicalDeviceQueueFamilyProperties) \
	X(vkGetPhysicalDeviceMemoryProperties) \
	X(vkGetPhysicalDeviceFormatProperties) \
	X(vkGetPhysicalDeviceImageFormatProperties) \
	X(vkGetPhysicalDeviceFeatures2) \
	X(vkGetPhysicalDeviceProperties2) \
	X(vkEnumerateDeviceExtensionProperties) \
	X(vkCreateDevice) \
	X(vkGetDeviceProcAddr) \
	X(vkDestroySurfaceKHR) \
	X(vkGetPhysicalDeviceSurfaceSupportKHR) \
	X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
	X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
	X(vkGetPhysicalDeviceSurfacePresentModesKHR)

#define VK_DEVICE_FUNCS(X) \
	X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit) \
	X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkFreeCommandBuffers) \
	X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkResetCommandBuffer) \
	X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateSemaphore) X(vkDestroySemaphore) \
	X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) \
	X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) \
	X(vkAllocateMemory) X(vkFreeMemory) X(vkMapMemory) X(vkUnmapMemory) \
	X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateSampler) X(vkDestroySampler) \
	X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) \
	X(vkAllocateDescriptorSets) X(vkFreeDescriptorSets) X(vkUpdateDescriptorSets) \
	X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateShaderModule) X(vkDestroyShaderModule) \
	X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) \
	X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkCmdCopyImage) X(vkCmdBlitImage) \
	X(vkCmdClearColorImage) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) \
	X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) \
	X(vkCmdSetBlendConstants) X(vkCmdSetDepthTestEnable) X(vkCmdSetDepthWriteEnable) X(vkCmdSetDepthCompareOp) \
	X(vkCmdSetStencilTestEnable) X(vkCmdSetStencilOp) X(vkCmdSetStencilCompareMask) X(vkCmdSetStencilWriteMask) \
	X(vkCmdSetStencilReference) X(vkCmdDrawIndexed) X(vkCmdDraw) \
	X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)

/* The shaders' push constants: the scene's (the drawing space, the dither, the STP pass), then a shader effect's (its
 * time and parameters), the quarter turns of a layer drawn into a swapchain image on its side (scene.vert), a post or
 * screen stage's source and picture sizes, and whether a post stage's fx_depth reads distances. 76 bytes, as the GLSL
 * blocks lay them out. */
/* The push constants, one range for every pipeline (at most 128 bytes, the least a device gives). A post stage, which
 * has no use for the scene's size, dither and pass, takes the frame's projection in their 16 bytes (view: fx_post.glsl's
 * fx_view, bust_vk_set_fx_view). The game's state for a shader effect's stages is not here but in a uniform block of
 * its own (fx_game), which has room to grow. */
typedef struct { union { struct { f32 size[2]; s32 dither, pass; }; f32 view[4]; }; f32 fx_time; f32 fx_p[BUST_VK_FX_PARAMS]; s32 turns; f32 src_size[2]; union { f32 out_size[2]; s32 ordered; }; s32 depth; } push_consts;
_Static_assert(sizeof(push_consts) == 76, "the push constants' layout (scene.frag, fx_post.glsl, fx_screen.glsl)");
/* The game's state for a shader effect's stages (gfx_gl.h BUST_GL_FX_STATE): set 2 of both pipeline layouts, one block
 * per frame's set (vk_slot.gubo), the GLSL `float state[BUST_VK_FX_STATE]` of scene.frag, fx_post.glsl and
 * fx_screen.glsl under std140, which gives each float a 16-byte slot. */
typedef struct { f32 state[BUST_VK_FX_STATE][4]; } fx_game;
/* scene.vert reads src_size as its nudge (a turned layer's): no stage that reads the sizes draws a layer. mesh.vert reads
 * `ordered` where the stages read out_size: a face's depth is then its place in the painter's order (draw_ordered). */

/* ── state ─────────────────────────────────────────────────────────────────────────────────────────────────── */

typedef struct {
	VkImage image;
	VkDeviceMemory mem;
	VkImageView view;
	int w, h;
	VkFormat format;
	bool lazy;   /* in lazily allocated memory */
	VkDeviceSize bytes;   /* the memory the driver asked for it (bust_vk_memory_report) */
} vk_image;

typedef struct {
	bust_gpu_tex at;   /* its size, mode and place in the atlas; first (bust_gpu_tex_of) */
	vk_image index, pal, direct;   /* its own images (none in the atlas) */
	VkDescriptorSet set;           /* its own images' set (direct, or indexed out of the atlas) */
	u32 *pal_hash;                 /* each palette row's entries as last sent, hashed (store_palette); pal_hashed of them */
	int pal_hashed;
} vk_tex;

/* A shader effect's buffer (bust_vk_effect.buffers): its pass, and its two images, the one last drawn (front) and the
 * other; the format the passes draw in. */
typedef struct { VkShaderModule fs; VkPipeline pipe; vk_image img[2]; int front; f32 scale; int when; /* bust_vk_effect.buf_when - 1 */ } vk_fxbuf;
#define FXB_FORMAT VK_FORMAT_R8G8B8A8_UNORM

typedef struct {
	VkBuffer buf;
	VkDeviceMemory mem;
	void *map;
	VkDeviceSize size;
} vk_buffer;

/* What one frame writes for the GPU and the GPU may still read while the next frame is made: the back end holds this
 * twice (the fields of the same names in bust_vk are the frame's being made, `other` the last frame's). */
typedef struct {
	VkCommandBuffer cmd, pcmd;
	VkFence fence, pfence;
	VkSemaphore acquired;
	bool in_flight;
	vk_buffer vbuf, ibuf, obuf, mubo[3], svbuf, sibuf, fvbuf, fibuf, stage;
	VkDescriptorSet mesh_set;
	vk_buffer gubo;                /* the game's state for the effects' stages (fx_game), on set 2: gset */
	VkDescriptorSet gset;
	VkDescriptorSet post_set[2];   /* a post stage's set, nearest and linear (post_set_write), which this set's present reads */
	u32 seq, pseq;   /* the last frame's commands and the last present posted from this set (sub_post) */
	VkDescriptorSet fxb_set[2][BUST_VK_FX_BUFFERS + 1];   /* the effects' buffers' sets (fxb_sets_write) */
} vk_slot;

/* One submission: a command buffer with its fence; a present's waits for the acquire's semaphore, signals the image's
 * and is followed by the image's present. */
typedef struct {
	VkCommandBuffer cmd;
	VkFence fence;
	VkSemaphore wait, signal;
	VkSwapchainKHR swapchain;   /* a present's, else null */
	u32 image;
} vk_job;
enum {
	SUB_QUEUE = 4,
	SUB_GAP_NS = 2000000,
};

struct bust_vk {
#define X(n) PFN_##n n;
	VK_GLOBAL_FUNCS(X)
	VK_INSTANCE_FUNCS(X)
	VK_DEVICE_FUNCS(X)
#undef X
	bust_vk_getproc getproc;
	VkInstance inst;
	VkPhysicalDevice phys;
	VkDevice dev;
	VkQueue queue;
	u32 qfam;
	VkPhysicalDeviceMemoryProperties memprops;
	char name[300];
	u32 driver_version;          /* bust_vk_driver_version */
	VkCommandPool pool;
	VkCommandBuffer cmd, ucmd;   /* the frame's, the uploads' */
	VkFence fence, ufence;
	bool in_flight;              /* the frame's command buffer was submitted and not yet waited for */
	int fence_skip;              /* wait_frame: the frames left that sleep on the fence without asking first */
	vk_slot other;               /* the last frame's (frame_next) */
	u32 seq, pseq;               /* this frame's set's last submissions (vk_slot.seq, pseq) */
	/* The submissions' thread (sub_work): vkQueueSubmit and vkQueuePresentKHR are system calls that take a fifth of an
	 * uncapped frame, and nothing the frame's thread does next depends on them. It posts them (sub_post) and goes on
	 * (at a display's rate it makes them itself: waking the thread would cost more);
	 * before it touches what a posted submission uses (a fence, the queue, the swapchain) it waits for that one
	 * (sub_wait, sub_drain). The acquire and the present of one swapchain exclude each other (swap_mu). */
	pthread_t sub_thread;
	bool sub_on;                 /* the thread runs (BUST_VK_THREAD=0: every submission at once, on the caller) */
	bool sub_made;               /* its locks exist */
	pthread_mutex_t sub_mu, swap_mu;
	pthread_cond_t sub_wake, sub_idle;
	vk_job sub_q[SUB_QUEUE];
	u32 sub_posted, sub_done;
	bool sub_quit;
	s64 sub_last;                /* when a frame's commands were last posted (sub_post) */
	bool sub_slow;               /* and whether that was long after the ones before: this frame's jobs are made by the caller */
	bool late;                   /* bust_vk_set_late: the frames miss their rate, so the thread takes the calls whatever the gap */
	atomic_bool swap_stale;      /* a present found the swapchain out of date: it is made again at the next present */
	bool swap_upright;           /* made with the identity on purpose (BUST_VK_UPRIGHT): SUBOPTIMAL is expected, not stale */
	bool slot_used;              /* something of this frame's was submitted: the next frame takes the other set */
	bool stage_busy;             /* this frame's commands read its staging buffer */
	bool one_frame;              /* BUST_VK_FRAMES=1: a frame is waited for before the next one is submitted */
	VkFormat depth_format;
	bool depth_sampleable;       /* the depth format can be sampled (a post stage's fx_depth) */
	vk_image color, depth, frame;   /* the target, its depth and stencil, the last frame's copy */
	/* a post stage that reads the depth (bust_vk_effect.depth): the depth image is kept (sampled, stored, not transient)
	 * and seen through depth_sview, its depth alone, on binding 0 of post_set (the frame on binding 2) */
	bool fx_depth;
	bool post_depth;             /* this present's fx_depth reads distances: the frame's depth is the scene's (BUST_DEPTH_SCENE) */
	/* the buffers of the scene effect's post stage [0] and of the screen effect [1]: their passes draw with fx_layout, set 1
	 * (fxb_set_layout) holding every buffer's last drawn image; a set per pass and one for the stage, per frame's set */
	vk_fxbuf fxb[2][BUST_VK_FX_BUFFERS];
	int fxb_n[2];
	VkDescriptorSetLayout fxb_set_layout;
	VkPipelineLayout fx_layout;
	VkDescriptorPool fxb_pool;
	VkDescriptorSet fxb_set[2][BUST_VK_FX_BUFFERS + 1];
	VkImageView depth_sview;
	VkDescriptorSet post_set[2];   /* nearest, linear: this frame's set (vk_slot) */
	VkDescriptorSet frame_set, frame_lset;   /* the last frame's image as a texture; its linear set, kept for frame_swap */
	bool frame_used, frame_want;
	int frame_idle;              /* the frames drawn since one last showed the last frame (FRAME_IDLE_FREE) */
	bust_gpu gpu;                /* the frame being made, the atlas's bookkeeping (atlas_index, atlas_pal) and the textures (gpu_draw.h) */
	bool ps1_colour, no_dither;
	bool submitted;
	bool soft;                   /* the colour target holds a picture bust_vk_upload_frame put there, not a drawn frame */

	VkSampler sampler;
	VkDescriptorSetLayout set_layout;
	VkDescriptorPool dpool;
	VkPipelineLayout layout;
	VkShaderModule vs, fs;
	VkPipeline pipes[5][2][6];   /* [texture: 0 palette, 1 direct, PIPE_FLAT none, PIPE_INSIDE palette unwrapped, PIPE_STORE the store's][ps1][blend: 0 opaque 1 add 2 sub 3 quarter 4 PIPE_SOLID 5 avg] */
	VkPipeline spipes[4][6];     /* the screen layer's: [kind: 0 indexed 1 direct 2 filtered 3 lettering][blend], the swapchain's format, no depth */
	VkFormat spipes_format;
	/* the shader effects (bust_vk_set_effect, bust_vk_set_screen_effect): a scene shader's shade stage is the scene
	 * pipelines' fragment shader while it is on (fxpipes), its post stage and a screen shader's stage whole-rectangle
	 * pipelines for the swapchain's format (the window, and the composed picture's target `out`) */
	VkShaderModule blit_vs, turn_vs, turn_fs, picture_fs, fx_turn_vs, fx_shade_fs, fx_post_fs, fx_screen_fs;
	/* a scene shader's vertex stage in the polygons' and the meshes' vertex shader, its outline's code in the meshes' hull
	 * (NULL: the back end's own); fx_gen counts the scene shaders set, for what a thread made with one's modules */
	VkShaderModule fx_vs, fx_mesh_vs, fx_hull_vs;
	u32 fx_gen;
	VkPipeline fxpipes[5][2][6];
	VkPipeline post_pipe, screen_pipe;
	VkPipeline post_turn_pipe;   /* the post stage drawn turned (fx_turn.vert), for a swapchain on its side */
	VkFormat fxp_format;
	f32 fx_param[BUST_VK_FX_PARAMS], sfx_param[BUST_VK_FX_PARAMS], fx_time;
	f32 fx_state[BUST_VK_FX_STATE];   /* bust_vk_set_fx_state, copied into gubo where a stage is drawn (fx_game_bind) */
	VkDescriptorSetLayout g_set_layout;   /* set 2: the game's state (fx_game) */
	vk_buffer gubo;
	VkDescriptorSet gset;
	f32 fx_view[4];                   /* bust_vk_set_fx_view */
	int fx_params, sfx_params;
	u32 stat_draws, stat_vertices;   /* since the last bust_vk_take_stats */
	u32 stat_unwrapped;              /* the draws by a pipeline that does not wrap the texel, since the last bust_vk_take_unwrapped */
	bool for_unwrapped;              /* pipeline_for's last answer is such a pipeline */
	u32 stat_stored, stat_resolved;  /* the draws by a pipeline that reads the store, and the rectangles resolved into it, since the last bust_vk_take_stored */
	bool for_stored;
	VkSampler lsampler;          /* linear, for the stages' fx_src */
	VkDescriptorSet color_set[2];/* the frame as a stage's source: nearest, linear */
	vk_image out;                /* the picture composed at the window's resolution, a screen shader's source */
	vk_image off;                /* bust_vk_present_offscreen's window, kept while its size stays */
	VkDescriptorSet out_set;
	/* a swapchain whose images lie on their side (swapchain_make): the present's upright picture, drawn turned into them */
	int turns;                   /* the quarter turns (0: the swapchain is upright and none of this is used) */
	int draw_turns;              /* the quarter turns layer_draw's draws are turned by (scene.vert), 0 outside a present */
	f32 draw_nudge[2];           /* and their move in clip space (scene.vert) */
	f32 subpixel;                /* one sub-pixel step of the rasteriser, in pixels (subPixelPrecisionBits) */
	int swap_iw, swap_ih;        /* the swapchain images' own size (swap_w x swap_h turned) */
	vk_image upright;
	VkDescriptorSet upright_set;
	VkPipeline turn_pipe, picture_pipe;
	VkFormat turn_format;

	/* the GPU meshes (gfx.h): their vertex shader with the scene's fragment shaders, their faces' records in a buffer of
	 * their own (both frames'), the frame's nodes and meshes in three uniform buffers (the descriptor set 1 of the one
	 * pipeline layout). What gfx.c hands over during a frame is copied into the buffers by bust_vk_end. */
	bool mesh_ok;
	VkShaderModule mesh_vs;
	/* an outline's hull (gfx.h bust_gfx_set_outline): the meshes' vertex shader built as the hull, its fragment shader
	 * and the one pipeline (a scene shader's own hull module in place of mesh_hull_vs while it has one) */
	VkShaderModule mesh_hull_vs, hull_fs;
	VkPipeline hull_pipe;
	bool hull_on;   /* bust_vk_set_outline: outlines are drawn, the hull's pipeline is part of a round's load */
	VkDescriptorSetLayout mesh_set_layout;
	VkDescriptorSet mesh_set;
	vk_buffer mbuf, mubo[3];
	VkPipeline mpipes[5][2][6], mfxpipes[5][2][6];   /* as pipes and fxpipes */
	vk_buffer obuf;              /* morder for the GPU (binding 1 of the meshes' pipelines) */
	bust_mesh_rec const *mesh_v; /* faces waiting for the copy: [mesh_first, mesh_first + mesh_count) of mesh_total */
	int mesh_first, mesh_count, mesh_total;
	void const *mesh_block[4];   /* the frame's blocks waiting for it (nodes, lights, the meshes' integers and floats) */

	vk_image atlas_index, atlas_pal, dummy_u8, dummy_rgba;
	VkDescriptorSet atlas_set;
	/* the store (gpu_draw.h bust_gpu_store): its image, the atlas set's direct texture; store.frag and its pipeline */
	vk_image store;
	VkShaderModule store_fs;
	VkPipeline store_pipe;
	VkDescriptorSet store_src_set;
	/* the image a larger one replaced (store_step) and the atlas set that names it, kept while the frames that read them
	 * are drawn: freed at the start of the STORE_OLD_FRAMES-th frame after (store_old_free) */
	vk_image store_old;
	VkDescriptorSet store_old_set;
	int store_old_frames;
	/* the meshes' pipelines made during a round's load (warm_work): by blend, the thread's until it is joined */
	struct bust_vk_fx_built const *fx_built;   /* an effect's builds made ahead, while it is being set from them */
	pthread_t warm_thread;
	bool warm_on;
	int warm_ps1;
	bool warm_need[6];
	/* and a scene shader's (mfxpipes) and the hull's, made with the modules of the scene shader of the begin (`warm_gen`) */
	VkPipeline warm_fx[6], warm_hull;
	bool warm_fx_need[6], warm_hull_need;
	/* and the untextured faces' solid one (PIPE_FLAT), the back end's own and a scene shader's */
	VkPipeline warm_flat, warm_fx_flat;
	bool warm_flat_need, warm_fx_flat_need;
	/* and the polygons' (pipes, fxpipes), by texture kind and blend */
	VkPipeline warm_poly[5][6], warm_fx_poly[5][6];
	bool warm_poly_need[5][6], warm_fx_poly_need[5][6];
	/* a pipeline made behind the draws (late_work: one of the meshes' for untextured faces under a blend, or an unwrapped
	 * one): its thread, its slot (the texture kind, the polygons' or the meshes', the colour mode, the blend, a scene
	 * shader's or not, of which generation) and the pipeline once made */
	pthread_t late_thread;
	bool late_on, late_fx, late_mesh;
	bool late_off;   /* BUST_VK_LATE=0: such a pipeline is made at its first draw (the tests': a frame's pipelines are then the same each run) */
	int late_tex, late_ps1, late_blend;
	u32 late_gen;
	VkPipeline late_pipe;
	atomic_bool late_finished;
	u32 warm_gen;
	VkPipeline warm[6];
	atomic_bool warm_stop, warm_finished;
	bool warm_cut;   /* a warm stopped for a scene shader's builds (bust_vk_effect_settable): begun again once it is set */
	int image_max;   /* maxImageDimension2D: no image is asked for past it (image_make) */
	vk_tex *tex;

	vk_buffer vbuf, ibuf;   /* the frame's vertices and indices, host-visible */
	vk_buffer rbuf;         /* a read-back's pixels (bust_vk_read_rect), in CPU-cached memory, kept between reads */
	vk_buffer svbuf, sibuf;
	/* the last frame's flat layer, kept for the next frame's command buffer (bust_vk_flat_bake_later): its lists, the
	 * frame's rectangle it is drawn in and its drawing space */
	bust_gpu_stream bake_st;
	bool bake_pending;
	int bake_box[4], bake_w, bake_h;
	vk_buffer fvbuf, fibuf;
	/* texture uploads waiting for the next frame's command buffer: their texels in the frame's staging buffer (the
	 * other one may still be read by the frame in flight), each a copy into an image */
	vk_buffer stage;
	VkDeviceSize stage_used;
	struct { VkImage image; VkBufferImageCopy region; } *ups;
	int up_count, up_cap;

	/* the window's: the surface, its swapchain and the semaphores of a present */
	VkSurfaceKHR surface;
	VkSwapchainKHR swapchain;
	VkFormat swap_format;
	VkFormat target_format;   /* the colour target's, and the scene pipelines': RGBA8, or R5G6B5 (target_want) */
	bool frame16, frame16_ok; /* the frame asked for in 16 bits (bust_vk_set_frame16); the device draws into such an image */
	VkImage swap_images[8];
	u32 swap_count;
	bool swap_logged;           /* the surface's transform was logged once */
	int logged_mode;            /* the present mode last logged (VkPresentModeKHR; -1 none yet) */
	int swap_w, swap_h;
	bool swap_vsync;
	VkImageView swap_views[8];
	VkSemaphore acquired, rendered[8];   /* a present's: one to signal for each swapchain image */
	VkCommandBuffer pcmd;
	VkFence pfence;
	bool present_pending;
};

/* ── memory, buffers, images ───────────────────────────────────────────────────────────────────────────────── */

static int mem_type(bust_vk const *const v, u32 const bits, VkMemoryPropertyFlags const want)
{
	for (u32 i = 0; i < v->memprops.memoryTypeCount; i++) {
		if ((bits & (1u << i)) && (v->memprops.memoryTypes[i].propertyFlags & want) == want) {
			return (int)i;
		}
	}
	return -1;
}

/* A mapped buffer. `read`: one the CPU reads from (a frame read back): in memory the CPU caches where the device has
 * such a type (the write-combined kind a discrete GPU offers first takes over a second to read a 2560 x 1440 frame). */
static bool buffer_make_for(bust_vk *const v, vk_buffer *b, VkDeviceSize const size, VkBufferUsageFlags const usage, bool const read)
{
	memset(b, 0, sizeof *b);
	VkBufferCreateInfo const bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, size, usage, VK_SHARING_MODE_EXCLUSIVE, 0, NULL };
	if (v->vkCreateBuffer(v->dev, &bi, NULL, &b->buf) != VK_SUCCESS) {
		return false;
	}
	VkMemoryRequirements rq;
	v->vkGetBufferMemoryRequirements(v->dev, b->buf, &rq);
	int t = read ? mem_type(v, rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
		| VK_MEMORY_PROPERTY_HOST_CACHED_BIT) : -1;
	if (t < 0) {
		t = mem_type(v, rq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
	}
	VkMemoryAllocateInfo const ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, rq.size, (u32)t };
	if (t < 0 || v->vkAllocateMemory(v->dev, &ai, NULL, &b->mem) != VK_SUCCESS) {
		v->vkDestroyBuffer(v->dev, b->buf, NULL); b->buf = VK_NULL_HANDLE; return false;
	}
	v->vkBindBufferMemory(v->dev, b->buf, b->mem, 0);
	v->vkMapMemory(v->dev, b->mem, 0, VK_WHOLE_SIZE, 0, &b->map);
	b->size = size;
	return true;
}

static bool buffer_make(bust_vk *const v, vk_buffer *b, VkDeviceSize const size, VkBufferUsageFlags const usage) { return buffer_make_for(v, b, size, usage, false); }

static void buffer_free(bust_vk *const v, vk_buffer *b)
{
	if (b->mem) {
		v->vkUnmapMemory(v->dev, b->mem); v->vkFreeMemory(v->dev, b->mem, NULL);
	}
	if (b->buf) {
		v->vkDestroyBuffer(v->dev, b->buf, NULL);
	}
	memset(b, 0, sizeof *b);
}

static void image_free(bust_vk *const v, vk_image *const im)
{
	if (im->view) {
		v->vkDestroyImageView(v->dev, im->view, NULL);
	}
	if (im->image) {
		v->vkDestroyImage(v->dev, im->image, NULL);
	}
	if (im->mem) {
		v->vkFreeMemory(v->dev, im->mem, NULL);
	}
	memset(im, 0, sizeof *im);
}

/* A submission's two calls. */
static void sub_run(bust_vk *const v, vk_job const *const j)
{
	VkPipelineStageFlags const stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	VkSubmitInfo const si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, j->wait ? 1u : 0u, &j->wait, &stage, 1, &j->cmd, j->signal ? 1u : 0u, &j->signal };
	v->vkQueueSubmit(v->queue, 1, &si, j->fence);
	if (!j->swapchain) {
		return;
	}
	VkPresentInfoKHR const pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, NULL, 1, &j->signal, 1, &j->swapchain, &j->image, NULL };
	pthread_mutex_lock(&v->swap_mu);
	VkResult const pr = v->vkQueuePresentKHR(v->queue, &pi);
	pthread_mutex_unlock(&v->swap_mu);
	/* an upright swapchain on a turned surface is SUBOPTIMAL at every present (its transform is not the window's hint):
	 * made again only when out of date */
	if (pr == VK_ERROR_OUT_OF_DATE_KHR || (pr == VK_SUBOPTIMAL_KHR && !v->swap_upright)) {
		atomic_store(&v->swap_stale, true);
	}
}

static void *sub_work(void *const arg)
{
	bust_vk *const v = (bust_vk *)arg;
	pthread_mutex_lock(&v->sub_mu);
	for (;;) {
		while (!v->sub_quit && v->sub_done == v->sub_posted) {
			pthread_cond_wait(&v->sub_wake, &v->sub_mu);
		}
		if (v->sub_done == v->sub_posted) {
			break;
		}
		vk_job const j = v->sub_q[v->sub_done % SUB_QUEUE];
		pthread_mutex_unlock(&v->sub_mu);
		sub_run(v, &j);
		pthread_mutex_lock(&v->sub_mu);
		v->sub_done++;
		pthread_cond_broadcast(&v->sub_idle);
	}
	pthread_mutex_unlock(&v->sub_mu);
	return NULL;
}

static void sub_drain(bust_vk *v);

/* A submission from this frame's set (a frame's commands, or its present): made by the thread, in the order posted. */
static void sub_post(bust_vk *const v, vk_job const *j, bool const present)
{
	if (!v->sub_on) {
		sub_run(v, j); return;
	}
	/* at a display's rate the thread would be woken from sleep for every job, which costs more than the call it takes
	 * over (5 % of the process's CPU time at 60 frames a second): a job that comes SUB_GAP_NS or more after the last
	 * is made here, once the thread has made what it holds. Not when the frames miss the rate asked for (a slow
	 * machine at 25 frames a second for 60): there the calls' time is the frame's, and the thread takes them */
	if (!present) {   /* a frame's present goes the way its commands went */
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		s64 const now = (s64)ts.tv_sec * 1000000000 + ts.tv_nsec;
		v->sub_slow = now - v->sub_last >= SUB_GAP_NS && !v->late;
		v->sub_last = now;
	}
	if (v->sub_slow) {
		sub_drain(v);
		sub_run(v, j);
		return;
	}
	pthread_mutex_lock(&v->sub_mu);
	while (v->sub_posted - v->sub_done == SUB_QUEUE) {
		pthread_cond_wait(&v->sub_idle, &v->sub_mu);
	}
	v->sub_q[v->sub_posted % SUB_QUEUE] = *j;
	*(present ? &v->pseq : &v->seq) = ++v->sub_posted;
	pthread_cond_signal(&v->sub_wake);
	pthread_mutex_unlock(&v->sub_mu);
}

/* The submission numbered `seq` (a set's last) has been made: its fence can be waited for. */
static void sub_wait(bust_vk *const v, u32 const seq)
{
	if (!v->sub_on) {
		return;
	}
	pthread_mutex_lock(&v->sub_mu);
	while ((s32)(v->sub_done - seq) < 0) {
		pthread_cond_wait(&v->sub_idle, &v->sub_mu);
	}
	pthread_mutex_unlock(&v->sub_mu);
}

/* Every posted submission has been made: the queue and the swapchain are the caller's. */
static void sub_drain(bust_vk *const v)
{
	if (!v->sub_on) {
		return;
	}
	pthread_mutex_lock(&v->sub_mu);
	while (v->sub_done != v->sub_posted) {
		pthread_cond_wait(&v->sub_idle, &v->sub_mu);
	}
	pthread_mutex_unlock(&v->sub_mu);
}

/* A one-time command buffer: begun, then submitted and waited for by one_end. */
static VkCommandBuffer one_begin(bust_vk *v)
{
	v->vkResetCommandBuffer(v->ucmd, 0);
	VkCommandBufferBeginInfo const bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
	v->vkBeginCommandBuffer(v->ucmd, &bi);
	return v->ucmd;
}

static void one_end(bust_vk *v)
{
	v->vkEndCommandBuffer(v->ucmd);
	sub_drain(v);
	VkSubmitInfo const si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &v->ucmd, 0, NULL };
	v->vkResetFences(v->dev, 1, &v->ufence);
	v->vkQueueSubmit(v->queue, 1, &si, v->ufence);
	v->vkWaitForFences(v->dev, 1, &v->ufence, VK_TRUE, UINT64_MAX);
}

/* Everything before against everything after (the back end's images live in GENERAL). */
static void barrier(bust_vk const *v, VkCommandBuffer const c)
{
	VkMemoryBarrier const mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
	v->vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void layout_to(bust_vk const *v, VkCommandBuffer const c, VkImage img, VkImageAspectFlags const aspect, VkImageLayout const from, VkImageLayout const to)
{
	VkImageMemoryBarrier const ib = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT,
		VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img,
		{ aspect, 0, 1, 0, 1 } };
	v->vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
}

/* BUST_VK_TILING=optimal: every image in the driver's own layout (image_make), to compare. */
static bool tiling_optimal_only(void)
{
	static int only = -1;
	if (only < 0) {
		char const *const e = getenv("BUST_VK_TILING");
		only = e && !strcmp(e, "optimal");
	}
	return only != 0;
}

static bool image_make(bust_vk *v, vk_image *const im, VkFormat f, int const w, int const h, VkImageUsageFlags const usage, VkImageAspectFlags const aspect)
{
	memset(im, 0, sizeof *im);
	if (w < 1 || h < 1 || (v->image_max > 0 && (w > v->image_max || h > v->image_max))) {
		return false;
	}
	VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL, 0, VK_IMAGE_TYPE_2D, f, { (u32)w, (u32)h, 1 }, 1, 1,
		VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, usage, VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED };
	if (v->vkCreateImage(v->dev, &ii, NULL, &im->image) != VK_SUCCESS) {
		return false;
	}
	VkMemoryRequirements rq;
	v->vkGetImageMemoryRequirements(v->dev, im->image, &rq);
	/* An attachment the driver's own layout makes far larger than its pixels (a GPU that pads it to powers of two: 32 MB
	 * for a 2560 x 1440 target of 14 MB) is made in linear tiling instead, where the format takes the same uses there and
	 * the image is smaller for it (RESOURCES.md "Memory"; BUST_VK_TILING=optimal keeps the driver's layout). Far larger:
	 * half as much again as its pixels, at four bytes each or the 16-bit target's two. */
	if ((usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))
		&& rq.size > (VkDeviceSize)w * (VkDeviceSize)h * (f == VK_FORMAT_R5G6B5_UNORM_PACK16 ? 3 : 6) && !tiling_optimal_only()) {
		VkImageFormatProperties ip;
		VkImage linear = VK_NULL_HANDLE;
		ii.tiling = VK_IMAGE_TILING_LINEAR;
		if (v->vkGetPhysicalDeviceImageFormatProperties(v->phys, f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_LINEAR, usage, 0, &ip) == VK_SUCCESS
			&& ip.maxExtent.width >= (u32)w && ip.maxExtent.height >= (u32)h
			&& v->vkCreateImage(v->dev, &ii, NULL, &linear) == VK_SUCCESS) {
			VkMemoryRequirements lq;
			v->vkGetImageMemoryRequirements(v->dev, linear, &lq);
			if (lq.size * 4 <= rq.size * 3) {
				v->vkDestroyImage(v->dev, im->image, NULL);
				im->image = linear;
				rq = lq;
			} else {
				v->vkDestroyImage(v->dev, linear, NULL);
			}
		}
	}
	/* a transient attachment in lazily allocated memory where the device has it (a tile-based GPU): its contents live in
	 * the tiles alone, and the memory is not committed */
	int t = usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT
		? mem_type(v, rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) : -1;
	if (t < 0) {
		t = mem_type(v, rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
	}
	if (t < 0) {
		t = mem_type(v, rq.memoryTypeBits, 0);
	}
	VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, rq.size, (u32)t };
	if (t < 0 || v->vkAllocateMemory(v->dev, &ai, NULL, &im->mem) != VK_SUCCESS) {
		image_free(v, im); return false;
	}
	im->lazy = (v->memprops.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) != 0;
	v->vkBindImageMemory(v->dev, im->image, im->mem, 0);
	VkImageViewCreateInfo const vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, im->image, VK_IMAGE_VIEW_TYPE_2D, f,
		{ VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY },
		{ aspect, 0, 1, 0, 1 } };
	if (v->vkCreateImageView(v->dev, &vi, NULL, &im->view) != VK_SUCCESS) {
		image_free(v, im); return false;
	}
	im->w = w;
	im->h = h;
	im->format = f;
	im->bytes = rq.size;
	VkCommandBuffer const c = one_begin(v);
	/* a depth image is only ever an attachment: in its own layout the driver keeps its fast paths (RADV its
	 * hierarchical depth, which VK_IMAGE_LAYOUT_GENERAL turns off) */
	layout_to(v, c, im->image, aspect, VK_IMAGE_LAYOUT_UNDEFINED,
		(aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL);
	if (aspect == VK_IMAGE_ASPECT_COLOR_BIT && (usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		VkClearColorValue const zero = { { 0 } };
		VkImageSubresourceRange const rg = { aspect, 0, 1, 0, 1 };
		v->vkCmdClearColorImage(c, im->image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &rg);
	}
	one_end(v);
	return true;
}

static void frame_next(bust_vk *v);
static void store_old_free(bust_vk *v);

/* The pending uploads recorded into `c`: the staging buffer's copies, ordered against what came before and after. */
static void record_uploads(bust_vk *v, VkCommandBuffer c)
{
	if (!v->up_count) {
		return;
	}
	barrier(v, c);
	int since = 0;   /* the first copy after the last barrier */
	for (int i = 0; i < v->up_count; i++) {
		/* a copy onto texels an earlier one of this run wrote (a palette row set twice in a frame) comes after it */
		VkBufferImageCopy const *r = &v->ups[i].region;
		if (i - since >= 256) {
			barrier(v, c); since = i;
		}   /* a load's thousands of copies: no long look back */
		for (int j = since; j < i; j++) {
			VkBufferImageCopy const *const o = &v->ups[j].region;
			if (v->ups[j].image != v->ups[i].image || r->imageOffset.x >= o->imageOffset.x + (s32)o->imageExtent.width
				|| o->imageOffset.x >= r->imageOffset.x + (s32)r->imageExtent.width || r->imageOffset.y >= o->imageOffset.y + (s32)o->imageExtent.height
				|| o->imageOffset.y >= r->imageOffset.y + (s32)r->imageExtent.height) {
				continue;
			}
			barrier(v, c);
			since = i;
			break;
		}
		v->vkCmdCopyBufferToImage(c, v->stage.buf, v->ups[i].image, VK_IMAGE_LAYOUT_GENERAL, 1, r);
	}
	barrier(v, c);
}

/* The uploads made at once (a texture going away while its copy waits): submitted and waited for. */
static void flush_uploads(bust_vk *v)
{
	if (!v->up_count) {
		return;
	}
	if (v->in_flight) {
		sub_wait(v, v->seq); v->vkWaitForFences(v->dev, 1, &v->fence, VK_TRUE, UINT64_MAX); v->in_flight = false;
	}
	VkCommandBuffer c = one_begin(v);
	record_uploads(v, c);
	one_end(v);
	v->up_count = 0;
	v->stage_used = 0;
}

/* `bpp` bytes a texel, rows `stride` texels apart in `data`, into (x, y, w, h) of the image: copied into the staging buffer
 * now and onto the image at the head of the next frame's commands (as GL's upload reaches the frame's draws). */
static void image_upload(bust_vk *v, vk_image const *const im, int const x, int const y, int w, int const h, void const *const data, int const bpp, int const stride)
{
	if (!im->image || w <= 0 || h <= 0) {
		return;
	}
	if (v->stage_busy) {
		frame_next(v);   /* the frame just submitted reads this buffer: the other one */
	}
	VkDeviceSize const bytes = (VkDeviceSize)w * h * bpp, off = (v->stage_used + 15) & ~(VkDeviceSize)15;
	vk_buffer *const st = &v->stage;
	if (off + bytes > st->size) {
		/* a larger staging buffer: the uploads already in this one go first */
		flush_uploads(v);
		if (bytes > st->size) {
			buffer_free(v, st);
			VkDeviceSize sz = 1u << 20;
			while (sz < bytes) {
				sz *= 2;
			}
			if (!buffer_make(v, st, sz, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) {
				return;
			}
		}
		return image_upload(v, im, x, y, w, h, data, bpp, stride);
	}
	for (int r = 0; r < h; r++) {
		memcpy((u8 *)st->map + off + (size_t)r * w * bpp, (u8 const *)data + ((size_t)r * stride) * bpp, (size_t)w * bpp);
	}
	if (v->up_count == v->up_cap) {
		int const nc = v->up_cap ? v->up_cap * 2 : 64;
		void *const n = bust_realloc(v->ups, (size_t)nc * sizeof v->ups[0]);
		if (!n) {
			return;
		}
		v->ups = n;
		v->up_cap = nc;
	}
	v->ups[v->up_count].image = im->image;
	v->ups[v->up_count].region = (VkBufferImageCopy){ off, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { x, y, 0 }, { (u32)w, (u32)h, 1 } };
	v->up_count++;
	v->stage_used = off + bytes;
}

/* A descriptor set of the three bindings (the index plane, the palette, the direct texture; a dummy where unused). */
static VkDescriptorSet set_make_with(bust_vk *v, VkSampler sm, vk_image const *index, vk_image const *pal, vk_image const *direct);
static VkDescriptorSet set_make(bust_vk *v, vk_image const *const index, vk_image const *const pal, vk_image const *const direct) { return set_make_with(v, v->sampler, index, pal, direct); }

static VkDescriptorSet set_make_with(bust_vk *v, VkSampler const sm, vk_image const *const index, vk_image const *const pal, vk_image const *const direct)
{
	VkDescriptorSet s = VK_NULL_HANDLE;
	VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, v->dpool, 1, &v->set_layout };
	if (v->vkAllocateDescriptorSets(v->dev, &ai, &s) != VK_SUCCESS) {
		return VK_NULL_HANDLE;
	}
	VkDescriptorImageInfo const ii[3] = {
		{ v->sampler, (index ? index : &v->dummy_u8)->view, VK_IMAGE_LAYOUT_GENERAL },
		{ v->sampler, (pal ? pal : &v->dummy_rgba)->view, VK_IMAGE_LAYOUT_GENERAL },
		{ sm, (direct ? direct : &v->dummy_rgba)->view, VK_IMAGE_LAYOUT_GENERAL },
	};
	VkWriteDescriptorSet w[3];
	for (int k = 0; k < 3; k++) {
		w[k] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, s, (u32)k, 0, 1,
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[k], NULL, NULL };
	}
	v->vkUpdateDescriptorSets(v->dev, 3, w, 0, NULL);
	return s;
}

/* ── the target ────────────────────────────────────────────────────────────────────────────────────────────── */

/* The frame in flight is done. At an uncapped rate on a fast GPU the two run neck and neck: a frame ends some tens of
 * microseconds before the GPU has drawn the last one, less than a sleep on the fence takes to wake from (a tenth of
 * such a frame). So the fence is asked FENCE_POLLS times before it is slept on. A GPU that is further behind than
 * that (a frame bound by its pixels) is slept on at once for the next FENCE_RETRY frames, then asked again. */
enum {
	FENCE_POLLS = 256,
	FENCE_RETRY = 64,
};
static void wait_frame(bust_vk *v)
{
	if (!v->in_flight) {
		return;
	}
	v->in_flight = false;
	sub_wait(v, v->seq);
	if (v->fence_skip) {
		v->fence_skip--;
	} else {
		for (int i = 0; i < FENCE_POLLS; i++) {
			if (v->vkWaitForFences(v->dev, 1, &v->fence, VK_TRUE, 0) == VK_SUCCESS) {
				return;
			}
		}
		v->fence_skip = FENCE_RETRY;
	}
	v->vkWaitForFences(v->dev, 1, &v->fence, VK_TRUE, UINT64_MAX);
}

/* The last frame's commands are done too (what both frames read is about to change). */
static void wait_frames(bust_vk *v)
{
	wait_frame(v);
	if (v->other.in_flight) {
		v->other.in_flight = false;
		sub_wait(v, v->other.seq);
		v->vkWaitForFences(v->dev, 1, &v->other.fence, VK_TRUE, UINT64_MAX);
	}
}

/* Nothing submitted is still running: the frames' commands and the presents' (before an image or a set they use goes). */
static void wait_all(bust_vk *v)
{
	wait_frames(v);
	sub_drain(v);
	if (v->pfence) {
		v->vkWaitForFences(v->dev, 1, &v->pfence, VK_TRUE, UINT64_MAX);
	}
	if (v->other.pfence) {
		v->vkWaitForFences(v->dev, 1, &v->other.pfence, VK_TRUE, UINT64_MAX);
	}
}

/* The next frame's turn: the set of things the frame before last used becomes this frame's, once the GPU is done with
 * that frame and its present. So the last frame is drawn while this one is made, recorded and submitted, and the CPU
 * is never more than those two ahead of the picture. Nothing changes hands while uploads wait in this frame's staging
 * buffer (what was submitted from this set is then waited for where it is used again). */
static void frame_next(bust_vk *v)
{
	if (v->up_count) {
		return;
	}
	v->slot_used = v->stage_busy = false;
	vk_slot mine = { v->cmd, v->pcmd, v->fence, v->pfence, v->acquired, v->in_flight, v->vbuf, v->ibuf, v->obuf,
		{ v->mubo[0], v->mubo[1], v->mubo[2] }, v->svbuf, v->sibuf, v->fvbuf, v->fibuf, v->stage, v->mesh_set, v->gubo, v->gset,
		{ v->post_set[0], v->post_set[1] }, v->seq, v->pseq, { { 0 } } };
	memcpy(mine.fxb_set, v->fxb_set, sizeof mine.fxb_set);
	vk_slot const *const o = &v->other;
	v->cmd = o->cmd; v->pcmd = o->pcmd; v->fence = o->fence; v->pfence = o->pfence; v->acquired = o->acquired;
	v->in_flight = o->in_flight;
	v->vbuf = o->vbuf; v->ibuf = o->ibuf; v->obuf = o->obuf;
	for (int k = 0; k < 3; k++) {
		v->mubo[k] = o->mubo[k];
	}
	v->svbuf = o->svbuf; v->sibuf = o->sibuf; v->fvbuf = o->fvbuf; v->fibuf = o->fibuf; v->stage = o->stage;
	v->post_set[0] = o->post_set[0]; v->post_set[1] = o->post_set[1];
	v->mesh_set = o->mesh_set;
	v->gubo = o->gubo; v->gset = o->gset;
	v->seq = o->seq;
	v->pseq = o->pseq;
	memcpy(v->fxb_set, o->fxb_set, sizeof v->fxb_set);
	v->other = mine;
	wait_frame(v);
	sub_wait(v, v->pseq);
	v->vkWaitForFences(v->dev, 1, &v->pfence, VK_TRUE, UINT64_MAX);
}

/* The last frame's image and its sets, unused this long (frames), are given up: made again at the next frame that
 * shows the last frame, which the colour target then holds (nothing is lost; one image of the target's size kept for
 * nothing after a stage with a screen otherwise). */
enum { FRAME_IDLE_FREE = 120 };

static void frame_free(bust_vk *v)
{
	wait_all(v);
	if (v->frame_set) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->frame_set); v->frame_set = VK_NULL_HANDLE;
	}
	if (v->frame_lset) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->frame_lset); v->frame_lset = VK_NULL_HANDLE;
	}
	image_free(v, &v->frame);
}

/* The colour target's uses, and the last frame's image's: the two change places (frame_swap). */
#define COLOR_USAGE (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)

static bool make_target(bust_vk *v, int w, int const h)
{
	wait_all(v);
	v->bake_pending = false;
	for (int k = 0; k < 2; k++) {
		if (v->color_set[k]) {
			v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->color_set[k]); v->color_set[k] = VK_NULL_HANDLE;
		}
	}
	if (v->frame_set) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->frame_set); v->frame_set = VK_NULL_HANDLE;
	}
	if (v->frame_lset) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->frame_lset); v->frame_lset = VK_NULL_HANDLE;
	}
	image_free(v, &v->frame);
	image_free(v, &v->color);
	if (v->depth_sview) {
		v->vkDestroyImageView(v->dev, v->depth_sview, NULL); v->depth_sview = VK_NULL_HANDLE;
	}
	image_free(v, &v->depth);
	v->gpu.f.w = w;
	v->gpu.f.h = h;
	/* the depth and stencil are never loaded or stored (rendering_begin_in), but for a post stage that reads the depth */
	bool const keep = v->fx_depth && v->depth_sampleable;
	if (!image_make(v, &v->color, v->target_format, w, h, COLOR_USAGE, VK_IMAGE_ASPECT_COLOR_BIT)
		|| !image_make(v, &v->depth, v->depth_format, w, h,
			VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | (keep ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT),
			VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) {
		return false;
	}
	if (keep) {
		VkImageViewCreateInfo const vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, v->depth.image, VK_IMAGE_VIEW_TYPE_2D, v->depth_format,
			{ VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY },
			{ VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 } };
		if (v->vkCreateImageView(v->dev, &vi, NULL, &v->depth_sview) != VK_SUCCESS) {
			v->depth_sview = VK_NULL_HANDLE;
		}
	}
	if (v->depth.lazy) {
		bust_infof("vulkan: the depth and stencil %d x %d in lazily allocated memory\n", w, h);
	}
	return true;
}

/* ── the pipelines ─────────────────────────────────────────────────────────────────────────────────────────── */

static VkShaderModule shader(bust_vk *v, u32 const *const code, size_t const size)
{
	VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, size, code };
	VkShaderModule m = VK_NULL_HANDLE;
	v->vkCreateShaderModule(v->dev, &ci, NULL, &m);
	return m;
}

/* One of the back end's own shaders (`file` in src/gfx/vk; `hull`: mesh.vert's hull build): the SPIR-V the engine was
 * built with (vk/spirv.h), or under $BUST_VK_SHC=1 the file's text compiled now by the engine's own compiler (vk_fx.h),
 * which the tests that compare this back end's pictures then check against the reference compiler's. */
static VkShaderModule own_shader(bust_vk *v, char const *const file, bool const hull, u32 const *const code, size_t const size)
{
	char const *const e = getenv("BUST_VK_SHC");
	if (!e || e[0] != '1') {
		return shader(v, code, size);
	}
	size_t words = 0;
	u32 *const spv = bust_vk_fx_builtin(file, hull, &words);
	if (!spv) {
		return VK_NULL_HANDLE;
	}
	VkShaderModule const m = shader(v, spv, words * sizeof(u32));
	bust_free(spv);
	return m;
}

/* A pipeline: the frame's (RGBA8, its depth and stencil), or the screen layer's (the swapchain's format, no depth, the
 * console's colour off). */
/* The blend slot the pipelines' tables leave unused: an opaque pipeline whose shader has no transparency test (scene.frag's
 * SOLID), for the polygons whose texels are all opaque. */
enum {
	PIPE_SOLID = 4,
	WARM_PIPES = 6,
};
/* The third texture kind of the pipelines' tables, after the palette and the direct ones: none. Its fragment shader reads no
 * texel (scene.frag's FLAT: the neutral one's value is its own), for the batches of untextured polygons alone: an ordered
 * frame's `plain` list and its other lists' batches of mode 0 (gpu_draw.h). A texel read is a pass of the texture unit over
 * the polygon on a tile-based GPU, and an untextured polygon's two are a third of its time there.
 * The fourth, PIPE_INSIDE: the palette one whose fragment shader does not wrap the texel (scene.frag WRAP), for the batches
 * marked BUST_GPU_INSIDE; the palette pipelines draw those with the same pixels (the atlas's ring, gpu_draw.h), and do
 * until this one is made (late_work). */
/* The fifth, PIPE_STORE: the direct one unwrapped, for the batches marked BUST_GPU_STORED, whose vertices name a view of the
 * store (the atlas set's direct texture). Those can be drawn by no other, so no view is ready before these are all made
 * (store_pipes), behind the draws as well. */
enum { PIPE_FLAT = 2, PIPE_INSIDE = 3, PIPE_STORE = 4, PIPE_TEXTURES = 5 };
_Static_assert(sizeof ((bust_vk *)0)->pipes / sizeof ((bust_vk *)0)->pipes[0] == PIPE_TEXTURES, "the pipelines' tables hold every texture kind");

/* A scene pipeline made: the polygons' or the meshes' vertex shader with the scene's fragment shader (a shader effect's
 * with `fx`), for one texture kind, colour mode and blend. Reads the back end and changes nothing of it (warm_work calls
 * it from its own thread). */
/* A stage's specialisation constants: the scene's shaders' four (the texture kind, the console's colour, no transparency
 * test, and for the meshes' vertex shader whether an effect reads each corner's light alone: constant_id 0 to 3), the scaled planes' filter (constant_id 4), whether the lettering goes out with its share of the pixel (constant_id 5) and an
 * effect's parameters (vk_fx.c: constant_id 8 + k, each
 * `fx_<id>`), and whether the polygons are untextured (constant_id 6), so that what a parameter's value switches off is not in the pipeline's code at all (a tile-based GPU's
 * shader pays for both sides of a branch on a value it reads). A module without an id takes no notice of its entry. */
typedef struct {
	struct { VkBool32 b[4]; s32 filter; VkBool32 cover; VkBool32 flat; VkBool32 wrap; f32 p[BUST_VK_FX_PARAMS]; } val;
	VkSpecializationMapEntry map[8 + BUST_VK_FX_PARAMS];
	VkSpecializationInfo info;
} fx_spec;

static void fx_spec_make(fx_spec *const s, int const direct, int const ps1, int const solid, int const light, int const filter, f32 const *const param)
{
	memset(s, 0, sizeof *s);
	s->val.b[0] = (VkBool32)direct; s->val.b[1] = (VkBool32)ps1; s->val.b[2] = (VkBool32)solid; s->val.b[3] = (VkBool32)light;
	for (u32 k = 0; k < 4; k++) {
		s->map[k] = (VkSpecializationMapEntry){ k, (u32)(k * sizeof(VkBool32)), sizeof(VkBool32) };
	}
	s->val.filter = filter;
	s->map[4] = (VkSpecializationMapEntry){ 4, (u32)(offsetof(fx_spec, val.filter) - offsetof(fx_spec, val)), sizeof(s32) };
	s->map[5] = (VkSpecializationMapEntry){ 5, (u32)(offsetof(fx_spec, val.cover) - offsetof(fx_spec, val)), sizeof(VkBool32) };
	for (u32 k = 0; k < BUST_VK_FX_PARAMS; k++) {
		s->val.p[k] = param ? param[k] : 0.0f;
		s->map[6 + k] = (VkSpecializationMapEntry){ 8 + k, (u32)(offsetof(fx_spec, val.p) - offsetof(fx_spec, val) + k * sizeof(f32)), sizeof(f32) };
	}
	s->map[6 + BUST_VK_FX_PARAMS] = (VkSpecializationMapEntry){ 6, (u32)(offsetof(fx_spec, val.flat) - offsetof(fx_spec, val)), sizeof(VkBool32) };
	s->val.wrap = VK_TRUE;
	s->map[7 + BUST_VK_FX_PARAMS] = (VkSpecializationMapEntry){ 7, (u32)(offsetof(fx_spec, val.wrap) - offsetof(fx_spec, val)), sizeof(VkBool32) };
	s->info = (VkSpecializationInfo){ 8 + BUST_VK_FX_PARAMS, s->map, sizeof s->val, &s->val };
}

/* `tex`: the texture kind (0 a palette one, 1 direct, PIPE_FLAT none, PIPE_INSIDE a palette one unwrapped, PIPE_STORE the store's). `flags`: a batch's (BUST_GPU_FILTERED,
 * BUST_GPU_LETTER), read for the screen layer alone. */
static VkPipeline pipeline_make(bust_vk const *v, int const tex, int const ps1, int blend, int const flags, bool const screen, bool const mesh, bool const fx, bool const hull)
{
	bool const direct = tex == 1 || tex == PIPE_STORE, flat = tex == PIPE_FLAT;
	fx_spec spec;
	fx_spec_make(&spec, direct, ps1, blend == PIPE_SOLID, fx, hull || direct || flat || (screen ? !(flags & BUST_GPU_FILTERED) : v->gpu.letters) ? 0 : v->gpu.filter, fx || hull ? v->fx_param : NULL);
	bool const cover = screen && !direct && !flat && blend == BUST_BLEND_OPAQUE && (flags & BUST_GPU_LETTER) && v->gpu.filter;
	spec.val.cover = (VkBool32)cover;
	spec.val.flat = (VkBool32)flat;
	spec.val.wrap = (VkBool32)(tex != PIPE_INSIDE && tex != PIPE_STORE);
	VkPipelineShaderStageCreateInfo const stages[2] = {
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT,
			hull ? (v->fx_hull_vs ? v->fx_hull_vs : v->mesh_hull_vs) : mesh ? (fx && v->fx_mesh_vs ? v->fx_mesh_vs : v->mesh_vs)
			: fx && v->fx_vs ? v->fx_vs : v->vs, "main", &spec.info },
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
			hull ? v->hull_fs : fx && v->fx_shade_fs ? v->fx_shade_fs : v->fs, "main", &spec.info },
	};
	/* a mesh's corners: their depth in an ordered frame (obuf); the rest is the face's record (mesh.vert FACE) */
	VkVertexInputBindingDescription const mbind = { 0, sizeof(f32), VK_VERTEX_INPUT_RATE_VERTEX };
	VkVertexInputAttributeDescription const mattrs = { 0, 0, VK_FORMAT_R32_SFLOAT, 0 };
	VkVertexInputBindingDescription const bind = { 0, sizeof(bust_gpu_vtx), VK_VERTEX_INPUT_RATE_VERTEX };
	VkVertexInputAttributeDescription const attrs[7] = {
		{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
		{ 1, 0, VK_FORMAT_R32G32_SFLOAT, 12 },
		{ 2, 0, VK_FORMAT_R32_SFLOAT, 20 },
		{ 3, 0, VK_FORMAT_R8G8B8A8_UNORM, 24 },
		{ 4, 0, VK_FORMAT_R32_SFLOAT, 28 },
		{ 5, 0, VK_FORMAT_R16G16B16A16_UINT, 32 },
		{ 6, 0, VK_FORMAT_R16G16B16A16_UINT, 40 },
	};
	VkPipelineVertexInputStateCreateInfo const vin = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 1,
		mesh ? &mbind : &bind, mesh ? 1u : 7u, mesh ? &mattrs : attrs };
	VkPipelineInputAssemblyStateCreateInfo const ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0,
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
	VkPipelineViewportStateCreateInfo const vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL };
	VkPipelineRasterizationStateCreateInfo const rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, NULL, 0, VK_FALSE,
		VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };
	VkPipelineMultisampleStateCreateInfo const ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0,
		VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, NULL, VK_FALSE, VK_FALSE };
	VkPipelineDepthStencilStateCreateInfo const ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, NULL, 0, VK_FALSE,
		VK_FALSE, VK_COMPARE_OP_LESS, VK_FALSE, VK_FALSE, { 0 }, { 0 }, 0, 1 };
	VkPipelineColorBlendAttachmentState ba = { VK_FALSE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
		VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xf };
	switch (blend) {   /* set_blend's of gfx_gl.c */
	case BUST_BLEND_ADDITIVE:
		ba = (VkPipelineColorBlendAttachmentState){ VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0xf };
		break;
	case BUST_BLEND_SUBTRACTIVE:   /* dst - src */
		ba = (VkPipelineColorBlendAttachmentState){ VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_REVERSE_SUBTRACT,
			VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_REVERSE_SUBTRACT, 0xf };
		break;
	case BUST_BLEND_AVG:           /* 0.5 src + 0.5 dst through the constant (0.5) */
		ba = (VkPipelineColorBlendAttachmentState){ VK_TRUE, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_OP_ADD, 0xf };
		break;
	case BUST_BLEND_QUARTER:       /* dst + src / 4 through the constant (0.25) */
		ba = (VkPipelineColorBlendAttachmentState){ VK_TRUE, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
			VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0xf };
		break;
	default:
		if (cover) {   /* by the shader's alpha: 1 but on the lettering's edges */
			ba = (VkPipelineColorBlendAttachmentState){ VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD,
				VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, 0xf };
		}
		break;
	}
	if (fx && v->fx_shade_fs && ba.blendEnable) {   /* a shade stage's blended draw leaves the frame's alpha, the scene's part (fx_part), as it is */
		ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
	}
	VkPipelineColorBlendStateCreateInfo const cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE,
		VK_LOGIC_OP_COPY, 1, &ba, { 0, 0, 0, 0 } };
	static VkDynamicState const dyn[] = {
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
		VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
		VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
		VK_DYNAMIC_STATE_STENCIL_REFERENCE,
	};
	VkPipelineDynamicStateCreateInfo const dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0,
		(u32)(sizeof dyn / sizeof dyn[0]), dyn };
	VkFormat const cf = screen ? v->swap_format : v->target_format;
	VkFormat const df = screen ? VK_FORMAT_UNDEFINED : v->depth_format;
	VkPipelineRenderingCreateInfo const ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf, df, df };
	VkGraphicsPipelineCreateInfo const pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri, 0, 2, stages, &vin, &ia, NULL, &vp, &rs,
		&ms, &ds, &cb, &dy, v->layout, VK_NULL_HANDLE, 0, VK_NULL_HANDLE, -1 };
	VkPipeline p = VK_NULL_HANDLE;
	if (v->vkCreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &pi, NULL, &p) != VK_SUCCESS) {
		return VK_NULL_HANDLE;
	}
	return p;
}

/* The meshes' pipelines made as part of a round's load (bust_vk_warm_begin when the load begins, bust_vk_warm_done
 * before its page closes), on a thread of their own so that the page goes on drawing. The meshes' vertex shader is
 * large, and a driver that compiles it again for every pipeline (a phone's: 165 ms each) otherwise does so in the
 * round's first frames, as each blend is first drawn (three at once: half a second). The six of palette textures in the
 * colour mode of the load, the solid one first, then, under a scene shader with a shade or a vertex stage, its six
 * (mfxpipes: as long again), and the outlines' hull; a mesh's direct texture is still made at its first use. Then the
 * polygons' pipelines of every texture kind, each blend's: such a driver takes tens of milliseconds for each
 * of those too, a frame of that length in the middle of a round the first time a stage draws a blend (the frame's own
 * draws never wait for these: one drawn before the thread made it is made there, and the thread's is dropped). */
static int const WARM_ORDER[WARM_PIPES] = { PIPE_SOLID, BUST_BLEND_OPAQUE, BUST_BLEND_AVG, BUST_BLEND_ADDITIVE, BUST_BLEND_SUBTRACTIVE, BUST_BLEND_QUARTER };

static void *warm_work(void *const user)
{
	bust_vk *v = (bust_vk *)user;
	for (int k = 0; k < WARM_PIPES && !atomic_load(&v->warm_stop); k++) {
		int const b = WARM_ORDER[k];
		if (v->warm_need[b]) {
			v->warm[b] = pipeline_make(v, 0, v->warm_ps1, b, 0, false, true, false, false);
		}
	}
	if (v->warm_flat_need && !atomic_load(&v->warm_stop)) {
		v->warm_flat = pipeline_make(v, PIPE_FLAT, v->warm_ps1, PIPE_SOLID, 0, false, true, false, false);
	}
	for (int k = 0; k < WARM_PIPES && !atomic_load(&v->warm_stop); k++) {
		int const b = WARM_ORDER[k];
		if (v->warm_fx_need[b]) {
			v->warm_fx[b] = pipeline_make(v, 0, v->warm_ps1, b, 0, false, true, true, false);
		}
	}
	if (v->warm_fx_flat_need && !atomic_load(&v->warm_stop)) {
		v->warm_fx_flat = pipeline_make(v, PIPE_FLAT, v->warm_ps1, PIPE_SOLID, 0, false, true, true, false);
	}
	if (v->warm_hull_need && !atomic_load(&v->warm_stop)) {
		v->warm_hull = pipeline_make(v, 0, 0, BUST_BLEND_OPAQUE, 0, false, true, false, true);
	}
	for (int k = 0; k < PIPE_TEXTURES * WARM_PIPES && !atomic_load(&v->warm_stop); k++) {
		int const t = k / WARM_PIPES, b = WARM_ORDER[k % WARM_PIPES];
		if (v->warm_poly_need[t][b]) {
			v->warm_poly[t][b] = pipeline_make(v, t, v->warm_ps1, b, 0, false, false, false, false);
		}
	}
	for (int k = 0; k < PIPE_TEXTURES * WARM_PIPES && !atomic_load(&v->warm_stop); k++) {
		int const t = k / WARM_PIPES, b = WARM_ORDER[k % WARM_PIPES];
		if (v->warm_fx_poly_need[t][b]) {
			v->warm_fx_poly[t][b] = pipeline_make(v, t, v->warm_ps1, b, 0, false, false, true, false);
		}
	}
	atomic_store(&v->warm_finished, true);
	return NULL;
}

static void target_sync(bust_vk *v);

void bust_vk_warm_begin(bust_vk *v)
{
	if (!v || !v->mesh_ok || !v->mesh_vs || v->warm_on) {
		return;
	}
	target_sync(v);   /* the thread's pipelines are the target's of the round */
	int const ps1 = v->ps1_colour ? 1 : 0;
	bool any = false;
	bool const fx = v->fx_shade_fs != VK_NULL_HANDLE || v->fx_mesh_vs != VK_NULL_HANDLE;
	v->warm_gen = v->fx_gen;
	for (int b = 0; b < WARM_PIPES; b++) {
		v->warm_need[b] = v->mpipes[0][ps1][b] == VK_NULL_HANDLE;
		v->warm[b] = VK_NULL_HANDLE;
		v->warm_fx_need[b] = fx && v->mfxpipes[0][ps1][b] == VK_NULL_HANDLE;
		v->warm_fx[b] = VK_NULL_HANDLE;
		any = any || v->warm_need[b] || v->warm_fx_need[b];
	}
	v->warm_hull_need = v->hull_on && v->mesh_hull_vs && v->hull_fs && v->hull_pipe == VK_NULL_HANDLE;
	v->warm_hull = VK_NULL_HANDLE;
	v->warm_flat_need = v->gpu.f.plain_on && v->mpipes[PIPE_FLAT][ps1][PIPE_SOLID] == VK_NULL_HANDLE;
	v->warm_fx_flat_need = v->gpu.f.plain_on && fx && v->mfxpipes[PIPE_FLAT][ps1][PIPE_SOLID] == VK_NULL_HANDLE;
	v->warm_flat = v->warm_fx_flat = VK_NULL_HANDLE;
	any = any || v->warm_hull_need || v->warm_flat_need || v->warm_fx_flat_need;
	bool const pfx = v->fx_shade_fs != VK_NULL_HANDLE || v->fx_vs != VK_NULL_HANDLE;   /* pipeline_for's */
	for (int k = 0; k < PIPE_TEXTURES * WARM_PIPES; k++) {
		int const t = k / WARM_PIPES, b = k % WARM_PIPES;
		bool const used = (t != PIPE_FLAT || v->gpu.f.plain_on) && t != PIPE_INSIDE && t != PIPE_STORE;   /* the unwrapped ones: behind the draws (late_work) */
		v->warm_poly_need[t][b] = used && v->pipes[t][ps1][b] == VK_NULL_HANDLE;
		v->warm_fx_poly_need[t][b] = used && pfx && v->fxpipes[t][ps1][b] == VK_NULL_HANDLE;
		v->warm_poly[t][b] = v->warm_fx_poly[t][b] = VK_NULL_HANDLE;
		any = any || v->warm_poly_need[t][b] || v->warm_fx_poly_need[t][b];
	}
	if (!any) {
		return;   /* an earlier load made them */
	}
	v->warm_ps1 = ps1;
	atomic_store(&v->warm_stop, false);
	atomic_store(&v->warm_finished, false);
	v->warm_on = pthread_create(&v->warm_thread, NULL, warm_work, v) == 0;
}

/* The meshes' pipelines for untextured faces under a blend (PIPE_FLAT; the solid one is warm_work's): a round may draw
 * none, each is long to make on a driver that compiles the meshes' vertex shader again for it, and the palette
 * pipelines draw such faces with the same pixels (they read the neutral texel). So the first draw of such faces asks
 * for theirs, made on a thread of its own, one at a time, and the palette pipelines draw them until it is there. The
 * unwrapped pipelines (PIPE_INSIDE), the polygons' and the meshes', are made the same way: the palette ones wrap a texel
 * the ring already holds, the same pixels again, so a round's load is no longer for them. */
static void *late_work(void *const user)
{
	bust_vk *v = (bust_vk *)user;
	v->late_pipe = pipeline_make(v, v->late_tex, v->late_ps1, v->late_blend, 0, false, v->late_mesh, v->late_fx, false);
	atomic_store(&v->late_finished, true);
	return NULL;
}

static VkPipeline *late_slot(bust_vk *const v, int const tex, int const ps1, int const blend, bool const mesh, bool const fx)
{
	return mesh ? (fx ? &v->mfxpipes[tex][ps1][blend] : &v->mpipes[tex][ps1][blend]) : fx ? &v->fxpipes[tex][ps1][blend] : &v->pipes[tex][ps1][blend];
}

/* The thread's pipeline into its slot once it is made (`wait`: now, waited for). */
static void late_take(bust_vk *const v, bool const wait)
{
	if (!v->late_on || (!wait && !atomic_load(&v->late_finished))) {
		return;
	}
	pthread_join(v->late_thread, NULL);
	v->late_on = false;
	VkPipeline *const slot = late_slot(v, v->late_tex, v->late_ps1, v->late_blend, v->late_mesh, v->late_fx);
	if (v->late_pipe && *slot == VK_NULL_HANDLE && (!v->late_fx || v->fx_gen == v->late_gen)) {
		*slot = v->late_pipe;
	} else if (v->late_pipe) {
		v->vkDestroyPipeline(v->dev, v->late_pipe, NULL);
	}
	v->late_pipe = VK_NULL_HANDLE;
}

static void late_begin(bust_vk *const v, int const tex, int const ps1, int const blend, bool const mesh, bool const fx)
{
	if (v->late_on) {
		return;
	}
	v->late_tex = tex; v->late_mesh = mesh;
	v->late_ps1 = ps1; v->late_blend = blend; v->late_fx = fx; v->late_gen = v->fx_gen;
	v->late_pipe = VK_NULL_HANDLE;
	atomic_store(&v->late_finished, false);
	v->late_on = pthread_create(&v->late_thread, NULL, late_work, v) == 0;
}

/* The thread joined (waited for, when it is still at work) and its pipelines put in their places; late_work's too. */
void bust_vk_warm_wait(bust_vk *v)
{
	if (v) {
		late_take(v, true);
	}
	if (!v || !v->warm_on) {
		return;
	}
	pthread_join(v->warm_thread, NULL);
	v->warm_on = false;
	for (int b = 0; b < WARM_PIPES; b++) {
		VkPipeline *const slot = &v->mpipes[0][v->warm_ps1][b];
		if (!v->warm[b]) {
			continue;
		}
		if (*slot == VK_NULL_HANDLE) {
			*slot = v->warm[b];
		} else {
			v->vkDestroyPipeline(v->dev, v->warm[b], NULL);
		}
		v->warm[b] = VK_NULL_HANDLE;
	}
	if (v->warm_hull) {
		if (v->hull_pipe == VK_NULL_HANDLE && v->fx_gen == v->warm_gen) {
			v->hull_pipe = v->warm_hull;
		} else {
			v->vkDestroyPipeline(v->dev, v->warm_hull, NULL);
		}
		v->warm_hull = VK_NULL_HANDLE;
	}
	if (v->warm_flat) {
		VkPipeline *const slot = &v->mpipes[PIPE_FLAT][v->warm_ps1][PIPE_SOLID];
		if (*slot == VK_NULL_HANDLE) {
			*slot = v->warm_flat;
		} else {
			v->vkDestroyPipeline(v->dev, v->warm_flat, NULL);
		}
		v->warm_flat = VK_NULL_HANDLE;
	}
	if (v->warm_fx_flat) {
		VkPipeline *const slot = &v->mfxpipes[PIPE_FLAT][v->warm_ps1][PIPE_SOLID];
		if (*slot == VK_NULL_HANDLE && v->fx_gen == v->warm_gen) {
			*slot = v->warm_fx_flat;
		} else {
			v->vkDestroyPipeline(v->dev, v->warm_fx_flat, NULL);
		}
		v->warm_fx_flat = VK_NULL_HANDLE;
	}
	for (int k = 0; k < PIPE_TEXTURES * WARM_PIPES; k++) {
		int const t = k / WARM_PIPES, b = k % WARM_PIPES;
		VkPipeline *const made[2] = { &v->warm_poly[t][b], &v->warm_fx_poly[t][b] };
		VkPipeline *const slot[2] = { &v->pipes[t][v->warm_ps1][b], &v->fxpipes[t][v->warm_ps1][b] };
		for (int i = 0; i < 2; i++) {
			if (!*made[i]) {
				continue;
			}
			if (*slot[i] == VK_NULL_HANDLE && (!i || v->fx_gen == v->warm_gen)) {
				*slot[i] = *made[i];
			} else {
				v->vkDestroyPipeline(v->dev, *made[i], NULL);
			}
			*made[i] = VK_NULL_HANDLE;
		}
	}
	for (int b = 0; b < WARM_PIPES; b++) {   /* a scene shader's: kept only while it is still the one they were made with */
		VkPipeline *const slot = &v->mfxpipes[0][v->warm_ps1][b];
		if (!v->warm_fx[b]) {
			continue;
		}
		if (*slot == VK_NULL_HANDLE && v->fx_gen == v->warm_gen) {
			*slot = v->warm_fx[b];
		} else {
			v->vkDestroyPipeline(v->dev, v->warm_fx[b], NULL);
		}
		v->warm_fx[b] = VK_NULL_HANDLE;
	}
}

bool bust_vk_warm_done(bust_vk *v)
{
	if (!v || !v->warm_on) {
		return true;
	}
	if (!atomic_load(&v->warm_finished)) {
		return false;
	}
	bust_vk_warm_wait(v);
	return true;
}

static void spipes_free(bust_vk *const v)
{
	for (int k = 0; k < 4 * 6; k++) {
		VkPipeline *const p = &v->spipes[k / 6][k % 6];
		if (*p) {
			v->vkDestroyPipeline(v->dev, *p, NULL); *p = VK_NULL_HANDLE;
		}
	}
}

/* `tex`: pipeline_make's. The meshes' untextured faces under a blend, and the batches drawn unwrapped (PIPE_INSIDE), are
 * drawn by the palette pipelines until theirs is made (late_work). */
static VkPipeline pipeline_for(bust_vk *v, int tex, int const ps1, int blend, int const flags, bool const screen, bool const mesh)
{
	if (blend < 0 || blend > 5) {
		blend = 0;
	}
	/* a scene shader's shade or vertex stage: the frame's pipelines with its shaders (never the layers') */
	bool const fx = !screen && (v->fx_shade_fs != VK_NULL_HANDLE || v->fx_vs != VK_NULL_HANDLE);
	if (tex == PIPE_FLAT && screen) {
		tex = 0;
	}
	if (tex == PIPE_INSIDE && screen) {
		tex = 0;
	}
	if ((tex == PIPE_FLAT && mesh && blend != PIPE_SOLID) || tex == PIPE_INSIDE) {
		VkPipeline const *const made = late_slot(v, tex, ps1, blend, mesh, fx);
		if (*made == VK_NULL_HANDLE) {
			late_take(v, false);
		}
		if (*made == VK_NULL_HANDLE && !v->late_off) {
			late_begin(v, tex, ps1, blend, mesh, fx);
			tex = 0;
		}
	}
	int const direct = tex == 1;
	v->for_unwrapped = tex == PIPE_INSIDE;
	v->for_stored = tex == PIPE_STORE;
	if (screen && v->spipes_format != v->swap_format) {   /* made for another format: made again */
		spipes_free(v);
		v->spipes_format = v->swap_format;
	}
	int const kind = direct ? 1 : (flags & BUST_GPU_LETTER) && blend == BUST_BLEND_OPAQUE ? 3 : flags & BUST_GPU_FILTERED ? 2 : 0;
	VkPipeline *const slot = screen ? &v->spipes[kind][blend] : mesh ? (fx ? &v->mfxpipes[tex][ps1][blend] : &v->mpipes[tex][ps1][blend])
		: fx ? &v->fxpipes[tex][ps1][blend] : &v->pipes[tex][ps1][blend];
	if (*slot != VK_NULL_HANDLE) {
		return *slot;
	}
	if (mesh && !direct && tex != PIPE_STORE && v->warm_on && ps1 == v->warm_ps1) {   /* a draw before its load is over: the thread's, waited for */
		bust_vk_warm_wait(v);
		if (*slot != VK_NULL_HANDLE) {
			return *slot;
		}
	}
	*slot = pipeline_make(v, tex, ps1, blend, flags, screen, mesh, fx, false);
	return *slot;
}

/* The outlines' hull pipeline (the meshes' hull shader and hull.frag; opaque, the depth state the batch's). */
static VkPipeline hull_pipeline(bust_vk *v)
{
	if (v->hull_pipe == VK_NULL_HANDLE && v->warm_on) {
		bust_vk_warm_wait(v);
	}
	if (v->hull_pipe == VK_NULL_HANDLE && v->mesh_hull_vs && v->hull_fs) {
		v->hull_pipe = pipeline_make(v, 0, 0, BUST_BLEND_OPAQUE, 0, false, true, false, true);
	}
	return v->hull_pipe;
}

/* Whether the store's pipelines are all made, the polygons' and the meshes' of every blend in the colour mode and with the
 * scene shader of now: one asked for behind the draws (late_work) each time one is missing and the thread is free. A
 * batch of the store can be drawn by no other pipeline, so no view is ready before (bust_gpu_store_frame's hold); one
 * still missing at a draw is made there (pipeline_for). */
static bool store_pipes(bust_vk *const v)
{
	if (v->late_off) {
		return true;   /* each at its first draw */
	}
	int const ps1 = v->ps1_colour ? 1 : 0;
	for (int k = 0; k < 2 * 6; k++) {
		bool const mesh = k >= 6;
		int const blend = k % 6;
		if (mesh && !v->mesh_vs) {
			break;
		}
		bool const fx = v->fx_shade_fs != VK_NULL_HANDLE || v->fx_vs != VK_NULL_HANDLE;   /* pipeline_for's */
		if (*late_slot(v, PIPE_STORE, ps1, blend, mesh, fx) == VK_NULL_HANDLE) {
			late_take(v, false);
		}
		if (*late_slot(v, PIPE_STORE, ps1, blend, mesh, fx) == VK_NULL_HANDLE) {
			late_begin(v, PIPE_STORE, ps1, blend, mesh, fx);
			return false;
		}
	}
	return true;
}

/* A whole-rectangle pipeline (blit.vert and a stage's fragment shader) for the swapchain's format: no vertices, no depth,
 * no blend; the viewport and the scissor are the draw's. */
static VkPipeline cover_pipeline_in(bust_vk *v, VkShaderModule const vs, VkShaderModule const fs, VkPipelineLayout const layout, VkFormat const cf,
	f32 const *const param)
{
	fx_spec spec;   /* an effect's stage: its parameters (`param`; NULL: the back end's own shader) */
	fx_spec_make(&spec, 0, 0, 0, 0, 0, param);
	VkPipelineShaderStageCreateInfo const stages[2] = {
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", NULL },
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", param ? &spec.info : NULL },
	};
	VkPipelineVertexInputStateCreateInfo const vin = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0, 0, NULL, 0, NULL };
	VkPipelineInputAssemblyStateCreateInfo const ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0,
		VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
	VkPipelineViewportStateCreateInfo const vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, NULL, 1, NULL };
	VkPipelineRasterizationStateCreateInfo const rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, NULL, 0, VK_FALSE,
		VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };
	VkPipelineMultisampleStateCreateInfo const ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0,
		VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, NULL, VK_FALSE, VK_FALSE };
	VkPipelineDepthStencilStateCreateInfo const ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, NULL, 0, VK_FALSE,
		VK_FALSE, VK_COMPARE_OP_ALWAYS, VK_FALSE, VK_FALSE, { 0 }, { 0 }, 0, 1 };
	VkPipelineColorBlendAttachmentState const ba = { VK_FALSE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
		VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xf };
	VkPipelineColorBlendStateCreateInfo const cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0, VK_FALSE,
		VK_LOGIC_OP_COPY, 1, &ba, { 0, 0, 0, 0 } };
	static VkDynamicState const dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo const dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, dyn };
	VkPipelineRenderingCreateInfo const ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, NULL, 0, 1, &cf, VK_FORMAT_UNDEFINED,
		VK_FORMAT_UNDEFINED };
	VkGraphicsPipelineCreateInfo const pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri, 0, 2, stages, &vin, &ia, NULL, &vp, &rs,
		&ms, &ds, &cb, &dy, layout, VK_NULL_HANDLE, 0, VK_NULL_HANDLE, -1 };
	VkPipeline p = VK_NULL_HANDLE;
	if (v->vkCreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &pi, NULL, &p) != VK_SUCCESS) {
		return VK_NULL_HANDLE;
	}
	return p;
}

static VkPipeline cover_pipeline(bust_vk *v, VkShaderModule const vs, VkShaderModule const fs) { return cover_pipeline_in(v, vs, fs, v->layout, v->swap_format, NULL); }
/* a shader effect's post or screen stage (the swapchain's format) or a buffer's pass (FXB_FORMAT), on fx_layout */
static VkPipeline fx_pipeline(bust_vk *v, VkShaderModule const fs, f32 const *const param) { return cover_pipeline_in(v, v->blit_vs, fs, v->fx_layout, v->swap_format, param); }

/* ── creation ──────────────────────────────────────────────────────────────────────────────────────────────── */

static void atlas_reserve_flat(bust_vk *v);

/* The GPU meshes' shader, uniform buffers and their set; without them (a device whose uniform buffers are too small)
 * the back end draws polygons alone. */
static void mesh_setup(bust_vk *v)
{
	VkPhysicalDeviceProperties pp;
	v->vkGetPhysicalDeviceProperties(v->phys, &pp);
	static VkDeviceSize const size[3] = { BUST_MESH_NODES_MAX * 48, BUST_MESH_NODES_MAX * 48, BUST_MESH_MAX * 112 };
	if (pp.limits.maxUniformBufferRange < size[0]) {
		return;
	}
	v->mesh_vs = own_shader(v, "mesh.vert", false, bust_vk_spv_mesh_vert, sizeof bust_vk_spv_mesh_vert);
	if (!v->mesh_vs) {
		return;
	}
	v->mesh_hull_vs = own_shader(v, "mesh.vert", true, bust_vk_spv_mesh_hull_vert, sizeof bust_vk_spv_mesh_hull_vert);
	v->hull_fs = own_shader(v, "hull.frag", false, bust_vk_spv_hull_frag, sizeof bust_vk_spv_hull_frag);
	for (int f = 0; f < 2; f++) {   /* each frame's blocks and the set that names them */
		VkDescriptorSet *const set = f ? &v->other.mesh_set : &v->mesh_set;
		vk_buffer *const ubo = f ? v->other.mubo : v->mubo;
		VkDescriptorSetAllocateInfo const ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, v->dpool, 1, &v->mesh_set_layout };
		if (v->vkAllocateDescriptorSets(v->dev, &ai, set) != VK_SUCCESS) {
			return;
		}
		VkDescriptorBufferInfo bi[3];
		VkWriteDescriptorSet w[3];
		for (int k = 0; k < 3; k++) {
			if (!buffer_make(v, &ubo[k], size[k], VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)) {
				return;
			}
			memset(ubo[k].map, 0, (size_t)size[k]);
			bi[k] = (VkDescriptorBufferInfo){ ubo[k].buf, 0, size[k] };
			w[k] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, *set, (u32)k, 0, 1,
				VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &bi[k], NULL };
		}
		v->vkUpdateDescriptorSets(v->dev, 3, w, 0, NULL);
	}
	v->mesh_ok = true;
	{ char const *const o = getenv("BUST_VK_ORDER"); v->gpu.f.order_on = v->gpu.f.order_scene_on = !(o && o[0] == '0'); }
	{ char const *const o = getenv("BUST_VK_PLAIN"); v->gpu.f.plain_on = !(o && o[0] == '0'); }
	{ char const *const o = getenv("BUST_VK_INSIDE"); v->gpu.f.inside_on = !(o && o[0] == '0'); }
	{ char const *const o = getenv("BUST_VK_LATE"); v->late_off = o && o[0] == '0'; }
	/* the store's pipeline; the store itself is the renderer's call (bust_vk_set_store) or BUST_VK_STORE=1's */
	if (v->gpu.f.inside_on && v->store_fs) {
		v->store_pipe = cover_pipeline_in(v, v->blit_vs, v->store_fs, v->layout, VK_FORMAT_R8G8B8A8_UNORM, NULL);
	}
	bust_vk_set_store(v, false);
}

/* The instance's devices (16 at most; kept until the next call). */
static VkPhysicalDevice *devs_of(bust_vk *v, u32 *count)
{
	static VkPhysicalDevice devs[16];
	u32 nd = 0;
	v->vkEnumeratePhysicalDevices(v->inst, &nd, NULL);
	if (nd > 16) {
		nd = 16;
	}
	v->vkEnumeratePhysicalDevices(v->inst, &nd, devs);
	if (count) {
		*count = nd;
	}
	for (u32 i = nd; i < 16; i++) {
		devs[i] = VK_NULL_HANDLE;
	}
	return devs;
}

/* The device to draw on: $BUST_VK_DEVICE's index, else the first discrete GPU with a graphics queue and Vulkan 1.3, else
 * the first integrated one, else any; -1 none. `gpus` counts the devices that are GPUs. */
static int pick_device(bust_vk const *v, VkPhysicalDevice const *devs, int *const queue, int *const gpus)
{
	char const *const want = getenv("BUST_VK_DEVICE");
	int pick = -1, pick_score = -1;
	if (gpus) {
		*gpus = 0;
	}
	for (u32 i = 0; i < 16 && devs[i] != VK_NULL_HANDLE; i++) {
		VkPhysicalDeviceProperties pp;
		v->vkGetPhysicalDeviceProperties(devs[i], &pp);
		if (gpus && pp.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) {
			(*gpus)++;
		}
		if (pp.apiVersion < VK_API_VERSION_1_3) {
			continue;
		}
		u32 nq = 0;
		v->vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, NULL);
		VkQueueFamilyProperties qs[16];
		if (nq > 16) {
			nq = 16;
		}
		v->vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, qs);
		int q = -1;
		for (u32 k = 0; k < nq; k++) {
			if (q >= 0) {
				break;
			}
			if (qs[k].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
				q = (int)k;
			}
		}
		if (q < 0) {
			continue;
		}
		int score = pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
		if (want && *want && atoi(want) == (int)i) {
			score = 100;
		}
		if (score > pick_score) {
			pick = (int)i; *queue = q; pick_score = score;
		}
	}
	return pick;
}

bool bust_vk_best_gpu(bust_vk_getproc const getproc, bust_vk_gpu *out)
{
	memset(out, 0, sizeof *out);
	if (!getproc) {
		return false;
	}
	bust_vk *v = bust_calloc(1, sizeof(bust_vk));
	if (!v) {
		return false;
	}
	v->getproc = getproc;
#define X(n) v->n = (PFN_##n)getproc(NULL, #n);
	VK_GLOBAL_FUNCS(X)
#undef X
	VkApplicationInfo const app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "OpenGroove", 1, "OpenGroove", 1, VK_API_VERSION_1_3 };
	VkInstanceCreateInfo const ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL };
	u32 ver = VK_API_VERSION_1_0;
	if (v->vkEnumerateInstanceVersion) {
		v->vkEnumerateInstanceVersion(&ver);
	}
	if (!v->vkCreateInstance || ver < VK_API_VERSION_1_3 || v->vkCreateInstance(&ici, NULL, &v->inst) != VK_SUCCESS) {
		v->inst = VK_NULL_HANDLE; bust_vk_destroy(v); return false;
	}
#define X(n) v->n = (PFN_##n)getproc(v->inst, #n);
	VK_INSTANCE_FUNCS(X)
#undef X
	int q = -1;
	VkPhysicalDevice const *devs = devs_of(v, NULL);
	int const pick = pick_device(v, devs, &q, &out->count);
	if (pick >= 0) {
		VkPhysicalDeviceProperties pp;
		v->vkGetPhysicalDeviceProperties(devs[pick], &pp);
		snprintf(out->name, sizeof out->name, "%s", pp.deviceName);
		out->vendor = pp.vendorID;
		out->device = pp.deviceID;
		out->discrete = pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
		static VkExtensionProperties ext[512];
		u32 ne = 512;
		bool pci = false;
		v->vkEnumerateDeviceExtensionProperties(devs[pick], NULL, &ne, ext);
		for (u32 i = 0; i < ne; i++) {
			if (!strcmp(ext[i].extensionName, VK_EXT_PCI_BUS_INFO_EXTENSION_NAME)) {
				pci = true;
			}
		}
		VkPhysicalDevicePCIBusInfoPropertiesEXT bus;
		memset(&bus, 0, sizeof bus);
		bus.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT;
		VkPhysicalDeviceDriverProperties drv;
		memset(&drv, 0, sizeof drv);
		drv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
		if (pci) {
			drv.pNext = &bus;
		}
		VkPhysicalDeviceProperties2 p2;
		memset(&p2, 0, sizeof p2);
		p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		p2.pNext = &drv;
		v->vkGetPhysicalDeviceProperties2(devs[pick], &p2);
		out->nvidia_driver = drv.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
		out->has_pci = pci;
		out->pci_domain = bus.pciDomain; out->pci_bus = bus.pciBus; out->pci_dev = bus.pciDevice; out->pci_fn = bus.pciFunction;
	}
	bust_vk_destroy(v);
	return pick >= 0;
}

bust_vk *bust_vk_create(bust_vk_getproc const getproc, char const *const *inst_exts, unsigned const n_exts, int width, int height,
	char *const err, size_t const err_size)
{
	if (err && err_size) {
		err[0] = 0;
	}
	bust_vk *v = bust_calloc(1, sizeof(bust_vk));
	if (!v) {
		return NULL;
	}
	v->logged_mode = -1;
	v->getproc = getproc;
#define FAIL(...) do { if (err) { snprintf(err, err_size, __VA_ARGS__); } bust_vk_destroy(v); return NULL; } while (0)
#define X(n) v->n = (PFN_##n)getproc(NULL, #n);
	VK_GLOBAL_FUNCS(X)
#undef X
	if (!v->vkCreateInstance) {
		FAIL("no Vulkan loader");
	}
	u32 ver = VK_API_VERSION_1_0;
	if (v->vkEnumerateInstanceVersion) {
		v->vkEnumerateInstanceVersion(&ver);
	}
	if (ver < VK_API_VERSION_1_3) {
		FAIL("the Vulkan loader is %u.%u; 1.3 is needed", VK_API_VERSION_MAJOR(ver), VK_API_VERSION_MINOR(ver));
	}
	VkApplicationInfo const app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "OpenGroove", 1, "OpenGroove", 1, VK_API_VERSION_1_3 };
	VkInstanceCreateInfo const ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, n_exts, inst_exts };
	if (v->vkCreateInstance(&ici, NULL, &v->inst) != VK_SUCCESS) {
		FAIL("vkCreateInstance failed");
	}
#define X(n) v->n = (PFN_##n)getproc(v->inst, #n);
	VK_INSTANCE_FUNCS(X)
#undef X

	int pick_q = -1;
	int const pick = pick_device(v, devs_of(v, NULL), &pick_q, NULL);
	if (pick < 0) {
		FAIL("no device with Vulkan 1.3 and a graphics queue");
	}
	v->phys = devs_of(v, NULL)[pick];
	v->qfam = (u32)pick_q;
	{
		VkPhysicalDeviceProperties pp;
		v->vkGetPhysicalDeviceProperties(v->phys, &pp);
		snprintf(v->name, sizeof v->name, "%s (Vulkan %u.%u)", pp.deviceName, VK_API_VERSION_MAJOR(pp.apiVersion), VK_API_VERSION_MINOR(pp.apiVersion));
		v->driver_version = pp.driverVersion;
	}
	v->vkGetPhysicalDeviceMemoryProperties(v->phys, &v->memprops);
	VkPhysicalDeviceVulkan13Features f13;
	memset(&f13, 0, sizeof f13);
	f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
	VkPhysicalDeviceFeatures2 f2;
	memset(&f2, 0, sizeof f2);
	f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
	f2.pNext = &f13;
	v->vkGetPhysicalDeviceFeatures2(v->phys, &f2);
	if (!f13.dynamicRendering) {
		FAIL("%s has no dynamic rendering", v->name);
	}
	if (!f13.shaderDemoteToHelperInvocation) {
		FAIL("%s cannot demote a fragment (the shaders' discard)", v->name);
	}
	VkPhysicalDeviceVulkan13Features on13;
	memset(&on13, 0, sizeof on13);
	on13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
	on13.dynamicRendering = VK_TRUE;
	on13.shaderDemoteToHelperInvocation = VK_TRUE;   /* SPIR-V 1.6 makes `discard` OpDemoteToHelperInvocation */
	/* the swapchain extension where the device has it and the instance was given the surface's (a window's present) */
	char const *dexts[1];
	u32 ndext = 0, nde = 0;
	bool surface_ext = false;
	for (unsigned i = 0; i < n_exts; i++) {
		if (inst_exts[i] && !strcmp(inst_exts[i], VK_KHR_SURFACE_EXTENSION_NAME)) {
			surface_ext = true;
		}
	}
	v->vkEnumerateDeviceExtensionProperties(v->phys, NULL, &nde, NULL);
	VkExtensionProperties *ep = bust_calloc(nde ? nde : 1, sizeof *ep);
	if (ep) {
		v->vkEnumerateDeviceExtensionProperties(v->phys, NULL, &nde, ep);
		for (u32 i = 0; surface_ext && i < nde; i++) {
			if (!strcmp(ep[i].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
				dexts[0] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
				ndext = 1;
				break;
			}
		}
		bust_free(ep);
	}
	float const prio = 1.0f;
	VkDeviceQueueCreateInfo const qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, v->qfam, 1, &prio };
	VkDeviceCreateInfo const dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &on13, 0, 1, &qci, 0, NULL, ndext, dexts, NULL };
	if (v->vkCreateDevice(v->phys, &dci, NULL, &v->dev) != VK_SUCCESS) {
		FAIL("vkCreateDevice failed on %s", v->name);
	}
#define X(n) v->n = (PFN_##n)v->vkGetDeviceProcAddr(v->dev, #n);
	VK_DEVICE_FUNCS(X)
#undef X
	v->vkGetDeviceQueue(v->dev, v->qfam, 0, &v->queue);

	VkCommandPoolCreateInfo const cpi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, v->qfam };
	if (v->vkCreateCommandPool(v->dev, &cpi, NULL, &v->pool) != VK_SUCCESS) {
		FAIL("no command pool");
	}
	VkCommandBuffer cbs[5];
	VkCommandBufferAllocateInfo const cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, v->pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 5 };
	if (v->vkAllocateCommandBuffers(v->dev, &cai, cbs) != VK_SUCCESS) {
		FAIL("no command buffers");
	}
	v->cmd = cbs[0]; v->ucmd = cbs[1]; v->pcmd = cbs[2]; v->other.cmd = cbs[3]; v->other.pcmd = cbs[4];
	VkFenceCreateInfo const fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0 };
	v->vkCreateFence(v->dev, &fci, NULL, &v->fence);
	v->vkCreateFence(v->dev, &fci, NULL, &v->other.fence);
	v->vkCreateFence(v->dev, &fci, NULL, &v->ufence);
	VkFenceCreateInfo const fci_on = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, VK_FENCE_CREATE_SIGNALED_BIT };
	v->vkCreateFence(v->dev, &fci_on, NULL, &v->pfence);
	v->vkCreateFence(v->dev, &fci_on, NULL, &v->other.pfence);
	VkSemaphoreCreateInfo const sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, NULL, 0 };
	v->vkCreateSemaphore(v->dev, &sci, NULL, &v->acquired);
	v->vkCreateSemaphore(v->dev, &sci, NULL, &v->other.acquired);
	{ char const *const e = getenv("BUST_VK_FRAMES"); v->one_frame = e && e[0] == '1'; }
	pthread_mutex_init(&v->sub_mu, NULL);
	pthread_mutex_init(&v->swap_mu, NULL);
	pthread_cond_init(&v->sub_wake, NULL);
	pthread_cond_init(&v->sub_idle, NULL);
	v->sub_made = true;
	{ char const *const e = getenv("BUST_VK_THREAD"); v->sub_on = !(e && e[0] == '0') && pthread_create(&v->sub_thread, NULL, sub_work, v) == 0; }
	for (int i = 0; i < 8; i++) {
		v->vkCreateSemaphore(v->dev, &sci, NULL, &v->rendered[i]);
	}

	/* the depth and stencil format: D24S8 where it is an attachment, else D32S8 */
	VkFormatProperties fp;
	v->vkGetPhysicalDeviceFormatProperties(v->phys, VK_FORMAT_D24_UNORM_S8_UINT, &fp);
	v->depth_format = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT;
	v->vkGetPhysicalDeviceFormatProperties(v->phys, v->depth_format, &fp);
	v->depth_sampleable = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
	/* a 16-bit target: drawn into with every blend, shown as a texture, read back */
	VkFormatFeatureFlags const need16 = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT
		| VK_FORMAT_FEATURE_BLIT_SRC_BIT;
	v->vkGetPhysicalDeviceFormatProperties(v->phys, VK_FORMAT_R5G6B5_UNORM_PACK16, &fp);
	v->frame16_ok = (fp.optimalTilingFeatures & need16) == need16;
	v->target_format = VK_FORMAT_R8G8B8A8_UNORM;

	VkSamplerCreateInfo const smi = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, NULL, 0, VK_FILTER_NEAREST, VK_FILTER_NEAREST,
		VK_SAMPLER_MIPMAP_MODE_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, 0, VK_FALSE, 1, VK_FALSE, VK_COMPARE_OP_ALWAYS, 0, 0, VK_BORDER_COLOR_INT_TRANSPARENT_BLACK, VK_FALSE };
	if (v->vkCreateSampler(v->dev, &smi, NULL, &v->sampler) != VK_SUCCESS) {
		FAIL("no sampler");
	}
	VkSamplerCreateInfo lsi = smi;
	lsi.magFilter = lsi.minFilter = VK_FILTER_LINEAR;
	if (v->vkCreateSampler(v->dev, &lsi, NULL, &v->lsampler) != VK_SUCCESS) {
		FAIL("no sampler");
	}
	VkDescriptorSetLayoutBinding lb[3];
	for (int k = 0; k < 3; k++) {
		lb[k] = (VkDescriptorSetLayoutBinding){ (u32)k, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
	}
	VkDescriptorSetLayoutCreateInfo const lci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, lb };
	if (v->vkCreateDescriptorSetLayout(v->dev, &lci, NULL, &v->set_layout) != VK_SUCCESS) {
		FAIL("no descriptor set layout");
	}
	/* set 1: the meshes' three uniform blocks and their faces' records (mesh.vert), which the other pipelines leave unbound */
	VkDescriptorSetLayoutBinding mb[4];
	for (int k = 0; k < 4; k++) {
		mb[k] = (VkDescriptorSetLayoutBinding){ (u32)k, k < 3 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
			VK_SHADER_STAGE_VERTEX_BIT, NULL };
	}
	VkDescriptorSetLayoutCreateInfo const mci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 4, mb };
	if (v->vkCreateDescriptorSetLayout(v->dev, &mci, NULL, &v->mesh_set_layout) != VK_SUCCESS) {
		FAIL("no descriptor set layout");
	}
	/* set 2: the game's state for the effects' stages (fx_game), the last set of both layouts */
	VkDescriptorSetLayoutBinding const gb = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
	VkDescriptorSetLayoutCreateInfo const gci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1, &gb };
	if (v->vkCreateDescriptorSetLayout(v->dev, &gci, NULL, &v->g_set_layout) != VK_SUCCESS) {
		FAIL("no descriptor set layout");
	}
	/* the textures' sets, the meshes' (one a frame's set: three uniform blocks and a storage buffer) and the game's (one
	 * uniform block a frame's set) */
	VkDescriptorPoolSize const ps[3] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * 4096 }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 * 3 + 2 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 } };
	VkDescriptorPoolCreateInfo const dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, 4096 + 2 + 2, 3, ps };
	if (v->vkCreateDescriptorPool(v->dev, &dpi, NULL, &v->dpool) != VK_SUCCESS) {
		FAIL("no descriptor pool");
	}
	VkPushConstantRange const pcr = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push_consts) };
	VkDescriptorSetLayout const sets[3] = { v->set_layout, v->mesh_set_layout, v->g_set_layout };
	VkPipelineLayoutCreateInfo const pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 3, sets, 1, &pcr };
	if (v->vkCreatePipelineLayout(v->dev, &pli, NULL, &v->layout) != VK_SUCCESS) {
		FAIL("no pipeline layout");
	}
	for (int f = 0; f < 2; f++) {   /* each frame's block of the game's state and the set that names it */
		vk_buffer *const ubo = f ? &v->other.gubo : &v->gubo;
		VkDescriptorSet *const set = f ? &v->other.gset : &v->gset;
		VkDescriptorSetAllocateInfo const ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, v->dpool, 1, &v->g_set_layout };
		if (!buffer_make(v, ubo, sizeof(fx_game), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) || v->vkAllocateDescriptorSets(v->dev, &ai, set) != VK_SUCCESS) {
			FAIL("no game state block");
		}
		memset(ubo->map, 0, sizeof(fx_game));
		VkDescriptorBufferInfo const bi = { ubo->buf, 0, sizeof(fx_game) };
		VkWriteDescriptorSet const w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, *set, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NULL, &bi, NULL };
		v->vkUpdateDescriptorSets(v->dev, 1, &w, 0, NULL);
	}
	{   /* the shader effects' post, screen and buffer passes: set 0 the frame's (set_layout), set 1 the buffers' images; their
		 * own pool, every set made now (two kinds, a pass each and the stage, both frames' sets) */
		VkDescriptorSetLayoutBinding fb[BUST_VK_FX_BUFFERS];
		for (int k = 0; k < BUST_VK_FX_BUFFERS; k++) {
			fb[k] = (VkDescriptorSetLayoutBinding){ (u32)k, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
		}
		VkDescriptorSetLayoutCreateInfo const bci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, BUST_VK_FX_BUFFERS, fb };
		if (v->vkCreateDescriptorSetLayout(v->dev, &bci, NULL, &v->fxb_set_layout) != VK_SUCCESS) {
			FAIL("no descriptor set layout");
		}
		VkDescriptorSetLayout const fsets[3] = { v->set_layout, v->fxb_set_layout, v->g_set_layout };
		VkPipelineLayoutCreateInfo const fli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 3, fsets, 1, &pcr };
		if (v->vkCreatePipelineLayout(v->dev, &fli, NULL, &v->fx_layout) != VK_SUCCESS) {
			FAIL("no pipeline layout");
		}
		enum { SETS = 2 * 2 * (BUST_VK_FX_BUFFERS + 1) };
		VkDescriptorPoolSize const fps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SETS * BUST_VK_FX_BUFFERS };
		VkDescriptorPoolCreateInfo const fpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, SETS, 1, &fps };
		if (v->vkCreateDescriptorPool(v->dev, &fpi, NULL, &v->fxb_pool) != VK_SUCCESS) {
			FAIL("no descriptor pool");
		}
		VkDescriptorSetLayout lays[SETS];
		for (int k = 0; k < SETS; k++) {
			lays[k] = v->fxb_set_layout;
		}
		VkDescriptorSet got[SETS];
		VkDescriptorSetAllocateInfo const fai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, v->fxb_pool, SETS, lays };
		if (v->vkAllocateDescriptorSets(v->dev, &fai, got) != VK_SUCCESS) {
			FAIL("no descriptor sets");
		}
		memcpy(v->fxb_set, got, sizeof v->fxb_set);
		memcpy(v->other.fxb_set, got + SETS / 2, sizeof v->other.fxb_set);
	}
	v->vs = own_shader(v, "scene.vert", false, bust_vk_spv_scene_vert, sizeof bust_vk_spv_scene_vert);
	v->fs = own_shader(v, "scene.frag", false, bust_vk_spv_scene_frag, sizeof bust_vk_spv_scene_frag);
	v->blit_vs = own_shader(v, "blit.vert", false, bust_vk_spv_blit_vert, sizeof bust_vk_spv_blit_vert);
	v->turn_vs = own_shader(v, "turn.vert", false, bust_vk_spv_turn_vert, sizeof bust_vk_spv_turn_vert);
	v->turn_fs = own_shader(v, "turn.frag", false, bust_vk_spv_turn_frag, sizeof bust_vk_spv_turn_frag);
	v->picture_fs = own_shader(v, "picture.frag", false, bust_vk_spv_picture_frag, sizeof bust_vk_spv_picture_frag);
	v->store_fs = own_shader(v, "store.frag", false, bust_vk_spv_store_frag, sizeof bust_vk_spv_store_frag);
	v->fx_turn_vs = own_shader(v, "fx_turn.vert", false, bust_vk_spv_fx_turn_vert, sizeof bust_vk_spv_fx_turn_vert);
	bust_shc_release(false);   /* BUST_VK_SHC compiled them: the compiler's memory back */
	if (!v->vs || !v->fs || !v->blit_vs || !v->turn_vs || !v->turn_fs || !v->picture_fs || !v->fx_turn_vs) {
		FAIL("the shaders did not load");
	}
	v->swap_format = VK_FORMAT_R8G8B8A8_UNORM;   /* until a window's swapchain names its own (bust_vk_present_read's) */

	if (!image_make(v, &v->dummy_u8, VK_FORMAT_R8_UINT, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)
		|| !image_make(v, &v->dummy_rgba, VK_FORMAT_R8G8B8A8_UNORM, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
		FAIL("no dummy images");
	}
	/* the atlas: as gfx_gl.c's, up to 4096 x 8192 index texels and 2048 palette rows, less when the device's limit is */
	VkPhysicalDeviceProperties pp;
	v->vkGetPhysicalDeviceProperties(v->phys, &pp);
	int const lim = (int)pp.limits.maxImageDimension2D;
	v->image_max = lim;
	v->subpixel = 1.0f / (f32)(1u << (pp.limits.subPixelPrecisionBits < 12 ? pp.limits.subPixelPrecisionBits : 12));
	v->gpu.atlas.w = lim < 4096 ? lim : 4096;
	v->gpu.atlas.max_h = lim < 8192 ? lim : 8192;
	v->gpu.atlas.pal_max_h = lim < 2048 ? lim : 2048;
	v->gpu.atlas.h = v->gpu.atlas.max_h < 1024 ? v->gpu.atlas.max_h : 1024;
	v->gpu.atlas.pal_h = v->gpu.atlas.pal_max_h < 512 ? v->gpu.atlas.pal_max_h : 512;
	if (!image_make(v, &v->atlas_index, VK_FORMAT_R8_UINT, v->gpu.atlas.w, v->gpu.atlas.h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT)
		|| !image_make(v, &v->atlas_pal, VK_FORMAT_R8G8B8A8_UNORM, 256, v->gpu.atlas.pal_h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
		FAIL("no atlas");
	}
	v->atlas_set = set_make(v, &v->atlas_index, &v->atlas_pal, NULL);
	atlas_reserve_flat(v);
	if (width > lim || height > lim) {
		FAIL("a frame of %d x %d is past the device's largest (%d a side)", width, height, lim);
	}
	if (!make_target(v, width, height)) {
		FAIL("no target of %d x %d", width, height);
	}
#undef FAIL
	mesh_setup(v);
	return v;
}

void *bust_vk_instance(bust_vk *const v) { return v ? (void *)v->inst : NULL; }
char const *bust_vk_device_name(bust_vk const *const v) { return v ? v->name : ""; }
bool bust_vk_tiled(bust_vk const *const v)
{
	for (u32 i = 0; v && i < v->memprops.memoryTypeCount; i++) {
		if (v->memprops.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) {
			return true;
		}
	}
	return false;
}

u32 bust_vk_driver_version(bust_vk const *const v) { return v ? v->driver_version : 0; }

static void swapchain_free(bust_vk *v);
static void fx_free(bust_vk *v);
static void screen_fx_free(bust_vk *v);
static void fx_buffers_free(bust_vk *v, int kind);
static bool stage_module(bust_vk *v, bust_vk_effect const *fx, bust_vk_fx_stage stage, int buffer, VkShaderModule *m, char *err, size_t err_size);

void bust_vk_destroy(bust_vk *const v)
{
	if (!v) {
		return;
	}
	if (v->dev) {
		atomic_store(&v->warm_stop, true);
		bust_vk_warm_wait(v);
		if (v->sub_on) {
			pthread_mutex_lock(&v->sub_mu);
			v->sub_quit = true;
			pthread_cond_signal(&v->sub_wake);
			pthread_mutex_unlock(&v->sub_mu);
			pthread_join(v->sub_thread, NULL);   /* it makes what was posted first */
			v->sub_on = false;
		}
		if (v->sub_made) {
			pthread_mutex_destroy(&v->sub_mu);
			pthread_mutex_destroy(&v->swap_mu);
			pthread_cond_destroy(&v->sub_wake);
			pthread_cond_destroy(&v->sub_idle);
		}
		v->vkDeviceWaitIdle(v->dev);
		swapchain_free(v);
		for (u32 i = 0; i < v->gpu.tex_cap; i++) {
			image_free(v, &v->tex[i].index); image_free(v, &v->tex[i].pal); image_free(v, &v->tex[i].direct);
			bust_texels_free(&v->tex[i].at.tk);
			bust_free(v->tex[i].pal_hash);
		}
		if (v->depth_sview) {
			v->vkDestroyImageView(v->dev, v->depth_sview, NULL);
		}
		image_free(v, &v->color); image_free(v, &v->depth); image_free(v, &v->frame); image_free(v, &v->out); image_free(v, &v->upright); image_free(v, &v->off);
		if (v->turn_pipe) {
			v->vkDestroyPipeline(v->dev, v->turn_pipe, NULL);
		}
		if (v->picture_pipe) {
			v->vkDestroyPipeline(v->dev, v->picture_pipe, NULL);
		}
		if (v->turn_vs) {
			v->vkDestroyShaderModule(v->dev, v->turn_vs, NULL);
		}
		if (v->turn_fs) {
			v->vkDestroyShaderModule(v->dev, v->turn_fs, NULL);
		}
		if (v->picture_fs) {
			v->vkDestroyShaderModule(v->dev, v->picture_fs, NULL);
		}
		if (v->store_pipe) {
			v->vkDestroyPipeline(v->dev, v->store_pipe, NULL);
		}
		if (v->store_fs) {
			v->vkDestroyShaderModule(v->dev, v->store_fs, NULL);
		}
		image_free(v, &v->store);
		store_old_free(v);
		if (v->fx_turn_vs) {
			v->vkDestroyShaderModule(v->dev, v->fx_turn_vs, NULL);
		}
		fx_free(v);
		screen_fx_free(v);
		if (v->blit_vs) {
			v->vkDestroyShaderModule(v->dev, v->blit_vs, NULL);
		}
		if (v->lsampler) {
			v->vkDestroySampler(v->dev, v->lsampler, NULL);
		}
		image_free(v, &v->atlas_index); image_free(v, &v->atlas_pal); image_free(v, &v->dummy_u8); image_free(v, &v->dummy_rgba);
		buffer_free(v, &v->rbuf);
		buffer_free(v, &v->mbuf);
		for (int f = 0; f < 2; f++) {   /* each frame's own */
			buffer_free(v, &v->vbuf); buffer_free(v, &v->ibuf); buffer_free(v, &v->obuf);
			for (int k = 0; k < 3; k++) {
				buffer_free(v, &v->mubo[k]);
			}
			buffer_free(v, &v->svbuf); buffer_free(v, &v->sibuf); buffer_free(v, &v->fvbuf); buffer_free(v, &v->fibuf);
			buffer_free(v, &v->stage); buffer_free(v, &v->gubo);
			if (v->fence) {
				v->vkDestroyFence(v->dev, v->fence, NULL);
			}
			if (v->pfence) {
				v->vkDestroyFence(v->dev, v->pfence, NULL);
			}
			if (v->acquired) {
				v->vkDestroySemaphore(v->dev, v->acquired, NULL);
			}
			if (f == 0) {
				v->up_count = 0; frame_next(v);
			}
		}
		for (int a = 0; a < PIPE_TEXTURES; a++) {
			for (int b = 0; b < 2; b++) {
				for (int c = 0; c < 6; c++) {
					if (v->mpipes[a][b][c]) {
						v->vkDestroyPipeline(v->dev, v->mpipes[a][b][c], NULL);
					}
				}
			}
		}
		if (v->mesh_vs) {
			v->vkDestroyShaderModule(v->dev, v->mesh_vs, NULL);
		}
		if (v->hull_pipe) {
			v->vkDestroyPipeline(v->dev, v->hull_pipe, NULL);
		}
		if (v->mesh_hull_vs) {
			v->vkDestroyShaderModule(v->dev, v->mesh_hull_vs, NULL);
		}
		if (v->hull_fs) {
			v->vkDestroyShaderModule(v->dev, v->hull_fs, NULL);
		}
		for (int a = 0; a < 4; a++) {
			for (int b = 0; b < 6; b++) {
				if (v->spipes[a][b]) {
					v->vkDestroyPipeline(v->dev, v->spipes[a][b], NULL);
				}
			}
		}
		for (int a = 0; a < PIPE_TEXTURES; a++) {
			for (int b = 0; b < 2; b++) {
				for (int c = 0; c < 6; c++) {
					if (v->pipes[a][b][c]) {
						v->vkDestroyPipeline(v->dev, v->pipes[a][b][c], NULL);
					}
				}
			}
		}
		if (v->vs) {
			v->vkDestroyShaderModule(v->dev, v->vs, NULL);
		}
		if (v->fs) {
			v->vkDestroyShaderModule(v->dev, v->fs, NULL);
		}
		if (v->layout) {
			v->vkDestroyPipelineLayout(v->dev, v->layout, NULL);
		}
		if (v->fx_layout) {
			v->vkDestroyPipelineLayout(v->dev, v->fx_layout, NULL);
		}
		if (v->fxb_pool) {
			v->vkDestroyDescriptorPool(v->dev, v->fxb_pool, NULL);
		}
		if (v->fxb_set_layout) {
			v->vkDestroyDescriptorSetLayout(v->dev, v->fxb_set_layout, NULL);
		}
		if (v->dpool) {
			v->vkDestroyDescriptorPool(v->dev, v->dpool, NULL);
		}
		if (v->set_layout) {
			v->vkDestroyDescriptorSetLayout(v->dev, v->set_layout, NULL);
		}
		if (v->mesh_set_layout) {
			v->vkDestroyDescriptorSetLayout(v->dev, v->mesh_set_layout, NULL);
		}
		if (v->g_set_layout) {
			v->vkDestroyDescriptorSetLayout(v->dev, v->g_set_layout, NULL);
		}
		if (v->sampler) {
			v->vkDestroySampler(v->dev, v->sampler, NULL);
		}
		if (v->ufence) {
			v->vkDestroyFence(v->dev, v->ufence, NULL);
		}
		for (int i = 0; i < 8; i++) {
			if (v->rendered[i]) {
				v->vkDestroySemaphore(v->dev, v->rendered[i], NULL);
			}
		}
		if (v->pool) {
			v->vkDestroyCommandPool(v->dev, v->pool, NULL);
		}
		v->vkDestroyDevice(v->dev, NULL);
	}
	if (v->surface && v->vkDestroySurfaceKHR) {
		v->vkDestroySurfaceKHR(v->inst, v->surface, NULL);
	}
	if (v->inst && v->vkDestroyInstance) {
		v->vkDestroyInstance(v->inst, NULL);
	}
	bust_free(v->tex); bust_free(v->gpu.atlas.packer.shelf); bust_free(v->ups);
	bust_gpu_store_free(&v->gpu.store);
	bust_gpu_frame_free(&v->gpu.f);
	bust_gpu_stream_free(&v->bake_st);
	bust_free(v);
}

void bust_vk_resize(bust_vk *const v, int width, int height)
{
	if (!v || width <= 0 || height <= 0 || (width == v->gpu.f.w && height == v->gpu.f.h)) {
		return;
	}
	if (v->image_max > 0 && (width > v->image_max || height > v->image_max)) {
		return;   /* the target that is stays */
	}
	make_target(v, width, height);
}

/* The store's views left (bust_gpu_store_stop): the pipelines that draw from them are gone or are another mode's now. */
static void store_stop(bust_vk *const v)
{
	if (bust_gpu_store_stop(&v->gpu.store)) {
		v->gpu.atlas.layout++;
	}
}

void bust_vk_set_ps1_colour(bust_vk *const v, bool const on)
{
	if (v && v->ps1_colour != on) {
		v->ps1_colour = on;
		store_stop(v);
	}
}
void bust_vk_set_late(bust_vk *const v, bool const late)
{
	if (v) {
		v->late = late;
	}
}
void bust_vk_set_dither(bust_vk *const v, bool const on)
{
	if (v) {
		v->no_dither = !on;
	}
}

/* ── textures (gfx_gl.c's atlas, item for item) ────────────────────────────────────────────────────────────── */

/* The atlas's sets made again (one of their images changed): the index planes, the palettes and the store as the direct
 * texture; and the same without the store, for the pass that draws into it (store_record). */
/* The store's image that a larger one replaced and its set, freed: the frames that read them are drawn. */
static void store_old_free(bust_vk *const v)
{
	if (v->store_old_set) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->store_old_set); v->store_old_set = VK_NULL_HANDLE;
	}
	image_free(v, &v->store_old);
	v->store_old_frames = 0;
}

static void atlas_sets_make(bust_vk *const v)
{
	if (v->atlas_set) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->atlas_set);
	}
	if (v->store_src_set) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->store_src_set);
	}
	v->atlas_set = set_make(v, &v->atlas_index, &v->atlas_pal, v->store.image ? &v->store : NULL);
	v->store_src_set = v->gpu.store.on ? set_make(v, &v->atlas_index, &v->atlas_pal, NULL) : VK_NULL_HANDLE;
}

bool bust_vk_store_on(bust_vk const *const v) { return v && v->gpu.store.on; }

void bust_vk_set_store(bust_vk *const v, bool on)
{
	if (!v || !v->store_pipe) {
		return;
	}
	char const *const e = getenv("BUST_VK_STORE");
	if (e && *e) {
		on = e[0] != '0';
	}
	bust_gpu_store *const s = &v->gpu.store;
	if (on == s->on) {
		return;
	}
	if (on) {
		s->on = true;
		s->max_w = v->image_max < 4096 ? v->image_max : 4096;
		s->max_h = v->image_max < 2048 ? v->image_max : 2048;
		s->w = s->h = 0;
		s->reset = s->fresh = true;
		s->reset_at = s->frame + BUST_GPU_STORE_QUIET;
	} else {
		store_stop(v);
		bust_gpu_store_clear(s);
		s->on = false;
		wait_all(v);   /* the last frames read the image */
		image_free(v, &v->store);
		store_old_free(v);
	}
	v->gpu.f.store = on ? s : NULL;
	atlas_sets_make(v);
}

/* The ring's texels that repeat those of the rectangle x, y, w, h of e's plane in the atlas (the plane's texels, `part`
 * the rectangle's with rows `stride` apart), written beside it (gpu_draw.h BUST_GPU_RING). */
static void atlas_ring(bust_vk *const v, vk_tex const *const e, int const x, int const y, int const w, int const h, u8 const *const part, int const stride)
{
	int const s = e->at.scale > 1 ? e->at.scale : 1;
	bust_gpu_ring_part ring[8];
	int const n = bust_gpu_ring_parts(e->at.w * s, e->at.h * s, x, y, w, h, ring);
	for (int i = 0; i < n; i++) {
		image_upload(v, &v->atlas_index, e->at.ax + ring[i].dx, e->at.ay + ring[i].dy, ring[i].w, ring[i].h,
			part + (size_t)ring[i].sy * (size_t)stride + (size_t)ring[i].sx, 1, stride);
	}
}

/* The plane, scaled where the texture is (bust_gpu_plane), and the palette rows into the atlas at the texture's place. */
static void atlas_write(bust_vk *const v, vk_tex const *const e, bust_texture const *const t, u8 const *const pal)
{
	bool owned;
	u8 const *const plane = bust_gpu_plane(&e->at, t, &owned);
	int const s = e->at.scale > 1 ? e->at.scale : 1;
	if (plane) {
		image_upload(v, &v->atlas_index, e->at.ax, e->at.ay, e->at.w * s, e->at.h * s, plane, 1, e->at.w * s);
		atlas_ring(v, e, 0, 0, e->at.w * s, e->at.h * s, plane, e->at.w * s);
	}
	if (owned) {
		bust_free((void *)plane);
	}
	if (e->at.rows > 0 && pal) {
		image_upload(v, &v->atlas_pal, 0, e->at.pbase, 256, e->at.rows, pal, 4, 256);
	}
}

static void atlas_reserve_flat(bust_vk *const v)
{
	static u8 const zero = 0;
	u8 row[256 * 4];
	if (!bust_gpu_frame_flat_place(&v->gpu.f, &v->gpu.atlas, row)) {
		return;
	}
	image_upload(v, &v->atlas_index, v->gpu.f.flat_tex[0], v->gpu.f.flat_tex[1], 1, 1, &zero, 1, 1);
	image_upload(v, &v->atlas_pal, 0, v->gpu.f.flat_pal[0], 256, 1, row, 4, 256);
}

/* e's palette rows as they go up (`pal`: 256 RGBA entries a row): the store is told the rows whose entries changed since
 * the last time (bust_gpu_store_row), by a hash kept of each; the views of its other rows stay as they are. */
static void store_palette(bust_vk *const v, vk_tex *const e, u32 const id, u8 const *const pal)
{
	if (!v->gpu.store.on || !pal || e->at.rows <= 0) {
		return;
	}
	if (e->pal_hashed != e->at.rows) {
		u32 *const n = bust_realloc(e->pal_hash, (size_t)e->at.rows * sizeof *n);
		if (!n) {
			e->pal_hashed = 0;
			bust_gpu_store_written(&v->gpu.store, id);
			return;
		}
		e->pal_hash = n;
		e->pal_hashed = 0;
	}
	for (int r = 0; r < e->at.rows; r++) {
		u32 h = 2166136261u;   /* FNV-1a */
		for (int i = 0; i < 256 * 4; i++) {
			h = (h ^ pal[r * 256 * 4 + i]) * 16777619u;
		}
		if (r >= e->pal_hashed || h != e->pal_hash[r]) {
			e->pal_hash[r] = h;
			bust_gpu_store_row(&v->gpu.store, id, r);
		}
	}
	e->pal_hashed = e->at.rows;
}

static void tex_release(bust_vk *v, vk_tex *const e)
{
	bust_gpu_store_drop(&v->gpu.store, (u32)(e - v->tex) + 1);
	bust_free(e->pal_hash);
	bust_texels_free(&e->at.tk);
	if (e->index.image || e->pal.image || e->direct.image) {
		flush_uploads(v);   /* no copy may wait for an image that goes */
	}
	if (e->set) {
		wait_all(v); v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &e->set);
	}
	if (e->index.image || e->pal.image || e->direct.image) {
		wait_all(v);
	}
	image_free(v, &e->index);
	image_free(v, &e->pal);
	image_free(v, &e->direct);
	if (e->at.atlas) {
		v->gpu.atlas.lost += (long)e->at.w * e->at.h * (e->at.scale > 1 ? e->at.scale * e->at.scale : 1);
	}
	memset(e, 0, sizeof *e);
}

void bust_vk_texture(bust_vk *v, u32 const id, bust_texture const *const t)
{
	if (!v || id == 0) {
		return;
	}
	if (id > v->gpu.tex_cap) {
		if (!t) {
			return;
		}
		u32 cap = v->gpu.tex_cap ? v->gpu.tex_cap : 16;
		while (cap < id) {
			cap *= 2;
		}
		vk_tex *n = bust_realloc(v->tex, cap * sizeof(vk_tex));
		if (!n) {
			return;
		}
		memset(n + v->gpu.tex_cap, 0, (cap - v->gpu.tex_cap) * sizeof(vk_tex));
		v->tex = n;
		v->gpu.tex = n;
		v->gpu.tex_size = sizeof(vk_tex);
		v->gpu.tex_cap = cap;
	}
	vk_tex *const e = &v->tex[id - 1];
	if (t && bust_gpu_tex_in_place(&e->at, t)) {
		int const filter = bust_gpu_filtered(&v->gpu, t);
		if (e->at.rows != (int)t->clut_count || e->at.filter != filter) {
			v->gpu.atlas.layout++;
		}
		e->at.filter = filter;
		e->at.rows = (int)t->clut_count;
		u8 *const pal = e->at.rows > 0 ? bust_gpu_palette_rgba(t) : NULL;
		atlas_write(v, e, t, pal);
		store_palette(v, e, id, pal);
		bust_free(pal);
		bust_gpu_tex_keep(&v->gpu.atlas, &e->at, t, 0, 0, e->at.w, e->at.h, true);
		bust_gpu_store_written(&v->gpu.store, id);
		return;
	}
	/* a repack brings the texture as it is: a direct one stays where it is, and an indexed one keeps what is known of
	 * its texels (working that out is the largest part of an upload) */
	bust_texels kept;
	bool keep = false;
	if (v->gpu.atlas.repacking && t && e->at.mode && bust_gpu_tex_same_size(&e->at, t)) {
		if (e->at.mode == 2 && t->direct) {
			return;
		}
		/* a scaled one's: kept while they are its own texels' and its stand-in is what comes again; its plane's kinds are
		 * read from the plane, whose cells the back end did not all hold yet */
		if (bust_gpu_tex_same_rows(&e->at, t) && !e->at.tk.scaled && !(bust_gpu_scale_of(t) > 1 && t->real)) {
			kept = e->at.tk; memset(&e->at.tk, 0, sizeof e->at.tk); keep = true;
		}
	}
	v->gpu.atlas.layout++;   /* its place, its palette or its kind changes */
	tex_release(v, e);
	if (!t || t->w == 0 || t->h == 0) {
		return;
	}
	e->at.w = (int)t->w;
	e->at.h = (int)t->h;
	e->at.scale = 1;
	if (t->direct) {
		e->at.mode = 2;
		u8 *const px = bust_gpu_direct_rgba(t);
		if (!px || !image_make(v, &e->direct, VK_FORMAT_R8G8B8A8_UNORM, e->at.w, e->at.h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
				VK_IMAGE_ASPECT_COLOR_BIT)) {
			bust_free(px); e->at.mode = 0; return;
		}
		image_upload(v, &e->direct, 0, 0, e->at.w, e->at.h, px, 4, e->at.w);
		bust_free(px);
		e->set = set_make(v, NULL, NULL, &e->direct);
		bust_gpu_tex_keep(&v->gpu.atlas, &e->at, t, 0, 0, e->at.w, e->at.h, false);
		return;
	}
	e->at.mode = 1;
	bust_gpu_store_written(&v->gpu.store, id);
	e->at.rows = (int)t->clut_count;
	e->at.scale = bust_gpu_scale_of(t);
	e->at.filter = bust_gpu_filtered(&v->gpu, t);
	u8 *const pal = e->at.rows > 0 ? bust_gpu_palette_rgba(t) : NULL;
	if (e->at.rows > 0 && !pal) {
		e->at.mode = 0;
		if (keep) {
			bust_texels_free(&kept);
		}
		return;
	}
	if (bust_gpu_atlas_put(&v->gpu.atlas, &e->at)) {
		atlas_write(v, e, t, pal);
		store_palette(v, e, id, pal);
	} else {
		int const s = e->at.scale;
		if (image_make(v, &e->index, VK_FORMAT_R8_UINT, e->at.w * s, e->at.h * s, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
			bool owned;
			u8 const *const plane = bust_gpu_plane(&e->at, t, &owned);
			if (plane) {
				image_upload(v, &e->index, 0, 0, e->at.w * s, e->at.h * s, plane, 1, e->at.w * s);
			}
			if (owned) {
				bust_free((void *)plane);
			}
		}
		if (pal && image_make(v, &e->pal, VK_FORMAT_R8G8B8A8_UNORM, 256, e->at.rows, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				VK_IMAGE_ASPECT_COLOR_BIT)) {
			image_upload(v, &e->pal, 0, 0, 256, e->at.rows, pal, 4, 256);
		}
		e->set = set_make(v, &e->index, pal ? &e->pal : NULL, NULL);
	}
	bust_free(pal);
	if (keep) {
		e->at.tk = kept; return;
	}
	bust_gpu_tex_keep(&v->gpu.atlas, &e->at, t, 0, 0, e->at.w, e->at.h, true);
}

bool bust_vk_texture_palette(bust_vk *v, u32 const id, bust_texture const *const t)
{
	if (!v || !t || id == 0 || id > v->gpu.tex_cap) {
		return false;
	}
	vk_tex *const e = &v->tex[id - 1];
	if (!bust_gpu_tex_same_rows(&e->at, t) || e->at.rows <= 0) {
		return false;
	}
	if (!e->at.atlas && !e->pal.image) {
		return false;
	}
	/* entries that change kind need the plane again, which the whole upload has (the caller's next step) */
	if (!bust_texels_palette_keeps(&e->at.tk, t, e->at.rows)) {
		return false;
	}
	u8 *const pal = bust_gpu_palette_rgba(t);
	if (!pal) {
		return false;
	}
	image_upload(v, e->at.atlas ? &v->atlas_pal : &e->pal, 0, e->at.atlas ? e->at.pbase : 0, 256, e->at.rows, pal, 4, 256);
	store_palette(v, e, id, pal);
	bust_free(pal);
	bust_texels_palette(&e->at.tk, t, e->at.rows, &v->gpu.atlas.texels_count);
	return true;
}

/* A texture's plane back from its image, as it was given (gfx_gl.c's bust_gl_texture_read): the copies still waiting go
 * first, then one copy into the read buffer. */
bool bust_vk_texture_read(bust_vk *v, u32 const id, u8 *const out)
{
	if (!v || !out || id == 0 || id > v->gpu.tex_cap) {
		return false;
	}
	vk_tex const *const e = &v->tex[id - 1];
	if ((e->at.mode != 1 && e->at.mode != 2) || e->at.scale > 1) {
		return false;   /* a scaled plane is not the texture's (gfx.c keeps those in memory) */
	}
	vk_image const *const im = e->at.mode == 2 ? &e->direct : e->at.atlas ? &v->atlas_index : &e->index;
	int const x = e->at.mode == 1 && e->at.atlas ? e->at.ax : 0, y = e->at.mode == 1 && e->at.atlas ? e->at.ay : 0;
	if (!im->image) {
		return false;
	}
	flush_uploads(v);
	size_t const n = (size_t)e->at.w * e->at.h;
	VkDeviceSize const bytes = (VkDeviceSize)n * (e->at.mode == 2 ? 4 : 1);
	if (v->rbuf.size < bytes) {
		buffer_free(v, &v->rbuf);
		if (!buffer_make_for(v, &v->rbuf, bytes < 65536 ? 65536 : bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) {
			return false;
		}
	}
	VkCommandBuffer const c = one_begin(v);
	barrier(v, c);
	VkBufferImageCopy const rg = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { x, y, 0 }, { (u32)e->at.w, (u32)e->at.h, 1 } };
	v->vkCmdCopyImageToBuffer(c, im->image, VK_IMAGE_LAYOUT_GENERAL, v->rbuf.buf, 1, &rg);
	barrier(v, c);
	one_end(v);
	memcpy(out, v->rbuf.map, (size_t)bytes);
	if (e->at.mode == 2) {
		bust_gpu_direct_alpha_back(out, n);
	}
	return true;
}

void bust_vk_texture_rect(bust_vk *v, u32 const id, bust_texture const *const t, int x, int y, int w, int h)
{
	if (!v || !t || id == 0 || id > v->gpu.tex_cap || w <= 0 || h <= 0) {
		return;
	}
	vk_tex *const e = &v->tex[id - 1];
	if (!bust_gpu_tex_rect_ok(&e->at, t, x, y, w, h)) {
		bust_vk_texture(v, id, t);
		return;
	}
	vk_image const *const im = e->at.atlas ? &v->atlas_index : &e->index;
	int const ox = e->at.atlas ? e->at.ax : 0, oy = e->at.atlas ? e->at.ay : 0;
	bust_gpu_store_rect(&v->gpu.store, &e->at, id, x, y, w, h);
	if (e->at.scale > 1) {   /* the rectangle of the scaled plane */
		int const s = e->at.scale;
		int rx = x, ry = y, rw = w, rh = h, stride;
		bool owned;
		u8 const *const part = bust_gpu_scaled_part(t, s, rx, ry, rw, rh, &stride, &owned);
		if (part) {
			image_upload(v, im, ox + rx * s, oy + ry * s, rw * s, rh * s, part, 1, stride);
			if (e->at.atlas) {
				atlas_ring(v, e, rx * s, ry * s, rw * s, rh * s, part, stride);
			}
		}
		if (owned) {
			bust_free((void *)part);
		}
	} else {
		image_upload(v, im, ox + x, oy + y, w, h, t->index + (size_t)y * t->w + (size_t)x, 1, (int)t->w);
		if (e->at.atlas) {
			atlas_ring(v, e, x, y, w, h, t->index + (size_t)y * t->w + (size_t)x, (int)t->w);
		}
	}
	bust_gpu_tex_keep(&v->gpu.atlas, &e->at, t, x, y, w, h, false);
}

void bust_vk_atlas_clear(bust_vk *v)
{
	if (!v) {
		return;
	}
	if (v->gpu.atlas.grow || v->gpu.atlas.pal_grow) {   /* more rows: a larger image in the old one's place, and the set that names it; without the memory it stays as it is */
		int const ah = bust_gpu_atlas_next_h(&v->gpu.atlas), ph = bust_gpu_atlas_next_pal_h(&v->gpu.atlas);
		flush_uploads(v);   /* no copy may wait for an image that goes */
		wait_all(v);
		vk_image ni = v->atlas_index, np = v->atlas_pal;
		bool ok = true;
		if (v->gpu.atlas.grow) {
			ok = image_make(v, &ni, VK_FORMAT_R8_UINT, v->gpu.atlas.w, ah, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
		}
		if (ok && v->gpu.atlas.pal_grow) {
			ok = image_make(v, &np, VK_FORMAT_R8G8B8A8_UNORM, 256, ph, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
			if (!ok && v->gpu.atlas.grow) {
				image_free(v, &ni);
			}
		}
		if (ok) {
			if (v->gpu.atlas.grow) {
				image_free(v, &v->atlas_index); v->atlas_index = ni; v->gpu.atlas.h = ah;
			}
			if (v->gpu.atlas.pal_grow) {
				image_free(v, &v->atlas_pal); v->atlas_pal = np; v->gpu.atlas.pal_h = ph;
			}
			atlas_sets_make(v);
		}
	}
	bust_gpu_atlas_empty(&v->gpu.atlas);
	bust_gpu_store_clear(&v->gpu.store);
	for (u32 i = 0; i < v->gpu.tex_cap; i++) {
		v->tex[i].at.atlas = false;
	}
	atlas_reserve_flat(v);
}

void bust_vk_frame_used(bust_vk *const v)
{
	if (v) {
		v->frame_want = true;
	}
}

/* ── a frame's polygons ────────────────────────────────────────────────────────────────────────────────────── */

bust_gpu *bust_vk_base(bust_vk *const v) { return &v->gpu; }

/* The colour target's format: 16 bits (R5G6B5) where the frame is asked for so, the device draws into such an image and
 * nothing reads the target's alpha: a shader effect marks the scene's parts in it; without one every pixel's alpha is 1,
 * which is what a 16-bit image gives a polygon that shows the last frame. */
static VkFormat target_want(bust_vk const *const v)
{
	return v->frame16 && v->frame16_ok && !bust_vk_effect_on(v) ? VK_FORMAT_R5G6B5_UNORM_PACK16 : VK_FORMAT_R8G8B8A8_UNORM;
}

/* The target and the scene's pipelines in the format wanted: made again when it is another (a frame's start, a round's
 * load). The pipelines of the old format go; the frame's are made at their first draw, the meshes' by the next load. */
static void target_sync(bust_vk *const v)
{
	VkFormat const want = target_want(v);
	if (want == v->target_format) {
		return;
	}
	bust_vk_warm_wait(v);   /* the threads' pipelines are of the old format */
	wait_all(v);
	store_stop(v);          /* no view is ready before the store's pipelines are made again */
	for (int a = 0; a < PIPE_TEXTURES; a++) {
		for (int b = 0; b < 2; b++) {
			for (int c = 0; c < 6; c++) {
				VkPipeline *const slot[4] = { &v->pipes[a][b][c], &v->mpipes[a][b][c], &v->fxpipes[a][b][c], &v->mfxpipes[a][b][c] };
				for (int k = 0; k < 4; k++) {
					if (*slot[k]) {
						v->vkDestroyPipeline(v->dev, *slot[k], NULL); *slot[k] = VK_NULL_HANDLE;
					}
				}
			}
		}
	}
	if (v->hull_pipe) {
		v->vkDestroyPipeline(v->dev, v->hull_pipe, NULL); v->hull_pipe = VK_NULL_HANDLE;
	}
	v->target_format = want;
	if (v->color.image && !make_target(v, v->gpu.f.w, v->gpu.f.h) && want != VK_FORMAT_R8G8B8A8_UNORM) {
		v->frame16_ok = false;   /* no such image after all: the 24-bit target again */
		v->target_format = VK_FORMAT_R8G8B8A8_UNORM;
		make_target(v, v->gpu.f.w, v->gpu.f.h);
	}
}

void bust_vk_set_frame16(bust_vk *const v, bool const on)
{
	if (v) {
		v->frame16 = on;
	}
}

bool bust_vk_frame16(bust_vk const *const v) { return v && v->target_format == VK_FORMAT_R5G6B5_UNORM_PACK16; }

void bust_vk_begin(bust_vk *const v, u32 const clear_color)
{
	if (!v) {
		return;
	}
	if (v->slot_used) {
		frame_next(v);   /* the frame before last is waited for; the last one draws while this one is made */
	}
	target_sync(v);
	/* a frame's start hands this frame the set of the frame before last, drawn by then, or leaves the set where it is,
	 * and the frame's end then waits for the last frame: after two starts every frame older than the last is drawn */
	if (v->store_old_frames && --v->store_old_frames == 0) {
		store_old_free(v);
	}
	v->submitted = false;
	bust_gpu_frame_begin(&v->gpu.f, clear_color);
}

/* The flat layer's lists and the kept ones (bust_vk_flat_bake_later) change places. */
static void swap_bake(bust_vk *const v) { bust_gpu_stream_swap(&v->gpu.f.flat_st, &v->bake_st); }   /* the flat layer with the last frame's kept one */

/* A frame's list into a mapped buffer. A list never filled has no memory yet (a frame of no polygon, an order with no
 * blended face): its pointer is null and its length nothing, which memcpy may not be given. */
static void list_copy(void *const to, void const *const from, size_t const bytes)
{
	if (bytes) {
		memcpy(to, from, bytes);
	}
}

/* The vertex and index buffers at least this large (made again, larger, when the frame's lists outgrow them). */
static bool buffers_fit(bust_vk *const v, VkDeviceSize const vbytes, VkDeviceSize const ibytes)
{
	if (v->vbuf.size < vbytes) {
		buffer_free(v, &v->vbuf);
		if (!buffer_make(v, &v->vbuf, vbytes * 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) {
			return false;
		}
	}
	if (v->ibuf.size < ibytes) {
		buffer_free(v, &v->ibuf);
		if (!buffer_make(v, &v->ibuf, ibytes * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
			return false;
		}
	}
	return true;
}

/* The meshes' records and the frame's blocks gfx.c handed over, into their buffers. */
static void mesh_flush(bust_vk *const v)
{
	if (v->mesh_v && v->mesh_total > 0) {
		wait_frames(v);   /* the records are both frames' */
		VkDeviceSize const need = (VkDeviceSize)v->mesh_total * sizeof(bust_mesh_rec);
		if (v->mbuf.size < need) {   /* a larger buffer: every face again, and the set's binding */
			buffer_free(v, &v->mbuf);
			if (buffer_make(v, &v->mbuf, need + need / 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
				v->mesh_first = 0;
				v->mesh_count = v->mesh_total;
				VkDescriptorBufferInfo const bi = { v->mbuf.buf, 0, VK_WHOLE_SIZE };
				VkWriteDescriptorSet const w[2] = {
					{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, v->mesh_set, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL },
					{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, v->other.mesh_set, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi, NULL } };
				v->vkUpdateDescriptorSets(v->dev, 2, w, 0, NULL);
			}
		}
		if (v->mbuf.map) {
			memcpy((u8 *)v->mbuf.map + (size_t)v->mesh_first * sizeof(bust_mesh_rec), v->mesh_v + v->mesh_first,
				(size_t)v->mesh_count * sizeof(bust_mesh_rec));
		}
		v->mesh_v = NULL;
	}
	if (v->mbuf.buf) {   /* the corners' depths in an ordered frame: four floats a face the buffer holds */
		VkDeviceSize const need = v->mbuf.size / sizeof(bust_mesh_rec) * 4 * sizeof(f32);
		if (v->obuf.size < need) {
			buffer_free(v, &v->obuf);
			buffer_make(v, &v->obuf, need, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
		}
		if (v->obuf.map && v->gpu.f.morder_hi > v->gpu.f.morder_lo && (VkDeviceSize)v->gpu.f.morder_hi * sizeof(f32) <= v->obuf.size) {
			memcpy((u8 *)v->obuf.map + (size_t)v->gpu.f.morder_lo * sizeof(f32), v->gpu.f.morder + v->gpu.f.morder_lo, (size_t)(v->gpu.f.morder_hi - v->gpu.f.morder_lo) * sizeof(f32));
		}
	}
	if (v->mesh_block[0]) {
		memcpy(v->mubo[0].map, v->mesh_block[0], BUST_MESH_NODES_MAX * 48);
		memcpy(v->mubo[1].map, v->mesh_block[1], BUST_MESH_NODES_MAX * 48);
		memcpy(v->mubo[2].map, v->mesh_block[2], BUST_MESH_MAX * 64);
		memcpy((u8 *)v->mubo[2].map + BUST_MESH_MAX * 64, v->mesh_block[3], BUST_MESH_MAX * 48);
		v->mesh_block[0] = NULL;
	}
}

/* The game's state into this frame's block and its set bound as set 2 of `layout` (the scene's, or the effects' after
 * their set 1: sets 0 and 2 are alike in both, set 1 differs, so a set 2 bound under one layout is undone by a set 1
 * bound under the other). The pipelines without a shader effect leave it unused. */
static void fx_game_bind(bust_vk *const v, VkCommandBuffer const c, VkPipelineLayout const layout)
{
	if (!v->gubo.map) {
		return;
	}
	fx_game g;
	memset(&g, 0, sizeof g);
	for (int k = 0; k < BUST_VK_FX_STATE; k++) {
		g.state[k][0] = v->fx_state[k];
	}
	memcpy(v->gubo.map, &g, sizeof g);
	v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &v->gset, 0, NULL);
}

/* gfx_gl.c's draw_batches: the batches of [b0, b1) into the open rendering. depth_test 0 none, 1 less, 2 the dancers'. */
static void draw_batches_in(bust_vk *v, VkCommandBuffer c, int b0, int b1, int depth_test, bool screen, f32 sw, f32 sh);
static void draw_batches(bust_vk *const v, VkCommandBuffer const c, int const b0, int const b1, int const depth_test) { draw_batches_in(v, c, b0, b1, depth_test, false, (f32)v->gpu.f.w, (f32)v->gpu.f.h); }

static VkCompareOp compare_op(bust_gpu_compare const c) { return c == BUST_GPU_ALWAYS ? VK_COMPARE_OP_ALWAYS : c == BUST_GPU_LEQUAL ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS; }

/* The descriptor set of the textures a batch's vertices address (the atlas's, one texture's own, the last frame's) and whether
 * it is a direct one; none when the texture is gone. */
static VkDescriptorSet batch_set(bust_vk const *const v, bust_gpu_batch const *const b, int *const direct)
{
	*direct = b->tex == BUST_GFX_FRAME_TEXTURE;
	if (*direct) {
		return v->frame_set;
	}
	if (b->tex == BUST_GPU_ATLAS) {
		return v->atlas_set;
	}
	vk_tex const *const t = b->tex && b->tex <= v->gpu.tex_cap ? &v->tex[b->tex - 1] : NULL;
	if (!t || !t->at.mode) {
		return VK_NULL_HANDLE;
	}
	*direct = t->at.mode == 2;
	return !*direct && t->at.atlas ? v->atlas_set : t->set;
}

static void draw_batches_in(bust_vk *const v, VkCommandBuffer const c, int const b0, int const b1, int const depth_test, bool const screen, f32 const sw, f32 const sh)
{
	push_consts pc;
	memset(&pc, 0, sizeof pc);
	pc.size[0] = sw; pc.size[1] = sh;
	pc.dither = v->no_dither ? 0 : 1;
	pc.turns = v->draw_turns;
	pc.src_size[0] = v->draw_nudge[0]; pc.src_size[1] = v->draw_nudge[1];
	pc.fx_time = v->fx_time;
	memcpy(pc.fx_p, v->fx_param, sizeof pc.fx_p);
	pc.ordered = depth_test == 3 ? 2 : 0;
	fx_game_bind(v, c, v->layout);   /* the scene's depth: the meshes' corners a step nearer (mesh.vert ORDERED 2) */
	v->vkCmdSetDepthTestEnable(c, depth_test ? VK_TRUE : VK_FALSE);
	v->vkCmdSetDepthWriteEnable(c, depth_test ? VK_TRUE : VK_FALSE);
	bust_gpu_compare last_compare = depth_test == 1 ? BUST_GPU_LEQUAL : BUST_GPU_LESS;
	v->vkCmdSetDepthCompareOp(c, compare_op(last_compare));
	v->vkCmdSetStencilTestEnable(c, VK_FALSE);
	v->vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_NOT_EQUAL);
	v->vkCmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
	v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
	v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, 1);
	int last_mask = -1, last_far = depth_test == 2 ? -1 : 0, last_write = 1;
	int pushed_pass = -1;   /* the push constants as last sent: they outlive a pipeline change (one layout) */
	f32 last_k = 0.5f;   /* rendering_begin's */
	VkPipeline bound = VK_NULL_HANDLE;
	VkDescriptorSet bound_set = VK_NULL_HANDLE;
	int cur_src = 0;
	bool blocks_bound = false;
	for (int i = b0; i < b1; i++) {
		bust_gpu_batch const *b = &v->gpu.f.st.batches[i];
		int const bl = b->blend & 0xff, mask = (b->blend & 0x100) != 0;
		if (b->src != cur_src) {   /* the vertices the indices address: the frame's polygons, or the meshes' own */
			if (b->src && (!v->mbuf.buf || !v->obuf.buf)) {
				continue;
			}
			cur_src = b->src;
			VkDeviceSize const zero = 0;
			v->vkCmdBindVertexBuffers(c, 0, 1, cur_src ? &v->obuf.buf : &v->vbuf.buf, &zero);
			if (cur_src && !blocks_bound) {
				v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 1, 1, &v->mesh_set, 0, NULL);
				blocks_bound = true;
			}
		}
		bust_gpu_depth const d = bust_gpu_batch_depth(depth_test, b->blend);
		if (d.compare != last_compare) {
			v->vkCmdSetDepthCompareOp(c, compare_op(d.compare)); last_compare = d.compare;
		}
		if (d.write != last_write) {
			v->vkCmdSetDepthWriteEnable(c, d.write ? VK_TRUE : VK_FALSE); last_write = d.write;
		}
		if (d.far_plane != last_far) {
			VkViewport const vp = { 0, 0, sw, sh, d.far_plane ? 1.0f : 0.0f, 1.0f };
			v->vkCmdSetViewport(c, 0, 1, &vp);
			last_far = d.far_plane;
		}
		if (mask != last_mask) {
			v->vkCmdSetStencilTestEnable(c, mask ? VK_TRUE : VK_FALSE); last_mask = mask;
		}
		if (b->blend & BUST_GPU_HULL) {   /* an outline's hull: the meshes' faces again by the hull's shaders, no texture */
			VkPipeline const pl = hull_pipeline(v);
			if (!pl) {
				continue;
			}
			if (pl != bound) {
				v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl); bound = pl;
			}
			if (pushed_pass < 0) {
				v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
				pushed_pass = pc.pass;
			}
			v->vkCmdDrawIndexed(c, (u32)b->count, 1, (u32)b->first, 0, 0);
			v->stat_draws++;
			v->stat_vertices += (u32)b->count;
			continue;
		}
		int direct;
		VkDescriptorSet const set = batch_set(v, b, &direct);
		if (!set) {
			continue;
		}
		if (set != bound_set) {
			v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &set, 0, NULL); bound_set = set;
		}
		int const ps1 = v->ps1_colour && !screen ? 1 : 0;
		/* a textured semi-transparent batch: the STP-clear texels opaque, then the STP-set ones blended */
		int const passes = b->mode && bl != BUST_BLEND_OPAQUE ? 2 : 1;
		for (int pass = 0; pass < passes; pass++) {
			int const pb = passes == 2 && pass == 0 ? BUST_BLEND_OPAQUE : bl;
			VkPipeline const pl = pipeline_for(v, direct ? 1 : b->blend & BUST_GPU_STORED ? PIPE_STORE : b->blend & BUST_GPU_INSIDE ? PIPE_INSIDE : 0, ps1, pb, passes == 2 ? b->blend & ~BUST_GPU_LETTER : b->blend, screen, b->src != 0);
			if (!pl) {
				continue;
			}
			if (pl != bound) {
				v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl); bound = pl;
			}
			if (depth_test == 3) {   /* a blended batch's first pass is an opaque one */
				bool const zw = bust_gpu_batch_depth(3, (b->blend & ~0xff) | pb).write;
				if (zw != last_write) {
					v->vkCmdSetDepthWriteEnable(c, zw ? VK_TRUE : VK_FALSE); last_write = zw;
				}
			}
			f32 const k = pb == BUST_BLEND_QUARTER ? 0.25f : 0.5f;   /* the constant colour: B + F / 4, or (B + F) / 2 */
			if (k != last_k) {
				float const kk[4] = { k, k, k, k }; v->vkCmdSetBlendConstants(c, kk); last_k = k;
			}
			pc.pass = passes == 2 ? pass + 1 : 0;
			if (pc.pass != pushed_pass) {
				v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
				pushed_pass = pc.pass;
			}
			v->vkCmdDrawIndexed(c, (u32)b->count, 1, (u32)b->first, 0, 0);
			v->stat_draws++;
			v->stat_vertices += (u32)b->count;
			v->stat_unwrapped += v->for_unwrapped;
			v->stat_stored += v->for_stored;
		}
	}
	if (last_far == 1) {
		VkViewport const vp = { 0, 0, sw, sh, 0.0f, 1.0f };
		v->vkCmdSetViewport(c, 0, 1, &vp);
	}
	if (cur_src) {   /* what follows in this rendering draws polygons */
		VkDeviceSize const zero = 0;
		v->vkCmdBindVertexBuffers(c, 0, 1, &v->vbuf.buf, &zero);
	}
}

/* An ordered frame's draws (gpu_draw.c order_frame), into the open rendering: the solid polygons with the depth test and write, by
 * the shader without the transparency test (first: on a tile-based GPU what they cover is then not shaded at all, theirs
 * or anyone's); the ones with a transparent texel the same way with the test; then the blended ones in the painter's
 * order against that depth, without writing it. The first two lists are drawn nearest first (bust_vk_end turned their
 * indices round; the batches are walked from the last): a GPU that tests the depth before it shades then shades little
 * that is hidden. Each polygon has a depth of its own, so a draw at the depth already there is the polygon's own: among
 * the unblended draws the first one wins (LESS: its second triangle, drawn first, over its first), and a blended one
 * passes over its own opaque texels (LESS_OR_EQUAL). The untextured solid polygons are a list of their own (`plain`),
 * drawn as the solid ones by the pipelines that read no texel (PIPE_FLAT), and so is every batch of untextured polygons
 * in the last list. The index buffer holds the four lists one after the other.
 * An ordered scene frame (the scene's depth: gpu_draw.c order_scene, scene_indices) has the same three lists and other
 * tests. The first two are the tested faces' opaque texels at their own depth (LESS_OR_EQUAL: each face a step nearer
 * than the one painted before it), each batch writing its wave into the stencil's low seven bits where it is drawn. The
 * third is every other polygon in the painter's order: drawn where the stencil's wave is under its own (painted after
 * the tested face that shows there), untested against the depth unless it is a tested one (0x200: not behind what shows),
 * writing neither; a masked one (the shadows) where no tested face shows and no masked one drew, marking the eighth bit;
 * a LATE one as the painter's draw paints it. */
static void draw_ordered(bust_vk *const v, VkCommandBuffer const c)
{
	bool const waves = v->gpu.f.order_state == 3;
	push_consts pc;
	memset(&pc, 0, sizeof pc);
	pc.size[0] = (f32)v->gpu.f.w; pc.size[1] = (f32)v->gpu.f.h;
	pc.dither = v->no_dither ? 0 : 1;
	pc.fx_time = v->fx_time;
	memcpy(pc.fx_p, v->fx_param, sizeof pc.fx_p);
	pc.ordered = waves ? 2 : 1;
	fx_game_bind(v, c, v->layout);
	v->vkCmdSetDepthTestEnable(c, VK_TRUE);
	v->vkCmdSetDepthWriteEnable(c, VK_TRUE);
	v->vkCmdSetDepthCompareOp(c, waves ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS);
	v->vkCmdSetStencilTestEnable(c, waves ? VK_TRUE : VK_FALSE);
	if (waves) {   /* the first two lists: the wave written where the face is drawn */
		v->vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS);
		v->vkCmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
		v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0x7f);
		v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
	} else {
		/* the mask: a masked polygon marks its pixels where a nearer polygon hides it too, as it does when painted first */
		v->vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_NOT_EQUAL);
		v->vkCmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
		v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
		v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, 1);
	}
	int last_ref = 0;
	bust_gpu_list const main_list = { v->gpu.f.st.idx, v->gpu.f.st.idx_count, v->gpu.f.st.idx_cap, v->gpu.f.st.batches, v->gpu.f.st.batch_count, v->gpu.f.st.batch_cap };
	bust_gpu_list const *const lists[4] = { &main_list, &v->gpu.f.plain, &v->gpu.f.cut, &v->gpu.f.blended };
	int const ps1 = v->ps1_colour ? 1 : 0;
	int pushed_pass = -1, cur_src = 0, last_mask = 0, first0 = 0;
	f32 last_k = 0.5f;
	VkPipeline bound = VK_NULL_HANDLE;
	VkDescriptorSet bound_set = VK_NULL_HANDLE;
	bool blocks_bound = false;
	for (int li = 0; li < 4; li++) {
		bust_gpu_list const *const l = lists[li];
		int const k = li < 2 ? 0 : li - 1;   /* the list's kind: 0 solid (the frame's own and `plain`), 1 cut, 2 blended */
		if (k == 2 && !waves) {
			v->vkCmdSetDepthWriteEnable(c, VK_FALSE);
			v->vkCmdSetDepthCompareOp(c, VK_COMPARE_OP_LESS_OR_EQUAL);
		}
		for (int n = 0; n < l->batch_count; n++) {
			bust_gpu_batch const *b = &l->batches[k < 2 ? l->batch_count - 1 - n : n];
			int const first = k < 2 ? l->idx_count - b->first - b->count : b->first;
			int const bl = b->blend & 0xff, mask = (b->blend & 0x100) != 0;
			if (b->src != cur_src) {
				if (b->src && (!v->mbuf.buf || !v->obuf.buf)) {
					continue;
				}
				cur_src = b->src;
				VkDeviceSize const zero[2] = { 0, 0 };
				v->vkCmdBindVertexBuffers(c, 0, 1, cur_src ? &v->obuf.buf : &v->vbuf.buf, zero);
				if (cur_src && !blocks_bound) {
					v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 1, 1, &v->mesh_set, 0, NULL);
					blocks_bound = true;
				}
			}
			if (!waves && mask != last_mask) {
				v->vkCmdSetStencilTestEnable(c, mask ? VK_TRUE : VK_FALSE); last_mask = mask;
			}
			bool const late = waves && (b->blend & BUST_GPU_LATE) != 0, zg = (b->blend & 0x200) != 0;
			if (waves && k < 2 && bust_gpu_wave(b->blend) != last_ref) {
				last_ref = bust_gpu_wave(b->blend);
				v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, (u32)last_ref);
			}
			if (waves && k == 2) {
				int const wave = bust_gpu_wave(b->blend);
				v->vkCmdSetDepthCompareOp(c, zg ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_ALWAYS);
				if (late) {
					v->vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS);
					v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, BUST_GPU_WAVE_LAST);
				} else if (mask && wave == 1) {   /* nothing tested shows here and no masked polygon drew: the stencil is 0 */
					v->vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_INVERT, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL);
					v->vkCmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0xff);
					v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0x80);
					v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
				} else {   /* over the tested faces painted before it: the stencil's wave is under its own */
					v->vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, mask ? VK_STENCIL_OP_INVERT : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP,
						VK_COMPARE_OP_GREATER);
					v->vkCmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, 0x7f);
					v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, mask ? 0x80 : 0);
					v->vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, (u32)wave);
				}
			}
			if (b->blend & BUST_GPU_HULL) {   /* an outline's hull: the meshes' faces again by the hull's shaders, no texture */
				VkPipeline const pl = hull_pipeline(v);
				if (!pl) {
					continue;
				}
				if (pl != bound) {
					v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl); bound = pl;
				}
				if (waves && k == 2) {
					v->vkCmdSetDepthWriteEnable(c, late ? VK_TRUE : VK_FALSE);
					v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, late ? 0x7f : 0);
				}
				if (pushed_pass < 0) {
					pc.pass = 0;
					v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
					pushed_pass = 0;
				}
				v->vkCmdDrawIndexed(c, (u32)b->count, 1, (u32)(first0 + first), 0, 0);
				v->stat_draws++;
				v->stat_vertices += (u32)b->count;
				continue;
			}
			int direct;
			VkDescriptorSet const set = batch_set(v, b, &direct);
			if (!set) {
				continue;
			}
			if (set != bound_set) {
				v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &set, 0, NULL); bound_set = set;
			}
			int p0, p1;
			bust_gpu_order_passes(b, k, &p0, &p1);
			for (int pass = p0; pass <= p1; pass++) {
				int const pb = k == 0 || (waves && pass != 2 && (b->blend & BUST_GPU_SOLID)) ? PIPE_SOLID : k == 1 || pass == 1 ? BUST_BLEND_OPAQUE : bl;
				/* a list's batch is of one mode, and 0 is the untextured polygons' */
				VkPipeline const pl = pipeline_for(v, li && !b->mode ? PIPE_FLAT : direct ? 1 : b->blend & BUST_GPU_STORED ? PIPE_STORE : b->blend & BUST_GPU_INSIDE ? PIPE_INSIDE : 0, ps1, pb, 0, false, b->src != 0);
				if (!pl) {
					continue;
				}
				if (waves && k == 2) {   /* a late tested polygon's opaque pass writes the depth and its wave, as the painter's draw does */
					bool const writes = late && (pb == PIPE_SOLID || pb == BUST_BLEND_OPAQUE);
					v->vkCmdSetDepthWriteEnable(c, writes ? VK_TRUE : VK_FALSE);
					if (late) {
						v->vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, writes ? 0x7f : 0);
					}
				}
				if (pl != bound) {
					v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl); bound = pl;
				}
				f32 const kk = pb == BUST_BLEND_QUARTER ? 0.25f : 0.5f;
				if (kk != last_k) {
					float const k4[4] = { kk, kk, kk, kk }; v->vkCmdSetBlendConstants(c, k4); last_k = kk;
				}
				pc.pass = pass;
				if (pass != pushed_pass) {
					v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
					pushed_pass = pass;
				}
				v->vkCmdDrawIndexed(c, (u32)b->count, 1, (u32)(first0 + first), 0, 0);
				v->stat_draws++;
				v->stat_vertices += (u32)b->count;
				v->stat_unwrapped += v->for_unwrapped;
			v->stat_stored += v->for_stored;
			}
		}
		first0 += l->idx_count;
	}
	if (cur_src) {
		VkDeviceSize const zero = 0;
		v->vkCmdBindVertexBuffers(c, 0, 1, &v->vbuf.buf, &zero);
	}
}
/* A rendering into the target: cleared (the scene's), or over what is there (the rectangles after it), in its rectangle
 * x, y, w, h (w <= 0: the whole target). `depth`: its draws read the depth or the stencil, cleared then; left as it is
 * otherwise (a tile-based GPU that leaves the tiles no draw reaches alone gives that up for a clear: every tile of the
 * target is then loaded and stored, 4.3 ms in place of 1 for a fifth of 2560 x 1440 on a phone). */
static void rendering_begin_in(bust_vk *const v, VkCommandBuffer const c, bool const clear, bool const depth, int x, int y, int w, int h)
{
	if (w <= 0 || h <= 0) {
		x = y = 0; w = v->gpu.f.w; h = v->gpu.f.h;
	}
	/* under a shade stage the alpha is the scene's mark (0.5 off the scene: fx_scene and fx_part 0 where nothing is drawn) */
	VkClearValue const cc = { .color = { { (f32)((v->gpu.f.clear_color >> 16) & 0xff) / 255.0f, (f32)((v->gpu.f.clear_color >> 8) & 0xff) / 255.0f,
		(f32)(v->gpu.f.clear_color & 0xff) / 255.0f, v->fx_shade_fs ? 0.5f : 1.0f } } };
	VkClearValue const cd = { .depthStencil = { 1.0f, 0 } };
	VkRenderingAttachmentInfo const ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, v->color.view, VK_IMAGE_LAYOUT_GENERAL,
		VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED, clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
		VK_ATTACHMENT_STORE_OP_STORE, cc };
	/* a post stage that reads the depth reads what the frame's renderings leave in it */
	bool const kept = v->depth_sview != VK_NULL_HANDLE;
	VkRenderingAttachmentInfo const da = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, v->depth.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
		VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED,
		depth ? VK_ATTACHMENT_LOAD_OP_CLEAR : kept ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		kept ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE, cd };
	VkRect2D const sc = { { x, y }, { (u32)w, (u32)h } };
	VkRenderingInfo const ri = { VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, sc, 1, 0, 1, &ca, &da, &da };
	v->vkCmdBeginRendering(c, &ri);
	VkViewport const vp = { 0, 0, (f32)v->gpu.f.w, (f32)v->gpu.f.h, 0.0f, 1.0f };
	v->vkCmdSetViewport(c, 0, 1, &vp);
	v->vkCmdSetScissor(c, 0, 1, &sc);
	float const k[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
	v->vkCmdSetBlendConstants(c, k);
	VkDeviceSize const zero = 0;
	v->vkCmdBindVertexBuffers(c, 0, 1, &v->vbuf.buf, &zero);
	v->vkCmdBindIndexBuffer(c, v->ibuf.buf, 0, VK_INDEX_TYPE_UINT32);
}

static void rendering_begin(bust_vk *const v, VkCommandBuffer const c, bool const clear) { rendering_begin_in(v, c, clear, true, 0, 0, 0, 0); }

/* The flat layer's lists drawn into the frame (the colour target) as one rendering of c, in the frame's rectangle x, y,
 * w, h (w <= 0: all of it), their drawing space sw x sh, from the frame's buffers at the offsets the caller copied them
 * to. */
static void bake_record(bust_vk *const v, VkCommandBuffer const c, VkDeviceSize const voff, VkDeviceSize const ioff, int const x, int const y, int const w, int const h, int const sw, int const sh)
{
	barrier(v, c);
	bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.flat_st);
	/* the layer is drawn untested; only a masked polygon (the stencil) would read what the rendering starts with */
	bool masked = false;
	for (int i = 0; i < v->gpu.f.st.batch_count; i++) {
		if (v->gpu.f.st.batches[i].blend & 0x100) {
			masked = true;
		}
	}
	rendering_begin_in(v, c, false, masked, x, y, w, h);
	if (voff || ioff) {
		v->vkCmdBindVertexBuffers(c, 0, 1, &v->vbuf.buf, &voff);
		v->vkCmdBindIndexBuffer(c, v->ibuf.buf, ioff, VK_INDEX_TYPE_UINT32);
	}
	draw_batches_in(v, c, 0, v->gpu.f.st.batch_count, 0, false, (f32)sw, (f32)sh);
	bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.flat_st);
	v->vkCmdEndRendering(c);
	barrier(v, c);
}

/* The store's step for this frame (bust_gpu_store_frame): its image made anew where the step asks, and the count of
 * rectangles to resolve before the frame's draws (store_record). */
enum { STORE_OLD_FRAMES = 3 };   /* frame starts a replaced store image outlives (store_step): one more than it needs */

static int store_step(bust_vk *const v)
{
	bust_gpu_store *const s = &v->gpu.store;
	if (!s->on) {
		return 0;
	}
	bool remake, changed;
	int n = bust_gpu_store_frame(s, &v->gpu, !store_pipes(v), &remake, &changed);
	if (changed) {
		v->gpu.atlas.layout++;   /* the mesh faces placed again: by a view, or by the atlas */
	}
	if (remake) {
		/* The last frames read the old image through the atlas set that names it: both are kept until those frames are
		 * drawn, and this frame goes on with a new image and set. A wait for the GPU here would hold the frame for as long
		 * as the frames in flight take, which shows as a frame or two late where the GPU bounds the picture. A second
		 * larger image before the first has gone does wait. */
		if (v->store_old.image || v->store_old_set) {
			wait_all(v);
			store_old_free(v);
		}
		v->store_old = v->store;
		v->store_old_set = v->atlas_set;
		v->store_old_frames = STORE_OLD_FRAMES;
		memset(&v->store, 0, sizeof v->store);
		if (!image_make(v, &v->store, VK_FORMAT_R8G8B8A8_UNORM, s->w, s->h,
				VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
			s->on = false;   /* without the memory: none (no view is ready after a reset) */
			v->gpu.f.store = NULL;
			n = 0;
		}
		v->atlas_set = set_make(v, &v->atlas_index, &v->atlas_pal, v->store.image ? &v->store : NULL);
	}
	return n;
}

/* The step's rectangles resolved (store.frag), each texel the palette entry of its plane's texel in the atlas as it is
 * after this frame's uploads. */
static void store_record(bust_vk *const v, VkCommandBuffer const c, int const n)
{
	bust_gpu_store_job const *const job = v->gpu.store.job;
	int x0 = job[0].x, y0 = job[0].y, x1 = x0 + job[0].w, y1 = y0 + job[0].h;
	for (int i = 1; i < n; i++) {
		x0 = job[i].x < x0 ? job[i].x : x0;
		y0 = job[i].y < y0 ? job[i].y : y0;
		x1 = job[i].x + job[i].w > x1 ? job[i].x + job[i].w : x1;
		y1 = job[i].y + job[i].h > y1 ? job[i].y + job[i].h : y1;
	}
	VkRenderingAttachmentInfo const ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, v->store.view, VK_IMAGE_LAYOUT_GENERAL,
		VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
		{ .color = { { 0.0f, 0.0f, 0.0f, 0.0f } } } };
	VkRenderingInfo const ri = { VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, { { x0, y0 }, { (u32)(x1 - x0), (u32)(y1 - y0) } }, 1, 0, 1, &ca, NULL, NULL };
	barrier(v, c);
	v->vkCmdBeginRendering(c, &ri);
	VkViewport const vp = { 0.0f, 0.0f, (f32)v->store.w, (f32)v->store.h, 0.0f, 1.0f };
	v->vkCmdSetViewport(c, 0, 1, &vp);
	v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->store_pipe);
	v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &v->store_src_set, 0, NULL);
	for (int i = 0; i < n; i++) {
		vk_tex const *const e = &v->tex[job[i].tex - 1];
		VkRect2D const sc = { { job[i].x, job[i].y }, { (u32)job[i].w, (u32)job[i].h } };
		/* store.frag's: the plane's texel under a pixel less the pixel's place, the plane's place, the palette row's line */
		s32 const at[5] = { job[i].tx - job[i].x, job[i].ty - job[i].y, e->at.ax, e->at.ay, e->at.pbase + job[i].row };
		v->vkCmdSetScissor(c, 0, 1, &sc);
		v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof at, at);
		v->vkCmdDraw(c, 3, 1, 0, 0);
	}
	v->vkCmdEndRendering(c);
	barrier(v, c);
	v->stat_resolved += (u32)n;
}

void bust_vk_end(bust_vk *const v)
{
	if (!v) {
		return;
	}
	v->gpu.f.ended = true;
	v->soft = false;
	int const poly_batches = v->gpu.f.st.batch_count;
	/* the rectangles under the polygons: their own batches after the polygons' (drawn first); in an ordered frame, solid
	 * and behind every polygon */
	/* (an ordered scene frame's: at the far plane with wave 0, behind every tested face and under every painted polygon) */
	bool const waves = v->gpu.f.order_state == 3, ordered = v->gpu.f.order_state == 1 || waves;
	v->gpu.f.quad_z = waves ? 1.0f : ordered ? BUST_GPU_ORDER_FAR : 0.0f;
	for (int i = 0; i < v->gpu.f.pre_count; i++) {
		if (ordered) {
			bust_gpu_frame_solid_quad(&v->gpu.f, v->gpu.f.pre[i].x, v->gpu.f.pre[i].y, v->gpu.f.pre[i].w, v->gpu.f.pre[i].h, v->gpu.f.pre[i].color);
		} else {
			bust_gpu_frame_quad(&v->gpu.f, v->gpu.f.pre[i].x, v->gpu.f.pre[i].y, v->gpu.f.pre[i].w, v->gpu.f.pre[i].h, v->gpu.f.pre[i].color);
		}
	}
	v->gpu.f.quad_z = 0.0f;
	int const all_batches = v->gpu.f.st.batch_count;
	int const more_idx = ordered ? v->gpu.f.plain.idx_count + v->gpu.f.cut.idx_count + v->gpu.f.blended.idx_count : 0;
	wait_frame(v);   /* what this frame's set submitted before (a frame made without a begin, uploads that kept the set) */
	if (v->one_frame) {
		wait_frames(v);
	}
	/* the last frame's layer kept for this command buffer: its lists after the frame's in the buffers */
	bool const bake = v->bake_pending;
	VkDeviceSize const voff = (VkDeviceSize)v->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx), ioff = (VkDeviceSize)(v->gpu.f.st.idx_count + more_idx) * sizeof(u32);
	VkDeviceSize const bake_v = bake ? (VkDeviceSize)v->bake_st.vtx_count * sizeof(bust_gpu_vtx) : 0, bake_i = bake ? (VkDeviceSize)v->bake_st.idx_count * sizeof(u32) : 0;
	v->bake_pending = false;
	if (!buffers_fit(v, (VkDeviceSize)(v->gpu.f.st.vtx_count + 4096) * sizeof(bust_gpu_vtx) + bake_v, (VkDeviceSize)(v->gpu.f.st.idx_count + more_idx + 6144) * sizeof(u32) + bake_i)) {
		return;
	}
	if (ordered) {
		/* the unblended lists nearest first (draw_ordered), turned round here: the buffers' memory is for writing alone */
		bust_gpu_triangles_reverse(v->gpu.f.st.idx, v->gpu.f.st.idx_count);
		bust_gpu_triangles_reverse(v->gpu.f.plain.idx, v->gpu.f.plain.idx_count);
		bust_gpu_triangles_reverse(v->gpu.f.cut.idx, v->gpu.f.cut.idx_count);
	}
	list_copy(v->vbuf.map, v->gpu.f.st.vtx, (size_t)v->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx));
	list_copy(v->ibuf.map, v->gpu.f.st.idx, (size_t)v->gpu.f.st.idx_count * sizeof(u32));
	if (ordered) {
		bust_gpu_list const *const more[3] = { &v->gpu.f.plain, &v->gpu.f.cut, &v->gpu.f.blended };
		u32 *at = (u32 *)v->ibuf.map + v->gpu.f.st.idx_count;
		for (int k = 0; k < 3; k++) {
			list_copy(at, more[k]->idx, (size_t)more[k]->idx_count * sizeof(u32));
			at += more[k]->idx_count;
		}
	}
	if (bake) {
		list_copy((u8 *)v->vbuf.map + voff, v->bake_st.vtx, (size_t)bake_v);
		list_copy((u8 *)v->ibuf.map + ioff, v->bake_st.idx, (size_t)bake_i);
	}
	int const resolves = store_step(v);
	mesh_flush(v);
	VkCommandBuffer const c = v->cmd;
	v->vkResetCommandBuffer(c, 0);
	VkCommandBufferBeginInfo const bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
	v->vkBeginCommandBuffer(c, &bi);
	if (bake) {
		/* into the target while it still holds the last frame, and before this frame's uploads change a texture the layer
		 * shows. With the frame in one command buffer and one submit the GPU goes from the last present to this without
		 * a wait: a bake submitted at the frame's begin waits for the last frame first, and the frame is then built
		 * while the GPU has nothing to draw. */
		swap_bake(v);
		bake_record(v, c, voff, ioff, v->bake_box[0], v->bake_box[1], v->bake_box[2], v->bake_box[3], v->bake_w, v->bake_h);
		swap_bake(v);
	}
	record_uploads(v, c);   /* the textures as they are for this frame's draws */
	v->up_count = 0;
	v->stage_used = 0;
	v->stage_busy = true;   /* the next uploads go to the other frame's buffer while this one is read */
	if (resolves) {
		store_record(v, c, resolves);
	}
	barrier(v, c);
	if (v->frame_used || v->frame_want) {
		/* the last frame, for this frame's polys that show it (BUST_GFX_FRAME_TEXTURE): the colour target, which holds
		 * it, becomes that texture, and the image that was the texture becomes the target (cleared below), each with
		 * its sets. Nothing is copied. */
		if (!v->frame.image) {
			image_make(v, &v->frame, v->target_format, v->gpu.f.w, v->gpu.f.h, COLOR_USAGE, VK_IMAGE_ASPECT_COLOR_BIT);
		}
		if (v->frame.image) {
			vk_image const im = v->color;
			v->color = v->frame;
			v->frame = im;
			VkDescriptorSet s = v->color_set[0];
			v->color_set[0] = v->frame_set;
			v->frame_set = s;
			s = v->color_set[1];
			v->color_set[1] = v->frame_lset;
			v->frame_lset = s;
			if (!v->frame_set) {
				v->frame_set = set_make(v, NULL, NULL, &v->frame);
			}
		}
	}
	if (v->frame_used || v->frame_want) {
		v->frame_idle = 0;
	} else if (v->frame.image) {
		v->frame_idle++;
		if (v->frame_idle >= FRAME_IDLE_FREE) {
			frame_free(v);
		}
	}
	v->frame_used = v->frame_want;
	v->frame_want = false;
	rendering_begin(v, c, true);
	if (ordered) {
		draw_ordered(v, c);
	} else {
		if (all_batches > poly_batches) {
			draw_batches(v, c, poly_batches, all_batches, 0);
		}
		draw_batches(v, c, 0, poly_batches, v->gpu.f.depth_buffer);
	}
	v->vkCmdEndRendering(c);
	barrier(v, c);
	v->vkEndCommandBuffer(c);
	v->vkResetFences(v->dev, 1, &v->fence);
	sub_post(v, &(vk_job){ c, v->fence, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, 0 }, false);
	v->in_flight = true;
	v->slot_used = true;
	v->submitted = true;
	/* the lists start over for the rectangles drawn after the end (bust_vk_finish) */
	v->gpu.f.st.vtx_count = 0;
	v->gpu.f.st.idx_count = 0;
	v->gpu.f.st.batch_count = 0;
}

void bust_vk_finish(bust_vk *const v)
{
	if (!v || !v->gpu.f.ended || v->gpu.f.post_count == 0) {
		return;
	}
	wait_frame(v);
	v->gpu.f.st.vtx_count = 0;
	v->gpu.f.st.idx_count = 0;
	v->gpu.f.st.batch_count = 0;
	for (int i = 0; i < v->gpu.f.post_count; i++) {
		bust_gpu_frame_quad(&v->gpu.f, v->gpu.f.post[i].x, v->gpu.f.post[i].y, v->gpu.f.post[i].w, v->gpu.f.post[i].h, v->gpu.f.post[i].color);
	}
	v->gpu.f.post_count = 0;
	if (!buffers_fit(v, (VkDeviceSize)v->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx), (VkDeviceSize)v->gpu.f.st.idx_count * sizeof(u32))) {
		return;
	}
	list_copy(v->vbuf.map, v->gpu.f.st.vtx, (size_t)v->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx));
	list_copy(v->ibuf.map, v->gpu.f.st.idx, (size_t)v->gpu.f.st.idx_count * sizeof(u32));
	VkCommandBuffer const c = v->cmd;
	v->vkResetCommandBuffer(c, 0);
	VkCommandBufferBeginInfo const bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
	v->vkBeginCommandBuffer(c, &bi);
	barrier(v, c);
	rendering_begin(v, c, false);
	draw_batches(v, c, 0, v->gpu.f.st.batch_count, 0);
	v->vkCmdEndRendering(c);
	barrier(v, c);
	v->vkEndCommandBuffer(c);
	v->vkResetFences(v->dev, 1, &v->fence);
	sub_post(v, &(vk_job){ c, v->fence, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, 0 }, false);
	v->in_flight = true;
	v->slot_used = true;
	v->gpu.f.st.vtx_count = 0;
	v->gpu.f.st.idx_count = 0;
	v->gpu.f.st.batch_count = 0;
}

/* The flat layer's lists (copied to the frame's buffers) baked now, in a command buffer of their own. */
static void bake_submit(bust_vk *v, int const x, int const y, int const w, int const h, int const sw, int const sh)
{
	wait_frame(v);
	if (!buffers_fit(v, (VkDeviceSize)v->gpu.f.flat_st.vtx_count * sizeof(bust_gpu_vtx), (VkDeviceSize)v->gpu.f.flat_st.idx_count * sizeof(u32))) {
		return;
	}
	list_copy(v->vbuf.map, v->gpu.f.flat_st.vtx, (size_t)v->gpu.f.flat_st.vtx_count * sizeof(bust_gpu_vtx));
	list_copy(v->ibuf.map, v->gpu.f.flat_st.idx, (size_t)v->gpu.f.flat_st.idx_count * sizeof(u32));
	VkCommandBuffer const c = v->cmd;
	v->vkResetCommandBuffer(c, 0);
	VkCommandBufferBeginInfo const bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
	v->vkBeginCommandBuffer(c, &bi);
	bake_record(v, c, 0, 0, x, y, w, h, sw, sh);
	v->vkEndCommandBuffer(c);
	v->vkResetFences(v->dev, 1, &v->fence);
	sub_post(v, &(vk_job){ c, v->fence, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, 0 }, false);
	v->in_flight = true;
	v->slot_used = true;
}

void bust_vk_flat_bake(bust_vk *v, int const x, int const y, int const w, int const h)
{
	if (!v || !v->gpu.f.ended || !v->gpu.f.flat_st.idx_count || v->gpu.f.fu_w <= 0 || v->gpu.f.fu_h <= 0) {
		return;
	}
	bust_vk_finish(v);   /* the rectangles drawn after the end first: they are the frame's */
	bake_submit(v, x, y, w, h, v->gpu.f.fu_w, v->gpu.f.fu_h);
}

void bust_vk_flat_bake_later(bust_vk *v, int const x, int const y, int const w, int const h)
{
	if (!v || !v->gpu.f.ended || !v->gpu.f.flat_st.idx_count || v->gpu.f.fu_w <= 0 || v->gpu.f.fu_h <= 0) {
		return;
	}
	bust_vk_finish(v);
	swap_bake(v);
	v->bake_pending = true;
	v->bake_box[0] = x; v->bake_box[1] = y; v->bake_box[2] = w; v->bake_box[3] = h;
	v->bake_w = v->gpu.f.fu_w; v->bake_h = v->gpu.f.fu_h;
}

/* A kept layer baked now: something reads the last frame before the next one ends. */
static void bake_flush(bust_vk *v)
{
	if (!v->bake_pending) {
		return;
	}
	v->bake_pending = false;
	swap_bake(v);
	bake_submit(v, v->bake_box[0], v->bake_box[1], v->bake_box[2], v->bake_box[3], v->bake_w, v->bake_h);
	swap_bake(v);
}

void bust_vk_read_rect(bust_vk *v, int const x, int const y, int const w, int const h, u32 *const out)
{
	if (!v || !out || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > v->gpu.f.w || y + h > v->gpu.f.h) {
		return;
	}
	bust_vk_finish(v);
	bake_flush(v);
	wait_frame(v);
	/* the read buffer is kept (a freeze reads the whole frame twice, the orbit a few pixels every frame) */
	bool const packed = v->target_format == VK_FORMAT_R5G6B5_UNORM_PACK16;
	VkDeviceSize const bytes = (VkDeviceSize)w * h * (packed ? 2 : 4);
	if (v->rbuf.size < bytes) {
		buffer_free(v, &v->rbuf);
		if (!buffer_make_for(v, &v->rbuf, bytes < 65536 ? 65536 : bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) {
			return;
		}
	}
	VkCommandBuffer const c = one_begin(v);
	barrier(v, c);
	VkBufferImageCopy const rg = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { x, y, 0 }, { (u32)w, (u32)h, 1 } };
	v->vkCmdCopyImageToBuffer(c, v->color.image, VK_IMAGE_LAYOUT_GENERAL, v->rbuf.buf, 1, &rg);
	barrier(v, c);
	one_end(v);
	u8 const *const px = (u8 const *)v->rbuf.map;
	for (size_t i = 0; packed && i < (size_t)w * h; i++) {   /* 5, 6 and 5 bits as a sampler widens them: n / 31 or n / 63 of 255, rounded */
		u16 p;
		memcpy(&p, px + i * 2, sizeof p);
		out[i] = 0xff000000u | ((((u32)p >> 11) * 255 + 15) / 31 << 16) | (((((u32)p >> 5) & 63) * 255 + 31) / 63 << 8) | ((((u32)p & 31) * 255 + 15) / 31);
	}
	for (size_t i = 0; !packed && i < (size_t)w * h; i++) {
		out[i] = 0xff000000u | ((u32)px[i * 4] << 16) | ((u32)px[i * 4 + 1] << 8) | px[i * 4 + 2];
	}
}

void bust_vk_frame_size(bust_vk const *v, int *const w, int *const h)
{
	if (w) {
		*w = v ? v->gpu.f.w : 0;
	}
	if (h) {
		*h = v ? v->gpu.f.h : 0;
	}
}

void bust_vk_read(bust_vk *v, u32 *const out)
{
	if (v) {
		bust_vk_read_rect(v, 0, 0, v->gpu.f.w, v->gpu.f.h, out);
	}
}

/* ── the window ────────────────────────────────────────────────────────────────────────────────────────────── */

static void swapchain_free(bust_vk *v)
{
	sub_drain(v);
	if (v->swapchain) {
		v->vkDeviceWaitIdle(v->dev);
		for (u32 i = 0; i < v->swap_count; i++) {
			if (v->swap_views[i]) {
				v->vkDestroyImageView(v->dev, v->swap_views[i], NULL); v->swap_views[i] = VK_NULL_HANDLE;
			}
		}
		v->vkDestroySwapchainKHR(v->dev, v->swapchain, NULL);
		v->swapchain = VK_NULL_HANDLE;
	}
	v->swap_count = 0;
}

bool bust_vk_set_surface(bust_vk *v, void *surface, char *const err, size_t const err_size)
{
	if (!v) {
		return false;
	}
	swapchain_free(v);
	if (v->surface) {
		v->vkDestroySurfaceKHR(v->inst, v->surface, NULL);
	}
	v->surface = (VkSurfaceKHR)surface;
	if (!v->surface) {
		return true;
	}
	VkBool32 ok = VK_FALSE;
	v->vkGetPhysicalDeviceSurfaceSupportKHR(v->phys, v->qfam, v->surface, &ok);
	if (!ok) {
		if (err) {
			snprintf(err, err_size, "%s cannot present to the window", v->name);
		}
		return false;
	}
	return true;
}

static bool swapchain_make(bust_vk *v, int const w, int const h, bool const vsync)
{
	swapchain_free(v);
	VkSurfaceCapabilitiesKHR caps;
	if (v->vkGetPhysicalDeviceSurfaceCapabilitiesKHR(v->phys, v->surface, &caps) != VK_SUCCESS) {
		return false;
	}
	VkExtent2D ext = caps.currentExtent;
	if (ext.width == 0xffffffffu) {
		ext.width = (u32)w; ext.height = (u32)h;
	}
	if (ext.width == 0 || ext.height == 0) {
		return false;
	}
	u32 nf = 0;
	v->vkGetPhysicalDeviceSurfaceFormatsKHR(v->phys, v->surface, &nf, NULL);
	VkSurfaceFormatKHR fmts[32];
	if (nf > 32) {
		nf = 32;
	}
	v->vkGetPhysicalDeviceSurfaceFormatsKHR(v->phys, v->surface, &nf, fmts);
	VkSurfaceFormatKHR fmt = fmts[0];
	for (u32 i = 0; i < nf; i++) {
		if ((fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM || fmts[i].format == VK_FORMAT_R8G8B8A8_UNORM) && fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
			fmt = fmts[i]; break;
		}
	}
	/* VSYNC on: FIFO, a frame a refresh. Off: MAILBOX, drawn without waiting and the newest whole frame shown at each
	 * refresh, so a variable refresh rate (FreeSync, G-Sync) follows the draws and nothing tears; IMMEDIATE (shown mid-scan,
	 * torn: a compositor lets a full-screen window flip at once) only where the driver has no MAILBOX. */
	VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
	if (!vsync) {
		u32 nm = 0;
		v->vkGetPhysicalDeviceSurfacePresentModesKHR(v->phys, v->surface, &nm, NULL);
		VkPresentModeKHR modes[8];
		if (nm > 8) {
			nm = 8;
		}
		v->vkGetPhysicalDeviceSurfacePresentModesKHR(v->phys, v->surface, &nm, modes);
		bool mailbox = false, immediate = false;
		for (u32 i = 0; i < nm; i++) {
			if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) {
				mailbox = true;
			}
			if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) {
				immediate = true;
			}
		}
		mode = mailbox ? VK_PRESENT_MODE_MAILBOX_KHR : immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_FIFO_KHR;
	}
	if ((int)mode != v->logged_mode) {
		v->logged_mode = (int)mode;
		bust_infof("vulkan: present mode %s\n", mode == VK_PRESENT_MODE_FIFO_KHR ? "FIFO" : mode == VK_PRESENT_MODE_MAILBOX_KHR
			? "MAILBOX" : "IMMEDIATE");
	}
	u32 count = caps.minImageCount + 1;
	if (caps.maxImageCount && count > caps.maxImageCount) {
		count = caps.maxImageCount;
	}
	/* A panel mounted sideways (a phone's, a handheld's) reports a rotation as the surface's current transform. A swapchain
	 * made with the identity has the system turn every frame; one made with the current transform takes images that lie on
	 * their side (their width and height the window's, exchanged for a quarter turn) and shows them as they are, so the
	 * present draws the picture turned into them (present_record; under a screen shader upright first, then turn_draw).
	 * Naming the current transform without turning the picture would show it on its side, stretched.
	 * BUST_VK_UPRIGHT=1 makes it with the identity whatever the panel reports (where the surface offers it): nothing is
	 * turned here and the system turns the picture, an A/B test of a compositor or display that turns it. */
	char const *const up = getenv("BUST_VK_UPRIGHT");
	bool const upright_forced = up && up[0] == '1' && (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR);
	VkSurfaceTransformFlagBitsKHR const turn = upright_forced ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
	v->swap_upright = upright_forced && caps.currentTransform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
	v->turns = turn == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ? 1 : turn == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2
		: turn == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 3 : 0;
	VkExtent2D const upright = ext;
	if (v->turns & 1) {
		ext.width = upright.height; ext.height = upright.width;
	}
	VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
	if (!(caps.supportedCompositeAlpha & alpha)) {
		alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;   /* some Android surfaces offer this one alone */
	}
	if (!v->swap_logged) {
		v->swap_logged = true;
		bust_infof("vulkan: surface %u x %u, transform 0x%x: %d quarter turns, images %u x %u%s\n", upright.width, upright.height,
			(unsigned)caps.currentTransform, v->turns, ext.width, ext.height, upright_forced ? " (upright: BUST_VK_UPRIGHT)" : "");
	}
	VkSwapchainCreateInfoKHR const sci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, NULL, 0, v->surface, count, fmt.format, fmt.colorSpace,
		ext, 1, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL,
		turn, alpha, mode, VK_TRUE, VK_NULL_HANDLE };
	if (v->vkCreateSwapchainKHR(v->dev, &sci, NULL, &v->swapchain) != VK_SUCCESS) {
		return false;
	}
	v->swap_count = 8;
	v->vkGetSwapchainImagesKHR(v->dev, v->swapchain, &v->swap_count, v->swap_images);
	v->swap_format = fmt.format;
	for (u32 i = 0; i < v->swap_count; i++) {   /* views to draw the screen layer into */
		VkImageViewCreateInfo const vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, v->swap_images[i], VK_IMAGE_VIEW_TYPE_2D, fmt.format,
			{ VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY },
			{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
		v->vkCreateImageView(v->dev, &vi, NULL, &v->swap_views[i]);
	}
	v->swap_w = (int)upright.width;
	v->swap_h = (int)upright.height;
	v->swap_iw = (int)ext.width;
	v->swap_ih = (int)ext.height;
	v->swap_vsync = vsync;
	return true;
}

/* A present's rendering into an image aw x ah (the window's, or the composed picture's target): cleared to black, over
 * what is there, or over nothing worth keeping (a draw then covers it all). One rendering takes every draw into the
 * image: each one more would have a tile-based GPU load the image again. */
static void target_begin(bust_vk const *const v, VkCommandBuffer const c, VkImageView const view, int const aw, int const ah, VkAttachmentLoadOp const load)
{
	VkRenderingAttachmentInfo const ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, view, VK_IMAGE_LAYOUT_GENERAL,
		VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED, load, VK_ATTACHMENT_STORE_OP_STORE,
		{ .color = { { 0.0f, 0.0f, 0.0f, 1.0f } } } };
	VkRenderingInfo const ri = { VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, { { 0, 0 }, { (u32)aw, (u32)ah } }, 1, 0, 1, &ca, NULL, NULL };
	v->vkCmdBeginRendering(c, &ri);
}

/* The rectangle x, y, w, h of an upright picture W x H where an image turned by `turns` quarter turns holds it (o: x, y,
 * w, h), as turn.vert turns the picture: a quarter turn takes the point (x, y) to (H - y, x), three to (y, W - x). */
static void turn_rect(int const turns, int const W, int const H, int const x, int const y, int const w, int const h, int *const o)
{
	switch (turns & 3) {
	case 1: o[0] = H - y - h; o[1] = x; o[2] = h; o[3] = w; break;
	case 2: o[0] = W - x - w; o[1] = H - y - h; o[2] = w; o[3] = h; break;
	case 3: o[0] = y; o[1] = W - x - w; o[2] = h; o[3] = w; break;
	default: o[0] = x; o[1] = y; o[2] = w; o[3] = h; break;
	}
}

/* A layer's lists (swapped in as the frame's) drawn into the open rendering's image, aw x ah, over what is there, in
 * its rectangle (x, y, w, h) at its own pixels, their coordinates in a space sw x sh over it; from the layer's own
 * buffers (the frame's may still be read). */
static void layer_draw(bust_vk *const v, VkCommandBuffer const c, int const aw, int const ah, vk_buffer *const vbuf, vk_buffer *const ibuf, int const x, int const y, int const w,
	int const h, f32 const sw, f32 const sh)
{
	VkDeviceSize const vb = (VkDeviceSize)v->gpu.f.st.vtx_count * sizeof(bust_gpu_vtx), ib = (VkDeviceSize)v->gpu.f.st.idx_count * sizeof(u32);
	if (!vb || !ib || w <= 0 || h <= 0) {
		return;
	}
	if (vbuf->size < vb) {
		buffer_free(v, vbuf);
		if (!buffer_make(v, vbuf, vb * 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) {
			return;
		}
	}
	if (ibuf->size < ib) {
		buffer_free(v, ibuf);
		if (!buffer_make(v, ibuf, ib * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
			return;
		}
	}
	list_copy(vbuf->map, v->gpu.f.st.vtx, (size_t)vb);
	list_copy(ibuf->map, v->gpu.f.st.idx, (size_t)ib);
	/* the rectangle's part of the image (a picture wider than the window is cut by the scissor), both turned with the
	 * draws (v->draw_turns) */
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > aw ? aw : x + w, y1 = y + h > ah ? ah : y + h;
	if (x1 < x0) {
		x1 = x0;
	}
	if (y1 < y0) {
		y1 = y0;
	}
	int vr[4], sr[4];
	turn_rect(v->draw_turns, aw, ah, x, y, w, h, vr);
	turn_rect(v->draw_turns, aw, ah, x0, y0, x1 - x0, y1 - y0, sr);
	VkViewport const vp = { (f32)vr[0], (f32)vr[1], (f32)vr[2], (f32)vr[3], 0.0f, 1.0f };
	VkRect2D const sc = { { sr[0], sr[1] }, { (u32)sr[2], (u32)sr[3] } };
	v->vkCmdSetViewport(c, 0, 1, &vp);
	v->vkCmdSetScissor(c, 0, 1, &sc);
	/* upright, a pixel whose centre is on an edge is the polygon's on its top and left edges alone; turned, those are other
	 * edges. The upright rule is the polygon moved up and left by a sub-pixel step with no centre on an edge: turned, that
	 * move is (+, -) for a quarter turn, (+, +) for two, (-, +) for three (turn_rect's turn of (-1, -1)), in clip space. */
	int const t = v->draw_turns & 3;
	f32 const mx = t == 3 ? -1.0f : 1.0f, my = t == 1 ? -1.0f : 1.0f;
	v->draw_nudge[0] = t && vr[2] ? mx * 2.0f * v->subpixel / (f32)vr[2] : 0.0f;
	v->draw_nudge[1] = t && vr[3] ? my * 2.0f * v->subpixel / (f32)vr[3] : 0.0f;
	float const k[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
	v->vkCmdSetBlendConstants(c, k);
	VkDeviceSize const zero = 0;
	v->vkCmdBindVertexBuffers(c, 0, 1, &vbuf->buf, &zero);
	v->vkCmdBindIndexBuffer(c, ibuf->buf, 0, VK_INDEX_TYPE_UINT32);
	draw_batches_in(v, c, 0, v->gpu.f.st.batch_count, 0, true, sw, sh);
}

/* A stage's whole-rectangle draw into the open rendering's image, aw x ah upright, at (x, y, w, h): its pipeline, its
 * source's set, its parameters, the source's pixels (sw x sh) and the picture's (w x h). `turns` quarter turns: the image
 * lies on its side (the pipeline's vertex shader turns the triangle, fx_turn.vert) and the viewport and scissor are
 * turned with it (turn_rect). */
static void stage_draw(bust_vk *const v, VkCommandBuffer const c, int const aw, int const ah, VkPipeline const pl, VkDescriptorSet const set, f32 const *const param,
	int const x, int const y, int const w, int const h, VkDescriptorSet const bufs, bool const post_like, int const turns)
{
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > aw ? aw : x + w, y1 = y + h > ah ? ah : y + h;
	if (x1 < x0) {
		x1 = x0;
	}
	if (y1 < y0) {
		y1 = y0;
	}
	int vr[4], sr[4];
	turn_rect(turns, aw, ah, x, y, w, h, vr);
	turn_rect(turns, aw, ah, x0, y0, x1 - x0, y1 - y0, sr);
	VkViewport const vp = { (f32)vr[0], (f32)vr[1], (f32)vr[2], (f32)vr[3], 0.0f, 1.0f };
	VkRect2D const sc = { { sr[0], sr[1] }, { (u32)sr[2], (u32)sr[3] } };
	v->vkCmdSetViewport(c, 0, 1, &vp);
	v->vkCmdSetScissor(c, 0, 1, &sc);
	push_consts pc;
	memset(&pc, 0, sizeof pc);
	pc.turns = turns;
	pc.fx_time = v->fx_time;
	memcpy(pc.fx_p, param, sizeof pc.fx_p);
	pc.src_size[0] = (f32)v->gpu.f.w; pc.src_size[1] = (f32)v->gpu.f.h;
	pc.out_size[0] = (f32)w; pc.out_size[1] = (f32)h;
	pc.depth = post_like && v->post_depth;
	if (post_like) {
		memcpy(pc.view, v->fx_view, sizeof pc.view);
	}
	v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl);
	v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &set, 0, NULL);
	if (bufs) {   /* set 1: the buffers' images, on the effects' layout (its set 0 and push constants are the scene's) */
		v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->fx_layout, 1, 1, &bufs, 0, NULL);
	}
	fx_game_bind(v, c, v->fx_layout);   /* after set 1: a set 2 bound before it under the other layout would be undone */
	v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
	v->vkCmdDraw(c, 3, 1, 0, 0);
}

/* The stages' pipelines for the swapchain's format, made again when it changes. */
static void stage_pipelines(bust_vk *const v)
{
	if (v->fxp_format != v->swap_format) {
		if (v->post_pipe) {
			v->vkDestroyPipeline(v->dev, v->post_pipe, NULL); v->post_pipe = VK_NULL_HANDLE;
		}
		if (v->post_turn_pipe) {
			v->vkDestroyPipeline(v->dev, v->post_turn_pipe, NULL); v->post_turn_pipe = VK_NULL_HANDLE;
		}
		if (v->screen_pipe) {
			v->vkDestroyPipeline(v->dev, v->screen_pipe, NULL); v->screen_pipe = VK_NULL_HANDLE;
		}
		v->fxp_format = v->swap_format;
	}
	if (v->fx_post_fs && !v->post_pipe) {
		v->post_pipe = fx_pipeline(v, v->fx_post_fs, v->fx_param);
	}
	if (v->fx_post_fs && !v->post_turn_pipe) {
		v->post_turn_pipe = cover_pipeline_in(v, v->fx_turn_vs, v->fx_post_fs, v->fx_layout, v->swap_format, v->fx_param);
	}
	if (v->fx_screen_fs && !v->screen_pipe) {
		v->screen_pipe = fx_pipeline(v, v->fx_screen_fs, v->sfx_param);
	}
	for (int kind = 0; kind < 2; kind++) {
		for (int k = 0; k < v->fxb_n[kind]; k++) {
			vk_fxbuf *const b = &v->fxb[kind][k];
			if (b->fs && !b->pipe) {
				b->pipe = cover_pipeline_in(v, v->blit_vs, b->fs, v->fx_layout, FXB_FORMAT, kind ? v->sfx_param : v->fx_param);
			}
		}
	}
}

/* A kind's buffers (0 the post stage's, 1 the screen stage's) gone: their passes and images. */
static void fx_buffers_free(bust_vk *const v, int const kind)
{
	for (int k = 0; k < BUST_VK_FX_BUFFERS; k++) {
		vk_fxbuf *const b = &v->fxb[kind][k];
		if (b->pipe) {
			v->vkDestroyPipeline(v->dev, b->pipe, NULL);
		}
		if (b->fs) {
			v->vkDestroyShaderModule(v->dev, b->fs, NULL);
		}
		image_free(v, &b->img[0]);
		image_free(v, &b->img[1]);
		memset(b, 0, sizeof *b);
	}
	v->fxb_n[kind] = 0;
}

/* A kind's buffers' images at `scale` x src_w x src_h, made again (black) when the size changes: the GPU is let finish
 * first, as the other frame's set may still read them. False when one cannot be made. */
static bool fx_buffer_images(bust_vk *const v, int const kind, int const src_w, int const src_h)
{
	bool ok = true;
	for (int k = 0; k < v->fxb_n[kind]; k++) {
		vk_fxbuf *const b = &v->fxb[kind][k];
		int w = (int)((f32)src_w * b->scale + 0.5f), h = (int)((f32)src_h * b->scale + 0.5f);
		w = w > 1 ? w : 1;
		h = h > 1 ? h : 1;
		if (b->img[0].image && b->img[0].w == w && b->img[0].h == h) {
			continue;
		}
		wait_all(v);
		for (int i = 0; i < 2; i++) {
			image_free(v, &b->img[i]);
			ok = ok && image_make(v, &b->img[i], FXB_FORMAT, w, h,
				VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
		}
		b->front = 0;
	}
	return ok;
}

/* This frame's sets of a kind's passes and stage (set 1): pass k reads the buffers before it as this frame's (the images
 * it is about to draw: front ^ 1) and itself and those after as the last frame's (front); the stage reads them all as this
 * frame's. Then each buffer's front is the image its pass draws now. Bindings past the buffers hold the dummy. */
static void fxb_sets_write(bust_vk *const v, int const kind)
{
	int const n = v->fxb_n[kind];
	VkDescriptorImageInfo ii[BUST_VK_FX_BUFFERS + 1][BUST_VK_FX_BUFFERS];
	VkWriteDescriptorSet w[(BUST_VK_FX_BUFFERS + 1) * BUST_VK_FX_BUFFERS];
	memset(w, 0, sizeof w);
	int nw = 0;
	for (int pass = 0; pass <= n; pass++) {
		for (int j = 0; j < BUST_VK_FX_BUFFERS; j++) {
			vk_fxbuf const *const b = &v->fxb[kind][j];
			int const img = j < pass ? b->front ^ 1 : b->front;
			ii[pass][j] = (VkDescriptorImageInfo){ v->lsampler, j < n && b->img[img].view ? b->img[img].view : v->dummy_rgba.view, VK_IMAGE_LAYOUT_GENERAL };
			w[nw++] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, v->fxb_set[kind][pass], (u32)j, 0, 1,
				VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[pass][j], NULL, NULL };
		}
	}
	v->vkUpdateDescriptorSets(v->dev, (u32)nw, w, 0, NULL);
	for (int j = 0; j < n; j++) {
		v->fxb[kind][j].front ^= 1;
	}
}

/* The target a screen shader reads, w x h (the picture's size on the window) in the swapchain's format, made again when
 * either changes. */
static bool out_target(bust_vk *const v, int const w, int const h)
{
	if (v->out.image && v->out.w == w && v->out.h == h && v->out.format == v->swap_format) {
		return true;
	}
	if (v->out_set) {
		v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->out_set); v->out_set = VK_NULL_HANDLE;
	}
	image_free(v, &v->out);
	if (!image_make(v, &v->out, v->swap_format, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
			VK_IMAGE_ASPECT_COLOR_BIT)) {
		return false;
	}
	v->out_set = set_make_with(v, v->lsampler, NULL, NULL, &v->out);
	return v->out_set != VK_NULL_HANDLE;
}

/* The turning pipeline (turn.vert, turn.frag) in the swapchain's format, made again when that changes (with the picture's). */
static bool turn_pipeline(bust_vk *const v)
{
	if (v->turn_format != v->swap_format) {
		if (v->turn_pipe) {
			v->vkDestroyPipeline(v->dev, v->turn_pipe, NULL); v->turn_pipe = VK_NULL_HANDLE;
		}
		if (v->picture_pipe) {
			v->vkDestroyPipeline(v->dev, v->picture_pipe, NULL); v->picture_pipe = VK_NULL_HANDLE;
		}
		v->turn_format = v->swap_format;
	}
	if (!v->turn_pipe) {
		v->turn_pipe = cover_pipeline(v, v->turn_vs, v->turn_fs);
	}
	return v->turn_pipe != VK_NULL_HANDLE;
}

/* The frame drawn in place of the blit (picture.frag over the target's set, `k` the filter: 1 linear): both made if
 * missing. */
static bool picture_ready(bust_vk *const v, int k)
{
	turn_pipeline(v);
	if (!v->picture_pipe) {
		v->picture_pipe = cover_pipeline(v, v->blit_vs, v->picture_fs);
	}
	if (!v->picture_pipe) {
		return false;
	}
	if (!v->color_set[k]) {
		v->color_set[k] = set_make_with(v, k ? v->lsampler : v->sampler, NULL, NULL, &v->color);
	}
	return v->color_set[k] != VK_NULL_HANDLE;
}

/* The frame drawn into the open rendering's image (the upright picture W x H, turned by `turns`) at the rectangle x, y,
 * w, h, filtered as `k` says: what the blit does, inside a rendering that the layers then draw into. */
static void picture_draw(bust_vk *const v, VkCommandBuffer const c, int k, int const W, int const H, int x, int y, int const w, int const h, int const turns)
{
	int const x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > W ? W : x + w, y1 = y + h > H ? H : y + h;
	if (x1 <= x0 || y1 <= y0) {
		return;
	}
	int vr[4], sr[4];
	turn_rect(turns, W, H, x, y, w, h, vr);
	turn_rect(turns, W, H, x0, y0, x1 - x0, y1 - y0, sr);
	VkViewport const vp = { (f32)vr[0], (f32)vr[1], (f32)vr[2], (f32)vr[3], 0.0f, 1.0f };
	VkRect2D const sc = { { sr[0], sr[1] }, { (u32)sr[2], (u32)sr[3] } };
	v->vkCmdSetViewport(c, 0, 1, &vp);
	v->vkCmdSetScissor(c, 0, 1, &sc);
	/* picture.frag's map from a pixel's centre in the image (fx, fy) to the frame's texels: the upright pixel's centre is
	 * (fx, fy), (fy, H - fx), (W - fx, H - fy) or (W - fy, fx) by the turn, and the texel under a centre c is
	 * (c - x) sw / w. Nearest: a centre on a texel's edge (every one at 2:1, where these numbers are exact) takes the
	 * texel before it, as the blit does, by a step back smaller than any other centre's distance to an edge. */
	f32 const kx = (f32)v->gpu.f.w / (f32)w, ky = (f32)v->gpu.f.h / (f32)h, e = k ? 0.0f : 1.0f / 2048.0f;
	push_consts pc;
	memset(&pc, 0, sizeof pc);
	pc.dither = k;
	f32 *const m = pc.fx_p;
	switch (turns & 3) {
	case 1: m[1] = kx; m[2] = -(f32)x * kx - e; m[3] = -ky; m[5] = (f32)(H - y) * ky - e; break;
	case 2: m[0] = -kx; m[2] = (f32)(W - x) * kx - e; m[4] = -ky; m[5] = (f32)(H - y) * ky - e; break;
	case 3: m[1] = -kx; m[2] = (f32)(W - x) * kx - e; m[3] = ky; m[5] = -(f32)y * ky - e; break;
	default: m[0] = kx; m[2] = -(f32)x * kx - e; m[4] = ky; m[5] = -(f32)y * ky - e; break;
	}
	m[6] = 1.0f / (f32)v->gpu.f.w; m[7] = 1.0f / (f32)v->gpu.f.h;
	v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->picture_pipe);
	v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &v->color_set[k], 0, NULL);
	v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
	v->vkCmdDraw(c, 3, 1, 0, 0);
}

/* The upright picture's image for a turned swapchain, w x h in the swapchain's format, its set and the turning pipeline,
 * made again when the size or the format changes. */
static bool turn_target(bust_vk *const v, int const w, int const h)
{
	turn_pipeline(v);
	if (!(v->upright.image && v->upright.w == w && v->upright.h == h && v->upright.format == v->swap_format)) {
		if (v->upright_set) {
			v->vkFreeDescriptorSets(v->dev, v->dpool, 1, &v->upright_set); v->upright_set = VK_NULL_HANDLE;
		}
		image_free(v, &v->upright);
		if (!image_make(v, &v->upright, v->swap_format, w, h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				VK_IMAGE_ASPECT_COLOR_BIT)) {
			return false;
		}
		v->upright_set = set_make_with(v, v->sampler, NULL, NULL, &v->upright);
	}
	return v->turn_pipe != VK_NULL_HANDLE && v->upright_set != VK_NULL_HANDLE;
}

/* The upright picture (v->upright) drawn turned over the whole of a swapchain image. */
static void turn_draw(bust_vk *const v, VkCommandBuffer const c, VkImageView const view)
{
	VkRenderingAttachmentInfo const ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, view, VK_IMAGE_LAYOUT_GENERAL,
		VK_RESOLVE_MODE_NONE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE, { { { 0 } } } };
	VkRenderingInfo const ri = { VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, { { 0, 0 }, { (u32)v->swap_iw, (u32)v->swap_ih } }, 1, 0, 1, &ca, NULL, NULL };
	v->vkCmdBeginRendering(c, &ri);
	VkViewport const vp = { 0.0f, 0.0f, (f32)v->swap_iw, (f32)v->swap_ih, 0.0f, 1.0f };
	VkRect2D const sc = { { 0, 0 }, { (u32)v->swap_iw, (u32)v->swap_ih } };
	v->vkCmdSetViewport(c, 0, 1, &vp);
	v->vkCmdSetScissor(c, 0, 1, &sc);
	push_consts pc;
	memset(&pc, 0, sizeof pc);
	pc.pass = v->turns;
	v->vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->turn_pipe);
	v->vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, v->layout, 0, 1, &v->upright_set, 0, NULL);
	v->vkCmdPushConstants(c, v->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
	v->vkCmdDraw(c, 3, 1, 0, 0);
	v->vkCmdEndRendering(c);
}

/* The post stage's set for the present (nearest k 0, linear 1), one per frame set (the last present may still read the
 * other's), written again each time: the colour target changes
 * places with the last frame's image (frame_swap), and the depth is there only for an effect that reads it. Binding 0
 * the depth alone (a float picture where there is none, which fx_depth then does not read), 2 the frame. */
static void post_set_write(bust_vk *const v, int const k)
{
	if (!v->post_set[k]) {
		VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, v->dpool, 1, &v->set_layout };
		if (v->vkAllocateDescriptorSets(v->dev, &ai, &v->post_set[k]) != VK_SUCCESS) {
			v->post_set[k] = VK_NULL_HANDLE; return;
		}
	}
	bool const depth = v->depth_sview != VK_NULL_HANDLE;
	VkDescriptorImageInfo const ii[3] = {
		{ v->sampler, depth ? v->depth_sview : v->dummy_rgba.view,
			depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL },
		{ v->sampler, v->dummy_rgba.view, VK_IMAGE_LAYOUT_GENERAL },
		{ k ? v->lsampler : v->sampler, v->color.view, VK_IMAGE_LAYOUT_GENERAL },
	};
	VkWriteDescriptorSet w[3];
	for (int b = 0; b < 3; b++) {
		w[b] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, v->post_set[k], (u32)b, 0, 1,
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[b], NULL, NULL };
	}
	v->vkUpdateDescriptorSets(v->dev, 3, w, 0, NULL);
	v->post_depth = depth && !v->soft && v->gpu.f.depth_buffer == BUST_DEPTH_SCENE;
}

/* A kind's buffers' passes (0 the post stage's, set 0 the frame's; 1 the screen stage's, the composed picture's), each its
 * own rendering into its image of this frame (front, fxb_sets_write), the images read by the next pass after a barrier. */
static void fx_passes(bust_vk *const v, VkCommandBuffer const c, int const kind, VkDescriptorSet const set0, f32 const *const param)
{
	for (int k = 0; k < v->fxb_n[kind]; k++) {
		vk_fxbuf const *const b = &v->fxb[kind][k];
		vk_image const *const im = &b->img[b->front];
		if (!b->pipe || !im->view || (b->when >= 0 && b->when < BUST_VK_FX_PARAMS && param[b->when] == 0.0f)) {
			continue;   /* nothing to draw with, or the parameter that switches the pass is 0 */
		}
		barrier(v, c);
		target_begin(v, c, im->view, im->w, im->h, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
		stage_draw(v, c, im->w, im->h, b->pipe, set0, param, 0, 0, im->w, im->h, v->fxb_set[kind][k], kind == 0, 0);
		v->vkCmdEndRendering(c);
	}
	if (v->fxb_n[kind]) {
		barrier(v, c);
	}
}

/* What a present needs made before its commands are recorded (nothing of the last present's still runs: its fence was
 * waited for): the stages' pipelines, the frame's set and, under a screen shader, the composed picture's target. Returns
 * whether the picture is composed. */
static bool present_prepare(bust_vk *const v, bool const linear, int const rw, int const rh)
{
	stage_pipelines(v);
	int const k = linear ? 1 : 0;
	if (v->post_pipe) {
		post_set_write(v, k);
		if (v->fxb_n[0] && fx_buffer_images(v, 0, v->gpu.f.w, v->gpu.f.h)) {
			fxb_sets_write(v, 0);
		}
	}
	bool const composed = v->screen_pipe && rw > 0 && rh > 0 && out_target(v, rw, rh);
	if (composed && v->fxb_n[1] && fx_buffer_images(v, 1, rw, rh)) {
		fxb_sets_write(v, 1);
	}
	return composed;
}

/* A present's commands into an image W x H (in VK_IMAGE_LAYOUT_GENERAL): black, the frame in the picture's rectangle
 * (a scene shader's post stage in place of the blit), the flat layer over it, a screen shader over both (the two composed
 * in `out` first, at the window's resolution), then the screen layer over the whole image. Each image takes one rendering,
 * which clears it where a draw is its first use; only the blit, which no rendering holds, has the image cleared ahead,
 * and then only where the picture leaves some of it bare.
 * Without a scene or screen shader, when a rendering is wanted anyway (a layer, or an image on its side: `turns`
 * quarter turns, the image H x W for an odd count), the frame is drawn in place of the blit and everything goes into the
 * image in that one rendering, turned: on a tile-based GPU each rendering or transfer more loads and stores a whole
 * image again. */
static void present_record(bust_vk *v, VkCommandBuffer const c, VkImage const image, VkImageView const view, int const W, int const H, bool const linear, bool const composed, int rx,
	int ry, int rw, int rh, int turns)
{
	/* the picture's target: the image at its rectangle, or the whole of `out` */
	VkImage const timg = composed ? v->out.image : image;
	VkImageView const tview = composed ? v->out.view : view;
	int const tw = composed ? rw : W, th = composed ? rh : H, tx = composed ? 0 : rx, ty = composed ? 0 : ry;
	int const k = linear ? 1 : 0;
	bool const post = v->post_pipe && v->post_set[k];
	bool const flat = v->gpu.f.flat_st.idx_count && v->gpu.f.fu_w > 0 && v->gpu.f.fu_h > 0 && tview && !v->soft;   /* an uploaded picture holds the layer */
	bool const screen = v->gpu.f.screen_st.idx_count && v->gpu.f.su_w > 0 && v->gpu.f.su_h > 0 && view;
	bool const covered = tx <= 0 && ty <= 0 && tx + rw >= tw && ty + rh >= th;
	if (!post && !composed && (turns || flat || screen) && view && picture_ready(v, k)) {
		target_begin(v, c, view, turns & 1 ? H : W, turns & 1 ? W : H, covered ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR);
		picture_draw(v, c, k, W, H, rx, ry, rw, rh, turns);
		v->draw_turns = turns;
		if (flat) {
			bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.flat_st);
			layer_draw(v, c, W, H, &v->fvbuf, &v->fibuf, rx, ry, rw, rh, (f32)v->gpu.f.fu_w, (f32)v->gpu.f.fu_h);
			bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.flat_st);
		}
		if (screen) {
			bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.screen_st);
			layer_draw(v, c, W, H, &v->svbuf, &v->sibuf, 0, 0, W, H, (f32)v->gpu.f.su_w, (f32)v->gpu.f.su_h);
			bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.screen_st);
		}
		v->draw_turns = 0;
		v->draw_nudge[0] = v->draw_nudge[1] = 0.0f;
		v->vkCmdEndRendering(c);
		barrier(v, c);
		return;
	}
	bool open = false;
	/* the post stage draws straight into an image on its side, as the picture above does, unless the picture is composed
	 * first (a screen shader) */
	int const pt = post && !composed && v->post_turn_pipe ? turns & 3 : 0;
	if (post) {
		/* the depth, which the frame left as an attachment, is read here and an attachment again at the end */
		if (v->depth_sview) {
			layout_to(v, c, v->depth.image, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
				VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
		}
		fx_passes(v, c, 0, v->post_set[k], v->fx_param);
		target_begin(v, c, tview, pt & 1 ? th : tw, pt & 1 ? tw : th, covered ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR);
		open = true;
		stage_draw(v, c, tw, th, pt ? v->post_turn_pipe : v->post_pipe, v->post_set[k], v->fx_param, tx, ty, rw, rh,
			v->fxb_n[0] ? v->fxb_set[0][v->fxb_n[0]] : VK_NULL_HANDLE, true, pt);
		v->draw_turns = pt;   /* the layers after it, turned with it (layer_draw) */
	} else {
		if (!covered) {
			VkClearColorValue const black = { { 0, 0, 0, 1 } };
			VkImageSubresourceRange const rg = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			v->vkCmdClearColorImage(c, timg, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &rg);
			barrier(v, c);
		}
		VkImageBlit const blit = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { { 0, 0, 0 }, { v->gpu.f.w, v->gpu.f.h, 1 } },
			{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { { tx, ty, 0 }, { tx + rw, ty + rh, 1 } } };
		v->vkCmdBlitImage(c, v->color.image, VK_IMAGE_LAYOUT_GENERAL, timg, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
			linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
		if (flat || (screen && !composed)) {
			barrier(v, c);
			target_begin(v, c, tview, tw, th, VK_ATTACHMENT_LOAD_OP_LOAD);
			open = true;
		}
	}
	if (flat) {   /* the flat layer over the picture */
		bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.flat_st);
		layer_draw(v, c, tw, th, &v->fvbuf, &v->fibuf, tx, ty, rw, rh, (f32)v->gpu.f.fu_w, (f32)v->gpu.f.fu_h);
		bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.flat_st);
	}
	if (composed) {   /* the composed picture through the screen shader, the image black around it */
		if (open) {
			v->vkCmdEndRendering(c);
		}
		barrier(v, c);
		fx_passes(v, c, 1, v->out_set, v->sfx_param);
		target_begin(v, c, view, W, H, VK_ATTACHMENT_LOAD_OP_CLEAR);
		open = true;
		stage_draw(v, c, W, H, v->screen_pipe, v->out_set, v->sfx_param, rx, ry, rw, rh, v->fxb_n[1] ? v->fxb_set[1][v->fxb_n[1]] : VK_NULL_HANDLE, false, 0);
	}
	if (screen) {   /* the screen layer over the whole window */
		bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.screen_st);
		layer_draw(v, c, W, H, &v->svbuf, &v->sibuf, 0, 0, W, H, (f32)v->gpu.f.su_w, (f32)v->gpu.f.su_h);
		bust_gpu_stream_swap(&v->gpu.f.st, &v->gpu.f.screen_st);
	}
	v->draw_turns = 0;
	v->draw_nudge[0] = v->draw_nudge[1] = 0.0f;
	if (open) {
		v->vkCmdEndRendering(c);
	}
	if (post && v->depth_sview) {
		layout_to(v, c, v->depth.image, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
			VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
	}
	barrier(v, c);
}

void bust_vk_present(bust_vk *v, int const win_w, int const win_h, bool const linear, bool const vsync, int rx, int ry, int rw, int rh)
{
	if (!v || !v->surface || win_w <= 0 || win_h <= 0) {
		return;
	}
	bust_vk_finish(v);
	if (atomic_exchange(&v->swap_stale, false)) {
		swapchain_free(v);   /* the last present's word */
	}
	if (!v->swapchain || v->swap_w != win_w || v->swap_h != win_h || v->swap_vsync != vsync) {
		if (!swapchain_make(v, win_w, win_h, vsync)) {
			return;
		}
	}
	sub_wait(v, v->pseq);
	v->vkWaitForFences(v->dev, 1, &v->pfence, VK_TRUE, UINT64_MAX);
	if (v->one_frame) {
		sub_wait(v, v->other.pseq); v->vkWaitForFences(v->dev, 1, &v->other.pfence, VK_TRUE, UINT64_MAX);
	}
	u32 img = 0;
	pthread_mutex_lock(&v->swap_mu);   /* not while the last present is being made */
	VkResult ar = v->vkAcquireNextImageKHR(v->dev, v->swapchain, UINT64_MAX, v->acquired, VK_NULL_HANDLE, &img);
	pthread_mutex_unlock(&v->swap_mu);
	if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
		swapchain_free(v); return;
	}
	if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
		return;
	}
	if (rw <= 0 || rh <= 0) {
		rx = ry = 0; rw = v->swap_w; rh = v->swap_h;
	}
	bool const composed = present_prepare(v, linear, rw, rh);
	/* a turned swapchain's image takes the picture turned in present_record's one rendering, a scene shader's post stage
	 * included; a screen shader's picture is composed upright first and then turned into it */
	bool const post = v->post_pipe && v->post_set[linear ? 1 : 0];
	bool const direct = !composed && (post ? v->post_turn_pipe != VK_NULL_HANDLE : picture_ready(v, linear ? 1 : 0));
	bool const turned = v->turns && !direct && turn_target(v, v->swap_w, v->swap_h);
	v->vkResetFences(v->dev, 1, &v->pfence);
	VkCommandBuffer c = v->pcmd;
	v->vkResetCommandBuffer(c, 0);
	VkCommandBufferBeginInfo const bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
	v->vkBeginCommandBuffer(c, &bi);
	layout_to(v, c, v->swap_images[img], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
	if (turned) {   /* the upright picture into its own image, then turned into the swapchain's */
		barrier(v, c);
		present_record(v, c, v->upright.image, v->upright.view, v->swap_w, v->swap_h, linear, composed, rx, ry, rw, rh, 0);
		turn_draw(v, c, v->swap_views[img]);
		barrier(v, c);
	} else {
		present_record(v, c, v->swap_images[img], v->swap_views[img], v->swap_w, v->swap_h, linear, composed, rx, ry, rw, rh,
			direct ? v->turns : 0);
	}
	layout_to(v, c, v->swap_images[img], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
	v->vkEndCommandBuffer(c);
	sub_post(v, &(vk_job){ c, v->pfence, v->acquired, v->rendered[img & 7], v->swapchain, img }, true);
	v->slot_used = true;
}

bool bust_vk_present_read(bust_vk *const v, int const win_w, int const win_h, bool const linear, int rx, int ry, int rw, int rh, u32 *const out)
{
	return bust_vk_present_read_turned(v, 0, win_w, win_h, linear, rx, ry, rw, rh, out);
}

bool bust_vk_present_read_turned(bust_vk *const v, int turns, int const win_w, int const win_h, bool const linear, int rx, int ry, int rw, int rh, u32 *const out)
{
	if (!v || !out || win_w <= 0 || win_h <= 0) {
		return false;
	}
	bust_vk_finish(v);
	wait_all(v);
	if (rw <= 0 || rh <= 0) {
		rx = ry = 0; rw = win_w; rh = win_h;
	}
	turns &= 3;
	int const iw = turns & 1 ? win_h : win_w, ih = turns & 1 ? win_w : win_h;
	vk_image win;
	memset(&win, 0, sizeof win);
	if (!image_make(v, &win, v->swap_format, iw, ih, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
			| VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
		return false;
	}
	vk_buffer st;
	if (!buffer_make_for(v, &st, (VkDeviceSize)win_w * win_h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) {
		image_free(v, &win); return false;
	}
	bool const composed = present_prepare(v, linear, rw, rh);
	VkCommandBuffer c = one_begin(v);
	barrier(v, c);
	present_record(v, c, win.image, win.view, win_w, win_h, linear, composed, rx, ry, rw, rh, turns);
	VkBufferImageCopy const rg = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { (u32)iw, (u32)ih, 1 } };
	v->vkCmdCopyImageToBuffer(c, win.image, VK_IMAGE_LAYOUT_GENERAL, st.buf, 1, &rg);
	barrier(v, c);
	one_end(v);
	u8 const *const px = (u8 const *)st.map;
	bool const bgr = v->swap_format == VK_FORMAT_B8G8R8A8_UNORM || v->swap_format == VK_FORMAT_B8G8R8A8_SRGB;
	for (int y = 0; y < win_h; y++) {
		for (int x = 0; x < win_w; x++) {
			/* the upright pixel's place in the image (turn_rect's turn, pixel centres) */
			int const sx = turns == 1 ? win_h - 1 - y : turns == 2 ? win_w - 1 - x : turns == 3 ? y : x;
			int const sy = turns == 1 ? x : turns == 2 ? win_h - 1 - y : turns == 3 ? win_w - 1 - x : y;
			u8 const *const q = px + ((size_t)sy * iw + sx) * 4;
			out[(size_t)y * win_w + x] = 0xff000000u | ((u32)q[bgr ? 2 : 0] << 16) | ((u32)q[1] << 8) | q[bgr ? 0 : 2];
		}
	}
	buffer_free(v, &st);
	image_free(v, &win);
	return true;
}

bool bust_vk_present_offscreen(bust_vk *const v, int const win_w, int const win_h, bool const linear)
{
	if (!v || win_w <= 0 || win_h <= 0) {
		return false;
	}
	bust_vk_finish(v);
	wait_all(v);
	if (v->off.image && (v->off.w != win_w || v->off.h != win_h)) {
		image_free(v, &v->off);
	}
	if (!v->off.image && !image_make(v, &v->off, v->swap_format, win_w, win_h, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
			VK_IMAGE_ASPECT_COLOR_BIT)) {
		return false;
	}
	bool const composed = present_prepare(v, linear, win_w, win_h);
	VkCommandBuffer const c = one_begin(v);
	barrier(v, c);
	present_record(v, c, v->off.image, v->off.view, win_w, win_h, linear, composed, 0, 0, win_w, win_h, 0);
	barrier(v, c);
	one_end(v);
	return true;
}

/* ── shader effects ────────────────────────────────────────────────────────────────────────────────────────── */

u32 bust_vk_take_unwrapped(bust_vk *const v)
{
	u32 const n = v ? v->stat_unwrapped : 0;
	if (v) {
		v->stat_unwrapped = 0;
	}
	return n;
}

void bust_vk_take_stored(bust_vk *const v, u32 *const draws, u32 *const resolved)
{
	*draws = v ? v->stat_stored : 0;
	*resolved = v ? v->stat_resolved : 0;
	if (v) {
		v->stat_stored = v->stat_resolved = 0;
	}
}

bool bust_vk_store_info(bust_vk const *const v, int *const w, int *const h, long *const used, long *const lost, int *const views)
{
	if (!v || !v->gpu.store.on) {
		return false;
	}
	bust_gpu_store const *const s = &v->gpu.store;
	*w = v->store.image ? s->w : 0;
	*h = v->store.image ? s->h : 0;
	*used = s->used;
	*lost = s->lost;
	*views = 0;
	for (int i = 0; i < s->view_count; i++) {
		*views += s->view[i].ready;
	}
	return true;
}

void bust_vk_take_stats(bust_vk *const v, u32 *const draws, u32 *const vertices)
{
	*draws = v ? v->stat_draws : 0;
	*vertices = v ? v->stat_vertices : 0;
	if (v) {
		v->stat_draws = v->stat_vertices = 0;
	}
}

void bust_vk_set_time(bust_vk *const v, f32 const seconds)
{
	if (v) {
		v->fx_time = seconds;
	}
}
void bust_vk_set_fx_view(bust_vk *const v, f32 const *const view)
{
	if (v && view) {
		memcpy(v->fx_view, view, sizeof v->fx_view);
	}
}

void bust_vk_set_fx_state(bust_vk *const v, f32 const *const st)
{
	if (v && st) {
		memcpy(v->fx_state, st, sizeof v->fx_state);
	}
}
void bust_vk_set_outline(bust_vk *const v, bool const on)
{
	if (v) {
		v->hull_on = on;
	}
}

bool bust_vk_effect_on(bust_vk const *const v) { return v && (v->fx_shade_fs || v->fx_post_fs || v->fx_vs || v->fx_hull_vs); }
bool bust_vk_screen_effect_on(bust_vk const *const v) { return v && v->fx_screen_fs; }

/* A scene shader's pipelines dropped (each is made again at its next use, the meshes' with a round's load): its stages'
 * modules go, or a parameter changed, which the pipelines hold as constants (fx_spec). */
static void fx_pipes_free(bust_vk *const v)
{
	bust_vk_warm_wait(v);   /* the warm thread may be making pipelines with the modules and values of before */
	wait_all(v);
	store_stop(v);
	v->fx_gen++;
	for (int k = 0; k < v->fxb_n[0]; k++) {
		if (v->fxb[0][k].pipe) {
			v->vkDestroyPipeline(v->dev, v->fxb[0][k].pipe, NULL); v->fxb[0][k].pipe = VK_NULL_HANDLE;
		}
	}
	if (v->hull_pipe) {   /* made with the effect's own hull module and values, or for the next one's */
		v->vkDestroyPipeline(v->dev, v->hull_pipe, NULL); v->hull_pipe = VK_NULL_HANDLE;
	}
	for (int a = 0; a < PIPE_TEXTURES; a++) {
		for (int b = 0; b < 2; b++) {
			for (int c = 0; c < 6; c++) {
				if (v->fxpipes[a][b][c]) {
					v->vkDestroyPipeline(v->dev, v->fxpipes[a][b][c], NULL); v->fxpipes[a][b][c] = VK_NULL_HANDLE;
				}
			}
		}
	}
	for (int a = 0; a < PIPE_TEXTURES; a++) {
		for (int b = 0; b < 2; b++) {
			for (int c = 0; c < 6; c++) {
				if (v->mfxpipes[a][b][c]) {
					v->vkDestroyPipeline(v->dev, v->mfxpipes[a][b][c], NULL); v->mfxpipes[a][b][c] = VK_NULL_HANDLE;
				}
			}
		}
	}
	if (v->post_pipe) {
		v->vkDestroyPipeline(v->dev, v->post_pipe, NULL); v->post_pipe = VK_NULL_HANDLE;
	}
	if (v->post_turn_pipe) {
		v->vkDestroyPipeline(v->dev, v->post_turn_pipe, NULL); v->post_turn_pipe = VK_NULL_HANDLE;
	}
}

void bust_vk_set_filter(bust_vk *const v, int const filter, bool const letters)
{
	if (!v || (v->gpu.filter == filter && v->gpu.letters == letters)) {
		return;
	}
	fx_pipes_free(v);   /* waits for the GPU and the warm thread too */
	for (int k = 0; k < PIPE_TEXTURES * 2 * 6; k++) {
		VkPipeline *const p[2] = { &v->pipes[k / 12][k / 6 % 2][k % 6], &v->mpipes[k / 12][k / 6 % 2][k % 6] };
		for (int i = 0; i < 2; i++) {
			if (*p[i]) {
				v->vkDestroyPipeline(v->dev, *p[i], NULL); *p[i] = VK_NULL_HANDLE;
			}
		}
	}
	spipes_free(v);
	v->gpu.filter = filter;
	v->gpu.letters = letters;
}

static void fx_free(bust_vk *const v)
{
	fx_pipes_free(v);
	VkShaderModule *const mods[4] = { &v->fx_shade_fs, &v->fx_vs, &v->fx_mesh_vs, &v->fx_hull_vs };
	for (int k = 0; k < 4; k++) {
		if (*mods[k]) {
			v->vkDestroyShaderModule(v->dev, *mods[k], NULL); *mods[k] = VK_NULL_HANDLE;
		}
	}
	if (v->fx_post_fs) {
		v->vkDestroyShaderModule(v->dev, v->fx_post_fs, NULL); v->fx_post_fs = VK_NULL_HANDLE;
	}
	fx_buffers_free(v, 0);
	v->fx_params = 0;
}

static void screen_fx_free(bust_vk *const v)
{
	wait_all(v);
	if (v->screen_pipe) {
		v->vkDestroyPipeline(v->dev, v->screen_pipe, NULL); v->screen_pipe = VK_NULL_HANDLE;
	}
	if (v->fx_screen_fs) {
		v->vkDestroyShaderModule(v->dev, v->fx_screen_fs, NULL); v->fx_screen_fs = VK_NULL_HANDLE;
	}
	fx_buffers_free(v, 1);
	v->sfx_params = 0;
}

/* A kind's buffers' passes (bust_vk_effect.buffers). */
static bool fx_buffers_make(bust_vk *const v, int const kind, bust_vk_effect const *const fx, char *const err, size_t const err_size)
{
	if (fx->buffers < 0 || fx->buffers > BUST_VK_FX_BUFFERS) {
		if (err && err_size) {
			snprintf(err, err_size, "too many buffers");
		}
		return false;
	}
	for (int k = 0; k < fx->buffers; k++) {
		vk_fxbuf *const b = &v->fxb[kind][k];
		if (!fx->buf_code[k] || !stage_module(v, fx, BUST_VK_FX_BUFFER, k, &b->fs, err, err_size)) {
			if (err && err_size && !fx->buf_code[k]) {
				snprintf(err, err_size, "buffer %d has no code", k);
			}
			fx_buffers_free(v, kind);
			return false;
		}
		f32 const s = fx->buf_scale[k];
		b->scale = s <= 0.0f ? 1.0f : s < 0.05f ? 0.05f : s > 1.0f ? 1.0f : s;
		b->when = fx->buf_when[k] - 1;
		v->fxb_n[kind] = k + 1;
	}
	return true;
}

/* A build of an effect's stage as a module (vk_fx.h), none when the effect has no such stage; false when its GLSL does
 * not compile (`err` says where). */
static bool stage_module(bust_vk *const v, bust_vk_effect const *const fx, bust_vk_fx_stage const stage, int const buffer, VkShaderModule *const m,
	char *const err, size_t const err_size)
{
	char const *const code = stage == BUST_VK_FX_SHADE ? fx->shade : stage == BUST_VK_FX_POST ? fx->post : stage == BUST_VK_FX_SCREEN ? fx->screen
		: stage == BUST_VK_FX_BUFFER ? fx->buf_code[buffer] : stage == BUST_VK_FX_OUTLINE ? fx->outline : fx->vertex;
	*m = VK_NULL_HANDLE;
	if (!code) {
		return true;
	}
	/* the builds made ahead (bust_vk_set_effect_built), else compiled here */
	if (v->fx_built) {
		bust_vk_fx_built const *const b = v->fx_built;
		u32 const *const made = stage == BUST_VK_FX_BUFFER ? b->buf_spv[buffer] : b->spv[stage];
		size_t const count = stage == BUST_VK_FX_BUFFER ? b->buf_words[buffer] : b->words[stage];
		*m = made ? shader(v, made, count * sizeof(u32)) : VK_NULL_HANDLE;
		if (!*m && err && err_size) {
			snprintf(err, err_size, made ? "the device does not take the stage's module" : "a stage was not built");
		}
		return *m != VK_NULL_HANDLE;
	}
	size_t words = 0;
	u32 *const spv = bust_vk_fx_build(fx, stage, buffer, &words, err, err_size);
	if (!spv) {
		return false;
	}
	*m = shader(v, spv, words * sizeof(u32));
	bust_free(spv);
	if (!*m && err && err_size) {
		snprintf(err, err_size, "the device does not take the stage's module");
	}
	return *m != VK_NULL_HANDLE;
}

static bool set_effect(bust_vk *v, bust_vk_effect const *fx, char *err, size_t err_size);
static bool set_screen_effect(bust_vk *v, bust_vk_effect const *fx, char *err, size_t err_size);

bool bust_vk_set_effect(bust_vk *const v, bust_vk_effect const *const fx, char *const err, size_t const err_size)
{
	bool const ok = set_effect(v, fx, err, err_size);
	bust_shc_release(false);
	return ok;
}

bool bust_vk_set_screen_effect(bust_vk *const v, bust_vk_effect const *const fx, char *const err, size_t const err_size)
{
	bool const ok = set_screen_effect(v, fx, err, err_size);
	bust_shc_release(false);
	return ok;
}

bool bust_vk_effect_settable(bust_vk *const v)
{
	if (!v || !v->warm_on || atomic_load(&v->warm_finished)) {
		return true;
	}
	atomic_store(&v->warm_stop, true);   /* it ends after the pipeline it is making */
	v->warm_cut = true;
	return false;
}

bool bust_vk_set_effect_built(bust_vk *const v, bust_vk_effect const *const fx, bool const screen, struct bust_vk_fx_built const *const built,
	char *const err, size_t const err_size)
{
	if (!v) {
		return false;
	}
	v->fx_built = built;
	bool const ok = screen ? set_screen_effect(v, fx, err, err_size) : set_effect(v, fx, err, err_size);
	v->fx_built = NULL;
	if (v->warm_cut && !screen) {   /* the load's warm, stopped for this: again, with the effect's pipelines */
		v->warm_cut = false;
		bust_vk_warm_begin(v);
	}
	return ok;
}

static bool set_effect(bust_vk *const v, bust_vk_effect const *const fx, char *const err, size_t const err_size)
{
	if (err && err_size) {
		err[0] = 0;
	}
	if (!v) {
		return false;
	}
	fx_free(v);
	/* a post stage that reads the depth keeps the depth image: the target is made again for it, and again without it */
	bool const want = fx && fx->post && fx->depth;
	if (want != v->fx_depth) {
		v->fx_depth = want;
		if (v->gpu.f.w > 0 && v->gpu.f.h > 0) {
			make_target(v, v->gpu.f.w, v->gpu.f.h);
		}
	}
	if (!fx || (!fx->shade && !fx->post && !fx->vertex && !fx->outline)) {
		return true;
	}
	bool ok = stage_module(v, fx, BUST_VK_FX_SHADE, 0, &v->fx_shade_fs, err, err_size);
	ok = ok && stage_module(v, fx, BUST_VK_FX_POST, 0, &v->fx_post_fs, err, err_size);
	ok = ok && stage_module(v, fx, BUST_VK_FX_VERTEX, 0, &v->fx_vs, err, err_size);
	ok = ok && stage_module(v, fx, BUST_VK_FX_MESH_VERTEX, 0, &v->fx_mesh_vs, err, err_size);
	ok = ok && stage_module(v, fx, BUST_VK_FX_OUTLINE, 0, &v->fx_hull_vs, err, err_size);
	if (!ok) {
		fx_free(v);
		return false;
	}
	if (fx->buffers > 0 && (!fx->post || !fx_buffers_make(v, 0, fx, err, err_size))) {
		if (!fx->post && err && err_size) {
			snprintf(err, err_size, "buffers need a post stage");
		}
		fx_free(v);
		return false;
	}
	v->fx_params = fx->params < 0 ? 0 : fx->params > BUST_VK_FX_PARAMS ? BUST_VK_FX_PARAMS : fx->params;
	memset(v->fx_param, 0, sizeof v->fx_param);
	for (int k = 0; k < v->fx_params; k++) {
		v->fx_param[k] = fx->param[k];
	}
	return true;
}

void bust_vk_set_effect_params(bust_vk *const v, f32 const *const p, int const n)
{
	if (!v || !p) {
		return;
	}
	bool changed = false;
	for (int k = 0; k < n && k < v->fx_params; k++) {
		changed = changed || v->fx_param[k] != p[k];
	}
	if (!changed) {
		return;
	}
	fx_pipes_free(v);   /* the values are the pipelines' constants */
	for (int k = 0; k < n && k < v->fx_params; k++) {
		v->fx_param[k] = p[k];
	}
}

static bool set_screen_effect(bust_vk *const v, bust_vk_effect const *const fx, char *const err, size_t const err_size)
{
	if (err && err_size) {
		err[0] = 0;
	}
	if (!v) {
		return false;
	}
	screen_fx_free(v);
	if (!fx || !fx->screen) {
		return true;
	}
	if (!stage_module(v, fx, BUST_VK_FX_SCREEN, 0, &v->fx_screen_fs, err, err_size)) {
		return false;
	}
	if (!fx_buffers_make(v, 1, fx, err, err_size)) {
		screen_fx_free(v);
		return false;
	}
	v->sfx_params = fx->params < 0 ? 0 : fx->params > BUST_VK_FX_PARAMS ? BUST_VK_FX_PARAMS : fx->params;
	memset(v->sfx_param, 0, sizeof v->sfx_param);
	for (int k = 0; k < v->sfx_params; k++) {
		v->sfx_param[k] = fx->param[k];
	}
	return true;
}

void bust_vk_set_screen_effect_params(bust_vk *const v, f32 const *const p, int const n)
{
	if (!v || !p) {
		return;
	}
	bool changed = false;
	for (int k = 0; k < n && k < v->sfx_params; k++) {
		changed = changed || v->sfx_param[k] != p[k];
	}
	if (!changed) {
		return;
	}
	wait_all(v);   /* the values are the pipelines' constants: the screen stage's and its buffers' are made again */
	if (v->screen_pipe) {
		v->vkDestroyPipeline(v->dev, v->screen_pipe, NULL); v->screen_pipe = VK_NULL_HANDLE;
	}
	for (int k = 0; k < v->fxb_n[1]; k++) {
		if (v->fxb[1][k].pipe) {
			v->vkDestroyPipeline(v->dev, v->fxb[1][k].pipe, NULL); v->fxb[1][k].pipe = VK_NULL_HANDLE;
		}
	}
	for (int k = 0; k < n && k < v->sfx_params; k++) {
		v->sfx_param[k] = p[k];
	}
}

void bust_vk_upload_frame(bust_vk *const v, u32 const *const px, int const w, int const h)
{
	if (!v || !px || w < 1 || h < 1) {
		return;
	}
	if (w != v->gpu.f.w || h != v->gpu.f.h) {
		bust_vk_resize(v, w, h);
	}
	if (!v->color.image) {
		return;
	}
	size_t const n = (size_t)w * h;
	bool const packed = v->target_format == VK_FORMAT_R5G6B5_UNORM_PACK16;
	u8 *const rgba = bust_alloc(n * (packed ? 2 : 4));
	if (!rgba) {
		return;
	}
	for (size_t i = 0; packed && i < n; i++) {   /* each channel to the nearest of its 5 or 6 bits, as the GPU stores a colour */
		u32 const c = px[i];
		u16 const p = (u16)(((((c >> 16) & 0xff) * 31 + 127) / 255) << 11 | ((((c >> 8) & 0xff) * 63 + 127) / 255) << 5 | (((c & 0xff) * 31 + 127) / 255));
		memcpy(rgba + i * 2, &p, sizeof p);
	}
	for (size_t i = 0; !packed && i < n; i++) {
		u32 const c = px[i];
		rgba[i * 4] = (u8)(c >> 16); rgba[i * 4 + 1] = (u8)(c >> 8); rgba[i * 4 + 2] = (u8)c; rgba[i * 4 + 3] = 255;
	}
	wait_all(v);   /* the frame's commands and the last present's may still read the target */
	image_upload(v, &v->color, 0, 0, w, h, rgba, packed ? 2 : 4, w);
	flush_uploads(v);
	bust_free(rgba);
	v->soft = true;
}

/* One line of the report: a named block's size, and its picture's size for an image. */
static VkDeviceSize report_line(char const *const name, VkDeviceSize const bytes, int const w, int const h, char const *const note)
{
	if (!bytes) {
		return 0;
	}
	if (w > 0) {
		bust_infof("vulkan memory: %-22s %8.2f MB  %d x %d%s\n", name, (double)bytes / 1048576.0, w, h, note);
	} else {
		bust_infof("vulkan memory: %-22s %8.2f MB%s\n", name, (double)bytes / 1048576.0, note);
	}
	return bytes;
}

static VkDeviceSize report_image(char const *const name, vk_image const *const im)
{
	return im->image ? report_line(name, im->bytes, im->w, im->h, im->lazy ? "  (lazily allocated: committed by the GPU as it needs)" : "") : 0;
}

void bust_vk_memory_report(bust_vk *const v)
{
	if (!v) {
		return;
	}
	VkDeviceSize sum = 0;
	sum += report_image("target colour", &v->color);
	sum += report_image("target depth+stencil", &v->depth);
	sum += report_image("last frame's copy", &v->frame);
	sum += report_image("window-size picture", &v->out);
	sum += report_image("upright picture", &v->upright);
	sum += report_image("atlas, index planes", &v->atlas_index);
	sum += report_image("atlas, palettes", &v->atlas_pal);
	sum += report_image("store", &v->store);
	VkDeviceSize own = 0;
	int owned = 0;
	for (u32 i = 0; i < v->gpu.tex_cap; i++) {
		vk_image const *const im[3] = { &v->tex[i].index, &v->tex[i].pal, &v->tex[i].direct };
		for (int k = 0; k < 3; k++) {
			if (im[k]->image) {
				own += im[k]->bytes; owned++;
			}
		}
	}
	char note[64];
	snprintf(note, sizeof note, "  (%d images)", owned);
	sum += report_line("textures of their own", own, 0, 0, note);
	/* the swapchain's images are the window system's: their size is the surface's, four bytes a pixel */
	snprintf(note, sizeof note, "  (%u images of %d x %d, the window system's; estimated)", v->swap_count, v->swap_iw, v->swap_ih);
	VkDeviceSize const swap = v->swapchain ? (VkDeviceSize)v->swap_count * (VkDeviceSize)v->swap_iw * (VkDeviceSize)v->swap_ih * 4 : 0;
	report_line("swapchain", swap, 0, 0, note);
	struct { char const *name; VkDeviceSize bytes; } const buf[] = {
		{ "scene vertices+indices", v->vbuf.size + v->ibuf.size + v->other.vbuf.size + v->other.ibuf.size },
		{ "layer vertices+indices", v->svbuf.size + v->sibuf.size + v->fvbuf.size + v->fibuf.size
			+ v->other.svbuf.size + v->other.sibuf.size + v->other.fvbuf.size + v->other.fibuf.size },
		{ "mesh face records", v->mbuf.size },
		{ "mesh order+uniforms", v->obuf.size + v->other.obuf.size + v->mubo[0].size + v->mubo[1].size + v->mubo[2].size
			+ v->other.mubo[0].size + v->other.mubo[1].size + v->other.mubo[2].size },
		{ "upload staging", v->stage.size + v->other.stage.size },
		{ "read-back", v->rbuf.size },
	};
	for (size_t i = 0; i < sizeof buf / sizeof buf[0]; i++) {
		sum += report_line(buf[i].name, buf[i].bytes, 0, 0, "");
	}
	report_line("the engine's total", sum, 0, 0, "  (without the swapchain)");
}

void bust_vk_release_readback(bust_vk *const v)
{
	if (!v) {
		return;
	}
	flush_uploads(v);
	wait_all(v);   /* the frames in flight read their staging buffers */
	buffer_free(v, &v->rbuf);
	buffer_free(v, &v->stage);
	buffer_free(v, &v->other.stage);
	v->stage_used = 0;
	/* the frame's lists and their buffers, both frames' sets: a still's text drawn pixel by pixel made them many times a
	 * frame's size (buffers_fit and layer_draw make them again at the next frame's) */
	if (!v->bake_pending) {
		bust_gpu_frame_trim(&v->gpu.f);
		bust_gpu_stream_free(&v->bake_st);
		vk_buffer *const bufs[] = { &v->vbuf, &v->ibuf, &v->svbuf, &v->sibuf, &v->fvbuf, &v->fibuf,
			&v->other.vbuf, &v->other.ibuf, &v->other.svbuf, &v->other.sibuf, &v->other.fvbuf, &v->other.fibuf };
		for (size_t i = 0; i < sizeof bufs / sizeof bufs[0]; i++) {
			buffer_free(v, bufs[i]);
		}
	}
}

/* ── the GPU meshes (gfx.h; gfx_gl.c's bust_gl_mesh_* item for item) ───────────────────────────────────────── */

_Static_assert(sizeof(bust_mesh_rec) == 128, "mesh.vert's FACE: eight groups of four words");

bool bust_vk_mesh_capable(bust_vk const *const v) { return v && v->mesh_ok; }
int bust_vk_max_frame(bust_vk const *const v) { return v ? v->image_max : 0; }

void bust_vk_mesh_records(bust_vk *const v, bust_mesh_rec const *const vtx, int first, int count, int const total)
{
	if (!v || !v->mesh_ok) {
		return;
	}
	if (!vtx || total <= 0) {   /* the meshes are gone (gfx.c bust_gfx_mesh_reset): nothing of them waits any more */
		v->mesh_v = NULL;
		v->mesh_block[0] = NULL;
		return;
	}
	if (v->mesh_v) {   /* a range still waiting: the two as one */
		int const end = first + count > v->mesh_first + v->mesh_count ? first + count : v->mesh_first + v->mesh_count;
		if (v->mesh_first < first) {
			first = v->mesh_first;
		}
		count = end - first;
	}
	v->mesh_v = vtx;
	v->mesh_first = first;
	v->mesh_count = count;
	v->mesh_total = total;
}

void bust_vk_mesh_frame(bust_vk *const v, s32 const (*node_m)[3][4], s32 const (*node_l)[3][4], s32 const (*mesh_i)[4][4], f32 const (*mesh_f)[3][4],
	bool const whole_pixels)
{
	if (!v || !v->mesh_ok) {
		return;
	}
	v->gpu.f.mesh_frame = true;
	v->gpu.f.mesh_whole = whole_pixels;
	v->mesh_block[0] = node_m;
	v->mesh_block[1] = node_l;
	v->mesh_block[2] = mesh_i;
	v->mesh_block[3] = mesh_f;
}

#endif
