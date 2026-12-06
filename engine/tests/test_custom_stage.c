/* test_custom_stage.c — a custom stage over a disc stage (script/custom_stage.h, app/custom_stage.h): a .glb written here
 * (a root, a textured floor quad, a "points" data node) with an embedded PNG and a definitions file replacing FRIE's mesh
 * and textures with no behaviours; the loaded round's mesh is native with those nodes, faces and points, the data node
 * reads through bust_mesh_points, and a rendered frame shows the texture's colour. */
#define _POSIX_C_SOURCE 200809L   /* setenv */
#include <stdlib.h>

#include <sys/stat.h>

#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/game/chart.h"
#include "../src/game/frontend.h"
#include "../src/gfx/gfx.h"
#include "../src/pack/png.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void w32(u8 *const p, u32 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

static bool write_file(char const *const path, void const *const data, size_t const n)
{
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	bool const ok = fwrite(data, 1, n, f) == n;
	return fclose(f) == 0 && ok;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	char dir[1024], path[1200];
	snprintf(dir, sizeof dir, "build/test_custom_stage");
	mkdir("build", 0700);
	mkdir(dir, 0700);
	/* a 4 x 4 magenta PNG */
	u8 pix[4 * 4 * 3];
	for (int i = 0; i < 16; i++) {
		pix[3 * i] = 255; pix[3 * i + 1] = 0; pix[3 * i + 2] = 255;
	}
	size_t png_size = 0;
	u8 *png = bust_png_encode(pix, 4, 4, 3, &png_size);
	CHECK(png != NULL, "the PNG encodes");
	/* BIN: 4 positions (f32 x 3), 4 uvs (f32 x 2), 6 u16 indices, 2 points (f32 x 3), the PNG */
	f32 const pos[4][3] = { { -1.5f, 0, -1.5f }, { 1.5f, 0, -1.5f }, { 1.5f, 0, 1.5f }, { -1.5f, 0, 1.5f } }, uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	u16 const idx[6] = { 0, 1, 2, 0, 2, 3 };
	f32 const pts[2][3] = { { -0.5f, 0, 0.25f }, { 0.75f, 0, -0.125f } };
	size_t const off_uv = 48, off_idx = 80, off_pts = 92, off_png = 116, bin_size = off_png + png_size;
	u8 *const bin = calloc(1, bin_size + 4);
	memcpy(bin, pos, 48); memcpy(bin + off_uv, uv, 32); memcpy(bin + off_idx, idx, 12); memcpy(bin + off_pts, pts, 24); memcpy(bin + off_png, png, png_size);
	char json[3000];
	snprintf(json, sizeof json,
		"{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
		"\"nodes\":[{\"name\":\"stage\",\"children\":[1,2]},{\"name\":\"floor\",\"mesh\":0,\"translation\":[0,0,0.5]},{\"name\":\"points_marks\",\"mesh\":1}],"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":0}]},"
		"{\"primitives\":[{\"mode\":0,\"attributes\":{\"POSITION\":3}}]}],"
		"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}},\"doubleSided\":true}],"
		"\"textures\":[{\"source\":0}],\"images\":[{\"bufferView\":4,\"mimeType\":\"image/png\"}],"
		"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\"},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
		"{\"bufferView\":2,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"},{\"bufferView\":3,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":32},"
		"{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":12},{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":24},{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}],"
		"\"buffers\":[{\"byteLength\":%zu}]}", off_uv, off_idx, off_pts, off_png, png_size, bin_size);
	size_t const jl = (strlen(json) + 3) & ~(size_t)3, bl = (bin_size + 3) & ~(size_t)3, total = 12 + 8 + jl + 8 + bl;
	u8 *const glb = calloc(1, total);
	w32(glb, 0x46546c67u); w32(glb + 4, 2); w32(glb + 8, (u32)total);
	w32(glb + 12, (u32)jl); w32(glb + 16, 0x4e4f534au); memset(glb + 20, ' ', jl); memcpy(glb + 20, json, strlen(json));
	w32(glb + 20 + jl, (u32)bl); w32(glb + 24 + jl, 0x004e4942u); memcpy(glb + 28 + jl, bin, bin_size);
	snprintf(path, sizeof path, "%s/stage.glb", dir);
	CHECK(write_file(path, glb, total), "the .glb writes");
	char const *const defs = "return { FRIE = { mesh = \"stage.glb\", unit = 1000, behaviours = {} },\n"
		"  MYST = { base = \"FRIE\", name = \"MY STAGE\", mesh = \"stage.glb\", behaviours = {},\n"
		"    camera = { { records = { { 0, 752, 4000, 0, 752, 0 }, { 100, 752, 4000, 0, 752, 0 } } }, { records = { { 0, 800, 3000, 0, 700, 0, 16 } } } },\n"
		"    data = \"myst.bdat\" } }\n";
	snprintf(path, sizeof path, "%s/myst.bdat", dir);
	char const *const myst = "# the base's floor and a panorama drawn with the custom stage's first image\n[floor]\ntim = -1\n"
		"[module]\nname = panorama\ntex = -1 -1\nband[] = 0xfa\n";
	CHECK(write_file(path, myst, strlen(myst)), "the stage data writes");
	snprintf(path, sizeof path, "%s/custom_stages.lua", dir);
	CHECK(write_file(path, defs, strlen(defs)), "the definitions write");
	setenv("BUST_CUSTOM_STAGES", path, 1);

	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 2, 1, 2);   /* on FRIE's stage */
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	printf("test: the custom mesh replaces FRIE's\n");
	CHECK(bust_setup_load_round(&st, &b), "the round loads");
	bust_mesh const *const m = &st.stage.mesh;
	CHECK(m->native && m->node_count == 3 && m->native_face_count == 2, "native, 3 nodes, 2 faces (%d, %d, %d)", m->native, m->node_count, m->native_face_count);
	CHECK(m->nodes[1].type == 1 && m->nodes[2].type == 3 && m->nodes[1].parent == 0 && m->nodes[0].child == 1 && m->nodes[1].sibling == 2,
		"the hierarchy and the node types");
	CHECK(m->nodes[1].world.m[2][3] == 500.0f, "the floor's translation in engine units (%.1f)", m->nodes[1].world.m[2][3]);
	s16 p[8];
	CHECK(bust_mesh_points(m, 2, p, 2) == 2 && p[0] == -500 && p[2] == 250 && p[4] == 750 && p[6] == -125, "the data node's points");
	CHECK(m->native_faces[0].tim >= 0 && m->native_faces[0].u[1] == 4.0f, "the face's TIM and texels (tim %d, u %.1f)", m->native_faces[0].tim, m->native_faces[0].u[1]);
	printf("test: a frame shows the texture\n");
	bust_setup_step_camera(&st, 600);
	bust_setup_pose_dancers(&st, &b);
	if (getenv("PD")) {
		bust_gfx_poly_dump = fopen(getenv("PD"), "w");
	}
	bust_gfx_begin(r, 0);
	bust_scene_render(&sc, r);
	bust_gfx_end(r);
	if (bust_gfx_poly_dump) {
		fclose((FILE *)bust_gfx_poly_dump); bust_gfx_poly_dump = NULL;
	}
	u32 const *const px = bust_gfx_pixels(r);
	long magenta = 0;
	for (int k = 0; k < 512 * 256; k++) {
		u32 const c = px[k] & 0xffffff;
		int const rr = (int)(c >> 16) & 0xff, gg = (int)(c >> 8) & 0xff, bb = (int)c & 0xff;
		if (rr > 150 && bb > 150 && gg < 60) {
			magenta++;
		}
	}
	CHECK(magenta > 2000, "the floor's magenta covers the frame's floor (%ld pixels)", magenta);
	bust_setup_free(&st);

	/* the slot after the disc's twelve and the engine's debug stage (.claude/docs/engine/STAGES.md: slot 12) */
	int const MY = BUST_CONTENT_STAGES + 1;
	printf("test: a new slot\n");
	bust_stage_def const *const my = bust_content_stage(MY), *const frie = bust_content_stage(2);
	CHECK(bust_content_stage_count() == MY + 1 && my && !strcmp(my->code, "MYST") && !strcmp(my->name, "MY STAGE"),
		"the slot after the disc's (%d stages)", bust_content_stage_count());
	CHECK(my && bust_stage_base(MY) == 2 && my->chart == 26 && my->alt_chart == 27 && !strcmp(my->file, frie->file),
		"its base, its own chart ids, the base's file");
	CHECK(bust_chart_stage_of("MYST") == MY && !strcmp(bust_stage_code(MY), "MYST"), "its code and id");
	CHECK(bust_chart_bars(26) == bust_chart_bars(2) && bust_chart_bars(26) > 0, "its chart, copied from the base's");
	CHECK(bust_fe_vs_stage_count() == 13 && bust_fe_vs_stage_id(12) == MY, "the versus picker lists it last, the debug stage not at all beside the disc's (%d)", bust_fe_vs_stage_count());
	static bust_battle_state b2;
	bust_battle_start(&b2, as, 7, 2, 1, MY);
	static bust_scene sc2;
	bust_scene_init(&sc2);
	static bust_battle_setup st2;
	bust_setup_init(&st2, as, r, &sc2);
	CHECK(bust_setup_load_round(&st2, &b2) && st2.stage.mesh.native && st2.stage.mesh.native_face_count == 2, "a round on it loads its mesh");
	CHECK(b2.chart == 26, "the battle plays its chart (%d)", b2.chart);
	CHECK(st2.stage.has_cam && st2.stage.cam_owned && st2.stage.cam.count == 2 && st2.stage.cam.sections[0].record_count == 2 &&
		st2.stage.cam.sections[0].records[1].eye[0] == 100 && st2.stage.cam.sections[1].record_count == 2 &&
		st2.stage.cam.sections[1].records[1].roll == 16, "its own camera path (the odd roll section padded)");
	CHECK(st2.stage.floor_tiles && st2.stage.floor_tex_tim == st2.stage.custom_tim0 && st2.stage.custom_tim0 > 0,
		"its floor draws its first custom image (TIM %d, the custom images from %d)", st2.stage.floor_tex_tim, st2.stage.custom_tim0);
	CHECK(sc2.pano_def && sc2.pano_def->ntex == 2 && sc2.pano_tex[0] && sc2.pano_tex[0] == st2.stage.tim_texture[st2.stage.custom_tim0],
		"its panorama draws its first custom image (%d slots)", sc2.pano_def ? sc2.pano_def->ntex : -1);
	bust_setup_free(&st2);
	{   /* Story under WEIGHTED: the slot takes its home dancer's round (its base FRIE's), the run's other rounds stay */
		static bust_battle_state b3;
		bust_battle_start(&b3, as, 7, 0, 1, -1);
		s8 order[BUST_LADDER_COLS], venue[BUST_LADDER_COLS];
		f32 place[BUST_ROSTER_MAX];
		for (int id = 0; id < BUST_ROSTER_MAX; id++) {
			place[id] = (f32)(id == 2 ? 0 : id + 1);   /* FRIE first */
		}
		bust_rng rng;
		bust_rng_seed(&rng, 5);
		int const len = bust_ladder_weighted_order(&b3.data, place, 0.0f, &rng, order);
		s16 const slot = (s16)MY;
		int home = 0;
		for (int t = 0; t < 50; t++) {
			bust_ladder_weighted_venues(order, len, &slot, 1, 1000.0f, &rng, venue);
			home += venue[0] == MY;
		}
		CHECK(len == 12 && order[0] == 2 && home == 50, "the slot takes FRIE's round (%d rounds, first %d, %d of 50)", len, order[0], home);
		bust_battle_set_order(&b3, order, venue, len);
		CHECK(b3.stage == MY && b3.ladder.moveset[1] == 2 && b3.ladder.stage_id == 2 && b3.chart == 26,
			"the first round: FRIE on the slot, its chart (stage %d, opponent %d, base %d, chart %d)", b3.stage,
			(int)b3.ladder.moveset[1], (int)b3.ladder.stage_id, b3.chart);
		b3.phase = BUST_PHASE_DONE;
		b3.result = BUST_ROUND_NEXT;
		b3.ladder.cursor = 1;
		int const opp = bust_battle_next_round(&b3);
		CHECK(opp == order[1] && b3.stage == bust_dancer_stage(order[1]), "the next round on its own stage (%d, stage %d)", opp, b3.stage);
	}
	bust_gfx_destroy(r);
	free(bin);
	free(glb);
	bust_free(png);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
