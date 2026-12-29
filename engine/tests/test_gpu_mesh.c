/* test_gpu_mesh.c — the GPU meshes (gfx.h "GPU meshes"; app/scene.c gpu_emit) against the mesh pass on the CPU.
 *
 * A battle's frames on several stages, drawn through each GPU back end twice: with every face projected, lit and
 * submitted as a polygon by the scene, and with the meshes handed to the back end's vertex shader. Under the original's
 * integer projection and the painter's sort the two are the same pixels (the console's colour and dither, the depth cue
 * and the light models included; on Mesa's software GL about a hundred pixels of a lit frame are one shade step apart,
 * a Gouraud tie its interpolation rounds the other way); under the float projection they differ on a few pixels of the
 * polygons' edges, and with a depth buffer on a few more (the meshes' depth is per pixel there, the polygons' per
 * corner). BUST_TEST_PIXELS=1 lists the first differing pixels of each frame.
 *
 * The outlines (gfx.h bust_gfx_set_outline) are checked on the same frames under the scene's depth: with a width for
 * the dancers, or for the stage, the frame differs from the plain one on thin lines of the line's colour alone, and
 * nowhere under another depth or with no width.
 *
 * Under Vulkan the scene's depth is drawn the tested faces first (gpu_draw.c order_scene): the same frames are drawn
 * that way and in the painter's order, with the meshes on the GPU and on the CPU, and must be the same pixels.
 *
 * The fixed-function pipeline's own transform of the meshes (gfx/mesh_soft.h) is checked the same way under its
 * reference driver, in the modes it takes (the original's projection, the painter's sort): every pixel the CPU pass's.
 *   build/test_test_gpu_mesh <disc tree>   (skips without one, and each back end where it does not start) */
#include <SDL3/SDL.h>

#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/gfx/ff.h"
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

/* The outlines on the frame as it stands under the scene's depth: `plain` is the GPU's frame without them. A part with
 * a width gains pixels of the line's colour and no other change, few enough to be lines (the inside of an open mesh's
 * hull would be a patch); no width, or another depth mode, changes nothing. */
static void outline_check(bust_battle_setup *s, bust_scene *scn, bust_renderer *r, bust_battle_state const *b, u32 const *const plain,
	char const *const back, char const *const stage)
{
	static u32 with[W * H];
	static f32 const rgb[3] = { 1.0f, 0.0f, 1.0f };
	static char const *const what[2] = { "the dancers", "the stage" };
	/* a stage that moves by the draw (a scrolled texture, a sprite on a frame count) differs from itself: so many pixels
	 * between two plain frames, and twice that allowed between any two */
	size_t moving = 0;
	draw(s, scn, r, b, true, with, NULL);
	for (size_t i = 0; i < (size_t)W * H; i++) {
		moving += (with[i] & 0xffffff) != (plain[i] & 0xffffff);
	}
	moving *= 2;
	for (int part = 0; part < 2; part++) {
		f32 w[BUST_PART_EFFECTS + 1] = { 0 };
		if (part == 0) {
			w[BUST_PART_DANCER1] = w[BUST_PART_DANCER2] = w[BUST_PART_COMPANION1] = w[BUST_PART_COMPANION2] = 2.0f;
		} else {
			w[BUST_PART_STAGE] = 2.5f;
		}
		bust_gfx_set_outline(r, w, rgb, false);
		draw(s, scn, r, b, true, with, NULL);
		size_t line = 0, other = 0;
		for (size_t i = 0; i < (size_t)W * H; i++) {
			if ((with[i] & 0xffffff) != (plain[i] & 0xffffff)) {
				if ((with[i] & 0xffffff) == 0xff00ffu) {
					line++;
				} else {
					other++;
				}
			}
		}
		printf("  %s %s: outlines on %s: %zu pixels of the line, %zu others changed\n", back, stage, what[part], line, other);
		/* a see-through face painted over a line blends with it: a few pixels of neither colour */
		CHECK(other <= moving + line / 8, "%s %s: outlines on %s change nothing but the lines' own pixels (%zu others, %zu the stage's own)", back, stage,
			what[part], other, moving);
		if (part == 0) {
			CHECK(line > 300 && line < (size_t)W * H / 40, "%s %s: the dancers' outlines are lines (%zu pixels)", back, stage, line);
		} else {
			CHECK(line < (size_t)W * H / 16, "%s %s: the stage's outlines are lines, not patches (%zu pixels)", back, stage, line);
		}
		bust_gfx_set_depth_mode(r, BUST_DEPTH_DANCERS);
		static u32 a[W * H], c[W * H];
		draw(s, scn, r, b, true, a, NULL);
		bust_gfx_set_outline(r, NULL, rgb, false);
		draw(s, scn, r, b, true, c, NULL);
		size_t off = 0;
		for (size_t i = 0; i < (size_t)W * H; i++) {
			off += (a[i] & 0xffffff) != (c[i] & 0xffffff);
		}
		CHECK(off <= moving, "%s %s: no outline outside the scene's depth (%zu pixels differ)", back, stage, off);
		bust_gfx_set_depth_mode(r, BUST_DEPTH_SCENE);
	}
	bust_gfx_set_outline(r, NULL, rgb, false);
	draw(s, scn, r, b, true, with, NULL);
	size_t left = 0;
	for (size_t i = 0; i < (size_t)W * H; i++) {
		left += (with[i] & 0xffffff) != (plain[i] & 0xffffff);
	}
	CHECK(left <= moving, "%s %s: with the outlines off the frame is the plain one (%zu pixels differ)", back, stage, left);
}

