/* test_gpu_mesh.c — the GPU meshes (gfx.h "GPU meshes"; app/scene.c gpu_emit) against the mesh pass on the CPU.
 *
 * A battle's frames on several stages, drawn through each GPU back end twice: with every face projected, lit and
 * submitted as a polygon by the scene, and with the meshes handed to the back end's vertex shader. Under the original's
 * integer projection and the painter's sort the two are the same pixels (the console's colour and dither, the depth cue
 * and the light models included; on Mesa's software GL about a hundred pixels of a lit frame are one shade step apart,
 * a Gouraud tie its interpolation rounds the other way); under the float projection they differ on a few pixels of the
 * polygons' edges, and with a depth buffer on a few more (the meshes' depth is per pixel there, the polygons' per
 * corner). BUST_TEST_PIXELS=1 lists the first differing pixels of each frame.
 *   build/test_test_gpu_mesh <disc tree>   (skips without one, and each back end where it does not start) */
#include <SDL3/SDL.h>

#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/gfx/gfx_gl.h"
#include "../src/script/content.h"
#include "testutil.h"
#ifdef BUST_VULKAN
#include "../src/gfx/gfx_vk.h"
#include "vk_loader.h"
#endif

#define W 1024
#define H 512

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

typedef struct {
	char const *name;
	bool enhanced;       /* the float projection with perspective-correct textures, else the original's */
	bool ps1;            /* the console's colour and dither */
	bust_depth_mode depth;
	bool light;
	int light_model;
	bool fog;
	int exact;           /* the most pixels allowed to differ by more than 1 */
} mode;

static mode const modes[] = {
	{ "integer, sorted, 15-bit, lit, fog", false, true, BUST_DEPTH_SORT, true, 0, true, 0 },
	{ "integer, sorted, 24-bit, unlit", false, false, BUST_DEPTH_SORT, false, 0, false, 0 },
	{ "integer, sorted, 24-bit, lit, fog", false, false, BUST_DEPTH_SORT, true, 0, true, 0 },
	{ "integer, sorted, 24-bit, SOFT", false, false, BUST_DEPTH_SORT, true, 1, false, 0 },
	{ "integer, dancers' depth, SOFT", false, false, BUST_DEPTH_DANCERS, true, 1, false, W * H / 500 },
	{ "float, dancers' depth, SOFT", true, false, BUST_DEPTH_DANCERS, true, 1, false, W * H / 500 },
	{ "float, scene's depth, SOFT", true, false, BUST_DEPTH_SCENE, true, 1, false, W * H / 500 },
	{ "float, sorted, lit, fog", true, false, BUST_DEPTH_SORT, true, 0, true, W * H / 2000 },
	{ "float, depth buffer, 15-bit", true, true, BUST_DEPTH_BUFFER, true, 0, false, W * H / 100 },
	{ "integer, depth buffer, 15-bit", false, true, BUST_DEPTH_BUFFER, true, 0, true, W * H / 100 },
};

static void *gl_getproc(char const *const name) { return (void *)SDL_GL_GetProcAddress(name); }

static void draw(bust_battle_setup *s, bust_scene *scn, bust_renderer *r, bust_battle_state const *b, bool gpu, u32 *const out, int *faces)
{
	scn->gpu_mesh = gpu;
	bust_gfx_begin(r, 0);
	bust_scene_render(scn, r);
	bust_setup_draw_attacks(s, r, b);
	bust_gfx_end(r);
	if (faces) {
		*faces = bust_gfx_mesh_drawn(r);
	}
	memcpy(out, bust_gfx_pixels(r), (size_t)W * H * sizeof(u32));
}

