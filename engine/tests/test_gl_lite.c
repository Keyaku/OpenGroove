/* test_gl_lite.c — the lite pipeline (gfx_gl.c "the lite pipeline's shaders") against the OpenGL ES 2.0 shaders.
 *
 * Three back ends on one OpenGL ES 2.0 context: the ES 2.0 shaders' (highp floats, the atlas, two reads a texel), the
 * lite pipeline's (mediump floats, a texture a palette row, one read; its store where the driver's varyings place a
 * texel in a texture of 1024 or more), and the lite pipeline's with the store left out. A driver that computes mediump
 * in 16-bit floats (Mesa's do) makes the lite frame what a GPU without highp fragment floats would draw.
 *
 * Scenes of its own first: the views' pictures, what is resolved when, and the same of the store. Then rounds on
 * several stages in the modes an ES 2.0 context draws, each round drawn whole by each back end and by the software
 * renderer. The views' frames are the ES 2.0 shaders' but for a level of the shade. The store's differ from them where
 * a pixel's centre is on the edge of two texels (the view's origin is added before the coordinate is interpolated), and
 * are held to the software renderer's exact texel as closely as the ES 2.0 shaders' are.
 *   build/test_test_gl_lite <disc tree>   (skips without one, or without an OpenGL ES 2.0 context) */
#include <SDL3/SDL.h>

#include "../src/app/battle_setup.h"
#include "../src/game/chart.h"
#include "../src/game/roster.h"
#include "../src/gfx/gfx_gl.h"
#include "../src/script/content.h"
#include "testutil.h"

#define W 512
#define H 256

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

typedef struct {
	char const *name;
	bool enhanced;       /* the float projection with perspective-correct textures, else the original's */
	bool ps1;            /* the console's colour and dither */
	bust_depth_mode depth;
	bool light, fog;
} mode;

static mode const modes[] = {
	{ "integer, sorted, 15-bit, lit, fog", false, true, BUST_DEPTH_SORT, true, true },
	{ "integer, sorted, 24-bit, unlit", false, false, BUST_DEPTH_SORT, false, false },
	{ "float, dancers' depth, lit", true, false, BUST_DEPTH_DANCERS, true, false },
	{ "float, scene's depth, lit, fog", true, false, BUST_DEPTH_SCENE, true, true },
	{ "float, depth buffer, 15-bit", true, true, BUST_DEPTH_BUFFER, true, false },
};

static void *gl_getproc(char const *const name) { return (void *)SDL_GL_GetProcAddress(name); }

enum { TICKS = 360, EVERY = 3, FRAMES = TICKS / EVERY, MODES = (int)(sizeof modes / sizeof modes[0]), LATE = 40 };
/* How many more pixels of a round's integer frames than the ES 2.0 shaders' may be a texel apart from the software
 * renderer's: a pixel on the edge of two texels takes either, and either pipeline takes the other one somewhere. */
enum { SOFT_SLACK = 400 };

/* The widest texture the lite back end's varyings place a texel in: 0, it has no store. */
static int st_reach(bust_gl const *const gl)
{
	int reach = 0, w = 0, h = 0, n = 0;
	u32 res = 0;
	bust_gl_lite_store(gl, &reach, &w, &h, &n, &res);
	return reach;
}

/* What a pass leaves of its back end: the lite pipeline's views and its store, and the draw calls of a frame over the
 * round's last LATE frames. */
typedef struct {
	int views, reach, store_w, store_h, store_views;
	long texels;
	u32 made, resolved, store_resolved, draws;
} pass_stats;

/* A round on `stage` through TICKS ticks drawn by one back end throughout (NULL: the software renderer), a frame every
 * EVERY ticks in each mode in turn: each frame's pixels handed to `each` with its number from 0. A pass draws what any
 * other does: the same ticks from the same start. False without the round. */
