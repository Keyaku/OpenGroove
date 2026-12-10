/* test_shaders.c — the shader effects' definitions (app/shaders.h): the shipped ones parse with their parameters, the
 * SHADERS page lists OFF and each effect with the chosen one marked and its parameters after, and the choice and a
 * parameter survive a new scan through <config>/shaders.txt; every effect's parameters are kept while it is off. No GL
 * here (test_gfx_gl compiles them). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/option_page.h"
#include "../src/app/options.h"
#include "../src/app/settings.h"
#include "../src/app/shaders.h"
#include "../src/gfx/gfx.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static int reload_lines;
static char reload_text[2048];
static void collect(void *user, bool ok, char const *line)
{
	(void)user; (void)ok;
	reload_lines++;
	size_t const k = strlen(reload_text);
	snprintf(reload_text + k, sizeof reload_text - k, "%s\n", line);
}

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
		CHECK(d->vertex && d->shade && !d->post && d->outline.on && !d->outline.code, "cel has a vertex stage, a shade stage and outlines, no post stage");
		CHECK(d->params == 4 && !strcmp(d->param[0].id, "bands") && d->param[0].count == 3 && !strcmp(d->param[1].id, "ink") && d->buffers == 0, "cel's parameters");
		CHECK(!strcmp(d->param[3].id, "stage") && d->param[3].value[d->param[3].def] == 2.5f, "cel inks the stage by default");
		CHECK(d->outline.param[BUST_PART_DANCER1] == 1 && d->outline.param[BUST_PART_COMPANION2] == 1 && d->outline.param[BUST_PART_STAGE] == 3
			&& d->outline.param[BUST_PART_FLOOR] == -1 && d->outline.width[BUST_PART_FLOOR] == 0.0f && d->outline.rgb[2] > d->outline.rgb[1],
			"cel's outlines: the figures' width is OUTLINES, the stage's STAGE, the floor has none");
		CHECK(d->param[0].value[d->param[0].def] == 3.0f, "the default's index follows the default value");
		CHECK(!strcmp(d->param[1].text[2], "BOLD"), "a value's label");
	}
	if (crt >= 0) {
		bust_shader_def const *const d = bust_shaders_get(crt);
		CHECK(!d->shade && !d->post && d->screen, "crt is the screen stage alone");
		CHECK(d->buffers == 1 && !strcmp(d->buf[0].id, "bright") && d->buf[0].scale == 0.25f && d->buf[0].code && d->buf[0].when == 4,
			"crt's buffer: bright at a quarter, run when HALO is not 0");
		CHECK(d->params == 5 && !strcmp(d->param[4].id, "halo") && d->param[4].value[d->param[4].def] == 0.0f, "crt's halo off by default");
		CHECK(bust_shader_kind_of(d) == BUST_SHADER_SCREEN && bust_shader_kind_of(bust_shaders_get(cel)) == BUST_SHADER_SCENE,
			"crt is a screen shader, cel a scene shader");
	}

	/* the effects' library: the string both back ends compile is the file's (else run tools/vk_spirv.sh), and a
	 * post stage that reads the depth through it keeps the depth */
	{
		FILE *const f = fopen("src/gfx/vk/fx_lib.glsl", "rb");
		static char lib[1 << 16];
		size_t const len = f ? fread(lib, 1, sizeof lib - 1, f) : 0;
		if (f) {
			fclose(f);
		}
		lib[len] = 0;
		CHECK(len > 0 && !strcmp(lib, bust_gl_fx_lib()), "src/gfx/fx_lib_glsl.h is src/gfx/vk/fx_lib.glsl's (run from engine/; else tools/vk_spirv.sh)");
		CHECK(bust_gl_fx_uses_depth("vec3 fx_post(vec2 uv) { return vec3(fx_depth(uv)); }")
			&& bust_gl_fx_uses_depth("vec3 fx_post(vec2 uv) { return vec3(fx_outline(uv, 1.0, FX_PARTS_FIGURES, 0)); }")
			&& bust_gl_fx_uses_depth("vec3 fx_post(vec2 uv) { return vec3(fx_inv_depth(uv)); }")
			&& !bust_gl_fx_uses_depth("vec3 fx_post(vec2 uv) { return fx_src(uv); }") && !bust_gl_fx_uses_depth(NULL),
			"the depth is kept for fx_depth, fx_inv_depth and fx_outline alone");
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
	bust_shaders_set_param(0, 2);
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
	CHECK(r == 1 + 2 + 2 + n + (1 + 4) + (1 + 5) && p0 > crt_row && q0 == p0 + 4 + 1, "each one's heading and parameters follow (%d rows)", r);

	bust_shaders_choose_off(BUST_SHADER_SCENE);
	CHECK(bust_shaders_current() == -1 && bust_shaders_current_of(BUST_SHADER_SCREEN) == crt, "the scene shader off leaves the screen shader");
	bust_shaders_choose(cel);
	CHECK(bust_shaders_param(0) == 2, "turned off and on again: its parameter as it was left (%d)", bust_shaders_param(0));
	CHECK(bust_shaders_param(1) == bust_shaders_get(cel)->param[1].def, "a parameter never set: its default");
	/* off across a restart (a new scan of shaders.txt), another effect's choice in between: still as left */
	bust_shaders_choose_off(BUST_SHADER_SCENE);
	bust_shaders_choose_off(BUST_SHADER_SCREEN);
	bust_shaders_scan();
	CHECK(bust_shaders_current() == -1 && bust_shaders_current_of(BUST_SHADER_SCREEN) == -1, "both off after the restart");
	bust_shaders_choose(crt);
	CHECK(bust_shaders_param_of(BUST_SHADER_SCREEN, 1) == 2, "crt again after a restart while off: its parameter as left");
	bust_shaders_choose(cel);
	CHECK(bust_shaders_param(0) == 2, "cel again after a restart while off: its parameter as left");
	bust_shaders_set_param(0, 2);
	bust_shaders_scan();
	CHECK(bust_shaders_current() == bust_shaders_find("cel") && bust_shaders_param(0) == 2, "the scene shader and its parameter are kept");
	CHECK(bust_shaders_current_of(BUST_SHADER_SCREEN) == bust_shaders_find("crt") && bust_shaders_param_of(BUST_SHADER_SCREEN, 1) == 2,
		"the screen shader and its parameter are kept");
	/* the console's `shaders reload`: the files read again, the choices and their parameters kept; `shaders` lists them */
	{
		reload_lines = 0;
		reload_text[0] = 0;
		CHECK(bust_shaders_reload(collect, NULL) == n && strstr(reload_text, "effects read again") && strstr(reload_text, "compile at the next frame"),
			"reload reads the effects again: %s", reload_text);
		CHECK(bust_shaders_current() == bust_shaders_find("cel") && bust_shaders_param(0) == 2
			&& bust_shaders_current_of(BUST_SHADER_SCREEN) == bust_shaders_find("crt"), "reload keeps the choices and their parameters");
		reload_lines = 0;
		reload_text[0] = 0;
		bust_shaders_list(collect, NULL);
		CHECK(reload_lines == n && strstr(reload_text, "* cel: scene shader, the engine's")
			&& strstr(reload_text, "* crt: screen shader, the engine's"), "the list marks the chosen ones: %s", reload_text);
	}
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
	/* what cel needs (`requires`): set when it is chosen, marked on its rows, and a change of one turns it off */
	{
		bust_shader_def const *const d = cel >= 0 ? bust_shaders_get(cel) : NULL;
		int const depth = bust_option_find("depth"), proj = bust_option_find("vertex_precision");
		CHECK(d && d->reqs == 2 && d->req[0].row == proj && !strcmp(d->req[0].value, "precise") && d->req[1].row == depth
			&& !strcmp(d->req[1].value, "refined"), "cel needs the precise projection and the REFINED depth, in the rows' order");
		bust_settings *const s = bust_settings_create();
		char nl[4][72];
		bust_shaders_take_notice(nl);
		bust_settings_set_preset(s, BUST_PRESET_PERFORMANCE);   /* the sorted depth and the PS1 projection */
		CHECK(bust_settings_depth(s) != BUST_DEPTH_KIND_REFINED && bust_settings_projection(s) != BUST_PROJECTION_ENHANCED, "PERFORMANCE has neither");
		CHECK(bust_shaders_pick(s, cel) && bust_shaders_current() == cel, "picked, cel is chosen");
		CHECK(bust_settings_depth(s) == BUST_DEPTH_KIND_REFINED && bust_settings_projection(s) == BUST_PROJECTION_ENHANCED, "the pick set what cel needs");
		CHECK(bust_shaders_take_notice(nl) && d && !strcmp(nl[0], d->name) && strstr(nl[2], "DEPTH: REFINED") && strstr(nl[2], "VERTEX PRECISION: PRECISE"),
			"the notice names cel and the settings it set (%s / %s)", nl[0], nl[2]);
		CHECK(d && bust_shaders_needing(depth) && !strcmp(bust_shaders_needing(depth), d->name) && bust_shaders_needing(proj)
			&& !bust_shaders_needing(bust_option_find("lighting")), "the rows cel needs are marked, the others not");
		{   /* the SYSTEM page's rows: those two starred */
			static bust_page_row sys_rows[BUST_PAGE_ROWS];
			bust_rebind rebind;
			bust_rebind_default(&rebind);
			bust_option_ctx const c = { s, s, NULL, &rebind, NULL };
			bust_page_ctx const ctx = { false };
			char sys_title[BUST_PAGE_TEXT];
			int const nr = bust_option_page_rows("system", &c, &ctx, sys_rows, sys_title, (int)sizeof sys_title);
			int starred = 0, right = 0;
			for (int i = 0; i < nr; i++) {
				starred += sys_rows[i].needed;
				right += sys_rows[i].needed && (sys_rows[i].setting == depth || sys_rows[i].setting == proj);
			}
			CHECK(starred == 2 && right == 2, "the SYSTEM page stars DEPTH and VERTEX PRECISION alone (%d starred)", starred);
		}
		char help[512];
		bust_shaders_help(cel, help, sizeof help);
		CHECK(d && strstr(help, d->description) && strstr(help, "NEEDS VERTEX PRECISION: PRECISE, DEPTH: REFINED"), "cel's help says what it needs: %s", help);
		bust_shaders_enforce(s);
		CHECK(bust_shaders_current() == cel && !bust_shaders_take_notice(nl), "met: cel stays on, nothing said");
		bust_settings_set_depth(s, BUST_DEPTH_KIND_SORT);
		bust_shaders_enforce(s);
		CHECK(bust_shaders_current() == -1, "the depth changed: cel is off");
		CHECK(d && bust_shaders_take_notice(nl) && !strcmp(nl[0], d->name) && !strcmp(nl[2], "DEPTH: REFINED"), "the notice says what it needed (%s / %s)", nl[0], nl[2]);
		CHECK(!bust_shaders_needing(depth), "no shader in force: no row marked");
		bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);   /* its rows are locked */
		CHECK(!bust_shaders_pick(s, cel) && bust_shaders_current() == -1 && bust_settings_depth(s) != BUST_DEPTH_KIND_REFINED,
			"locked rows: cel is not chosen and nothing changes");
		CHECK(bust_shaders_take_notice(nl) && strstr(nl[2], "DEPTH: REFINED"), "the notice says why (%s)", nl[2]);
		/* the PS1 types run no effect: the choice is kept, unchecked, and comes back with another type */
		bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
		CHECK(bust_shaders_pick(s, cel) && bust_shaders_current() == cel, "ENHANCED: cel picked");
		bust_shaders_take_notice(nl);
		int const ps1[2] = { BUST_PRESET_ORIGINAL, BUST_PRESET_PS1_CUSTOM };
		for (int k = 0; k < 2; k++) {
			bust_settings_set_preset(s, ps1[k]);
			bust_shaders_enforce(s);
			CHECK(bust_shaders_current() == cel && !bust_shaders_take_notice(nl), "PS1 type %d: cel stays chosen, nothing said", ps1[k]);
			static bust_page_row prow[BUST_PAGE_ROWS];
			char ptitle[BUST_PAGE_TEXT];
			int const pn = bust_shaders_page_rows(prow, BUST_PAGE_ROWS, ptitle, (int)sizeof ptitle);
			int on = 0;
			for (int i = 0; i < pn; i++) {
				on += prow[i].kind == BUST_PAGE_ACTION && prow[i].enabled && strcmp(prow[i].action, "shader_off") && strcmp(prow[i].action, "shader_soff");
			}
			CHECK(pn > 0 && !strcmp(prow[0].label, "NOT UNDER THE PS1 GRAPHICS TYPES") && on == 0,
				"PS1 type %d: the page says so and only OFF can be picked (%s, %d open)", ps1[k], prow[0].label, on);
		}
		bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
		bust_shaders_enforce(s);
		CHECK(bust_shaders_current() == cel && !bust_shaders_take_notice(nl), "ENHANCED again: cel back, nothing said");
		bust_shaders_choose_off(BUST_SHADER_SCENE);
		bust_settings_destroy(s);
	}
	/* the SHADERS page's BENCHMARK: something to measure only with an effect chosen, on a renderer that runs effects (the
	 * last sync's; a sync without a back end leaves none) */
	{
		bust_settings *const s = bust_settings_create();
		bust_shaders_choose_off(BUST_SHADER_SCENE);
		bust_shaders_choose_off(BUST_SHADER_SCREEN);
		bust_shaders_sync(NULL, NULL, 0.0);
		CHECK(!bust_shaders_testable(), "nothing chosen, no renderer: nothing to measure");
		CHECK(bust_shaders_pick(s, crt) && !bust_shaders_testable(), "crt picked, no renderer that runs it: nothing to measure");
		bust_shaders_choose_off(BUST_SHADER_SCREEN);
		bust_settings_destroy(s);
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
