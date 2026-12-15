/* shaders.h — the shader effects (.claude/docs/engine/SHADERS.md): Lua files with their settings and GLSL, listed from the engine's
 * scripts/shaders/ and each mod's shaders/, chosen under EXTRA > SHADERS (app/option_page.c's "shaders" page) and run by
 * the GPU back ends, each compiling the same GLSL (gfx_gl.h bust_gl_effect, gfx_vk.h bust_vk_effect). A scene shader and a
 * screen shader are chosen apart (bust_shader_kind).
 * The choices and their parameter values are the machine's, kept in <config>/shaders.txt beside the settings. */
#ifndef BUST_APP_SHADERS_H
#define BUST_APP_SHADERS_H

#include "../gfx/gfx_gl.h"
#include "../script/page.h"

enum { BUST_SHADERS_MAX = 24, BUST_SHADER_REQS = 8, BUST_SHADER_PARTS = 10 /* gfx.h BUST_PART_EFFECTS + 1 */ };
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
	int root;                    /* where the file is: -1 the engine's scripts, else the mod's index (mod_files.h) */
	char name[BUST_PAGE_TEXT];   /* the page's label */
	char description[160];
	int params;
	bust_shader_param param[BUST_GL_FX_PARAMS];
	char *shade, *post;          /* a scene shader's GLSL stages (NULL: not used) */
	char *vertex;                /* and its vertex stage (gfx_gl.h bust_gl_effect.vertex) */
	/* a scene shader's outlines (`outline = { figures = "ink", stage = 2, colour = { r, g, b }, code = [[...]] }`): each
	 * part's line width in pixels of a 720-line picture, a number or a parameter's value (param: its index, -1 the
	 * number), the lines' colour, and GLSL of its own for the line (NULL none); gfx.h bust_gfx_set_outline draws them */
	struct { bool on; f32 width[BUST_SHADER_PARTS]; int param[BUST_SHADER_PARTS]; f32 rgb[3]; char *code; } outline;
	char *screen;                /* a screen shader's stage: the file is one or the other */
	/* its buffers (`buffers = { { id, scale, code / code_file }, ... }`): passes before the post or the screen stage, read as
	 * fx_<id>(uv) (gfx_gl.h bust_gl_effect.buffers) */
	int buffers;
	struct { char id[24]; f32 scale; char *code; int when; /* the parameter whose 0 leaves the pass out, -1 none */ } buf[BUST_GL_FX_BUFFERS];
	/* the SYSTEM settings it needs (`requires = { depth = "refined", ... }`): each a row (options.h, by its name) and the
	 * value as the page writes it in English (settings_console.h bust_settings_row_is), in the page's row order */
	int reqs;
	struct { int row; char value[32]; } req[BUST_SHADER_REQS];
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
 * changed, and sets the effects' clock. Both NULL (the software renderer), or the PS1 graphics types in force at the last
 * bust_shaders_enforce: nothing, the choice kept. Under OpenGL a compile error is
 * printed once and the choice is dropped; under Vulkan an effect without its SPIR-V build stays chosen and off. */
struct bust_vk;
void bust_shaders_sync(bust_gl *gl, struct bust_vk *vk, f64 seconds);
/* The game's state the effects see this pass (gfx_gl.h BUST_GL_FX_STATE floats, kept until the next call): handed to the
 * last sync's back end now and to every later one. */
void bust_shaders_set_state(f32 const *st);
/* The running scene shader's outlines as gfx.h bust_gfx_set_outline takes them (BUST_SHADER_PARTS widths by part, the
 * colour, whether the frame's alpha carries the parts); false, and no width, when none runs. After bust_shaders_sync. */
bool bust_shaders_outline(f32 *width, f32 *rgb, bool *marks);
/* A back end was destroyed: the next sync applies the effects again, whatever its address (a new back end can be given
 * the old one's). */
void bust_shaders_forget_backend(void);
/* Under Vulkan a chosen effect's GLSL is compiled on a thread and the effect is set by the bust_shaders_sync that finds
 * its builds ready (the compiler takes up to a second the first time on a machine: gfx/shc.h); until then the back end
 * keeps what it had. bust_shaders_busy: an effect is waiting for its builds (a round's loading page stays up).
 * bust_shaders_set_blocking: the next sync that sets the effects waits for their builds instead (a run's first round
 * without a loading page: --battle, --headless); the syncs after it are threaded again.
 * bust_shaders_shutdown: the threads joined, before the program ends. */