static bool round_pass(bust_assets *const as, bust_renderer *const r, bust_gl *const gl, char const *const stage, char const *const dancer,
	void (*const each)(void *user, int frame, mode const *m, u32 const *px), void *const user, pass_stats *const st)
{
	static bust_battle_state b;
	static bust_battle_setup s;
	static bust_scene scn;
	memset(st, 0, sizeof *st);
	bust_gfx_attach_gl(r, gl);
	bust_gfx_set_view(r, 512, 256);
	bust_battle_start(&b, as, 7, bust_roster_id(dancer), 1, bust_chart_stage_of(stage));
	bust_scene_init(&scn);
	bust_setup_init(&s, as, r, &scn);
	if (!bust_setup_load_round(&s, &b)) {
		return false;
	}
	b.autoplay = 1;
	scn.gpu_mesh = false;
	u32 draws = 0, vertices = 0;
	for (int t = 1; t <= TICKS; t++) {
		bust_battle_tick(&b);
		bust_setup_pose_dancers(&s, &b);
		bust_setup_step_camera(&s, 1);
		if (t % EVERY) {
			continue;
		}
		int const frame = t / EVERY - 1;
		mode const *const m = &modes[frame % MODES];
		bust_projection_destroy(&scn.projection);
		bust_projection_destroy(&scn.overlay_projection);
		scn.projection = m->enhanced ? bust_projection_enhanced() : bust_projection_original();
		scn.overlay_projection = m->enhanced ? bust_projection_enhanced_overlay() : bust_projection_overlay();
		scn.gte_chain = scn.camera.gte = !m->enhanced;
		scn.persp_texture = m->enhanced;
		scn.light_enabled = m->light;
		scn.light_model = 0;
		scn.fog_enabled = m->fog;
		bust_gfx_set_ps1_colour(r, m->ps1);
		bust_gfx_set_depth_mode(r, m->depth);
		if (gl && frame == FRAMES - LATE) {
			bust_gl_take_stats(gl, &draws, &vertices);
		}
		bust_gfx_begin(r, 0);
		bust_scene_render(&scn, r);
		bust_setup_draw_attacks(&s, r, &b);
		bust_gfx_end(r);
		each(user, frame, m, bust_gfx_pixels(r));
	}
	if (gl) {
		bust_gl_take_stats(gl, &draws, &vertices);
		st->draws = draws / LATE;
		bust_gl_lite_stats(gl, &st->views, &st->texels, &st->made, &st->resolved);
		bust_gl_lite_store(gl, &st->reach, &st->store_w, &st->store_h, &st->store_views, &st->store_resolved);
	}
	bust_setup_free(&s);
	bust_scene_free(&scn);
	return true;
}

/* The frames of a round by the ES 2.0 shaders (the top byte set on a pixel a second pass draws otherwise: not the
 * ticks'), those of the modes the software renderer draws by it (the integer projection's: the first two), and a pass
 * against both. */
typedef struct {
	u32 *es2;        /* FRAMES frames */
	u32 *soft;       /* a frame of each of the first two modes in every MODES: soft_at */
	size_t moving;
	size_t differ, worst, far, far_worst;   /* against the ES 2.0 shaders' */
	size_t soft_far, es2_soft_far;          /* a texel apart from the software renderer's: this pass's pixels, and the ES 2.0 shaders' */
	int exact;
	char const *stage;
} round_frames;

enum { SOFT_MODES = 2 };
static u32 *soft_at(round_frames const *const f, int const frame)
{
	return frame % MODES < SOFT_MODES ? f->soft + (size_t)(frame / MODES * SOFT_MODES + frame % MODES) * W * H : NULL;
}

/* Whether two pixels are a texel apart: further than the corner colours' rounding (a level of the shade: two of a bright
 * texel's product, one step of the 15-bit colour's 32). */
static bool apart(u32 const a, u32 const c, mode const *const m)
{
	int const step = m->ps1 ? 9 : 2;
	for (int k = 0; k < 24; k += 8) {
		int const e = (int)(a >> k & 0xff) - (int)(c >> k & 0xff);
		if (e > step || e < -step) {
			return true;
		}
	}
	return false;
}

static void keep_es2(void *const user, int const frame, mode const *const m, u32 const *const px)
{
	round_frames *const f = user;
	(void)m;
	u32 *const o = f->es2 + (size_t)frame * W * H;
	for (size_t i = 0; i < (size_t)W * H; i++) {
		o[i] = px[i] & 0xffffff;
	}
}

static void mark_moving(void *const user, int const frame, mode const *const m, u32 const *const px)
{
	round_frames *const f = user;
	(void)m;
	u32 *const o = f->es2 + (size_t)frame * W * H;
	for (size_t i = 0; i < (size_t)W * H; i++) {
		if ((o[i] & 0xffffff) != (px[i] & 0xffffff)) {
			o[i] |= 0x1000000u;
			f->moving++;
		}
	}
}

