/* page_values.c — see page_values.h. */
#include "page_values.h"

#include <stdlib.h>
#include <string.h>

#include "../script/mod_settings.h"
#include "option_tables.h"
#include "options.h"
#include "shaders.h"

static bust_settings *g_settings;
static bust_rebind *g_rebind;
static int g_test_song, g_test_sfx;

void bust_page_values_set_settings(bust_settings *const s)
{
	g_settings = s;
}
bust_settings *bust_page_values_settings(void) { return g_settings; }
void bust_page_values_set_rebind(bust_rebind *const r) { g_rebind = r; }
bust_rebind *bust_page_values_rebind(void) { return g_rebind; }

static bust_input_map *g_input;
void bust_page_values_set_input(bust_input_map *const map) { g_input = map; }
bust_input_map const *bust_page_values_input(void) { return g_input ? g_input : g_settings ? bust_settings_input_map(g_settings) : NULL; }
void bust_page_values_put_input(bust_input_map const *const map)
{
	if (g_input) {
		*g_input = *map;
	} else if (g_settings) {
		bust_settings_set_input_map(g_settings, map);
	}
}

static bust_option_ctx ctx(void) { return (bust_option_ctx){ g_settings, g_settings, NULL, g_rebind, NULL }; }

/* A sound test's pick, NULL for another name. */
static int *test_pick(char const *const name)
{
	return !strcmp(name, "test_song") ? &g_test_song : !strcmp(name, "test_sfx") ? &g_test_sfx : NULL;
}

/* `shader_p<k>`, the chosen scene shader's parameter k, and `shader_q<k>`, the screen shader's. */
static bool shader_param(char const *const name, bust_shader_kind *const kind, int *const k)
{
	if (strncmp(name, "shader_p", 8) && strncmp(name, "shader_q", 8)) {
		return false;
	}
	*kind = name[7] == 'q' ? BUST_SHADER_SCREEN : BUST_SHADER_SCENE;
	*k = atoi(name + 8);
	return true;
}

int bust_page_value_count(char const *const name)
{
	int const i = bust_option_find(name);
	bust_shader_kind kind;
	int k;
	if (i >= 0) {
		bust_option_ctx const c = ctx();
		return g_settings ? bust_option_count(&c, i) : 0;
	}
	if (test_pick(name)) {
		return !bust_content_get()->ui.opt_available ? 0 : !strcmp(name, "test_song") ? BUST_ARRAY_LEN(bust_opt_test_count) : BUST_OPT_SFX;
	}
	if (shader_param(name, &kind, &k)) {
		bust_shader_def const *const d = bust_shaders_get(bust_shaders_current_of(kind));
		return d && k < d->params ? d->param[k].count : 0;
	}
	bust_mod_setting const *const own = bust_modsetting(name);
	return own ? own->hi - own->lo + 1 : bust_mods_count(name);
}

int bust_page_value_get(bust_mods const *const mods, char const *const name, int const none)
{
	int const i = bust_option_find(name);
	int const *const pick = test_pick(name);
	bust_shader_kind kind;
	int k;
	if (i >= 0) {
		bust_option_ctx const c = ctx();
		return g_settings ? bust_option_get(&c, i) : none;
	}
	if (pick) {
		return *pick;
	}
	if (shader_param(name, &kind, &k)) {
		return bust_shaders_param_of(kind, k);
	}
	bust_mod_setting const *const own = bust_modsetting(name);
	return own ? own->value : mods ? bust_mods_get(mods, name) : none;
}

void bust_page_value_set(bust_mods *const mods, char const *const name, int const v)
{
	int const i = bust_option_find(name);
	int *const pick = test_pick(name);
	bust_shader_kind kind;
	int k;
	if (i >= 0) {
		if (g_settings) {
			bust_option_ctx const c = ctx();
			bust_option_set(&c, i, v);
		}
	} else if (pick) {
		*pick = v;
	} else if (shader_param(name, &kind, &k)) {
		bust_shaders_set_param_of(kind, k, v);
	} else if (bust_modsetting(name)) {
		bust_modsetting_set(name, v);
	} else if (mods) {
		bust_mods_set(mods, name, v);
	}
}

char const *bust_page_value_text(char const *const name, int const v)
{
	if (!test_pick(name)) {
		return NULL;
	}
	if (v < 0 || v >= bust_page_value_count(name)) {
		return "?";
	}
	bust_content const *const c = bust_content_get();
	return !strcmp(name, "test_song") ? bust_content_song_title(c->ui.opt_test_xa[v]) : c->ui.opt_sfx[v].s;
}

int bust_page_value_art(char const *const name, int const v, bust_opt_prim const **const sprites)
{
	if (strcmp(name, "test_song") || v < 0 || v >= bust_page_value_count(name)) {
		return 0;
	}
	*sprites = bust_opt_tests[v];
	return bust_opt_test_count[v];
}