/* A round on `stage` drawn through the renderer's back end: each mode at two moments, the CPU's mesh pass against the GPU's. */
static void round_check(bust_assets *const as, bust_renderer *r, char const *const back, char const *const stage, char const *const dancer)
{
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	static u32 cpu[W * H], gpu[W * H];
	bust_gfx_set_view(r, 512, 256);
	bust_battle_start(&b, as, 7, bust_roster_id(dancer), 1, bust_chart_stage_of(stage));
	bust_scene_init(&scn);
	bust_setup_init(&s, as, r, &scn);
	if (!bust_setup_load_round(&s, &b)) {
		printf("  %s %s: no round, skipped\n", back, stage); return;
	}
	b.autoplay = 1;
	for (int t = 1; t <= 700; t++) {
		bust_battle_tick(&b);
		bust_setup_pose_dancers(&s, &b);
		bust_setup_step_camera(&s, 1);
		if (t != 350 && t != 700) {
			continue;
		}
		for (size_t k = 0; k < sizeof modes / sizeof modes[0]; k++) {
			mode const *const m = &modes[k];
			bust_projection_destroy(&scn.projection);
			bust_projection_destroy(&scn.overlay_projection);
			scn.projection = m->enhanced ? bust_projection_enhanced() : bust_projection_original();
			scn.overlay_projection = m->enhanced ? bust_projection_enhanced_overlay() : bust_projection_overlay();
			scn.gte_chain = scn.camera.gte = !m->enhanced;
			scn.persp_texture = m->enhanced;
			scn.light_enabled = m->light;
			scn.light_model = m->light_model;
			scn.fog_enabled = m->fog;
			bust_gfx_set_ps1_colour(r, m->ps1);
			bust_gfx_set_depth_mode(r, m->depth);
			int faces = 0, none = 0;
			draw(&s, &scn, r, &b, false, cpu, NULL);   /* once more, so both compared frames follow a frame of this mode */
			draw(&s, &scn, r, &b, false, cpu, &none);
			draw(&s, &scn, r, &b, true, gpu, &faces);
			size_t lit = 0, d1 = 0, d12 = 0;
			int shown = 0;
			for (size_t i = 0; i < (size_t)W * H; i++) {
				int d = 0;
				for (int sh = 0; sh <= 16; sh += 8) {
					int e = (int)((cpu[i] >> sh) & 0xff) - (int)((gpu[i] >> sh) & 0xff);
					if (e < 0) {
						e = -e;
					}
					if (e > d) {
						d = e;
					}
				}
				lit += (cpu[i] & 0xffffff) != 0;
				d1 += d > 1;
				d12 += d > 12;
				if (d > 1 && shown < 24 && getenv("BUST_TEST_PIXELS")) {   /* which pixels: x, y, the CPU pass's colour, the GPU's */
					printf("    %d,%d: %06x %06x\n", (int)(i % W), (int)(i / W), cpu[i] & 0xffffff, gpu[i] & 0xffffff);
					shown++;
				}
			}
			printf("  %s %s tick %d, %s: %d faces on the GPU; %zu of %d pixels differ by more than 1, %zu by more than 12\n", back, stage, t,
				m->name, faces, d1, W * H, d12);
			CHECK(none == 0, "%s %s: with the GPU meshes off no face goes through them (%d)", back, stage, none);
			CHECK(faces > 200, "%s %s %s: the meshes go through the GPU (%d faces)", back, stage, m->name, faces);
			CHECK(lit > (size_t)W * H / 8, "%s %s %s: the frame is drawn (%zu pixels lit)", back, stage, m->name, lit);
			/* a mode that is the same picture: no pixel a visible step apart; a GPU whose interpolation rounds a Gouraud
			 * shade's tie the other way (Mesa's software GL) may put a few one step off */
			if (m->exact == 0) {
				CHECK(d12 == 0 && d1 <= (size_t)W * H / 2000, "%s %s tick %d, %s: %zu pixels differ, %zu by more than 12", back, stage, t, m->name, d1, d12);
			} else {
				CHECK(d1 <= (size_t)m->exact, "%s %s tick %d, %s: %zu pixels differ (at most %d)", back, stage, t, m->name, d1, m->exact);
			}
		}
	}
	bust_setup_free(&s);
	bust_scene_free(&scn);
}

static void rounds(bust_assets *const as, bust_renderer *const r, char const *const back)
{
	/* ROBO: its stage faces sort 0x24 buckets farther (data/stages stage_depth), in both paths */
	static char const *const stage[] = { "FRIE", "KAPO", "SYOW", "GAS", "ROBO" };
	static char const *const dancer[] = { "FRIE", "HEAT", "HIRO", "KITY", "FRIE" };
	if (!bust_gfx_mesh_capable(r)) {
		printf("  %s: no GPU meshes on this back end, skipped\n", back); return;
	}
	for (size_t k = 0; k < sizeof stage / sizeof stage[0]; k++) {
		round_check(as, r, back, stage[k], dancer[k]);
	}
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_gpu_mesh: no disc tree, skipped\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("test_gpu_mesh: no content, skipped\n"); return 0;
	}

	if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
		SDL_setenv_unsafe("SDL_VIDEODRIVER", "offscreen", 0);
	}
	if (SDL_Init(SDL_INIT_VIDEO)) {
		char const *const es_env = SDL_getenv("BUST_GLES");
		bool const es = es_env && *es_env && *es_env != '0';
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, es ? 0 : 3);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_Window *const win = SDL_CreateWindow("t", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
		SDL_GLContext ctx = win ? SDL_GL_CreateContext(win) : NULL;
		char err[256] = "";
		bust_gl *gl = ctx ? bust_gl_create(gl_getproc, W, H, err, sizeof err) : NULL;
		if (gl) {
			bust_renderer *const r = bust_gfx_create(W, H);
			bust_gfx_attach_gl(r, gl);
			rounds(as, r, es ? "OpenGL ES" : "OpenGL");
			bust_gfx_attach_gl(r, NULL);
			bust_gfx_destroy(r);
			bust_gl_destroy(gl);
		} else {
			printf("  OpenGL: SKIP (%s)\n", ctx ? err : SDL_GetError());
		}
	} else {
		printf("  OpenGL: SKIP (SDL_Init: %s)\n", SDL_GetError());
	}

#ifdef BUST_VULKAN
	{
		bust_vk_getproc const gipa = test_vk_getproc();
		char err[256] = "";
		bust_vk *vk = gipa ? bust_vk_create(gipa, NULL, 0, W, H, err, sizeof err) : NULL;
		if (vk) {
			bust_renderer *const r = bust_gfx_create(W, H);
			bust_gfx_attach_vk(r, vk);
			rounds(as, r, "Vulkan");
			bust_gfx_attach_vk(r, NULL);
			bust_gfx_destroy(r);
			bust_vk_destroy(vk);
		} else {
			printf("  Vulkan: SKIP (%s)\n", gipa ? err : "no libvulkan");
		}
	}
#endif
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