static void keep_soft(void *const user, int const frame, mode const *const m, u32 const *const px)
{
	round_frames *const f = user;
	u32 *const o = soft_at(f, frame);
	if (!o) {
		return;
	}
	u32 const *const e = f->es2 + (size_t)frame * W * H;
	for (size_t i = 0; i < (size_t)W * H; i++) {
		o[i] = px[i] & 0xffffff;
		f->es2_soft_far += !(e[i] >> 24) && apart(o[i], e[i] & 0xffffff, m);
	}
}

static void against(void *const user, int const frame, mode const *const m, u32 const *const px)
{
	round_frames *const f = user;
	u32 const *const e = f->es2 + (size_t)frame * W * H, *const soft = soft_at(f, frame);
	size_t d = 0, far = 0;
	for (size_t i = 0; i < (size_t)W * H; i++) {
		u32 const a = e[i] & 0xffffff, c = px[i] & 0xffffff;
		if (e[i] >> 24) {
			continue;
		}
		f->soft_far += soft && apart(soft[i], c, m);
		if (a == c) {
			continue;
		}
		d++;
		bool const fr = apart(a, c, m);
		far += fr;
		if (fr && far <= 6 && getenv("BUST_TEST_PIXELS")) {
			printf("    %s frame %d (%s): %zu, %zu: %06x for %06x\n", f->stage, frame, m->name, i % W, i / W, c, a);
		}
	}
	f->exact += d == 0;
	f->differ += d;
	f->worst = d > f->worst ? d : f->worst;
	f->far += far;
	f->far_worst = far > f->far_worst ? far : f->far_worst;
}

/* A round on `stage`: by the ES 2.0 shaders twice, by the software renderer, by the lite pipeline with its store (where
 * the driver's varyings reach: `lite`) and without (`views`). */
static void round_check(bust_assets *const as, bust_renderer *const r, bust_gl *const es2, bust_gl *const lite, bust_gl *const views, char const *const stage,
	char const *const dancer)
{
	round_frames f;
	memset(&f, 0, sizeof f);
	f.stage = stage;
	f.es2 = malloc((size_t)FRAMES * W * H * sizeof *f.es2);
	f.soft = malloc((size_t)(FRAMES / MODES + 1) * SOFT_MODES * W * H * sizeof *f.soft);
	pass_stats st, sv;
	if (!f.es2 || !f.soft || !round_pass(as, r, es2, stage, dancer, keep_es2, &f, &st)) {
		printf("  %s: no round, skipped\n", stage);
		free(f.es2); free(f.soft);
		return;
	}
	round_pass(as, r, es2, stage, dancer, mark_moving, &f, &st);
	round_pass(as, r, NULL, stage, dancer, keep_soft, &f, &st);
	/* the views made are counted since the back end was made, over every stage before this one: the pass's own */
	int held0 = 0;
	long texels0 = 0;
	u32 made0 = 0, resolved0 = 0;
	bust_gl_lite_stats(views, &held0, &texels0, &made0, &resolved0);
	round_pass(as, r, views, stage, dancer, against, &f, &sv);
	sv.made -= made0;
	printf("  %s, the views: %d of %d frames the same pixels, %zu pixels differ in all (%zu in the worst), %zu of them a texel apart (%zu in the worst); %d views of %ld texels, %u made, "
		"%u texels resolved; %u draw calls a frame; %zu pixels a pass moves\n", stage, f.exact, FRAMES, f.differ, f.worst, f.far, f.far_worst, sv.views, sv.texels, sv.made, sv.resolved,
		sv.draws, f.moving);
	printf("    against the software renderer's, the integer projection's frames: %zu pixels a texel apart, the ES 2.0 shaders' %zu\n", f.soft_far, f.es2_soft_far);
	CHECK(f.moving < (size_t)FRAMES * W * H / 100, "%s: a round is the same frames twice (%zu pixels differ)", stage, f.moving);
	CHECK(f.far_worst <= (size_t)W * H / 100, "%s: a lite frame is the ES 2.0 shaders' but for texels' edges (%zu pixels differ in the worst, of %d)", stage, f.far_worst, W * H);
	CHECK(sv.views > 8 && sv.texels > 0, "%s: the round's textures are held as views (%d, %ld texels)", stage, sv.views, sv.texels);
	CHECK(sv.made <= (u32)sv.views + 8, "%s: a view is made once, not a frame (%u made for %d held)", stage, sv.made, sv.views);
	CHECK(f.soft_far <= f.es2_soft_far + SOFT_SLACK, "%s: the views' texels are the software renderer's as the ES 2.0 shaders' are (%zu pixels apart, theirs %zu)", stage, f.soft_far,
		f.es2_soft_far);
	if (!st_reach(lite)) {
		printf("    no store here: the driver's varyings do not place a texel in a texture of 1024\n");
		free(f.es2); free(f.soft);
		return;
	}
	f.differ = f.worst = f.far = f.far_worst = f.soft_far = 0;
	f.exact = 0;
	round_pass(as, r, lite, stage, dancer, against, &f, &st);
	printf("  %s, the store: %d of %d frames the same pixels, %zu pixels differ in all (%zu in the worst), %zu of them a texel apart (%zu in the worst); %d x %d, %d views ready, "
		"%u texels resolved; %u draw calls a frame\n", stage, f.exact, FRAMES, f.differ, f.worst, f.far, f.far_worst, st.store_w, st.store_h, st.store_views, st.store_resolved, st.draws);
	printf("    against the software renderer's: %zu pixels a texel apart\n", f.soft_far);
	/* a pixel whose centre is on the edge of two texels takes either: the view's origin is added before the coordinate is
	 * interpolated, and the sum rounds as the coordinate alone does not. Against the software renderer's exact texel
	 * neither picture is the worse one */
	CHECK(f.far_worst <= (size_t)W * H / 100, "%s: a frame from the store is the ES 2.0 shaders' but for texels' edges (%zu pixels differ in the worst, of %d)", stage, f.far_worst, W * H);
	CHECK(f.soft_far <= f.es2_soft_far + SOFT_SLACK, "%s: the store's texels are the software renderer's as the ES 2.0 shaders' are (%zu pixels apart, theirs %zu)", stage, f.soft_far,
		f.es2_soft_far);
	CHECK(st.store_w > 0 && st.store_views > 8, "%s: the round's views are in the store (%d ready, %d x %d)", stage, st.store_views, st.store_w, st.store_h);
	/* a round's first seconds: a view goes into the store once its box has stood for half a second */
	CHECK(st.draws * 2 < sv.draws, "%s: the store's batches take the frame in half the draw calls at most (%u, the views' %u)", stage, st.draws, sv.draws);
	free(f.es2); free(f.soft);
}

