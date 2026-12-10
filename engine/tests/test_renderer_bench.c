/* test_renderer_bench.c — the renderer benchmark's bookkeeping (app/renderer_bench.h): the choice between two frame
 * times, what a measurement holds for, and the file read back as written; the shader effects' cost file and when a cost
 * is worth the warning. No disc, no GPU. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/renderer_bench.h"
#include "../src/app/settings.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	CHECK(bust_bench_pick(1.0f, 0.5f) == BUST_RENDERER_VULKAN, "Vulkan twice as fast is kept");
	CHECK(bust_bench_pick(0.5f, 1.0f) == BUST_RENDERER_GL, "OpenGL twice as fast is kept");
	CHECK(bust_bench_pick(1.0f, 0.98f) == BUST_RENDERER_GL, "a difference under a twentieth is a tie: OpenGL stands");
	CHECK(bust_bench_pick(1.0f, 0.0f) == BUST_RENDERER_GL, "Vulkan did not start: OpenGL");
	CHECK(bust_bench_pick(0.0f, 2.0f) == BUST_RENDERER_VULKAN, "OpenGL did not start: Vulkan");
	CHECK(bust_bench_pick(0.0f, 0.0f) == BUST_RENDERER_GL, "neither started: the type's own");

	char a[160], c[160];
	bust_bench_mode(a, sizeof a, 1280, 720, 60);
	bust_bench_mode(c, sizeof c, 1920, 1080, 60);
	CHECK(strcmp(a, c) != 0, "another display mode is another mode line");
	CHECK(strstr(a, bust_bench_build()) != NULL, "the mode holds the build's stamp");

	bust_bench_result r, back;
	memset(&r, 0, sizeof r);
	snprintf(r.gl_name, sizeof r.gl_name, "OpenGL 3.3, a driver 1.0, a GPU");
	snprintf(r.vk_name, sizeof r.vk_name, "Vulkan, a GPU (Vulkan 1.4), driver 7");
	snprintf(r.mode, sizeof r.mode, "%s", a);
	r.renderer = BUST_RENDERER_VULKAN;
	r.gl_ms = 0.8125f;
	r.vk_ms = 0.5f;
	/* the measurement holds whichever of the two renderers the run started with, while each is the one measured */
	CHECK(bust_bench_holds(&r, false, "OpenGL 3.3, a driver 1.0, a GPU", a), "holds for a run under the OpenGL measured");
	CHECK(bust_bench_holds(&r, true, "Vulkan, a GPU (Vulkan 1.4), driver 7", a), "and for one under the Vulkan measured");
	CHECK(!bust_bench_holds(&r, false, "OpenGL 3.3, a driver 1.1, a GPU", a), "another OpenGL driver: measured again");
	CHECK(!bust_bench_holds(&r, true, "Vulkan, a GPU (Vulkan 1.4), driver 8", a), "another Vulkan driver: measured again");
	CHECK(!bust_bench_holds(&r, false, "OpenGL 3.3, a driver 1.0, a GPU", c), "another display mode: measured again");
	CHECK(!bust_bench_holds(&r, true, "", a), "a renderer without a name holds nothing");
	CHECK(bust_bench_holds(&r, false, "OpenGL 3.3, a driver 1.0,\na GPU", a), "a name is compared as the file keeps it, on one line");

	char const *const dir = getenv("TMPDIR");
	char path[600];
	snprintf(path, sizeof path, "%s/bust_test_renderer_bench.txt", dir && *dir ? dir : "/tmp");
	remove(path);
	CHECK(!bust_bench_load(path, &back), "no file: nothing loaded");
	CHECK(bust_bench_save(path, &r), "the file is written");
	CHECK(bust_bench_load(path, &back), "and read back");
	CHECK(!strcmp(back.gl_name, r.gl_name) && !strcmp(back.vk_name, r.vk_name) && !strcmp(back.mode, r.mode) && back.renderer == r.renderer
		&& back.gl_ms == r.gl_ms && back.vk_ms == r.vk_ms, "as it was written (%s | %s | %s, %d, %g, %g)", back.gl_name, back.vk_name, back.mode,
		back.renderer, (double)back.gl_ms, (double)back.vk_ms);
	bust_bench_result one = r;
	one.vk_name[0] = 0;   /* Vulkan did not start when it was measured */
	one.vk_ms = 0.0f;
	one.renderer = BUST_RENDERER_GL;
	CHECK(bust_bench_save(path, &one) && bust_bench_load(path, &back) && !back.vk_name[0] && back.renderer == BUST_RENDERER_GL,
		"a measurement with one renderer is kept too");
	FILE *const f = fopen(path, "w");
	if (f) {
		fputs("renderer 7\n", f); fclose(f);
	}
	CHECK(!bust_bench_load(path, &back), "a file that is not ours is not loaded");
	remove(path);

	/* the shader effects' cost (the SHADERS page's BENCHMARK): when it is worth the warning */
	bust_shader_cost const fast = { 2.0f, 6.0f }, slow = { 2.0f, 20.0f }, slow_anyway = { 30.0f, 31.0f }, slower = { 30.0f, 40.0f };
	CHECK(!bust_bench_shader_slow(&fast), "6 ms a frame with the effects: under 60 frames a second's 16.7, no warning");
	CHECK(bust_bench_shader_slow(&slow), "20 ms with them, 2 without: the warning");
	CHECK(!bust_bench_shader_slow(&slow_anyway), "31 ms with them, 30 without: slow anyway, the effects' share too small to warn of");
	CHECK(bust_bench_shader_slow(&slower), "40 ms with them, 30 without: the warning");
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
