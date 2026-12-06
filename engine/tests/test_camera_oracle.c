/* test_camera_oracle.c — validates the camera and the transform chain
 * against the battle RAM.
 *
 * The RAM holds the camera the game was using (eye 0x80061470, target
 * 0x800613f0, both s32 triples), the VIEW matrix built from it (0x80061410)
 * and, for every drawn node, the matrix VIEW x node+0x2c at node+0x6c. The
 * engine's camera, fed the RAM's eye and target, must reproduce VIEW, and
 * VIEW applied to a dancer's placement must land on the RAM's own node
 * translation. This is what pins the camera's units and handedness: the
 * path's eye is in the world's own units, not the stage mesh's 0.375.
 *
 * Skips itself when the dump is absent.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/camera.h"
#include "../src/util/bust_a_groove.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

#define RAM_BASE 0x80000000u

static u8 *ram;
static u32 ram_len;

static u8 const *at(u32 const addr) { return ram + (addr - RAM_BASE); }

/* An off-axis camera: the stage's X stretch (GPF with IR0 = 0x1806) scales the whole of row 0 and the translation's x. */
static void check_off_axis(void)
{
	vec3 const eye = v3(1000, 752, 4000), target = v3(0, 752, 0);
	bust_camera_placement const p = { eye, target, 0.0f };
	bust_camera_impl const o = bust_camera_original(), l = bust_camera_lookat();
	mat4 vo, vl;
	o.build(&o, &p, &vo, o.user);
	l.build(&l, &p, &vl, l.user);
	f32 const k = 6150.0f / 4096.0f;
	for (int j = 0; j < 4; j++) {
		CHECK(fabsf(vo.m[0][j] - vl.m[0][j] * k) <= 1e-3f * (1.0f + fabsf(vl.m[0][j] * k)), "off-axis row 0 [%d]: %g vs %g", j, vo.m[0][j], vl.m[0][j] * k);
	}
	for (int r = 1; r < 3; r++) {
		for (int j = 0; j < 4; j++) {
			CHECK(vo.m[r][j] == vl.m[r][j], "off-axis row %d [%d] is not stretched", r, j);
		}
	}
	vec3 const w = mat_transform_point(vo, v3(0, 752, -1000));
	CHECK(fabsf(w.x - 364.2f) < 0.5f, "off-axis: the point lands at view x %.1f (want 364.2)", w.x);
}

/* The integer builder (camera_matrix_build): a RAM's eye, target and roll give its VIEW word for word. The tables come
 * from the RAM: ratan2's (0x800608f8); the sine / cosine words (0x8005c8f8) must equal bust_sin's. */
static void check_gte_view(char const *const name)
{
	u8 const *const v = at(0x80061410);
	s16 tab[1025];
	for (int i = 0; i < 1025; i++) {
		tab[i] = rds16(at(0x800608f8u + 2u * (u32)i));
	}
	bust_ratan2_set_table(tab);
	int bad = 0;
	for (int i = 0; i < 4096; i++) {
		bad += rds16(at(0x8005c8f8u + 4u * (u32)i)) != bust_sin(i) || rds16(at(0x8005c8fau + 4u * (u32)i)) != bust_cos(i);
	}
	CHECK(!bad, "%s: %d of 4096 sine / cosine words differ from bust_sin", name, bad);
	s32 const e[3] = { rds32(at(0x80061470)), rds32(at(0x80061474)), rds32(at(0x80061478)) };
	s32 const t[3] = { rds32(at(0x800613f0)), rds32(at(0x800613f4)), rds32(at(0x800613f8)) };
	bust_gte_matrix g;
	bust_camera_gte_view(e, t, rds32(at(0x80061490)), &g);
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			CHECK(g.r[r][c] == rds16(v + (r * 3 + c) * 2), "%s: integer VIEW[%d][%d]: RAM %d, engine %d", name, r, c, rds16(v + (r * 3 + c) * 2), g.r[r][c]);
		}
		CHECK(g.t[r] == rds32(v + 0x14 + r * 4), "%s: integer VIEW T[%d]: RAM %d, engine %d", name, r, rds32(v + 0x14 + r * 4), g.t[r]);
	}
	printf("%s: eye %d %d %d target %d %d %d roll %d\n", name, e[0], e[1], e[2], t[0], t[1], t[2], rds32(at(0x80061490)));
}