/* An indexed texture of two palette rows: entry 0 transparent, 5 and 6 with the STP bit (6 the black that is drawn),
 * the rows' colours apart. */
static u32 make_texture(bust_renderer *const r, int const w, int const h)
{
	static u16 const rows[2][8] = {
		{ 0, 0x7fff, 0x001f, 0x03e0, 0x7c00, 0x8000 | 0x2108, 0x8000, 0x1ce7 },
		{ 0, 0x0c63, 0x7c1f, 0x7fe0, 0x03ff, 0x8000 | 0x4210, 0x8000, 0x6318 },
	};
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = (u32)w; t.h = (u32)h;
	t.index = malloc((size_t)w * (size_t)h);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			t.index[y * w + x] = (u8)((x * 3 + y * 5 + (x ^ y)) % 8);
		}
	}
	t.clut_count = 2;
	t.clut = calloc(512, sizeof(u16));
	memcpy(t.clut, rows[0], sizeof rows[0]);
	memcpy(t.clut + 256, rows[1], sizeof rows[1]);
	u32 const id = bust_gfx_upload_texture(r, &t);
	bust_texture_free(&t);
	return id;
}

/* A quad of texture `id` under `row`, its texels u0, v0 .. u1, v1, the corners' colours apart when `shade`. */
static void textured(bust_renderer *const r, u32 const id, u32 const row, int const x, int const y, int const w, int const h, f32 const u0, f32 const v0, f32 const u1,
	f32 const v1, int const blend, bool const shade)
{
	bust_poly p;
	memset(&p, 0, sizeof p);
	p.nverts = 4;
	for (int i = 0; i < 4; i++) {
		bool const right = i == 1 || i == 2, low = i >= 2;
		p.x[i] = (f32)(x + (right ? w : 0)); p.y[i] = (f32)(y + (low ? h : 0));
		p.u[i] = right ? u1 : u0; p.v[i] = low ? v1 : v0;
		p.r[i] = shade ? (u8)(90 + 40 * i) : 128; p.g[i] = shade ? (u8)(200 - 30 * i) : 128; p.b[i] = shade ? (u8)(60 + 55 * i) : 128;
		p.depth[i] = 1000;
	}
	p.double_sided = true;
	p.texture = id;
	p.clut_row = row;
	p.blend = (u8)blend;
	bust_gfx_submit(r, &p);
}

