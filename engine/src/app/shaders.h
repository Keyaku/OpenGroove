/* shaders.h — the shader effects (.claude/docs/engine/SHADERS.md): Lua files with their settings and GLSL, listed from the engine's
 * scripts/shaders/ and each mod's shaders/, chosen under EXTRA > SHADERS (app/option_page.c's "shaders" page) and run by
 * the OpenGL back end (gfx_gl.h bust_gl_effect). A scene shader and a screen shader are chosen apart (bust_shader_kind).
 * The choices and their parameter values are the machine's, kept in <config>/shaders.txt beside the settings. */
#ifndef BUST_APP_SHADERS_H
#define BUST_APP_SHADERS_H

#include "../gfx/gfx_gl.h"
#include "../script/page.h"

enum { BUST_SHADERS_MAX = 24 };
#define BUST_SHADER_CHOICES BUST_PAGE_CHOICES   /* a parameter's values, as the page steps them */

typedef struct {
	char id[24];             /* the GLSL uniform's name after fx_ */
	char label[BUST_PAGE_TEXT];
	int count;               /* its values */
	f32 value[BUST_SHADER_CHOICES];
	char text[BUST_SHADER_CHOICES][16];   /* their labels */
	int def;                 /* the default's index */
} bust_shader_param;

typedef struct {
	char id[24];                 /* the file's name without .lua: the key in shaders.txt */
	char name[BUST_PAGE_TEXT];   /* the page's label */
	char description[160];
	int params;
	bust_shader_param param[BUST_GL_FX_PARAMS];
	char *shade, *post;          /* a scene shader's GLSL stages (NULL: not used) */
	char *screen;                /* a screen shader's stage: the file is one or the other */
	/* the stages built for Vulkan, from <id>.spv beside the file (tools/vk_effect.py): SPIR-V words by stage (0 shade, 1
	 * post, 2 screen), NULL where the file has none or is not this definition's build */
	u32 *spv[3];
	size_t spv_words[3];
} bust_shader_def;

/* The two kinds, chosen apart and run together: a scene shader works on the 3D picture (its polygons' shade stage, the
 * frame's post stage: cel shading), a screen shader on the whole screen, the HUD and the menus too (a CRT). */
typedef enum { BUST_SHADER_SCENE, BUST_SHADER_SCREEN, BUST_SHADER_KINDS } bust_shader_kind;
static inline bust_shader_kind bust_shader_kind_of(bust_shader_def const *d) { return d && d->screen ? BUST_SHADER_SCREEN : BUST_SHADER_SCENE; }

/* Lists the effects again (the engine's, then the mods': a mod's file of the same id replaces the engine's) and reads the
 * choice from <config>/shaders.txt. Returns the count. */
int bust_shaders_scan(void);
int bust_shaders_count(void);
bust_shader_def const *bust_shaders_get(int i);
int bust_shaders_find(char const *id);

/* Each kind's chosen effect (-1 none) and its parameters' value indices. Setting them writes shaders.txt and is applied at
 * the next bust_shaders_sync. bust_shaders_choose(i) takes effect i for its own kind (-1: no scene shader);
 * bust_shaders_current / _param / _set_param are the scene shader's. */
int bust_shaders_current_of(bust_shader_kind kind);
void bust_shaders_choose(int i);
void bust_shaders_choose_off(bust_shader_kind kind);
int bust_shaders_param_of(bust_shader_kind kind, int k);
void bust_shaders_set_param_of(bust_shader_kind kind, int k, int value_index);
int bust_shaders_current(void);
int bust_shaders_param(int k);
void bust_shaders_set_param(int k, int value_index);

/* Brings the back end in use (`gl`, else `vk`) to the chosen effects when a choice, its parameters or the back end
 * changed, and sets the effects' clock. Both NULL (the software renderer): nothing. Under OpenGL a compile error is
 * printed once and the choice is dropped; under Vulkan an effect without its SPIR-V build stays chosen and off. */
struct bust_vk;
void bust_shaders_sync(bust_gl *gl, struct bust_vk *vk, f64 seconds);
/* A back end was destroyed: the next sync applies the effects again, whatever its address (a new back end can be given
 * the old one's). */
void bust_shaders_forget_backend(void);
/* Whether the last sync had a back end that runs effects (the page says so when not). */
bool bust_shaders_available(void);
/* Whether effect i can run on the last sync's back end (under Vulkan: its SPIR-V build is there). */
bool bust_shaders_runs(int i);

/* The EXTRA > SHADERS page's rows: under SCENE, OFF and each scene shader (actions "shader_off" / "shader_<i>",
 * the chosen one marked); under SCREEN, OFF and each screen shader ("shader_soff" / "shader_<i>"); then each chosen
 * effect's parameters (options "shader_p<k>" the scene shader's, "shader_q<k>" the screen shader's). Returns the count. */
int bust_shaders_page_rows(bust_page_row *rows, int max, char *title, int title_size);
/* What the SHADERS page lists folded into `h` (bust_fnv): the effects, the choices, their parameters, the back end's support. */
u32 bust_shaders_fold(u32 h);

/* A mod's shader effects built for Vulkan before it is packed: tools/vk_effect.py (`tool`, its path) run on each
 * <mod_dir>/shaders/<id>.lua, writing <id>.spv beside it. Returns the effects built, 0 when the mod has none, -1 when the
 * tool cannot run; each effect left without a build is told to `fn` (ok false) and stays OpenGL's alone. */
typedef void (*bust_shader_build_fn)(void *user, bool ok, char const *line);
int bust_shaders_build_vulkan(char const *tool, char const *mod_dir, bust_shader_build_fn fn, void *user);

#endif