/* More RAM dumps (BUST_CAMERA_RAMS, ':'-separated; pcsx-redux battle_dump.lua BD_RAMS captures) for the integer builder. */
static void check_more_rams(void)
{
	char const *const list = getenv("BUST_CAMERA_RAMS");
	if (!list) {
		return;
	}
	char buf[4096];
	snprintf(buf, sizeof buf, "%s", list);
	char *save = NULL;
	for (char *path = bust_strtok(buf, ":", &save); path; path = bust_strtok(NULL, ":", &save)) {
		FILE *const f = fopen(path, "rb");
		if (!f) {
			CHECK(0, "cannot open %s", path); continue;
		}
		u8 *const keep = ram;
		ram = bust_alloc(0x200000);
		size_t const n = fread(ram, 1, 0x200000, f);
		fclose(f);
		if (n == 0x200000) {
			check_gte_view(path);
		} else {
			CHECK(0, "%s: %zu bytes", path, n);
		}
		bust_free(ram);
		ram = keep;
	}
}

int main(void)
{
	check_off_axis();
	char full[1200];
	char const *const ram_path = bust_test_ram_path(full, sizeof(full));
	FILE *const f = ram_path ? fopen(ram_path, "rb") : NULL;
	if (!f) {
		printf("no battle RAM; the oracle test is skipped\n");
		printf("OK\n");
		return 0;
	}
	fseek(f, 0, SEEK_END);
	long const sz = ftell(f);
	rewind(f);
	ram = bust_alloc((size_t)sz);
	ram_len = (u32)fread(ram, 1, (size_t)sz, f);
	fclose(f);
	CHECK(ram_len >= 0x200000, "the RAM is %u bytes", ram_len);

	/* The camera's own state. */
	vec3 const eye = v3((f32)rds32(at(0x80061470)), (f32)rds32(at(0x80061474)),
		(f32)rds32(at(0x80061478)));
	vec3 const target = v3((f32)rds32(at(0x800613f0)), (f32)rds32(at(0x800613f4)),
		(f32)rds32(at(0x800613f8)));
	printf("RAM camera: eye (%.0f %.0f %.0f) target (%.0f %.0f %.0f)\n",
		eye.x, eye.y, eye.z, target.x, target.y, target.z);

	bust_camera_impl const impl = bust_camera_original();
	bust_camera_placement const p = { eye, target, 0.0f };
	mat4 view;
	impl.build(&impl, &p, &view, impl.user);

	/* VIEW: nine s16 (4096 = 1.0), then three s32 at +0x14. */
	u8 const *const v = at(0x80061410);
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			f32 const want = (f32)rds16(v + (r * 3 + c) * 2);
			f32 const got = view.m[r][c] * 4096.0f;
			CHECK(fabsf(want - got) <= 2.0f, "VIEW[%d][%d]: RAM %.0f, engine %.1f", r, c, want, got);
		}
		f32 const want = (f32)rds32(v + 0x14 + r * 4);
		CHECK(fabsf(want - view.m[r][3]) <= 1.0f, "VIEW T[%d]: RAM %.0f, engine %.1f", r, want, view.m[r][3]);
	}

	check_gte_view("battle RAM");

	/* A dancer's root: placement at node+0x40, VIEW x placement at node+0x6c+0x14. */
	u32 const bases[2] = { 0x80134b68u, 0x801aec98u };
	for (int i = 0; i < 2; i++) {
		u8 const *const n = at(bases[i]);
		vec3 const w = v3((f32)rds32(n + 0x40), (f32)rds32(n + 0x44), (f32)rds32(n + 0x48));
		for (int r = 0; r < 3; r++) {
			f32 const got = view.m[r][0] * w.x + view.m[r][1] * w.y + view.m[r][2] * w.z + view.m[r][3];
			f32 const want = (f32)rds32(n + 0x6c + 0x14 + r * 4);
			/* The node's own offset from its placement is a few units. */
			CHECK(fabsf(want - got) <= 20.0f, "dancer %d view[%d]: RAM %.0f, engine %.1f", i, r, want, got);
		}
	}

	check_more_rams();
	bust_free(ram);
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