/* The polygons of a power-of-two texture and of one that is not: inside it, leaving it by less than a period (`reach`
 * 1), by several (2), or all three (3); both palette rows, shaded corners, a blended one over them. */
static void wrap_scene(bust_renderer *const r, u32 const pot, u32 const npot, int const reach, u32 *const out)
{
	bust_gfx_begin(r, 0x00203040u);
	for (int k = 0; k < 2; k++) {
		u32 const id = k ? npot : pot;
		f32 const w = k ? 24.0f : 32.0f, h = k ? 20.0f : 16.0f;
		int const x = 8 + k * 250;
		textured(r, id, 0, x, 4, 64, 40, 0.0f, 0.0f, w, h, BUST_BLEND_OPAQUE, false);
		textured(r, id, 1, x + 70, 4, 96, 60, 0.0f, 0.0f, w, h, BUST_BLEND_OPAQUE, true);
		textured(r, id, 1, x + 20, 20, 72, 30, 2.0f, 1.0f, w - 3.0f, h - 2.0f, BUST_BLEND_AVG, false);
		if (reach & 1) {
			textured(r, id, 0, x, 70, 100, 60, -w / 2.0f, h / 4.0f, w - 1.0f, h * 1.25f, BUST_BLEND_OPAQUE, false);
			textured(r, id, 1, x + 110, 70, 110, 50, w * 5.0f + 3.0f, -h * 3.0f + 2.0f, w * 6.0f + 9.0f, -h * 2.0f + 1.0f, BUST_BLEND_ADDITIVE, true);
		}
		if (reach & 2) {
			textured(r, id, 0, x, 140, 230, 100, w / 3.0f, 0.0f, w * 3.0f + w / 3.0f, h * 2.0f + 3.0f, BUST_BLEND_OPAQUE, true);
		}
	}
	bust_gfx_end(r);
	memcpy(out, bust_gfx_pixels(r), (size_t)W * H * sizeof(u32));
}

/* The pixels of b that are not a's; *far, those further than two levels of a channel: another texel, not a corner colour
 * rounded the other way. */
static size_t differing(u32 const *const a, u32 const *const b, size_t *const far)
{
	size_t n = 0;
	*far = 0;
	for (size_t i = 0; i < (size_t)W * H; i++) {
		u32 const p = a[i] & 0xffffff, q = b[i] & 0xffffff;
		if (p == q) {
			continue;
		}
		n++;
		bool near = true;
		for (int k = 0; k < 24; k += 8) {
			int const e = (int)(p >> k & 0xff) - (int)(q >> k & 0xff);
			near = near && e <= 2 && e >= -2;
		}
		*far += !near;
		if (!near && *far <= 8 && getenv("BUST_TEST_PIXELS")) {
			printf("    %zu, %zu: %06x for %06x\n", i % W, i / W, q, p);
		}
	}
	return n;
}

