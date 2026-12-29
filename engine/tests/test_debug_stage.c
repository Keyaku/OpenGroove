/* test_debug_stage.c — the engine's debug stage and stages of their own (.claude/docs/engine/STAGES.md), with no disc.
 *
 * A mod (written under build/, $BUST_MODS) brings a glTF dancer of its own (base -, its stage one the content lacks) and a
 * stage of its own whose geometry fails. Checked: the debug stage is in the content without a disc (its slot, its own data:
 * the chart, the lights, the clear colours); the dancer without a stage dances on it; the engine's move table stands in for
 * the disc's; a round loads on it with its Lua geometry (the faces, the floor's layer, the lit records), its camera hook
 * placing the camera (the intro's formula, tick by tick), and plays its chart; a round forced onto the broken stage falls
 * back to the debug stage with its chart rebound.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/app/chart_song.h"
#include "../src/app/paths.h"
#include "../src/app/stage_behaviours.h"
#include "../src/game/animmap.h"
#include "../src/game/roster.h"
#include "../src/model/dancer_gltf.h"
#include "../src/script/content.h"
#include "../src/script/custom_stage.h"
#include "../src/script/mod_files.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static void put(char const *const path, void const *data, size_t n)
{
	char dir[1024];
	snprintf(dir, sizeof dir, "%s", path);
	char *const slash = strrchr(dir, '/');
	if (slash) {
		*slash = 0; bust_make_dirs(dir);
	}
	FILE *const f = fopen(path, "wb");
	if (f) {
		fwrite(data, 1, n, f); fclose(f);
	}
}

static void w32(u8 *const p, u32 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* a .glb of one node turning about y, a whole turn every 2 s (keys every 120 degrees), holding a triangle */
static size_t spinner_glb(u8 *const out)
{
	static f32 bin[9 + 4 + 16];
	f32 const pos[9] = { -0.5f, 0, 0, 0.5f, 0, 0, 0, 1.0f, 0 }, t[4] = { 0, 2.0f / 3, 4.0f / 3, 2.0f };
	memcpy(bin, pos, sizeof pos);
	memcpy(bin + 9, t, sizeof t);
	for (int k = 0; k < 4; k++) {
		f32 const h = (f32)k * 2.0943951f / 2.0f; bin[13 + 4 * k] = 0; bin[14 + 4 * k] = sinf(h); bin[15 + 4 * k] = 0; bin[16 + 4 * k] = cosf(h);
	}
	char const *const json = "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"spinner\",\"mesh\":0}],"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
		"\"animations\":[{\"name\":\"turn\",\"samplers\":[{\"input\":1,\"output\":2}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"rotation\"}}]}],"
		"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"SCALAR\"},"
		"{\"bufferView\":2,\"componentType\":5126,\"count\":4,\"type\":\"VEC4\"}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":16},{\"buffer\":0,\"byteOffset\":52,\"byteLength\":64}],"
		"\"buffers\":[{\"byteLength\":116}]}";
	size_t jl = (strlen(json) + 3) & ~(size_t)3, n = 12;
	w32(out + n, (u32)jl); w32(out + n + 4, 0x4e4f534au); memset(out + n + 8, ' ', jl); memcpy(out + n + 8, json, strlen(json)); n += 8 + jl;
	w32(out + n, 116); w32(out + n + 4, 0x004e4942u); memcpy(out + n + 8, bin, 116); n += 8 + 116;
	w32(out, 0x46546c67u); w32(out + 4, 2); w32(out + 8, (u32)n);
	return n;
}


/* a .glb of one node holding an upright triangle 1.7 units tall, no skin, no animation */
static size_t triangle_glb(u8 *const out)
{
	static f32 const pos[9] = { -0.2f, 0, 0, 0.2f, 0, 0, 0, 1.7f, 0 };
	char const *const json = "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"body\",\"mesh\":0}],"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
		"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
		"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36}],\"buffers\":[{\"byteLength\":36}]}";
	size_t jl = (strlen(json) + 3) & ~(size_t)3, n = 12;
	w32(out + n, (u32)jl); w32(out + n + 4, 0x4e4f534au); memset(out + n + 8, ' ', jl); memcpy(out + n + 8, json, strlen(json)); n += 8 + jl;
	w32(out + n, 36); w32(out + n + 4, 0x004e4942u); memcpy(out + n + 8, pos, 36); n += 8 + 36;
	w32(out, 0x46546c67u); w32(out + 4, 2); w32(out + 8, (u32)n);
	return n;
}

