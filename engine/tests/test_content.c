/* test_content.c — the content scripts: extracted from the disc's EXE, loaded back into the registry, and equal to the
 * engine's own reading of the same tables (the chart headers and codes, the stage codes and music channels). A malformed
 * script fails the load and leaves the registry unchanged. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"

#include "../src/extract/extract.h"
#include "../src/game/chart.h"
#include "../src/game/region.h"
#include "../src/game/roster.h"
#include "../src/game/tables.h"
#include "../src/script/content.h"
#include "../src/script/disc_params.h"
#include "../src/script/mod_files.h"
#include "../src/script/script.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(int const argc, char **const argv)
{
	bust_assets *a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	char const *const dir = "build/bust_test_content";   /* the extracted content is game data: kept in the ignored build tree */
	CHECK(bust_content_extract(a, dir), "extract the content scripts");
	CHECK(bust_content_ensure(a, "scripts", dir), "load them (with the committed scripts)");
	bust_content const *c = bust_content_get();
	CHECK(c->loaded, "the registry is loaded");
	int bad = 0;
	for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
		bust_stage_def const *const d = bust_content_stage_def(c, id);
		if (d->id != id || strcmp(d->code, bust_stage_codes[id]) || d->music_channel != id || d->alt_channel != id + 0x10) {
			bad++;
		}
	}
	CHECK(bad == 0, "the stages' ids, codes and music channels (%d differ)", bad);
	/* render_driver's shadow test: type 1 none, type 11 the special actors only (data/stages shadows) */
	bad = 0;
	for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
		if (bust_content_stage_def(c, id)->shadows != (id == 1 ? BUST_SHADOWS_NONE : id == 11 ? BUST_SHADOWS_SPECIAL : BUST_SHADOWS_ALL)) {
			bad++;
		}
	}
	CHECK(bad == 0, "the stages' shadow rules (%d differ)", bad);
	{
		/* the text names: the EXE's name table (dancers/<code>.bdat name, generated); no song title without data/names.bdat
		 * (the stage code stands in) */
		bust_exe exe;
		blob eb;
		bust_data tables;
		bool const have_exe = bust_test_exe_load(&exe, &eb, argv[1]) && bust_data_load(&tables, &exe);
		bad = 0;   /* without the PAL EXE beside the test (another edition): every disc dancer has a name */
		for (int id = 0; id < 14; id++) {
			if (!bust_content_character_id(id)->name[0] || (have_exe && strcmp(bust_content_character_id(id)->name, tables.name[id]))) {
				bad++;
			}
		}
		CHECK(bad == 0, "the dancers' text names are the EXE's (%d differ)", bad);
		if (have_exe) {
			blob_free(&eb);
		}
		bad = 0;
		for (int id = 0; id < 12; id++) {
			if (strcmp(bust_content_song_title(id), bust_stage_codes[id])) {
				bad++;
			}
		}
		CHECK(bad == 0 && bust_content_song_title(99)[0] == 0, "the song titles without names.bdat: the codes (%d differ)", bad);
		/* data/names.bdat from a mod: over the generated name, a song title by stage code, an unknown code left out */
		FILE *const mf = (system("mkdir -p build/bust_test_content_mods/names/data") == 0) ? fopen("build/bust_test_content_mods/names/mod.bdat", "w") : NULL;
		if (mf) {
			fputs("[mod]\nname = names\n", mf); fclose(mf);
		}
		FILE *const nf = fopen("build/bust_test_content_mods/names/data/names.bdat", "w");
		if (nf) {
			fputs("[dancers: code name]\nFRIE \"Test Dancer\"\nNONE x\n[songs: code title]\nHEAT \"Test Song\"\n", nf); fclose(nf);
		}
		setenv("BUST_MODS", "build/bust_test_content_mods", 1);
		bust_modfiles_reset();
		CHECK(bust_content_ensure(a, "scripts", dir), "load with a names.bdat");
		CHECK(!strcmp(bust_content_character_id(2)->name, "Test Dancer") && !strcmp(bust_content_song_title(0), "Test Song") &&
			!strcmp(bust_content_song_title(1), bust_stage_codes[1]) && (!have_exe || !strcmp(bust_content_character_id(0)->name, tables.name[0])),
			"names.bdat over the generated names");
		unsetenv("BUST_MODS");
		bust_modfiles_reset();
		CHECK(bust_content_ensure(a, "scripts", dir), "load again without it");
		c = bust_content_get();
	}
	{
		/* data/stages: the behaviours by name, their parameters, the traits */
		CHECK(bust_content_stage(3)->script_count == 5 && bust_stage_has_module("ROBO", BUST_MOD_PANORAMA) &&
			!bust_stage_has_module("STRI", BUST_MOD_PANORAMA), "the behaviours by name");
		CHECK(bust_content_stage(10)->script_count == 3 && !strcmp(bust_content_stage(10)->scripts[0], "stages.swing_panels") &&
			!strcmp(bust_content_stage(10)->scripts[1], "stages.horizon.kapo_sky") && !strcmp(bust_content_stage(10)->scripts[2], "stages.light_beams") &&
			bust_content_stage(6)->script_count == 1 && !strcmp(bust_content_stage(6)->scripts[0], "stages.ship") &&
			bust_content_stage(0)->script_count == 3 && !strcmp(bust_content_stage(0)->scripts[0], "stages.video_wall") &&
			!strcmp(bust_content_stage(0)->scripts[1], "stages.horizon.blocks") && !strcmp(bust_content_stage(0)->scripts[2], "stages.flames") &&
			bust_stage_module_param("KAPO", BUST_MOD_PANORAMA, "cue", -7) == -7, "the scripted behaviours, a missing parameter");
		s32 tex[4] = { 0, 0, 0, 0 };
		CHECK(bust_stage_module_params("KITY", BUST_MOD_PANORAMA, "tex", tex, 4) == 4 && tex[2] == 5 &&
			bust_stage_module_param("HEAT", BUST_MOD_PANORAMA, "after_wall", 0) == 1, "the list and boolean parameters");
		CHECK(bust_stage_world_div(11) == 8 && bust_stage_world_div(2) == 1 && bust_content_stage(11)->markers.on, "the stage traits");
		bust_char_def const *const kapo = bust_content_character_id(10), *const robo = bust_content_character_id(11);
		CHECK(kapo && kapo->couple.on && kapo->stand.x == 0x210 && robo && robo->special.on && robo->special.ready_clip == 0x54 &&
			bust_content_character_id(2)->stand.x == 0x310, "the dancer traits");
		/* the quirks that are content data, not dancer / stage id tests in C: the camera's special stage, HIRO's special voice,
		 * the signature rows, GAS's steal clip, PET taken for SYOW by the mirror rule */
		CHECK(bust_stage_camera_special(11) && !bust_stage_camera_special(2) && bust_content_stage(11)->dview_cameras.first == 7 &&
			bust_content_stage(11)->dview_cameras.count == 10 && bust_content_stage(2)->dview_cameras.count == 0, "the camera traits");
		static int const sig_ids[5] = { 2, 4, 6, 7, 11 };
		int sig_bad = 0;
		for (int i = 0; i < 14; i++) {
			int want = -1;
			for (int r = 0; r < 5; r++) {
				if (sig_ids[r] == i) {
					want = r;
				}
			}
			if (bust_content_character_id(i)->signature_row != want) {
				sig_bad++;
			}
		}
		CHECK(sig_bad == 0 && bust_content_character_id(8)->special_voice.first == 0x1707 && bust_content_character_id(8)->special_voice.count == 6 &&
			bust_content_character_id(2)->special_voice.count == 0 && bust_content_character_id(9)->steal_clip == 0x7b &&
			bust_content_character_id(2)->steal_clip == -1 && bust_dancer_mirror_id(12) == 5 && bust_dancer_mirror_id(13) == 13,
			"the dancer quirks as traits (%d signature rows differ)", sig_bad);
		CHECK(!strcmp(bust_content_character_id(5)->ending, "SOTY_END") && !bust_content_character_id(11)->ending[0] &&
			bust_content_character_id(11)->announce_p2 == 0 && bust_content_character_id(12)->announce_p2 == 0 &&
			bust_content_character_id(0)->announce_p2 == 1 && bust_content_character_id(13)->loading_name_x[1] == 0xa2 &&
			bust_content_character_id(0)->loading_name_x[0] == 0x180, "the ending movies and the loading page's traits");
	}
	{
		/* KAPO's sky by how early the doors opened (f_801e2f44: beat count < 0xa1 the early sky, the Earth and the stars) */
		bust_script *const ks = bust_content_runtime();
		bool const ran = ks && bust_script_run_string(ks,
			"local M = require('stages.horizon.kapo_sky'); local e, l = { params = { early_beat = 0xa1 } }, { params = { early_beat = 0xa1 } }\n"
			"M.init(e, {}); M.frame(e, { tier = 2, beat = 0x50 }, 2)\n"
			"M.init(l, {}); M.frame(l, { tier = 2, beat = 0xa1 }, 2)\n"
			"local q2, q3 = M.content(e, {}, 0, 2)[1], M.content(e, {}, 0, 3)[1]\n"
			"kapo_sky_test = e.sky == 'early' and l.sky == 'late' and q2.u[1] == 0 and q2.u[2] == 0x3f and q3.u[1] == 0x40\n", "=kapo_sky");
		lua_State *const KL = ran ? bust_script_state(ks) : NULL;
		bool good = false;
		if (KL) {
			lua_getglobal(KL, "kapo_sky_test"); good = lua_toboolean(KL, -1); lua_pop(KL, 1);
		}
		CHECK(good, "KAPO's sky: early before beat 0xa1, late from it; the star patches sample u 0 and 0x40 (%s)", ran ? "ran" : bust_script_error(ks));
	}
	/* the frontend: the boot function's font faces (0x8001e860), the option pages' lists as the Python generator gave them
	 * from the battle RAM, and the texts in the font the option screen's update (0x800a3570) selects */
	bust_ui_def const *const u = &c->ui;
	static s16 const faces[4][3] = { { 0, 40, 0 }, { 0, 0, 1 }, { 64, 40, 4 }, { 72, 80, 12 } };
	CHECK(u->present && !memcmp(u->font_face, faces, sizeof faces), "the font faces");
	/* the totals are PAL's (the generator ran on PAL's battle RAM); the other editions' pages are other packets (NTSC-U's
	 * overlay, the Japanese frames of small sprites, .claude/docs/decomp/japan.md "The option screen"), with no oracle for a total */
	bool const pal = bust_region_get() == BUST_REGION_PAL;
	CHECK(pal ? u->opt_prim_count == 1436 && u->opt_text_count == 448 : u->opt_prim_count > 0 && u->opt_text_count > 0,
		"the option lists (%d prims, %d texts)", u->opt_prim_count, u->opt_text_count);
	CHECK(u->opt_text_count > 0 && u->opt_texts[0].font == 2, "the option texts' font %d", u->opt_text_count ? u->opt_texts[0].font : -1);
	/* HIRO (stage 8) in the HEAT-vs-HIRO battle RAM: beat_start_tick 623, M 6343, N 244; the first countdown 65. The 60 Hz
	 * editions' stream 8: 750, 7628 (.claude/docs/decomp/ntsc.md "Timing (60 Hz)"; the Japanese stream 8 is NTSC-U's, japan.md) */
	bust_chart_def const *const h = &c->chart[8];
	CHECK(h->start_tick == (pal ? 623 : 750) && h->total_ticks == (pal ? 6343 : 7628) && h->beats == 244 && (h->packed & 0xff) + 1 == 65,
		"HIRO's chart header (%d %d %d %d)", h->start_tick, h->total_ticks, h->beats, h->packed);
	/* the frozen FRIE RAM (stage 2): the header halfwords at 0x80068756 / 0x8006873e / 0x800687da */
	char const *const rp = getenv("BUST_BATTLE_RAM");
	FILE *const rf = rp ? fopen(rp, "rb") : NULL;
	if (rf) {
		static u8 ram[0x200000];
		size_t const got = fread(ram, 1, sizeof ram, rf);
		fclose(rf);
		if (got == sizeof ram) {
			int const st = (s16)(ram[0x68756] | ram[0x68757] << 8), m = (s16)(ram[0x6873e] | ram[0x6873f] << 8),
				n = (s16)(ram[0x687da] | ram[0x687db] << 8);
			bust_chart_def const *const f2 = &c->chart[2];
			printf("  FRIE RAM: chart %d %d %d, scripts %d %d %d\n", st, m, n, f2->start_tick, f2->total_ticks, f2->beats);
			CHECK(st == f2->start_tick && m == f2->total_ticks && n == f2->beats, "FRIE's chart header equals the RAM's");
		}
	}
	/* the dancers: the scales the battle RAMs hold at A_SCALE (FRIE 132; HEAT 128 and HIRO 144), and every file opens */
	bust_char_def const *const fr = bust_content_character("FRIE"), *const he = bust_content_character("HEAT"), *const hi = bust_content_character("HIRO");
	CHECK(fr && he && hi && fr->scale == 132 && he->scale == 128 && hi->scale == 144, "the dancers' scales");
	int missing = 0, files = 0;
	for (int id = 0; id < BUST_ROSTER_DISC; id++) {
		for (int cs = 0; cs < 2; cs++) {
			for (int sd = 0; sd < 2; sd++) {
				size_t sz = 0;
				files += 2;
				if (!bust_assets_file(a, bust_content_dancer(c, id)->texture[cs][sd], &sz)) {
					missing++;
				}
				if (!bust_assets_file(a, bust_content_dancer(c, id)->mesh[cs][sd], &sz)) {
					missing++;
				}
			}
		}
	}
	printf("  %d dancers, %d files, %d missing on the disc\n", BUST_ROSTER_DISC, files, missing);
	CHECK(missing == 0 && !strcmp(bust_content_dancer(c, 3)->code, "HAM") && !strcmp(bust_content_dancer(c, 13)->code, "SHOP"), "the dancers' files");
	/* the VRAM animation: every animated stage's is its behaviours (test_stage_anim), so none of these has an extracted
	 * schedule */
	bust_stage_def const *const robo = bust_content_stage_def(c, 11), *const kity = bust_content_stage_def(c, 7), *const ham = bust_content_stage_def(c, 3), *const syow = bust_content_stage_def(c, 5), *const hiro = bust_content_stage_def(c, 8);
	bool robo_ok = false, kity_ok = false, hiro_ok = false;
	robo_ok = robo->cycler_count == 0 && robo->texel_count == 0;
	kity_ok = kity->cycler_count == 0 && kity->texel_count == 0;
	hiro_ok = hiro->cycler_count == 0 && hiro->texel_count == 0;
	printf("  cyclers: ROBO %d, KITY %d, HIRO %d, SYOW %d; HAM %d texel moves\n", robo->cycler_count, kity->cycler_count,
		hiro->cycler_count, syow->cycler_count, ham->texel_count);
	CHECK(robo_ok && kity_ok && hiro_ok && syow->cycler_count == 0 && ham->texel_count == 0 && ham->cycler_count == 0,
		"the stages' VRAM animation");
	int codes = 0;
	for (int ch = 0; ch < BUST_CONTENT_CHARTS; ch++) {
		codes += c->chart[ch].code_count;
	}
	printf("  %d stages, %d charts, %d move codes\n", BUST_CONTENT_STAGES, BUST_CONTENT_CHARTS, codes);

	/* a stage whose file is malformed (no chart) is left out; the dancer that has no other stage stays, without a stage (a
	 * round against it plays on the debug stage); the rest loads */
	FILE *const f = fopen("build/bust_test_content/stages/hiro.bdat", "w");
	if (f) {
		fputs("[stage]\nid = 8\ncode = HIRO\nfile = \"x\"\nmusic = 8 24\nshadows = all\n", f); fclose(f);
	}
	CHECK(bust_content_ensure(a, "scripts", dir), "the content loads without the malformed stage");
	CHECK(!bust_content_stage(8) && bust_stage_code(8)[0] == 0, "the malformed stage is a hole");
	CHECK(bust_content_stage(7) && bust_content_stage(9) && bust_content_get()->chart[7].beats > 0, "the other stages are there");
	CHECK(bust_content_character("HIRO") && bust_dancer_stage(8) == bust_debug_stage_id() && bust_debug_stage_id() >= 0,
		"the dancer whose only stage it was stays, on the debug stage (.claude/docs/engine/STAGES.md)");
	CHECK(bust_content_character("PET") && bust_dancer_stage(12) == 5 && bust_dancer_stage(13) == 3, "PET dances on SYOW's stage, SHOP on HAM's");
	CHECK(bust_stage_dancer(5) == 5 && bust_stage_dancer(8) == -1, "a stage's own dancer");
	/* the disc descriptors: every stage behaviour's parameters resolved from the content's [disc_bytes] equal the overlay's
	 * reading, and open no overlay */
	{
		bust_script *const sc = bust_content_runtime();
		lua_State *const L = sc ? bust_script_state(sc) : NULL;
		char const *const EQ = "function __deep_eq(a, b) if type(a) ~= type(b) then return false end if type(a) ~= 'table' then return a == b end "
			"for k, v in pairs(a) do if not __deep_eq(v, b[k]) then return false end end for k in pairs(b) do if a[k] == nil then return false end end return true end";
		int entries = 0, differ = 0, opens = 0, spans = 0;
		if (L && bust_script_run_string(sc, EQ, "=eq") && bust_script_require(sc, "stage_modules") && lua_istable(L, -1)) {
			int const mods = lua_gettop(L);
			for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
				bust_stage_def const *const d = bust_content_stage_def(c, id);
				spans += d->disc.count;
				lua_getfield(L, mods, d->code);
				for (int k = 0; k < d->script_count && lua_istable(L, -1); k++) {
					lua_rawgeti(L, -1, d->script_entry[k]);
					int const before = bust_disc_params_overlay_opens();
					bust_disc_params_push(L, -1, a, d->code, id, &d->disc);
					opens += bust_disc_params_overlay_opens() - before;
					bust_disc_params_push(L, -2, a, d->code, id, NULL);
					lua_getglobal(L, "__deep_eq");
					lua_insert(L, -3);
					if (lua_pcall(L, 2, 1, 0) != LUA_OK || !lua_toboolean(L, -1)) {
						differ++; printf("  %s behaviour %d differs\n", d->code, k);
					}
					lua_pop(L, 2);
					entries++;
				}
				lua_pop(L, 1);
			}
			lua_settop(L, mods - 1);
		}
		CHECK(entries > 20 && spans > 0, "the stage behaviours and their disc bytes are there (%d behaviours, %d runs)", entries, spans);
		CHECK(differ == 0, "the parameters from the disc bytes equal the overlay's (%d differ)", differ);
		CHECK(opens == 0, "no overlay is opened for them (%d opened)", opens);
	}
	/* the content read again under a round (a language change): a stage's definition and its blocks stay where they are, with
	 * the same bytes, so what the round reads through them holds */
	{
		static bust_stage_def was[BUST_CONTENT_STAGES];
		u8 *uv[BUST_CONTENT_STAGES] = { 0 };
		bust_stage_def const *at[BUST_CONTENT_STAGES];
		int blocks = 0, moved = 0, changed = 0;
		for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
			at[id] = bust_content_stage_def(c, id);
			was[id] = *at[id];
			size_t const n = (size_t)was[id].floor.cols * was[id].floor.rows * 10;
			if (was[id].floor.uv && (uv[id] = bust_alloc(n)) != NULL) {
				memcpy(uv[id], was[id].floor.uv, n);
			}
			blocks += (was[id].floor.uv != NULL) + (was[id].cyclers != NULL) + (was[id].tables != NULL);
		}
		CHECK(bust_content_reload(a), "the content reads again");
		for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
			bust_stage_def const *const d = bust_content_stage_def(c, id), *const w = &was[id];
			if (id == 8) {   /* HIRO's file, written over above, is the disc's again: a floor where it had none */
				CHECK(d == at[id] && !w->floor.uv && d->floor.uv && d->floor.cols > 0, "a stage whose counts changed has blocks of its new ones");
				continue;
			}
			moved += d != at[id] || d->floor.uv != w->floor.uv || d->floor.clut_rows != w->floor.clut_rows || d->floor.bins != w->floor.bins
				|| d->cyclers != w->cyclers || d->tables != w->tables;
			changed += d->cycler_count != w->cycler_count || d->table_count != w->table_count || d->floor.cols != w->floor.cols || d->floor.rows != w->floor.rows
				|| (uv[id] && memcmp(d->floor.uv, uv[id], (size_t)w->floor.cols * w->floor.rows * 10) != 0);
			bust_free(uv[id]);
		}
		CHECK(blocks > 12 && !moved && !changed, "the stages' %d blocks stay where they were (%d stages moved, %d changed)", blocks, moved, changed);
	}
	remove("build/bust_test_content/stages/hiro.bdat");   /* the next run extracts again (the version file goes with it) */
	remove("build/bust_test_content/version.bdat");
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