/* The lite pipeline's views on a scene of its own: the pictures against the ES 2.0 shaders', and what is resolved when. */
static void view_check(bust_gl *const es2, bust_gl *const lite)
{
	static u32 want[W * H], got[W * H];
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_gfx_attach_gl(r, es2);
	u32 const pot = make_texture(r, 32, 16), npot = make_texture(r, 24, 20);
	CHECK(pot && npot, "the textures go up");
	static char const *const what[4] = { "", "leaving them by less than a period", "leaving them by several periods", "all of them" };
	for (int reach = 0; reach < 4; reach++) {
		bust_gfx_attach_gl(r, es2);
		wrap_scene(r, pot, npot, reach, want);
		bust_gfx_attach_gl(r, lite);
		wrap_scene(r, pot, npot, reach, got);
		size_t far = 0;
		size_t const d = differing(want, got, &far);
		printf("  polygons inside their textures%s%s: %zu pixels differ, %zu by more than a corner colour's rounding\n", reach ? ", and " : "", what[reach], d, far);
		/* fract() of a 16-bit float places a texel of the texture that is no power of two to a fraction of it: the texels'
		 * edges alone (a twentieth of that quad's 23 000 pixels at most) */
		CHECK(d < (size_t)W * H / 50 && (reach & 2 ? far < 230 * 100 / 20 : far == 0), "polygons inside their textures%s%s: %zu pixels differ from the ES 2.0 shaders', %zu by another texel",
			reach ? ", and " : "", what[reach], d, far);
	}
	/* the lite back end stays attached: what a frame resolves */
	int views = 0;
	long texels = 0;
	u32 made = 0, made0 = 0, res = 0, res0 = 0;
	bust_gl_lite_stats(lite, &views, &texels, &made0, &res0);
	wrap_scene(r, pot, npot, 3, got);
	bust_gl_lite_stats(lite, &views, &texels, &made, &res);
	CHECK(made == made0 && res == res0, "a frame of the same textures resolves nothing (%u views made, %u texels)", made - made0, res - res0);
	CHECK(views == 4, "a view a texture and palette row drawn (%d, want 4)", views);
	/* 32 x 16 as it is; 24 x 20 twice each way with its ring, in 64 x 64 */
	CHECK(texels == 2 * 32 * 16 + 2 * 64 * 64, "the views' textures: %ld texels (want %d)", texels, 2 * 32 * 16 + 2 * 64 * 64);
	u16 row[16];
	CHECK(bust_gfx_texture_clut_row(r, pot, 1, row, 16) && bust_gfx_texture_set_clut_row(r, pot, 1, row, 16), "a palette row written as it was");
	wrap_scene(r, pot, npot, 3, got);
	bust_gl_lite_stats(lite, &views, &texels, &made0, &res0);
	CHECK(made0 == made && res0 == res, "a palette row written with the same colours resolves nothing (%u texels)", res0 - res);
	row[3] ^= 0x0155;
	CHECK(bust_gfx_texture_set_clut_row(r, pot, 1, row, 16), "a palette row changed");
	wrap_scene(r, pot, npot, 3, got);
	bust_gl_lite_stats(lite, &views, &texels, &made, &res);
	CHECK(made == made0 && res - res0 == 32 * 16, "a palette row changed resolves its own view (%u texels, want %d; %u views made)", res - res0, 32 * 16, made - made0);
	CHECK(bust_gfx_texture_copy_block(r, pot, 0, 0, 9, 5, 6, 4), "a block copied");
	wrap_scene(r, pot, npot, 3, got);
	bust_gl_lite_stats(lite, &views, &texels, &made0, &res0);
	CHECK(made0 == made && res0 - res == 2 * 6 * 4, "a block written resolves its texels in each view (%u, want %d)", res0 - res, 2 * 6 * 4);
	bust_gfx_attach_gl(r, es2);
	wrap_scene(r, pot, npot, 3, want);
	size_t far = 0;
	(void)differing(want, got, &far);
	CHECK(far < 230 * 100 / 20, "the picture after the writes: %zu pixels are another texel than the ES 2.0 shaders'", far);
	bust_gfx_attach_gl(r, lite);
	bust_gfx_free_texture(r, pot);
	wrap_scene(r, 0, npot, 0, got);
	bust_gl_lite_stats(lite, &views, &texels, &made, &res);
	CHECK(views == 2, "a freed texture's views go with it (%d left, want 2)", views);
	bust_gfx_attach_gl(r, NULL);
	bust_gfx_destroy(r);
}

/* Polygons inside two textures under both palette rows, an untextured one after each: a batch each without the store,
 * one with it; a blended one over them all. No pixel's centre is on the edge of two texels. */
static void store_scene(bust_renderer *const r, u32 const pot, u32 const npot, u32 *const out)
{
	bust_gfx_begin(r, 0x00203040u);
	for (int i = 0; i < 8; i++) {
		u32 const id = i & 1 ? npot : pot;
		f32 const w = i & 1 ? 24.0f : 32.0f, h = i & 1 ? 20.0f : 16.0f;
		int const x = 8 + (i % 4) * 120, y = 8 + (i / 4) * 120;
		if (id) {
			textured(r, id, (u32)(i >> 1 & 1), x, y, 40, 24, 1.0f, 1.0f, w - 1.0f, h - 1.0f, BUST_BLEND_OPAQUE, (i & 4) != 0);
		}
		textured(r, 0, 0, x + 44, y + 10, 40, 24, 0.0f, 0.0f, 0.0f, 0.0f, BUST_BLEND_OPAQUE, true);
	}
	if (npot) {   /* a blended one over them: its two passes are its view's, never the store's */
		textured(r, npot, 1, 30, 20, 400, 200, 2.0f, 1.0f, 21.0f, 18.0f, BUST_BLEND_AVG, false);
	}
	bust_gfx_end(r);
	memcpy(out, bust_gfx_pixels(r), (size_t)W * H * sizeof(u32));
}

