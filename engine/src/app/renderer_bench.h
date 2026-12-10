/* renderer_bench.h — which GPU renderer draws a battle frame faster on this machine.
 *
 * The ENHANCED graphics type draws with the faster of OpenGL and Vulkan. A run measures a fixed battle frame under each
 * one that starts (main.c renderer_benchmark) and keeps the answer in a small file beside the settings, with what it
 * was measured for: each renderer's name (its GPU and driver version), the display mode, and the build. A later run
 * reads the file and measures again only when one of those changed. This module is the answer's bookkeeping: the file,
 * what it holds for, the choice.
 */
#ifndef BUST_APP_RENDERER_BENCH_H
#define BUST_APP_RENDERER_BENCH_H

#include "../util/bust_a_groove.h"

#define BUST_BENCH_FILE "renderer_bench.txt"

typedef struct {
	char gl_name[256];  /* the OpenGL renderer measured: its kind, version and GPU ("" when it did not start) */
	char vk_name[256];  /* the Vulkan one: its device and driver version */
	char mode[160];     /* bust_bench_mode: the frame's size, the frame rate, the build */
	int renderer;       /* BUST_RENDERER_GL or BUST_RENDERER_VULKAN (settings.h): the one to draw with */
	f32 gl_ms, vk_ms;   /* a frame's time under each, in milliseconds; 0: it did not start */
} bust_bench_result;

/* The mode a measurement holds for: the frame's size, the display's rate and the build's stamp, on one line. */
void bust_bench_mode(char *out, size_t n, int width, int height, int hz);
/* The build's stamp in the mode: BUST_BUILD_STAMP when the build defines it, else this file's compile time. */
char const *bust_bench_build(void);
/* Whether a loaded measurement holds for this run: the same mode, and the running renderer (`vulkan` or OpenGL) is
 * the one measured under that name. */
bool bust_bench_holds(bust_bench_result const *r, bool vulkan, char const *running_name, char const *mode);
/* The renderer for two frame times: the faster of the two that started; OpenGL unless Vulkan is faster by more than a
 * twentieth (two close times are a tie, and the type's own renderer stands). */
int bust_bench_pick(f32 gl_ms, f32 vk_ms);
/* Reads / writes the file. Load is false when there is none or it is not one of ours. */
bool bust_bench_load(char const *path, bust_bench_result *out);
bool bust_bench_save(char const *path, bust_bench_result const *r);

/* The shader effects' cost (main.c, the SHADERS page's BENCHMARK, .claude/docs/engine/SHADERS.md "Cost"): the same
 * battle frame, presented into a window of the game's size, under the running renderer without effects and with the
 * chosen ones. The rate below which a battle is slow (frames a second): the engine's minimum (CLAUDE.md "Optimization"). */
enum { BUST_SHADER_FPS_MIN = 60 };
typedef struct {
	f32 base_ms, fx_ms;   /* a frame's time without effects and with them, in milliseconds */
} bust_shader_cost;
/* Whether a cost is worth the warning: with the effects a frame takes longer than BUST_SHADER_FPS_MIN allows, and they
 * are a tenth of it at least (a machine already slow without them is not told about an effect that costs it little). */
bool bust_bench_shader_slow(bust_shader_cost const *c);

#endif