#ifdef BUST_VULKAN
/* The scene's depth drawn the tested faces first against the painter's draw of the same frame: the same pixels, with the
 * meshes on the GPU and as the CPU's polygons, without and with outlines. */
static void order_check(bust_battle_setup *s, bust_scene *scn, bust_renderer *r, bust_battle_state const *b, char const *const back, char const *const stage, int const tick)
{
	if (!bust_gfx_vk(r)) {
		return;
	}
	static u32 first[W * H], painted[W * H], again[W * H];
	static f32 const rgb[3] = { 1.0f, 0.0f, 1.0f };
	bust_gpu *const g = bust_vk_base(bust_gfx_vk(r));
	bool const was = g->f.order_scene_on;
	for (int k = 0; k < 4; k++) {
		bool const gpu = (k & 1) == 0, lines = k >= 2;
		f32 w[BUST_PART_EFFECTS + 1] = { 0 };
		w[BUST_PART_STAGE] = w[BUST_PART_DANCER1] = w[BUST_PART_DANCER2] = w[BUST_PART_COMPANION1] = w[BUST_PART_COMPANION2] = 2.0f;
		bust_gfx_set_outline(r, lines ? w : NULL, rgb, false);
		g->f.order_scene_on = true;
		draw(s, scn, r, b, gpu, first, NULL);
		draw(s, scn, r, b, gpu, again, NULL);
		g->f.order_scene_on = false;
		draw(s, scn, r, b, gpu, painted, NULL);
		size_t moving = 0, differ = 0;
		for (size_t i = 0; i < (size_t)W * H; i++) {
			moving += (first[i] & 0xffffff) != (again[i] & 0xffffff);
			differ += (again[i] & 0xffffff) != (painted[i] & 0xffffff);
		}
		printf("  %s %s tick %d: the tested faces first against the painter's draw, meshes on the %s%s: %zu pixels differ (%zu the stage's own)\n", back, stage,
			tick, gpu ? "GPU" : "CPU", lines ? ", outlines" : "", differ, moving);
		CHECK(differ <= 2 * moving, "%s %s tick %d: the scene's depth drawn the tested faces first is the painter's picture (meshes on the %s%s: %zu pixels differ)",
			back, stage, tick, gpu ? "GPU" : "CPU", lines ? ", outlines" : "", differ);
		if (k == 0) {
			/* the untextured faces by the pipelines that read no texel (gfx_vk.c PIPE_FLAT) against the palette pipelines:
			 * the solid ones' at once, a blend's made behind the draws that ask for it (waited for here) */
			static u32 read[W * H];
			g->f.order_scene_on = true;
			g->f.plain_on = false;
			draw(s, scn, r, b, true, read, NULL);
			g->f.plain_on = true;
			draw(s, scn, r, b, true, again, NULL);
			bust_vk_warm_wait(bust_gfx_vk(r));
			draw(s, scn, r, b, true, again, NULL);
			size_t unread = 0;
			for (size_t i = 0; i < (size_t)W * H; i++) {
				unread += (again[i] & 0xffffff) != (read[i] & 0xffffff);
			}
			printf("  %s %s tick %d: the untextured faces without a texel read against the palette pipelines: %zu pixels differ\n", back, stage, tick, unread);
			CHECK(unread <= 2 * moving, "%s %s tick %d: the untextured faces drawn without a texel read are the palette pipelines' picture (%zu pixels differ)",
				back, stage, tick, unread);
		}
	}
	bust_gfx_set_outline(r, NULL, rgb, false);
	g->f.order_scene_on = was;
}

