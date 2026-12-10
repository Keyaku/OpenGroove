/* test_shc.c — the engine's shader compiler (src/gfx/shc.h) and the builds made with it (src/gfx/vk_fx.h), without a
 * GPU: the back end's own shaders, every stage of the shipped effects and the self-checking cases (shc_cases.h) compile to
 * SPIR-V, the same words each time, which spirv-val accepts when it is installed; what the language refuses is refused
 * with the line and the name. test_gfx_vk.c runs the cases on a device. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>

#include "../src/app/shaders.h"
#include "../src/gfx/shc.h"
#include "../src/gfx/vk_fx.h"
#include "shc_cases.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

#ifdef BUST_VULKAN

static bool g_val;   /* spirv-val is installed */
static int g_modules;
static size_t g_words;

/* The words are a SPIR-V 1.3 module, and spirv-val's when it is there. */
static void module_check(u32 const *const spv, size_t const words, char const *const what)
{
	CHECK(words > 5 && spv[0] == 0x07230203u && spv[1] == 0x00010300u, "%s: a SPIR-V 1.3 module (%zu words)", what, words);
	g_modules++;
	g_words += words;
	if (!g_val) {
		return;
	}
	FILE *const f = fopen("/tmp/bust-test-shc.spv", "wb");
	if (!f) {
		return;
	}
	for (size_t k = 0; k < words; k++) {
		u8 b[4];
		wr32(b, spv[k]);
		fwrite(b, 1, 4, f);
	}
	fclose(f);
	CHECK(system("spirv-val --target-env vulkan1.3 /tmp/bust-test-shc.spv") == 0, "%s: spirv-val takes it", what);
}

/* One build of an effect, twice: the same words. */
static void build_check(bust_vk_effect const *const fx, bust_vk_fx_stage const stage, int const buffer, char const *const what)
{
	char err[400] = "";
	size_t n = 0, n2 = 0;
	u32 *const a = bust_vk_fx_build(fx, stage, buffer, &n, err, sizeof err);
	CHECK(a != NULL, "%s compiles: %s", what, err);
	if (!a) {
		return;
	}
	module_check(a, n, what);
	u32 *const b = bust_vk_fx_build(fx, stage, buffer, &n2, err, sizeof err);
	CHECK(b && n2 == n && !memcmp(a, b, n * sizeof(u32)), "%s: the same words a second time", what);
	bust_free(a);
	bust_free(b);
}

static void effect_check(bust_vk_effect const *const fx, char const *const id)
{
	char what[96];
	static struct { bust_vk_fx_stage stage; char const *name; } const stages[] = { { BUST_VK_FX_SHADE, "shade" }, { BUST_VK_FX_POST, "post" },
		{ BUST_VK_FX_SCREEN, "screen" }, { BUST_VK_FX_VERTEX, "vertex" }, { BUST_VK_FX_MESH_VERTEX, "vertex (meshes)" }, { BUST_VK_FX_OUTLINE, "outline" } };
	for (int k = 0; k < BUST_ARRAY_LEN(stages); k++) {
		bust_vk_fx_stage const st = stages[k].stage;
		char const *const code = st == BUST_VK_FX_SHADE ? fx->shade : st == BUST_VK_FX_POST ? fx->post : st == BUST_VK_FX_SCREEN ? fx->screen
			: st == BUST_VK_FX_OUTLINE ? fx->outline : fx->vertex;
		if (code) {
			snprintf(what, sizeof what, "%s: the %s stage", id, stages[k].name);
			build_check(fx, st, 0, what);
		}
	}
	for (int k = 0; k < fx->buffers; k++) {
		snprintf(what, sizeof what, "%s: buffer %d", id, k);
		build_check(fx, BUST_VK_FX_BUFFER, k, what);
	}
}

/* A screen stage that must not compile: the error holds `want` and names line `line` of the stage (0: the engine's text
 * after the stage, where its function is called). */
static void refuse(char const *const code, int const line, char const *const want)
{
	bust_vk_effect const fx = { .screen = code };
	char err[400] = "", at[32];
	size_t n = 0;
	u32 *const spv = bust_vk_fx_build(&fx, BUST_VK_FX_SCREEN, 0, &n, err, sizeof err);
	snprintf(at, sizeof at, "line %d:", line);
	CHECK(!spv && (line == 0 || strstr(err, at)) && strstr(err, want) && strstr(err, "the screen stage"), "refused with \"%s\" at line %d: got \"%s\"", want, line, err);
	if (getenv("SHC_SHOW")) {
		printf("  %s\n", err);
	}
	bust_free(spv);
}

