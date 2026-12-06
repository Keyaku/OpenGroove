/* test_shaders.c — the shader effects' definitions (app/shaders.h): the shipped ones parse with their parameters, the
 * SHADERS page lists OFF and each effect with the chosen one marked and its parameters after, and the choice and a
 * parameter survive a new scan through <config>/shaders.txt. No GL here (test_gfx_gl compiles them). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/shaders.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(void)
{
	setenv("XDG_CONFIG_HOME", "/tmp/bust-test-shaders-config", 1);
	remove("/tmp/bust-test-shaders-config/bust_a_groove/shaders.txt");
	int const n = bust_shaders_scan();
	CHECK(n >= 2, "two effects at least (%d)", n);
	int const cel = bust_shaders_find("cel"), crt = bust_shaders_find("crt");
	CHECK(cel >= 0 && crt >= 0, "cel and crt are there");
	CHECK(bust_shaders_current() == -1, "none chosen without a file");
	if (cel >= 0) {
		bust_shader_def const *const d = bust_shaders_get(cel);
		CHECK(d->shade && d->post, "cel has both stages");
		CHECK(d->spv[0] && d->spv[1] && !d->spv[2] && d->spv[0][0] == 0x07230203u,
			"cel's Vulkan build is this file's: both stages (else run tools/vk_effect.py)");
		CHECK(d->params == 3 && !strcmp(d->param[0].id, "bands") && d->param[0].count == 5, "cel's parameters");
		CHECK(d->param[0].value[d->param[0].def] == 3.0f, "the default's index follows the default value");
		CHECK(!strcmp(d->param[1].text[2], "BOLD"), "a value's label");
	}
	if (crt >= 0) {
		bust_shader_def const *const d = bust_shaders_get(crt);
		CHECK(!d->shade && !d->post && d->screen, "crt is the screen stage alone");
		CHECK(d->spv[2] && !d->spv[0] && !d->spv[1], "crt's Vulkan build is this file's (else run tools/vk_effect.py)");
		CHECK(bust_shader_kind_of(d) == BUST_SHADER_SCREEN && bust_shader_kind_of(bust_shaders_get(cel)) == BUST_SHADER_SCENE,
			"crt is a screen shader, cel a scene shader");
	}

	/* the page: what GL it needs, then each kind's heading, OFF and its effects */
	bust_page_row rows[BUST_PAGE_ROWS];
	char title[BUST_PAGE_TEXT];
	int r = bust_shaders_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof title);
	int scene_off = -1, screen_off = -1, cel_row = -1, crt_row = -1;
	char act[32];
	for (int i = 0; i < r; i++) {
		if (!strcmp(rows[i].action, "shader_off")) {
			scene_off = i;
		}
		if (!strcmp(rows[i].action, "shader_soff")) {
			screen_off = i;
		}
		snprintf(act, sizeof act, "shader_%d", cel);
		if (!strcmp(rows[i].action, act)) {
			cel_row = i;
		}
		snprintf(act, sizeof act, "shader_%d", crt);
		if (!strcmp(rows[i].action, act)) {
			crt_row = i;
		}
	}
	CHECK(rows[0].kind == BUST_PAGE_HEADER, "without GL the page says what it needs first");
	CHECK(r == 1 + 2 + 2 + n, "a heading and OFF for each kind, and each effect once (%d rows)", r);
	CHECK(scene_off >= 0 && screen_off > scene_off && rows[scene_off].marked && rows[screen_off].marked, "both kinds start at OFF");
	CHECK(cel_row > scene_off && cel_row < screen_off && crt_row > screen_off, "cel under the scene shaders, crt under the screen shaders");

	/* one of each kind at once, each with its own parameters */
	bust_shaders_choose(cel);
	bust_shaders_set_param(0, 4);
	bust_shaders_choose(crt);
	bust_shaders_set_param_of(BUST_SHADER_SCREEN, 1, 2);
	CHECK(bust_shaders_current() == cel && bust_shaders_current_of(BUST_SHADER_SCREEN) == crt, "a scene shader and a screen shader are chosen together");
	r = bust_shaders_page_rows(rows, BUST_PAGE_ROWS, title, (int)sizeof title);
	CHECK(rows[cel_row].marked && rows[crt_row].marked && !rows[scene_off].marked && !rows[screen_off].marked, "the chosen effects are marked");
	int p0 = -1, q0 = -1;
	for (int i = 0; i < r; i++) {
		if (!strcmp(rows[i].option, "shader_p0")) {
			p0 = i;
		}
		if (!strcmp(rows[i].option, "shader_q0")) {
			q0 = i;
		}
	}
	CHECK(r == 1 + 2 + 2 + n + (1 + 3) + (1 + 4) && p0 > crt_row && q0 == p0 + 3 + 1, "each one's heading and parameters follow (%d rows)", r);

	bust_shaders_choose_off(BUST_SHADER_SCENE);
	CHECK(bust_shaders_current() == -1 && bust_shaders_current_of(BUST_SHADER_SCREEN) == crt, "the scene shader off leaves the screen shader");
	bust_shaders_choose(cel);
	CHECK(bust_shaders_param(0) == bust_shaders_get(cel)->param[0].def, "a new choice starts from the defaults");
	bust_shaders_set_param(0, 4);
	bust_shaders_scan();
	CHECK(bust_shaders_current() == bust_shaders_find("cel") && bust_shaders_param(0) == 4, "the scene shader and its parameter are kept");
	CHECK(bust_shaders_current_of(BUST_SHADER_SCREEN) == bust_shaders_find("crt") && bust_shaders_param_of(BUST_SHADER_SCREEN, 1) == 2,
		"the screen shader and its parameter are kept");
	bust_shaders_choose_off(BUST_SHADER_SCENE);
	bust_shaders_choose_off(BUST_SHADER_SCREEN);
	bust_shaders_scan();
	CHECK(bust_shaders_current() == -1 && bust_shaders_current_of(BUST_SHADER_SCREEN) == -1, "OFF is kept for both");
	/* an older file's `effect crt` puts it where its kind belongs */
	{
		FILE *const f = fopen("/tmp/bust-test-shaders-config/bust_a_groove/shaders.txt", "w");
		if (f) {
			fprintf(f, "effect crt\n"); fclose(f);
		}
		bust_shaders_scan();
		CHECK(bust_shaders_current() == -1 && bust_shaders_current_of(BUST_SHADER_SCREEN) == bust_shaders_find("crt"), "an older file's crt is the screen shader");
		remove("/tmp/bust-test-shaders-config/bust_a_groove/shaders.txt");
	}
	/* a mod's effect built for Vulkan as --pack-mod does (needs python3 and glslc; skipped without them): the copy of a
	 * shipped effect gets the shipped build */
	if (system("command -v glslc >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1") == 0) {
		int const made = system("rm -rf /tmp/bust-test-shaders-mod && mkdir -p /tmp/bust-test-shaders-mod/shaders"
			" && cp scripts/shaders/crt.lua /tmp/bust-test-shaders-mod/shaders/tube.lua");
		CHECK(made == 0, "the scratch mod");
		CHECK(bust_shaders_build_vulkan("tools/vk_effect.py", "/tmp/bust-test-shaders-mod", NULL, NULL) == 1, "one effect built");
		CHECK(system("cmp -s /tmp/bust-test-shaders-mod/shaders/tube.spv scripts/shaders/crt.spv") == 0, "its build is the shipped effect's");
		CHECK(bust_shaders_build_vulkan("tools/none.py", "/tmp/bust-test-shaders-mod", NULL, NULL) == -1, "no tool: nothing built");
		CHECK(bust_shaders_build_vulkan("tools/vk_effect.py", "/tmp/bust-test-shaders-config", NULL, NULL) == 0, "a mod without effects");
	} else {
		printf("  (the Vulkan build of a mod's effect: no glslc or python3, skipped)\n");
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