/* The store under a round (gfx_vk.c PIPE_STORE, off on a GPU that is not weak: turned on here): through `ticks` more of
 * the round, each frame drawn with it against the same frame drawn from the atlas (no polygon or face asks the store:
 * f.inside_on, the faces placed again by a new layout), the meshes' faces among the stored polygons, the stage's texel and
 * palette animation writing under the views. Two frames with the store come first, the second one's faces placed by
 * what the store itself said had changed; one more follows the atlas's, so the next tick's writes meet faces of the store. */
static void store_check(bust_battle_setup *s, bust_scene *scn, bust_renderer *r, bust_battle_state *b, char const *const back, char const *const stage, int const ticks,
	bool const rows)
{
	bust_vk *const vk = bust_gfx_vk(r);
	if (!vk) {
		return;
	}
	static u32 first[W * H], again[W * H], atlas[W * H];
	bust_gpu *const g = bust_vk_base(vk);
	bust_vk_set_store(vk, true);
	size_t moving = 0, differ = 0, worst = 0;
	u32 draws = 0, resolved = 0, from_store = 0, rects = 0;
	int with = 0, w = 0, h = 0, views = 0, most = 0;
	long used = 0, lost = 0;
	for (int t = 0; t < ticks; t++) {
		bust_battle_tick(b);
		bust_setup_pose_dancers(s, b);
		bust_setup_step_camera(s, 1);
		if (rows) {   /* the floor's tiles under the next palette row and back, as a stage's script blinks them */
			s->stage.floor_row = t / 40 % 2;
		}
		(void)bust_vk_take_stored(vk, &draws, &resolved);
		draw(s, scn, r, b, true, first, NULL);
		draw(s, scn, r, b, true, again, NULL);
		bust_vk_warm_wait(vk);
		bust_vk_take_stored(vk, &draws, &resolved);
		from_store += draws;
		rects += resolved;
		with += draws != 0;
		if (bust_vk_store_info(vk, &w, &h, &used, &lost, &views) && views > most) {
			most = views;
		}
		g->f.inside_on = false;
		g->atlas.layout++;
		draw(s, scn, r, b, true, atlas, NULL);
		g->f.inside_on = true;
		g->atlas.layout++;
		size_t m = 0, d = 0;
		for (size_t i = 0; i < (size_t)W * H; i++) {
			m += (first[i] & 0xffffff) != (again[i] & 0xffffff);
			d += (again[i] & 0xffffff) != (atlas[i] & 0xffffff);
		}
		moving += m;
		differ += d;
		worst = d > 2 * m && d > worst ? d : worst;
		draw(s, scn, r, b, true, first, NULL);
	}
	printf("  %s %s, the store through %d ticks: %zu pixels differ from the atlas's frames (%zu the stage's own); %d views in %ld texels of %d x %d, "
		"%u draws from it in %d of the ticks, %u rectangles resolved\n", back, stage, ticks, differ, moving, most, used, w, h, from_store, with, rects);
	CHECK(worst == 0, "%s %s: a frame drawn from the store is the atlas's (%zu pixels differ in one)", back, stage, worst);
	CHECK(with > ticks / 2 && most > 8, "%s %s: the round's polygons are drawn from the store (in %d of %d ticks, %d views)", back, stage, with, ticks, most);
	bust_vk_set_store(vk, false);
}
#endif