int main(void)
{
	g_val = system("command -v spirv-val >/dev/null 2>&1") == 0;
	if (!g_val) {
		printf("  (no spirv-val: the modules are not validated)\n");
	}

	/* the back end's own shaders, as $BUST_VK_SHC=1 builds them */
	static char const *const own[] = { "scene.vert", "scene.frag", "blit.vert", "turn.vert", "turn.frag", "picture.frag", "fx_turn.vert", "hull.frag",
		"mesh.vert", "mesh.vert" };
	for (int k = 0; k < BUST_ARRAY_LEN(own); k++) {
		size_t n = 0;
		bool const hull = k == BUST_ARRAY_LEN(own) - 1;
		u32 *const spv = bust_vk_fx_builtin(own[k], hull, &n);
		CHECK(spv != NULL, "%s%s compiles", own[k], hull ? " (hull)" : "");
		if (spv) {
			module_check(spv, n, own[k]);
		}
		bust_free(spv);
	}
	{
		size_t n = 1;
		CHECK(!bust_vk_fx_builtin("none.frag", false, &n) && n == 0, "a shader the back end has not: none");
	}
	/* the texts the engine is built with are the files' (tools/vk_spirv.sh writes them, with the SPIR-V) */
	static char const *const files[] = { "scene.vert", "scene.frag", "blit.vert", "turn.vert", "turn.frag", "picture.frag", "fx_turn.vert", "hull.frag",
		"fx_post.glsl", "fx_screen.glsl", "mesh.vert" };
	for (int k = 0; k < BUST_ARRAY_LEN(files); k++) {
		char path[96];
		static char text[1 << 16];
		int stage = 0;
		snprintf(path, sizeof path, "src/gfx/vk/%s", files[k]);
		FILE *const f = fopen(path, "rb");
		size_t const len = f ? fread(text, 1, sizeof text - 1, f) : 0;
		if (f) {
			fclose(f);
		}
		text[len] = 0;
		char const *const built = bust_vk_fx_text(files[k], &stage);
		/* the meshes' shader is kept without its first line, the version */
		char const *const from = !strcmp(files[k], "mesh.vert") && strchr(text, '\n') ? strchr(text, '\n') + 1 : text;
		CHECK(len > 0 && built && !strcmp(built, from), "%s: the text the engine holds is the file's (run from engine/; else tools/vk_spirv.sh)", files[k]);
	}

	/* the shipped effects, every stage (the engine's scripts/shaders) */
	setenv("XDG_CONFIG_HOME", "/tmp/bust-test-shc-config", 1);
	int const count = bust_shaders_scan();
	CHECK(count >= 2, "the shipped effects are listed (%d)", count);
	for (int i = 0; i < count; i++) {
		bust_shader_def const *const d = bust_shaders_get(i);
		bust_vk_effect fx = { .shade = d->shade, .post = d->post, .screen = d->screen, .vertex = d->vertex, .outline = d->outline.code,
			.params = d->params, .buffers = d->buffers };
		for (int k = 0; k < d->params; k++) {
			fx.param_name[k] = d->param[k].id;
		}
		for (int k = 0; k < d->buffers; k++) {
			fx.buf_id[k] = d->buf[k].id; fx.buf_code[k] = d->buf[k].code;
		}
		effect_check(&fx, d->id);
	}

	/* the cases (run by test_gfx_vk.c) */
	for (int i = 0; i < BUST_ARRAY_LEN(shc_cases); i++) {
		static char text[1 << 15];
		shc_case_text(&shc_cases[i], text, sizeof text);
		bust_vk_effect const fx = { .screen = text, .params = 1, .param_name = { "k" } };
		build_check(&fx, BUST_VK_FX_SCREEN, 0, shc_cases[i].name);
	}

	/* a vertex stage with the values it hands on, an outline's code, buffers of both kinds */
	{
		bust_vk_effect const vert = { .shade = "vec3 fx_shade(vec3 c, vec3 sh, vec3 tx) { return vec3(c.r, fx_light * 200.0, fx_v.y); }\n",
			.vertex = "void fx_vertex(inout vec3 shade, inout float light) { shade *= 0.5; light = 0.25; fx_v = vec4(0.0, 60.0, 0.0, 0.0); }\n",
			.outline = "vec4 fx_outline(vec4 line) { return vec4(line.rgb * fx_w, line.a); }\n", .params = 1, .param_name = { "w" } };
		effect_check(&vert, "a vertex effect");
		bust_vk_effect const bufs = { .post = "vec3 fx_post(vec2 uv) { return fx_b(uv) + fx_a(uv); }\n", .buffers = 2, .buf_id = { "a", "b" },
			.buf_code = { "vec3 fx_buffer(vec2 uv) { return fx_src(uv) * 0.5; }\n", "vec3 fx_buffer(vec2 uv) { return fx_a(uv).bgr + fx_b(uv) * 0.5; }\n" } };
		effect_check(&bufs, "a post stage's buffers");
		bust_vk_effect const sbuf = { .screen = "vec3 fx_screen(vec2 uv) { return fx_a(uv); }\n", .buffers = 1, .buf_id = { "a" },
			.buf_code = { "vec3 fx_buffer(vec2 uv) { return vec3(1.0) - fx_src(uv); }\n" } };
		effect_check(&sbuf, "a screen stage's buffer");
	}

	/* what is refused, and where */
	refuse("vec3 fx_screen(vec2 uv) { return nonsense; }\n", 1, "nonsense");
	refuse("\n\nvec3 fx_screen(vec2 uv) {\n\treturn vec3(1.0)\n}\n", 5, "");
	refuse("vec3 fx_screen(vec2 uv) { float x = vec2(1.0); return vec3(x); }\n", 1, "float");
	refuse("vec3 fx_screen(vec2 uv) { return vec2(1.0); }\n", 1, "");
	refuse("vec3 fx_screen(vec2 uv) { return fx_src(uv, 1.0); }\n", 1, "fx_src");
	refuse("vec3 fx_screen(vec2 uv) { return vec3(nothing(uv)); }\n", 1, "nothing");
	refuse("vec3 fx_screen(vec2 uv) { vec3 c = fx_src(uv); return c.xyzw.rgb; }\n", 1, "");
	refuse("vec3 fx_screen(vec2 uv) { const float k = 1.0; k = 2.0; return vec3(k); }\n", 1, "");
	refuse("vec3 fx_screen(vec2 uv) { int i = 1.5; return vec3(0.0); }\n", 1, "int");
	refuse("\nvec3 fx_screen(vec2 uv) { return vec3(1.0);\n", 0, "");
	refuse("vec3 fx_screen(vec2 uv) { break; return vec3(1.0); }\n", 1, "break");
	refuse("#error not this one\nvec3 fx_screen(vec2 uv) { return vec3(1.0); }\n", 1, "not this one");
	refuse("float f(float x) { return x; }\nvec3 fx_screen(vec2 uv) { return vec3(f()); }\n", 2, "f");
	refuse("vec3 fx_screen(vec2 uv) { return vec3(1.0, 2.0); }\n", 1, "");
	refuse("vec3 fx_screen(vec2 uv) { float x = 1.0; float x = 2.0; return vec3(x); }\n", 1, "x");
	refuse("float mine;\nvec2 mine;\nvec3 fx_screen(vec2 uv) { return vec3(1.0); }\n", 2, "mine");
	refuse("float again(float x) { return x > 1.0 ? again(x - 1.0) : x; }\nvec3 fx_screen(vec2 uv) { return vec3(again(uv.x)); }\n", 0, "ecursi");
	refuse("vec3 fx_screen(vec2 uv) { return vec3(max(uv.x, 0.5 < 1.0)); }\n", 1, "max");
	refuse("float fx_screen(vec2 uv) { return 1.0; }\n", 0, "where the engine calls its function");
	refuse("vec3 other(vec2 uv) { return vec3(1.0); }\n", 0, "where the engine calls its function");
	{   /* a stage without code, more parameters than there are */
		bust_vk_effect none = { 0 };
		char err[200] = "";
		size_t n = 1;
		CHECK(!bust_vk_fx_build(&none, BUST_VK_FX_SHADE, 0, &n, err, sizeof err) && n == 0 && strstr(err, "shade stage"), "a stage without code: none (%s)", err);
		none.screen = "vec3 fx_screen(vec2 uv) { return vec3(1.0); }\n";
		none.params = BUST_VK_FX_PARAMS + 1;
		CHECK(!bust_vk_fx_build(&none, BUST_VK_FX_SCREEN, 0, &n, err, sizeof err), "more parameters than the back end takes: none");
	}

	/* the compiler alone: the stage's interface */
	{
		static char const vs[] = "#version 450\nlayout(location = 0) in vec2 aPos;\nlayout(location = 0) out vec2 vUV;\n"
			"#ifdef FLIP\nconst float SIGN = -1.0;\n#else\nconst float SIGN = 1.0;\n#endif\n"
			"void main() { vUV = aPos; gl_Position = vec4(aPos * SIGN, 0.0, 1.0); }\n";
		static char const *const defs[1] = { "FLIP" };
		char err[200] = "";
		size_t n = 0, n2 = 0;
		u32 *const a = bust_shc_compile(vs, sizeof vs - 1, BUST_SHC_VERTEX, NULL, 0, &n, err, sizeof err);
		u32 *const b = bust_shc_compile(vs, sizeof vs - 1, BUST_SHC_VERTEX, defs, 1, &n2, err, sizeof err);
		CHECK(a && b, "a vertex shader compiles, with a definition too: %s", err);
		if (a && b) {
			module_check(a, n, "a vertex shader");
			CHECK(n != n2 || memcmp(a, b, n * sizeof(u32)) != 0, "the definition changes the module");
		}
		bust_free(a);
		bust_free(b);
		CHECK(!bust_shc_compile("#version 450\nvoid mian() { }\n", 28, BUST_SHC_FRAGMENT, NULL, 0, &n, err, sizeof err) && strstr(err, "entry point"), "no main: %s", err);
		CHECK(!bust_shc_compile("", 0, BUST_SHC_FRAGMENT, NULL, 0, &n, err, sizeof err) && err[0], "an empty source: %s", err);
	}
	/* the compiler's memory given back, then a compile again: the same words */
	{
		static char const fs[] = "#version 450\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(0.25); }\n";
		char err[200] = "";
		size_t n = 0, n2 = 0;
		u32 *const a = bust_shc_compile(fs, sizeof fs - 1, BUST_SHC_FRAGMENT, NULL, 0, &n, err, sizeof err);
		bust_shc_release(false);
		bust_shc_hold();
		u32 *const b = bust_shc_compile(fs, sizeof fs - 1, BUST_SHC_FRAGMENT, NULL, 0, &n2, err, sizeof err);
		bust_shc_release(true);
		CHECK(a && b && n == n2 && !memcmp(a, b, n * sizeof(u32)), "the same module after the compiler was released: %s", err);
		bust_free(a);
		bust_free(b);
		static char big[BUST_SHC_TEXT_MAX + 2];
		memset(big, ' ', sizeof big - 1);
		CHECK(!bust_shc_compile(big, sizeof big - 1, BUST_SHC_FRAGMENT, NULL, 0, &n, err, sizeof err) && strstr(err, "too long"), "a text over the limit: %s", err);
	}

	/* the builds kept between runs: compiled once, read from the directory after; a damaged file compiled anew */
	{
		static char const dir[] = "/tmp/bust-test-shc-cache";
		bust_vk_effect const fx = { .screen = "vec3 fx_screen(vec2 uv) { return fx_src(uv) * fx_k; }\n", .params = 1, .param_name = { "k" } };
		bust_vk_effect const other = { .screen = "vec3 fx_screen(vec2 uv) { return fx_src(uv) * fx_k * 0.5; }\n", .params = 1, .param_name = { "k" } };
		char err[300] = "", path[400] = "", cmd[200];
		snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s", dir, dir);
		CHECK(system(cmd) == 0, "the cache's scratch directory");
		bust_vk_fx_cache_dir(dir);
		int c0 = 0, k0 = 0, c1 = 0, k1 = 0;
		bust_vk_fx_built first, again, changed;
		bust_vk_fx_counts(&c0, &k0);
		CHECK(bust_vk_fx_build_all(&fx, true, &first, err, sizeof err), "an effect's builds: %s", err);
		bust_vk_fx_counts(&c1, &k1);
		CHECK(c1 == c0 + 1 && k1 == k0, "the first build is compiled (%d compiled, %d from the cache)", c1 - c0, k1 - k0);
		CHECK(bust_vk_fx_build_all(&fx, true, &again, err, sizeof err), "the builds again: %s", err);
		bust_vk_fx_counts(&c0, &k0);
		CHECK(c0 == c1 && k0 == k1 + 1, "the second comes from the cache (%d compiled, %d from the cache)", c0 - c1, k0 - k1);
		CHECK(first.words[BUST_VK_FX_SCREEN] == again.words[BUST_VK_FX_SCREEN] && first.spv[BUST_VK_FX_SCREEN] && again.spv[BUST_VK_FX_SCREEN]
			&& !memcmp(first.spv[BUST_VK_FX_SCREEN], again.spv[BUST_VK_FX_SCREEN], first.words[BUST_VK_FX_SCREEN] * sizeof(u32)), "the cache gives the compiler's words");
		CHECK(bust_vk_fx_build_all(&other, true, &changed, err, sizeof err), "another text's builds: %s", err);
		bust_vk_fx_counts(&c1, &k1);
		CHECK(c1 == c0 + 1 && k1 == k0, "another text is compiled, not taken from the cache");
		bust_vk_fx_built_free(&changed);
		bust_vk_fx_built_free(&again);
		/* the first text's file cut short, then with a word changed: neither is used */
		DIR *const d = opendir(dir);
		int spv_files = 0;
		for (struct dirent const *e = d ? readdir(d) : NULL; e; e = readdir(d)) {
			if (strstr(e->d_name, ".spv")) {
				spv_files++;
			}
		}
		if (d) {
			closedir(d);
		}
		CHECK(spv_files == 2, "a file a text (%d)", spv_files);
		for (int pass = 0; pass < 2; pass++) {
			snprintf(cmd, sizeof cmd, pass == 0 ? "for f in %s/*.spv; do truncate -s 100 \"$f\"; done" : "for f in %s/*.spv; do printf 'XXXX' | dd of=\"$f\" bs=1 seek=60 conv=notrunc 2>/dev/null; done", dir);
			CHECK(system(cmd) == 0, "the files damaged");
			bust_vk_fx_counts(&c0, &k0);
			CHECK(bust_vk_fx_build_all(&fx, true, &again, err, sizeof err), "the builds with a damaged file: %s", err);
			bust_vk_fx_counts(&c1, &k1);
			CHECK(c1 == c0 + 1 && k1 == k0, "a damaged file is not used (pass %d: %d compiled, %d from the cache)", pass, c1 - c0, k1 - k0);
			CHECK(again.words[BUST_VK_FX_SCREEN] == first.words[BUST_VK_FX_SCREEN]
				&& !memcmp(first.spv[BUST_VK_FX_SCREEN], again.spv[BUST_VK_FX_SCREEN], first.words[BUST_VK_FX_SCREEN] * sizeof(u32)), "and the words are the compiler's");
			bust_vk_fx_built_free(&again);
		}
		bust_vk_fx_built_free(&first);
		/* more files than the directory keeps: emptied when it is named */
		for (int k = 0; k <= BUST_VK_FX_CACHE_MAX; k++) {
			snprintf(path, sizeof path, "%s/filler%03d.spv", dir, k);
			FILE *const f = fopen(path, "wb");
			if (f) {
				fclose(f);
			}
		}
		bust_vk_fx_cache_dir(dir);
		snprintf(cmd, sizeof cmd, "[ \"$(ls %s | wc -l)\" = 0 ]", dir);
		CHECK(system(cmd) == 0, "a directory over its limit is emptied");
		bust_vk_fx_cache_dir(NULL);
		snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
		CHECK(system(cmd) == 0, "the scratch directory removed");
	}
	printf("  %d modules, %zu words\n", g_modules, g_words);
	remove("/tmp/bust-test-shc.spv");
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}

#else

int main(void)
{
	printf("  (built without Vulkan: no compiler)\nOK\n");
	return failures != 0;
}

#endif