bool bust_shaders_busy(void);
void bust_shaders_set_blocking(bool on);
void bust_shaders_shutdown(void);
/* Under OpenGL an effect's programs are linked by the driver on the thread that asks (half a second for an effect's
 * dozen where the driver holds no copy yet), so with a worker's context to link them on they are linked on a thread
 * first, the same way: the back end keeps what it had, bust_shaders_busy says so, and the sync that finds them ready
 * sets the effect from the programs' binaries (gfx_gl.h bust_gl_prebuild_effect). The app gives the context
 * (platform/sdl.h bust_platform_work_gl_*): `open` on the main thread, `current` on the worker, `close` on the main
 * thread once the worker is joined, `getproc` the context's functions. Without one, on a context without program
 * binaries, and for a blocking sync the programs are linked where they are set. */
typedef struct {
	bool (*open)(void *user);
	bool (*current)(bool on);
	void (*close)(void);
	void *(*getproc)(char const *name);
	void *user;
} bust_shaders_gl_worker;
void bust_shaders_set_gl_worker(bust_shaders_gl_worker const *w);   /* NULL: none */
/* The chosen effects on a back end of a measurement's own (`gl`, else `vk`; main.c, the SHADERS page's BENCHMARK,
 * .claude/docs/engine/SHADERS.md "Cost"): false with the error when one does not load. */
bool bust_shaders_apply_to(bust_gl *gl, struct bust_vk *vk, char *err, size_t n);
/* Whether the last sync had a back end that runs effects (the page says so when not). */
/* Whether the SHADERS page's BENCHMARK has something to measure: an effect chosen, on a renderer that runs effects. */
bool bust_shaders_testable(void);
bool bust_shaders_available(void);
/* Whether effect i can run on the last sync's back end (under Vulkan: its SPIR-V build is there). */
bool bust_shaders_runs(int i);

/* The EXTRA > SHADERS page's rows: under SCENE, OFF and each scene shader (actions "shader_off" / "shader_<i>",
 * the chosen one marked); under SCREEN, OFF and each screen shader ("shader_soff" / "shader_<i>"); then each chosen
 * effect's parameters (options "shader_p<k>" the scene shader's, "shader_q<k>" the screen shader's). Returns the count. */
int bust_shaders_page_rows(bust_page_row *rows, int max, char *title, int title_size);
/* What the SHADERS page lists folded into `h` (bust_fnv): the effects, the choices, their parameters, the back end's support. */
u32 bust_shaders_fold(u32 h);

/* The settings an effect needs (bust_shader_def.req). Choosing one sets them on the live settings first (bust_shaders_pick:
 * false, and the effect left unchosen, when one of them is locked there); a chosen effect whose settings change is turned
 * off (bust_shaders_enforce, each pass; under the PS1 graphics types it checks nothing and the effects stay off, chosen). Both leave a notice to show (bust_shaders_take_notice: up to four lines, the
 * effect's name first). */
struct bust_settings;
bool bust_shaders_pick(struct bust_settings *s, int i);
void bust_shaders_enforce(struct bust_settings const *s);
bool bust_shaders_take_notice(char lines[4][72]);
/* The chosen effect that needs the SYSTEM row (its name; NULL none): the page marks the row. */
char const *bust_shaders_needing(int row);
/* Effect i's help: its description, then what it needs ("NEEDS DEPTH: REFINED, ..."), in the language. */
void bust_shaders_help(int i, char *out, size_t n);
/* The effect whose page label is `label` (-1 none): the help box's row. */
int bust_shaders_by_name(char const *label);

/* Reads every effect file again and has the chosen ones compiled anew at the next sync, the same choice included (the debug
 * console's `shaders reload`): an effect being written is tried without a restart. What it did goes to `fn` a line at a
 * time. Returns the effects read. */
typedef void (*bust_shader_build_fn)(void *user, bool ok, char const *line);
int bust_shaders_reload(bust_shader_build_fn fn, void *user);
/* The effects, a line each, for the debug console's `shaders`: the id, its kind, where it is from, chosen. */
void bust_shaders_list(bust_shader_build_fn fn, void *user);

#endif
