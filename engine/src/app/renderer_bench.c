/* renderer_bench.c — see renderer_bench.h. */
#include "renderer_bench.h"

#include <stdio.h>
#include <string.h>

#include "settings.h"

/* the build's stamp keys the benchmark's result to the binary that measured it; zig's clang makes the date macros an
 * error (-Wdate-time, for reproducible builds), which this one use is not about */
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wdate-time"
#endif
#ifndef BUST_BUILD_STAMP
#define BUST_BUILD_STAMP __DATE__ " " __TIME__
#endif

char const *bust_bench_build(void) { return BUST_BUILD_STAMP; }

/* A value as one line of the file. */
static void one_line(char *s)
{
	for (; *s; s++) {
		if (*s == '\n' || *s == '\r') {
			*s = ' ';
		}
	}
}

void bust_bench_mode(char *const out, size_t const n, int const width, int const height, int const hz)
{
	if (!out || !n) {
		return;
	}
	snprintf(out, n, "%d x %d at %d Hz, build %s", width, height, hz, bust_bench_build());
	one_line(out);
}

bool bust_bench_holds(bust_bench_result const *const r, bool const vulkan, char const *const running_name, char const *mode)
{
	if (!r || !running_name || !mode || !running_name[0]) {
		return false;
	}
	char name[256];
	snprintf(name, sizeof name, "%s", running_name);
	one_line(name);
	return !strcmp(r->mode, mode) && !strcmp(vulkan ? r->vk_name : r->gl_name, name);
}

int bust_bench_pick(f32 const gl_ms, f32 const vk_ms)
{
	if (!(vk_ms > 0.0f)) {
		return BUST_RENDERER_GL;
	}
	if (!(gl_ms > 0.0f)) {
		return BUST_RENDERER_VULKAN;
	}
	return vk_ms * 1.05f < gl_ms ? BUST_RENDERER_VULKAN : BUST_RENDERER_GL;
}

/* The rest of a line after its key into a field. */
static void take(char *const field, size_t const n, char const *const value) { snprintf(field, n, "%.*s", (int)n - 1, value); }

bool bust_bench_load(char const *const path, bust_bench_result *const out)
{
	if (!path || !out) {
		return false;
	}
	FILE *const f = fopen(path, "r");
	if (!f) {
		return false;
	}
	memset(out, 0, sizeof *out);
	out->renderer = -1;
	char line[640];
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\r\n")] = 0;
		int v;
		float ms;
		if (!strncmp(line, "opengl ", 7)) {
			take(out->gl_name, sizeof out->gl_name, line + 7);
		} else if (!strncmp(line, "vulkan ", 7)) {
			take(out->vk_name, sizeof out->vk_name, line + 7);
		} else if (!strncmp(line, "mode ", 5)) {
			take(out->mode, sizeof out->mode, line + 5);
		} else if (sscanf(line, "renderer %d", &v) == 1) {
			out->renderer = v;
		} else if (sscanf(line, "opengl_ms %f", &ms) == 1) {
			out->gl_ms = ms;
		} else if (sscanf(line, "vulkan_ms %f", &ms) == 1) {
			out->vk_ms = ms;
		}
	}
	fclose(f);
	return out->mode[0] && (out->renderer == BUST_RENDERER_GL || out->renderer == BUST_RENDERER_VULKAN);
}

bool bust_bench_shader_slow(bust_shader_cost const *const c)
{
	return c && c->fx_ms > 1000.0f / (f32)BUST_SHADER_FPS_MIN && c->fx_ms > c->base_ms * 1.1f;
}

bool bust_bench_save(char const *const path, bust_bench_result const *const r)
{
	if (!path || !r) {
		return false;
	}
	char tmp[1100];
	FILE *const f = bust_atomic_open(path, tmp, sizeof tmp, "w");
	if (!f) {
		return false;
	}
	bust_bench_result c = *r;
	one_line(c.gl_name);
	one_line(c.vk_name);
	one_line(c.mode);
	fprintf(f, "# the renderer benchmark (.claude/docs/engine/SETTINGS.md): measured again when a renderer, the mode or the build changes\n");
	if (c.gl_name[0]) {
		fprintf(f, "opengl %s\n", c.gl_name);
	}
	if (c.vk_name[0]) {
		fprintf(f, "vulkan %s\n", c.vk_name);
	}
	fprintf(f, "mode %s\nrenderer %d\nopengl_ms %.4f\nvulkan_ms %.4f\n", c.mode, c.renderer, (double)c.gl_ms, (double)c.vk_ms);
	return bust_atomic_close(f, tmp, path, true);
}
