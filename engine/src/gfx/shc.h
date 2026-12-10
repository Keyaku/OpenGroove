/* shc.h — the engine's shader compiler: GLSL to SPIR-V, for the Vulkan back end (built with BUST_VULKAN).
 *
 * Vulkan takes SPIR-V and a shader effect is GLSL inside a Lua file (app/shaders.h), so the back end compiles an effect's
 * stages itself: its own shader's text (src/gfx/vk, the texts of vk/glsl.h) with the effects' library and the effect's
 * code at the marker (vk_fx.h). The compiler is glslang, Khronos' reference GLSL compiler, linked in (glslang.cmake,
 * tools/glslang.sh): GLSL 4.50 for Vulkan, whole; SPIR-V 1.3, as plain as the text reads (the driver's own compiler
 * does the optimising). .claude/docs/engine/SHADERS.md "The compiler".
 *
 * A compile is slow the first time (glslang reads its built-in declarations: a tenth of a second on a desktop, most of
 * a second on a handheld's small cores) and holds some 20 MB until bust_shc_release: callers compile off the main
 * thread and keep what they made (vk_fx.h: the effects' builds and their disk cache). Every function here may be
 * called from any thread; compiles run one at a time. */
#ifndef BUST_GFX_SHC_H
#define BUST_GFX_SHC_H

#include "../util/bust_a_groove.h"

enum { BUST_SHC_VERTEX, BUST_SHC_FRAGMENT };
enum { BUST_SHC_TEXT_MAX = 1 << 20 };   /* a longer text is refused */

/* Compiles the `len` bytes of GLSL at `src` for `stage`, with each of the `ndefines` names defined as 1 ahead of it.
 * Returns the SPIR-V's words (bust_free them) and their count in `words`; NULL with the first error in `err`
 * ("line N: ...", N counted as the text's #line directives say). */
u32 *bust_shc_compile(char const *src, size_t len, int stage, char const *const *defines, int ndefines, size_t *words,
	char *err, size_t err_size);
/* Gives back what the compiler keeps between compiles (its built-in declarations); the next compile reads them again.
 * A caller with several texts to compile, on whatever thread, holds the compiler first and releases with `held`: the
 * memory goes back when the last holder has released, so two effects compiled side by side read the declarations once. */
void bust_shc_hold(void);
void bust_shc_release(bool held);
/* The compiler's version as one number: what its output depends on beside the text (a cache's key). */
u32 bust_shc_version(void);

#endif