/* The lite pipeline's store on a scene of its own: the views go into it once they have stood, a frame's polygons are
 * then one batch, the pictures are the ES 2.0 shaders', and a write resolves its own texels there. */
static void store_check(bust_gl *const es2, bust_gl *const lite, bust_gl *const views)
{
	static u32 want[W * H], got[W * H];
	int reach = 0, sw = 0, sh = 0, held = 0;
	u32 res = 0, res0 = 0, draws = 0, draws_views = 0, vertices = 0;
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res);
	if (!reach) {
		printf("  no store here: the driver's varyings do not place a texel in a texture of 1024\n");
		return;
	}
	printf("  the store: a varying places a texel in a texture of %d\n", reach);
	bust_renderer *const r = bust_gfx_create(W, H);
	bust_gfx_attach_gl(r, views);
	u32 const pot = make_texture(r, 32, 16), npot = make_texture(r, 24, 20);
	store_scene(r, pot, npot, got);
	bust_gl_take_stats(views, &draws_views, &vertices);
	store_scene(r, pot, npot, got);
	bust_gl_take_stats(views, &draws_views, &vertices);
	bust_gfx_attach_gl(r, es2);
	store_scene(r, pot, npot, want);
	size_t far = 0;
	size_t const dv = differing(want, got, &far);   /* the views' frame: the corner colours' rounding the store's has too */
	bust_gfx_attach_gl(r, lite);
	for (int n = 0; n < 100; n++) {   /* past the frames a view's box and its texture must have stood */
		store_scene(r, pot, npot, got);
	}
	bust_gl_take_stats(lite, &draws, &vertices);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res0);
	store_scene(r, pot, npot, got);
	bust_gl_take_stats(lite, &draws, &vertices);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res);
	size_t d = differing(want, got, &far);
	printf("  the store's frame: %zu pixels differ (the views' %zu), %zu by more than a corner colour's rounding; %u draw calls, the views' %u; %d x %d, %d views\n", d, dv, far, draws,
		draws_views, sw, sh, held);
	CHECK(sw > 0 && held == 4, "the store holds a view a texture and palette row drawn (%d, want 4; %d x %d)", held, sw, sh);
	CHECK(far == 0 && d <= dv + 16, "the store's frame is the ES 2.0 shaders' as the views' is (%zu pixels differ, the views' %zu; %zu by another texel)", d, dv, far);
	/* and the blended polygon's two passes */
	CHECK(draws_views >= 18 && draws == 3, "the store's polygons and the untextured ones are one batch (%u draw calls, want 3; the views' %u)", draws, draws_views);
	CHECK(res == res0, "a frame of the same textures resolves nothing into the store (%u texels)", res - res0);
	u16 row[16];
	CHECK(bust_gfx_texture_clut_row(r, pot, 1, row, 16) && bust_gfx_texture_set_clut_row(r, pot, 1, row, 16), "a palette row written as it was");
	store_scene(r, pot, npot, got);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res0);
	CHECK(res0 == res, "a palette row written with the same colours resolves nothing into the store (%u texels)", res0 - res);
	row[3] ^= 0x0155;
	CHECK(bust_gfx_texture_set_clut_row(r, pot, 1, row, 16), "a palette row changed");
	store_scene(r, pot, npot, got);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res);
	/* the view's box, the texture's 32 x 16 (its polygons' texels to the next multiples of 4), and its ring */
	CHECK(res - res0 == 34 * 18 && held == 4, "a palette row changed resolves its own view in the store (%u texels, want %d; %d views)", res - res0, 34 * 18, held);
	CHECK(bust_gfx_texture_copy_block(r, pot, 0, 0, 9, 5, 6, 4), "a block copied");
	store_scene(r, pot, npot, got);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res0);
	CHECK(res0 - res == 2 * 6 * 4 && held == 4, "a block written resolves its texels in each view of the store (%u, want %d; %d views)", res0 - res, 2 * 6 * 4, held);
	/* a block at the texture's corner: its texels, and those of them the rings hold a period away (a column, a row, the corner) */
	CHECK(bust_gfx_texture_copy_block(r, pot, 8, 8, 0, 0, 3, 2), "a block copied to the corner");
	store_scene(r, pot, npot, got);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res);
	CHECK(res - res0 == 2 * (3 * 2 + 2 + 3 + 1), "a block written at the corner resolves the rings' copies of it too (%u texels, want %d)", res - res0, 2 * (3 * 2 + 2 + 3 + 1));
	bust_gfx_attach_gl(r, es2);
	store_scene(r, pot, npot, want);
	d = differing(want, got, &far);
	CHECK(far == 0, "the store's frame after the writes is the ES 2.0 shaders' (%zu pixels differ, %zu by another texel)", d, far);
	bust_gfx_attach_gl(r, lite);
	for (int n = 0; n < 100; n++) {
		store_scene(r, pot, npot, got);
	}
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res);
	CHECK(held == 4, "the views come back into the store after the textures went up again (%d)", held);
	bust_gfx_free_texture(r, pot);
	store_scene(r, 0, npot, got);
	bust_gl_lite_store(lite, &reach, &sw, &sh, &held, &res);
	CHECK(held == 2, "a freed texture's views leave the store (%d held, want 2)", held);
	bust_gfx_attach_gl(r, es2);
	store_scene(r, 0, npot, want);
	bust_gfx_attach_gl(r, lite);
	store_scene(r, 0, npot, got);
	d = differing(want, got, &far);
	CHECK(far == 0, "the frame without the freed texture is the ES 2.0 shaders' (%zu pixels differ, %zu by another texel)", d, far);
	bust_gfx_attach_gl(r, NULL);
	bust_gfx_destroy(r);
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_gl_lite: no disc tree, skipped\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("test_gl_lite: no content, skipped\n"); return 0;
	}
	if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
		SDL_setenv_unsafe("SDL_VIDEODRIVER", "offscreen", 0);
	}
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		printf("test_gl_lite: SKIP (SDL_Init: %s)\n", SDL_GetError()); return 0;
	}
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_Window *const win = SDL_CreateWindow("t", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
	SDL_GLContext const ctx = win ? SDL_GL_CreateContext(win) : NULL;
	if (!ctx) {
		printf("test_gl_lite: SKIP (no OpenGL ES 2.0 context: %s)\n", SDL_GetError()); return 0;
	}
	char err[256] = "";
	SDL_setenv_unsafe("BUST_GLES", "2", 1);
	SDL_setenv_unsafe("BUST_GL_LITE", "0", 1);
	bust_gl *const es2 = bust_gl_create(gl_getproc, W, H, err, sizeof err);
	if (!es2) {   /* a driver without highp fragment floats: nothing to compare the lite pipeline with */
		printf("test_gl_lite: SKIP (no ES 2.0 shaders here: %s)\n", err); return 0;
	}
	SDL_setenv_unsafe("BUST_GL_LITE", "1", 1);
	bust_gl *const lite = bust_gl_create(gl_getproc, W, H, err, sizeof err);
	CHECK(lite != NULL, "the lite pipeline's back end: %s", err);
	CHECK(lite && bust_gl_is_lite(lite) && !bust_gl_is_lite(es2), "BUST_GL_LITE picks the pipeline");
	/* and one whose store is left out: the views alone, as on a GPU whose varyings do not reach */
	SDL_setenv_unsafe("BUST_GL_LITE_STORE", "0", 1);
	bust_gl *const views = lite ? bust_gl_create(gl_getproc, W, H, err, sizeof err) : NULL;
	SDL_unsetenv_unsafe("BUST_GL_LITE_STORE");
	CHECK(!lite || (views && bust_gl_is_lite(views) && !st_reach(views)), "BUST_GL_LITE_STORE=0 leaves the store out: %s", err);
	if (lite && views) {
		view_check(es2, views);
		store_check(es2, lite, views);
		static char const *const stage[] = { "FRIE", "KAPO", "SYOW", "HIRO", "PINK" };
		static char const *const dancer[] = { "FRIE", "HEAT", "HIRO", "HIRO", "PINK" };
		bust_renderer *const r = bust_gfx_create(W, H);
		for (size_t k = 0; views && k < sizeof stage / sizeof stage[0]; k++) {
			round_check(as, r, es2, lite, views, stage[k], dancer[k]);
		}
		bust_gfx_attach_gl(r, NULL);
		bust_gfx_destroy(r);
		bust_gl_destroy(views);
		bust_gl_destroy(lite);
	}
	bust_gl_destroy(es2);
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