/* A round on `stage` drawn through the renderer's back end: each mode at two moments, the CPU's mesh pass against the GPU's.
 * `store`: the store's check alone, in the mode that draws the floor as a mesh (its faces change their palette rows). */
static void round_check(bust_assets *const as, bust_renderer *r, char const *const back, char const *const stage, char const *const dancer, bool const store)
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
			if (store && (m->enhanced || m->depth != BUST_DEPTH_SORT || m->light || t != 700)) {
				continue;   /* the floor is a mesh under the integer projection and the painter's order (scene.c floor_gpu) */
			}
			bool const soft = bust_gfx_mesh_soft(r);
			if (soft && (m->enhanced || m->depth != BUST_DEPTH_SORT)) {
				continue;   /* the pipeline's transform is the original's, its order the painter's */
			}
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
#ifdef BUST_VULKAN
			if (store) {
				store_check(&s, &scn, r, &b, back, stage, 240, true);
				continue;
			}
#endif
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
			if (soft) {
				bust_ff_counts const n = bust_ff_stats(bust_gfx_ff(r));
				printf("    the pipeline's frame: %d polygons in %d runs of %d vertices, %d of them two runs\n", n.polys, n.runs, n.vertices, n.split);
				size_t differ = 0;
				for (size_t i = 0; i < (size_t)W * H; i++) {
					differ += (cpu[i] & 0xffffff) != (gpu[i] & 0xffffff);
				}
				CHECK(differ == 0, "%s %s tick %d, %s: the pipeline's meshes are the CPU pass's pixels (%zu differ)", back, stage, t, m->name, differ);
			} else if (m->exact == 0) {
				CHECK(d12 == 0 && d1 <= (size_t)W * H / 2000, "%s %s tick %d, %s: %zu pixels differ, %zu by more than 12", back, stage, t, m->name, d1, d12);
			} else {
				CHECK(d1 <= (size_t)m->exact, "%s %s tick %d, %s: %zu pixels differ (at most %d)", back, stage, t, m->name, d1, m->exact);
			}
			if (m->depth == BUST_DEPTH_SCENE && t == 700) {
				outline_check(&s, &scn, r, &b, gpu, back, stage);
			}
#ifdef BUST_VULKAN
			if (m->depth == BUST_DEPTH_SCENE) {
				order_check(&s, &scn, r, &b, back, stage, t);
				if (t == 700) {
					store_check(&s, &scn, r, &b, back, stage, 150, false);
				}
			}
#endif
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
		round_check(as, r, back, stage[k], dancer[k], false);
	}
	if (bust_gfx_vk(r)) {   /* the floors whose tiles change their palette rows */
		round_check(as, r, back, "HIRO", "HIRO", true);
		round_check(as, r, back, "PINK", "PINK", true);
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

	/* a chip that draws one kind of texel a run, one that tells them apart, and one that holds a frame's corners and has
	 * the faces' states made ready */
	for (int kinds = 0; kinds < 3; kinds++) {
		bust_renderer *const r = bust_gfx_create(W, H);
		if (r && (kinds == 2 ? bust_gfx_ff_reference_held(r, false) : bust_gfx_ff_reference(r, kinds != 0))) {
			rounds(as, r, kinds == 2 ? "pipeline, held corners" : kinds ? "pipeline, texel kinds" : "pipeline");
		} else {
			CHECK(false, "the pipeline's reference driver starts");
		}
		bust_gfx_destroy(r);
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
