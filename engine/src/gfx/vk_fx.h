/* vk_fx.h — a shader effect's stages built for the Vulkan back end (gfx_vk.h bust_vk_effect): the back end's own
 * shader text (src/gfx/vk) with the effect's parameters as specialisation constants, the effects' library and the
 * stage's code at its marker, compiled by the engine's compiler (shc.h). What OpenGL's driver compiles from the same
 * pieces (gfx_gl.c). Nothing here touches the device: an effect's builds may be made on any thread
 * (bust_vk_fx_build_all) and handed to the back end when they are ready (gfx_vk.h bust_vk_set_effect_built). */
#ifndef BUST_GFX_VK_FX_H
#define BUST_GFX_VK_FX_H

#include "gfx_vk.h"

/* The builds: the shade stage in the scene's fragment shader, the post and the screen stage and a buffer's pass in
 * theirs, the vertex stage in the polygons' vertex shader and again in the meshes', an outline's code in the meshes'
 * hull. */
typedef enum { BUST_VK_FX_SHADE, BUST_VK_FX_POST, BUST_VK_FX_SCREEN, BUST_VK_FX_BUFFER, BUST_VK_FX_VERTEX, BUST_VK_FX_MESH_VERTEX,
	BUST_VK_FX_OUTLINE } bust_vk_fx_stage;

enum { BUST_VK_FX_STAGES = BUST_VK_FX_OUTLINE + 1 };

/* The SPIR-V of one build of `fx` (`buffer`: which buffer's pass, for BUST_VK_FX_BUFFER): its words (bust_free them)
 * and their count; NULL with the compiler's error in `err`, its line the stage's own ("the shade stage: line 3: ...").
 * Taken from the disk cache when the same text was compiled before (bust_vk_fx_cache_dir), and kept there. */
u32 *bust_vk_fx_build(bust_vk_effect const *fx, bust_vk_fx_stage stage, int buffer, size_t *words, char *err, size_t err_size);

/* Every build of an effect: the stages it has, by bust_vk_fx_stage, and its buffers' passes. */
typedef struct bust_vk_fx_built {
	u32 *spv[BUST_VK_FX_STAGES];
	size_t words[BUST_VK_FX_STAGES];
	u32 *buf_spv[BUST_VK_FX_BUFFERS];
	size_t buf_words[BUST_VK_FX_BUFFERS];
} bust_vk_fx_built;
/* The builds bust_vk_set_effect (`screen` false: shade, post, vertex, the meshes' vertex, outline, the post stage's
 * buffers) or bust_vk_set_screen_effect (`screen`: the screen stage and its buffers) makes its modules from, the
 * compiler's memory released after; false with the first error in `err` and nothing kept. */
bool bust_vk_fx_build_all(bust_vk_effect const *fx, bool screen, bust_vk_fx_built *out, char *err, size_t err_size);
void bust_vk_fx_built_free(bust_vk_fx_built *b);

/* The directory the builds are kept in between runs (the caller makes it), NULL none (the start): a file
 * per text compiled, named by the text's hash, so glslang runs once for an effect's stage on a machine and again only
 * when its code, the engine's shaders or the compiler change. Over BUST_VK_FX_CACHE_MAX files the directory is
 * emptied when it is named. */
enum { BUST_VK_FX_CACHE_MAX = 96 };
void bust_vk_fx_cache_dir(char const *dir);
/* How many builds were compiled and how many came from the cache, since the start (the tests'). */
void bust_vk_fx_counts(int *compiled, int *cached);

/* One of the back end's own shaders (its file's name in src/gfx/vk: "scene.frag"; `hull`: mesh.vert's hull build)
 * compiled by the engine's compiler instead of taken from vk/spirv.h: what $BUST_VK_SHC=1 runs the back end on, so the
 * tests that compare its pictures check the compiler. NULL when it does not compile (logged). */
u32 *bust_vk_fx_builtin(char const *file, bool hull, size_t *words);
/* The file's text as the engine was built with it (vk/glsl.h; mesh.vert without its version line), its stage in
 * `stage` (shc.h BUST_SHC_*); NULL for a file the back end has not. */
char const *bust_vk_fx_text(char const *file, int *stage);

#endif