int main(int const argc, char **const argv)
{
	(void)argc; (void)argv;
	char const *const root = "build/test_debug_stage";
	char p[1200];
	bust_make_dirs("build/test_debug_stage/nodisc");
	setenv("BUST_MODS", root, 1);
	unsetenv("BUST_CUSTOM_STAGES");
	snprintf(p, sizeof p, "%s/m/mod.bdat", root);
	char const *const mod = "[mod]\nname = \"debug stage test\"\nversion = 1\n";
	put(p, mod, strlen(mod));
	snprintf(p, sizeof p, "%s/m/data/roster.bdat", root);
	char const *const ro = "[dancers: code base]\nTRI -\n";
	put(p, ro, strlen(ro));
	snprintf(p, sizeof p, "%s/m/data/dancers/tri.bdat", root);
	char const *const df = "[dancer]\nstage = NOWHERE\nmodel = ../../tri.glb\nunit = 25000\n";
	put(p, df, strlen(df));
	static u8 glb[1024];
	size_t const gn = triangle_glb(glb);
	snprintf(p, sizeof p, "%s/m/tri.glb", root);
	put(p, glb, gn);
	/* a stage of its own whose geometry fails (its data is the debug stage's numbers) */
	snprintf(p, sizeof p, "%s/m/custom_stages.lua", root);
	char const *const defs = "return { BROKE = { name = \"BROKEN\", data = \"broke.bdat\", geometry = function(bust) error(\"on purpose\") end },\n"
		"  SPIN = { name = \"SPIN\", data = \"broke.bdat\", mesh = \"spin.glb\", unit = 1000, select_image = \"pic.png\",\n"
		"    sounds = { { cue = 0x1a02, file = \"clap.wav\", volume = 90 }, { cue = 0x1a03, file = \"missing.wav\" } } } }\n";
	put(p, defs, strlen(defs));
	{
		static u8 sg[2048];
		size_t const sn = spinner_glb(sg);
		snprintf(p, sizeof p, "%s/m/spin.glb", root);
		put(p, sg, sn);
	}
	{   /* a 0.1 s stereo 16-bit WAVE at 22050 Hz: left +1000, right -200 (mono: their mean, 400) */
		enum { FR = 2205 };
		static u8 wv[44 + FR * 4];
		memcpy(wv, "RIFF", 4); wr32(wv + 4, 36 + FR * 4); memcpy(wv + 8, "WAVEfmt ", 8); wr32(wv + 16, 16); wr16(wv + 20, 1); wr16(wv + 22, 2);
		wr32(wv + 24, 22050); wr32(wv + 28, 22050 * 4); wr16(wv + 32, 4); wr16(wv + 34, 16); memcpy(wv + 36, "data", 4); wr32(wv + 40, FR * 4);
		for (int i = 0; i < FR; i++) {
			wr16(wv + 44 + 4 * i, 1000); wr16(wv + 46 + 4 * i, (u16)-200);
		}
		snprintf(p, sizeof p, "%s/m/clap.wav", root);
		put(p, wv, sizeof wv);
	}
	snprintf(p, sizeof p, "%s/m/broke.bdat", root);
	char const *const bd = "[chart]\nstart_tick = 100\ntotal_ticks = 2000\nbeats = 64\npacked = 7\ncodes = 0x0120 0x0220\n"
		"[alt_chart]\nstart_tick = 100\ntotal_ticks = 2000\nbeats = 64\npacked = 7\ncodes = 0x0120 0x0220\n";
	put(p, bd, strlen(bd));
	bust_modfiles_reset();

	printf("test: the content without a disc\n");
	/* remove() takes an empty directory: an older run's first, then the check that this one made none */
	char const *const made = "build/test_debug_stage/scripts/language-e";
	remove(made);
	bust_assets *const as = bust_assets_open("build/test_debug_stage/nodisc");
	CHECK(as && bust_content_ensure_default(as), "the content loads with nothing");
	CHECK(remove(made) != 0, "a disc with nothing to extract gets no content directory beside it");
	int const dbg = bust_debug_stage_id();
	bust_stage_def const *const ds = bust_content_stage(dbg);
	CHECK(dbg >= BUST_CONTENT_STAGES && ds && ds->own && ds->fallback && !strcmp(bust_stage_code(dbg), BUST_DEBUG_STAGE), "the debug stage is a stage of its own (%d)", dbg);
	int broke_id = -1;
	for (int i = 0; i < bust_content_stage_count(); i++) {
		if (!strcmp(bust_stage_code(i), "BROKE")) {
			broke_id = i;
		}
	}
	CHECK(broke_id > dbg, "a mod's stage of its own follows it (%d)", broke_id);
	if (!ds || failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	bust_chart_def const *ch = &bust_content_get()->chart[ds->chart];
	CHECK(ch->beats == 160 && ch->total_ticks == 3980 && ch->start_tick == 250 && ch->code_count == 8, "its chart: 160 beats over 3980 ticks from 250");
	CHECK(ds->lights.present && ds->retarget_count == 2, "its lights and the two tier retargets");
	int const tri = bust_roster_id("TRI");
	CHECK(tri >= BUST_ROSTER_DISC && bust_dancer_stage(tri) == dbg, "a dancer without a stage dances on it (%d)", bust_dancer_stage(tri));
	CHECK(bust_anim_clip_for_move(1) == bust_dancer_clip_slot("A") && bust_anim_clip_for_state(106) == bust_dancer_clip_slot("WAIT")
		&& bust_anim_clip_for_move(50) == bust_dancer_clip_slot("SOLO_4_A") && bust_anim_clip_in_context(5, bust_dancer_clip_slot("E")) == bust_dancer_clip_slot("E_alt"),
		"the engine's move table: each move to its slot by name, an _alt on a repeat");
	{   /* the Dance View's own table (content.c view_defaults): the moves by their slots' names, 66 of them, and its words */
		bust_ui_def const *const u = &bust_content_get()->ui;
		CHECK(!strcmp(u->view_move_name[1], "A") && u->view_move_id[1] == 1 && u->view_move_beats[1] == 4
			&& u->view_move_id[36] == 50 && u->view_move_beats[36] == 4 && u->view_move_id[45] == 106 && u->view_move_beats[45] == 0
			&& u->view_move_id[BUST_VIEW_MOVES - 1] == 161 && u->view_move_beats[BUST_VIEW_MOVES - 1] == 32
			&& u->view_move_name[BUST_VIEW_MOVES - 1][0] && !strcmp(u->view_label[BUST_VIEW_S_ROUTE], "ROUTE") && u->view_x_label == 364,
			"the Dance View's own moves and words (%s, %d)", u->view_move_name[1], u->view_move_id[BUST_VIEW_MOVES - 1]);
	}

	printf("test: its song on the chart\n");
	{
		u32 frames = 0;
		s16 *pcm = bust_chart_song_make(ch, 49.7468, 37800, &frames);
		f64 const beat = 3980.0 / 160.0 / 49.7468, t0 = 250.0 / 49.7468;
		CHECK(pcm && fabs((f64)frames / 37800.0 - (t0 + 160 * beat + 3.0)) < 0.01, "its length: the chart and 3 s (%.2f s)", frames / 37800.0);
		/* every beat's kick: the 30 ms after the beat time far louder than the 30 ms before it */
		int late = 0;
		for (int k = 0; pcm && k < 160; k++) {
			u32 const at = (u32)((t0 + k * beat) * 37800.0), w = 1134;
			f64 before = 0, after = 0;
			for (u32 i = 0; i < w; i++) {
				f64 const a = pcm[2 * (at - w + i)], c = pcm[2 * (at + i)];
				before += a * a; after += c * c;
			}
			if (!(after > 4.0 * before)) {
				late++;
			}
		}
		CHECK(pcm && late == 0, "a kick on each of the 160 beats (%d not)", late);
		bust_free(pcm);
	}

	printf("test: a round on it\n");
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start_free(&b, as, 7, tri, tri, 1);
	CHECK(b.stage == dbg, "the round is on the debug stage (%d)", b.stage);
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b), "the round loads (%s)", st.load_error);
	bust_mesh const *const m = &st.stage.mesh;
	int far = 0, lit = 0;
	for (int i = 0; i < m->native_face_count; i++) {
		far += m->native_faces[i].backmost; lit += m->native_faces[i].shade[0] >= 0;
	}
	CHECK(m->native && m->node_count == 5 && m->native_face_count == 442 && far == 288 && lit == 436,
		"its Lua geometry: 5 nodes, 442 triangles, the floor's 288 at the floor's depth, 436 lit (%d %d %d %d)", m->node_count, m->native_face_count, far, lit);
	CHECK(!st.stage.archive && st.stage.has_cam && st.stage.cam.count == 1, "no archive; its camera path");
	CHECK(sc.actor_count == 2 && sc.actors[0].mesh.native, "the glTF dancers");
	/* the camera hook: the intro's formula at a tick */
	for (int i = 0; i < 100; i++) {
		bust_battle_tick(&b); bust_setup_step_camera(&st, 1);
	}
	{
		f32 const u = (f32)b.clock.tick / 250.0f, e = 1.0f - (1.0f - u) * (1.0f - u), a = (1.0f - e) * 1.2f;
		vec3 const want = v3(sinf(a) * 5200.0f * (1 - e), 752 + 2600 * (1 - e), 4000 + 1600 * (1 - e) * cosf(a));
		CHECK(st.hook_cam_on && v3_len(v3_sub(st.placement.eye, want)) < 1.0f, "the camera hook places the intro (tick %u: %.0f %.0f %.0f)", b.clock.tick,
			st.placement.eye.x, st.placement.eye.y, st.placement.eye.z);
	}
	for (int i = 0; i < 1400; i++) {
		bust_battle_tick(&b); bust_setup_step_camera(&st, 1);
	}
	{   /* the beats from tick 250, one every 3980 / 160 = 24.875 ticks: the count is the beats passed, the first at 250 */
		int const want = (((s32)b.clock.tick - 250) * 160 / 3980) + 1;
		CHECK(abs(b.ctx.beat_counter - want) <= 1, "its chart plays: beat %d at tick %u (%d expected)", b.ctx.beat_counter, b.clock.tick, want);
	}
	bust_setup_pose_dancers(&st, &b);
	bust_scene_render(&sc, r);
	CHECK(st.hook_cam_on && fabsf(st.placement.target.y - 752) < 100, "after the intro the hook frames the duel");
	/* the tiers' lights: light 0 (the stage's) blends to the tier 1 set, then to tier 2's, as its retargets say */
	{
		bust_light out[2];
		for (int k = 0; k < 60; k++) {
			bust_light_anim_frame(&st.lights, 1, b.ctx.beat_counter, 2, out);
		}
		bust_light_retarget const *const t1 = &ds->retargets[0];
		CHECK(st.lights.has_l0 && st.lights.cur[2].bk[0] == t1->key[2].bk[0] && st.lights.cur[2].lcm[0] == t1->key[2].lcm[0],
			"tier 1: light 0 at its retarget (bk %d, lcm %d)", st.lights.cur[2].bk[0], st.lights.cur[2].lcm[0]);
		for (int k = 0; k < 60; k++) {
			bust_light_anim_frame(&st.lights, 2, b.ctx.beat_counter, 2, out);
		}
		bust_light_retarget const *const t2 = &ds->retargets[1];
		CHECK(st.lights.cur[2].bk[2] == t2->key[2].bk[2] && st.lights.cur[2].lcm[6] == t2->key[2].lcm[6] && st.lights.cur[0].e0[1] == t2->key[0].e0[1],
			"tier 2: magenta, the key swung lower (bk %d, lcm %d, e0 %d)", st.lights.cur[2].bk[2], st.lights.cur[2].lcm[6], st.lights.cur[0].e0[1]);
	}
	bust_setup_free(&st);

	printf("test: a stage that fails falls back\n");
	static bust_battle_state b2;
	bust_battle_start(&b2, as, 9, tri, 1, broke_id);
	CHECK(b2.stage == broke_id, "the round is forced onto the broken stage (%d)", b2.stage);
	static bust_scene sc2;
	bust_scene_init(&sc2);
	static bust_battle_setup st2;
	bust_setup_init(&st2, as, r, &sc2);
	CHECK(bust_setup_load_round(&st2, &b2) && st2.fell_back && b2.stage == dbg && st2.stage.mesh.native_face_count == 442,
		"the broken stage's round plays on the debug stage (stage %d, fell back %d)", b2.stage, st2.fell_back);
	CHECK(b2.chart == ds->chart, "its chart rebound to the debug stage's (%d)", b2.chart);
	bust_setup_free(&st2);

	printf("test: a stage of its own whose .glb turns\n");
	int spin_id = -1;
	for (int i = 0; i < bust_content_stage_count(); i++) {
		if (!strcmp(bust_stage_code(i), "SPIN")) {
			spin_id = i;
		}
	}
	static bust_battle_state b3;
	bust_battle_start(&b3, as, 11, tri, 1, spin_id);
	static bust_scene sc3;
	bust_scene_init(&sc3);
	static bust_battle_setup st3;
	bust_setup_init(&st3, as, r, &sc3);
	bool const l3 = spin_id >= 0 && bust_setup_load_round(&st3, &b3);
	CHECK(l3 && !st3.fell_back && b3.stage == spin_id && st3.stage.clip.keys == 61, "its .glb and its 2-second animation (loaded %d, fell back %d, stage %d of %d, %d keys, %d nodes)", l3, st3.fell_back, b3.stage, spin_id, st3.stage.clip.keys, st3.stage.mesh.node_count);
	{   /* its picture in the versus stage picker: the path from the definition's directory */
		bust_custom_stage def;
		size_t const n = strlen("/m/pic.png");
		CHECK(bust_custom_stage_get("SPIN", &def) && strlen(def.select_image) > n && !strcmp(def.select_image + strlen(def.select_image) - n, "/m/pic.png"),
			"its select_image (%s)", def.select_image);
	}
	{   /* its sounds: the readable file a cue at its own rate and volume, in mono; the missing one left out */
		bust_sound_bank const *const sb = &st3.sound_bank;
		CHECK(sb->cue_count == 1 && sb->count == 1 && sb->cues[0].cue == 0x1a02 && sb->cues[0].volume == 90 && sb->cues[0].rate == 22050
			&& sb->sounds[0].frames == 2205 && sb->sounds[0].pcm && sb->sounds[0].pcm[0] == 400,
			"its own sound: one cue, 22050 Hz, volume 90, mono (%d cues, %d sounds)", sb->cue_count, sb->count);
	}
	f32 worst = 0;
	for (int i = 0; i < 300; i++) {
		bust_battle_tick(&b3);
		bust_stage_behaviours_tick(&st3, &b3, r, 0);
		/* the node's x axis after a turn of 2 pi t / 2 about y: (cos, 0, -sin) */
		f64 const a = fmod((f64)b3.clock.tick / 49.7468, 2.0) * 3.14159265358979;
		f32 const dx = sc3.stage_world[0].m[0][0] - (f32)cos(a), dz = sc3.stage_world[0].m[2][0] + (f32)sin(a);
		f32 const d = sqrtf(dx * dx + dz * dz);
		if (d > worst) {
			worst = d;
		}
	}
	CHECK(sc3.stage_world_on && worst < 0.03f, "the set turns as its animation says, looping (worst %.4f)", worst);
	bust_setup_free(&st3);
	bust_assets_close(as);
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
