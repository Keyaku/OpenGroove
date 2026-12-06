/* test_mod_stage.c — a mod's stage with an authored chart, delivered as a .zip, with no disc (.claude/docs/engine/CHARTS.md,
 * .claude/docs/engine/CONTENT.md "Mods").
 *
 * The mod is written as one archive under build/ ($BUST_MODS): a deflated mod.bdat with its credits, a glTF dancer and a
 * stage of its own whose [chart] is a tempo, a first beat and a [sections] table, with a behaviour that records what the
 * hooks see. Checked: the archive unpacks (its one top directory dropped) and is the mod, its credits read; an archive with
 * an entry outside its directory is refused; the chart's header in ticks from the tempo, its codes and names, the tail
 * after the last section, the alternate chart the same; in a round the stream's section, its name and beat as the script
 * sees them at every tick against the chart's own table; bust.stage.chart(); the dancer offset on the drawn place.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/battle_setup.h"
#include "../src/app/paths.h"
#include "../src/app/stage_behaviours.h"
#include "../src/game/chart.h"
#include "../src/game/region.h"
#include "../src/game/roster.h"
#include "../src/pack/crc32.h"
#include "../src/pack/deflate.h"
#include "../src/pack/zip.h"
#include "../src/script/content.h"
#include "../src/script/mod_check.h"
#include "../src/script/mod_files.h"
#include "../src/script/stage_script.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

/* a zip under construction: the entries' bytes and the central directory */
typedef struct { u8 data[65536], dir[8192]; size_t n, dn; int count; } zipw;

static void zip_add(zipw *const z, char const *const name, void const *bytes, size_t n, bool deflate)
{
	size_t cn = n;
	u8 *c = deflate ? bust_deflate((u8 const *)bytes, n, &cn) : NULL;
	u8 const *const body = c ? c : (u8 const *)bytes;
	u32 const crc = bust_crc32(0, bytes, n), nl = (u32)strlen(name), at = (u32)z->n;
	u8 *const h = z->data + z->n;
	wr32(h, 0x04034b50u); wr16(h + 4, 20); wr16(h + 6, 0); wr16(h + 8, c ? 8 : 0); wr16(h + 10, 0); wr16(h + 12, 0);
	wr32(h + 14, crc); wr32(h + 18, (u32)cn); wr32(h + 22, (u32)n); wr16(h + 26, (u16)nl); wr16(h + 28, 0);
	memcpy(h + 30, name, nl); memcpy(h + 30 + nl, body, cn);
	z->n += 30 + nl + cn;
	u8 *d = z->dir + z->dn;
	memset(d, 0, 46);
	wr32(d, 0x02014b50u); wr16(d + 4, 20); wr16(d + 6, 20); wr16(d + 10, c ? 8 : 0);
	wr32(d + 16, crc); wr32(d + 20, (u32)cn); wr32(d + 24, (u32)n); wr16(d + 28, (u16)nl); wr32(d + 42, at);
	memcpy(d + 46, name, nl);
	z->dn += 46 + nl;
	z->count++;
	bust_free(c);
}

static void zip_write(zipw const *const z, char const *const path)
{
	u8 end[22];
	memset(end, 0, sizeof end);
	wr32(end, 0x06054b50u); wr16(end + 8, (u16)z->count); wr16(end + 10, (u16)z->count); wr32(end + 12, (u32)z->dn); wr32(end + 16, (u32)z->n);
	FILE *const f = fopen(path, "wb");
	if (!f) {
		return;
	}
	fwrite(z->data, 1, z->n, f); fwrite(z->dir, 1, z->dn, f); fwrite(end, 1, sizeof end, f);
	fclose(f);
}

static void w32(u8 *p, u32 const v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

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

static bool never(void *const user, char const *const name, u8 const *data, size_t const n) { (void)user; (void)name; (void)data; (void)n; return true; }

static int g_errors;
static void count_errors(void *const user, int level, char const *line)
{
	(void)user; (void)line;
	if (level == BUST_LOG_ERROR) {
		g_errors++;
	}
}
static int g_api_warnings;
static void count_api(void *const user, int level, char const *line)
{
	(void)user;
	if (level == BUST_LOG_WARNING && strstr(line, "is not in the engine's API")) {
		g_api_warnings++;
	}
}

#define TXT(z, name, text, deflate) zip_add(z, name, text, strlen(text), deflate)

int main(int const argc, char **const argv)
{
	(void)argc; (void)argv;
	char const *const root = "build/test_mod_stage";
	char p[1200];
	bust_make_dirs("build/test_mod_stage/mods");
	bust_make_dirs("build/test_mod_stage/nodisc");
	setenv("XDG_DATA_HOME", "build/test_mod_stage/data", 1);
	setenv("BUST_MODS", "build/test_mod_stage/mods", 1);
	unsetenv("BUST_CUSTOM_STAGES");
	remove("build/test_mod_stage/data/bust_a_groove/mods/pack.stamp");

	static zipw z;
	TXT(&z, "pack-1.0/mod.bdat", "[mod]\nname = \"Zipped\"\nversion = 1.0\nauthor = \"A Modder\"\nlicense = \"CC BY 4.0\"\nurl = \"https://example.org/pack\"\n"
		"[credits: what who license]\n\"Dancer model\" \"Somebody Else\" \"CC BY 4.0\"\n\"Song\" \"A Composer\" \"with permission\"\n", true);
	TXT(&z, "pack-1.0/data/roster.bdat", "[dancers: code base]\nTRI -\n", false);
	TXT(&z, "pack-1.0/data/dancers/tri.bdat", "[dancer]\nstage = RIDE\nmodel = ../../tri.glb\nunit = 25000\n"
		"[sounds: cue file volume]\n0x2001 ../../hey.wav 90\n", false);
	{   /* a 0.05 s mono 16-bit WAVE at 11025 Hz */
		enum { FR = 551 };
		static u8 wv[44 + FR * 2];
		memcpy(wv, "RIFF", 4); wr32(wv + 4, 36 + FR * 2); memcpy(wv + 8, "WAVEfmt ", 8); wr32(wv + 16, 16); wr16(wv + 20, 1); wr16(wv + 22, 1);
		wr32(wv + 24, 11025); wr32(wv + 28, 11025 * 2); wr16(wv + 32, 2); wr16(wv + 34, 16); memcpy(wv + 36, "data", 4); wr32(wv + 40, FR * 2);
		for (int i = 0; i < FR; i++) {
			wr16(wv + 44 + 2 * i, 500);
		}
		zip_add(&z, "pack-1.0/hey.wav", wv, sizeof wv, true);
	}
	static u8 glb[1024];
	zip_add(&z, "pack-1.0/tri.glb", glb, triangle_glb(glb), true);
	TXT(&z, "pack-1.0/custom_stages.lua", "return { RIDE = { name = \"RIDE\", data = \"ride.bdat\", music = \"@chart\",\n"
		"  geometry = function(bust) return { nodes = { { name = \"n\" } }, faces = { { node = 1, { 0, 0, 0 }, { 100, 0, 0 }, { 0, 100, 0 }, rgb = { 255, 0, 0 } } } } end,\n"
		"  behaviours = { { script = \"stages.probe\", lift = 200 } } } }\n", true);
	/* 150 beats a minute from 2 s: 40 beats, the sections covering 32 (a tail of 8) */
	TXT(&z, "pack-1.0/ride.bdat", "[chart]\nbpm = 150\nfirst_beat = 2.0\nbeats = 40\n"
		"[sections: turn beats name]\nfree 8 slow\np1 8 slow\np2 4 fast\nfree 12 -\n", true);
	TXT(&z, "pack-1.0/stages/probe.lua",
		"local M = {}\n"
		"function M.init(self, ctx)\n"
		"\tlocal c = bust.stage.chart()\n"
		"\tself.beats, self.count, self.third, self.third_at = c.beats, #c.sections, c.sections[3].name, c.sections[3].start\n"
		"\tself.bpm = math.floor(c.bpm + 0.5)\n"
		"\tself.bad = 0\n"
		"end\n"
		"function M.tick(self, ctx)\n"
		"\tself.section, self.beat = ctx.section, ctx.section_beat\n"
		"\tself.fast = ctx.section_name == 'fast'\n"
		"\tlocal s = bust.stage.chart().sections[ctx.section]\n"
		"\tif not s or s.name ~= ctx.section_name or s.turn ~= ctx.turn then self.bad = self.bad + 1 end\n"
		"\tbust.dancer.offset(1, 10, self.params.lift, -30)\n"
		"\tself.tick_draws = pcall(bust.immediate.colour_quad, { 0, 0, 0 }, { 9, 0, 0 }, { 9, 9, 0 }, { 0, 9, 0 }, 1, 2, 3)\n"
		"end\n"
		"function M.draw(self, ctx)\n"
		"\tself.draws = (self.draws or 0) + 1\n"
		"\tself.sub_ok = type(ctx.sub) == 'number' and ctx.sub >= 0 and ctx.sub < 1 and ctx.tick ~= nil\n"
		"\tbust.immediate.screen_poly{ x = { 40, 80, 80, 40 }, y = { 30, 30, 60, 60 }, colour = { { 0, 255, 0 }, { 0, 255, 0 }, { 0, 255, 0 }, { 0, 255, 0 } }, depth = 1 }\n"
		"\tbust.immediate.colour_quad({ -50, 10, 0 }, { 50, 10, 0 }, { 50, 10, 80 }, { -50, 10, 80 }, 200, 0, 200)\n"
		"end\n"
		"function M.late_draw(self, ctx)\n"
		"\tself.lates = (self.lates or 0) + 1\n"
		"\tbust.immediate.screen_poly{ x = { 200, 240, 240, 200 }, y = { 30, 30, 60, 60 }, colour = { { 0, 0, 255 }, { 0, 0, 255 }, { 0, 0, 255 }, { 0, 0, 255 } }, depth = 1 }\n"
		"end\n"
		"return M\n", true);
	zip_write(&z, "build/test_mod_stage/mods/pack.zip");

	printf("test: the log\n");
	{
		u32 const before = bust_log_count();
		bust_infof("test: half a line, ");
		CHECK(bust_log_count() == before, "a line is kept when it ends");
		bust_errorf("its end is an %s\n", "error");
		bust_warnf("a warning\n\tand its second line\n");
		char line[BUST_LOG_LINE];
		int level = -1;
		CHECK(bust_log_count() == before + 3 && bust_log_get(before, line, sizeof line, &level) && !strcmp(line, "test: half a line, its end is an error")
			&& level == BUST_LOG_ERROR, "a line takes the heaviest level of the calls that wrote it (%s, %d)", line, level);
		CHECK(bust_log_get(before + 1, line, sizeof line, &level) && !strcmp(line, "a warning") && level == BUST_LOG_WARNING
			&& bust_log_get(before + 2, line, sizeof line, &level) && !strcmp(line, " and its second line") && level == BUST_LOG_WARNING,
			"a call's lines share its level, a continuation kept indented (%s)", line);
		for (int k = 0; k < BUST_LOG_LINES; k++) {
			bust_infof("filler %d\n", k);
		}
		CHECK(!bust_log_get(before, line, sizeof line, &level) && bust_log_get(bust_log_count() - 1, line, sizeof line, NULL), "the ring keeps the last %d", BUST_LOG_LINES);
	}

	printf("test: the archive\n");
	{
		static zipw bad;
		TXT(&bad, "ok.txt", "fine", false);
		TXT(&bad, "../outside.txt", "no", false);
		zip_write(&bad, "build/test_mod_stage/bad.zip");
		char err[300] = "", top[64];
		CHECK(bust_zip_read("build/test_mod_stage/bad.zip", never, NULL, top, sizeof top, err, sizeof err) == -1 && strstr(err, "outside"),
			"an entry leaving the directory refuses the archive (%s)", err);
		CHECK(bust_zip_read("build/test_mod_stage/mods/pack.zip", never, NULL, top, sizeof top, err, sizeof err) == 8 && !strcmp(top, "pack-1.0"),
			"eight files under one top directory (%s)", top);
	}
	bust_modfiles_reset();
	CHECK(bust_modfiles_count() == 1 && !strcmp(bust_modfiles_name(0), "Zipped"), "the zipped mod is a mod (%d)", bust_modfiles_count());
	bust_mod_info const *const in = bust_modfiles_info(0);
	CHECK(in && !strcmp(in->author, "A Modder") && !strcmp(in->license, "CC BY 4.0") && in->credit_count == 2
		&& !strcmp(in->credit[0].what, "Dancer model") && !strcmp(in->credit[0].who, "Somebody Else") && !strcmp(in->credit[1].license, "with permission"),
		"its author, licence and credits");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}

	printf("test: the mod's check, pack and install\n");
	{
		char const *const dir = bust_modfiles_dir(0);
		bust_mod_report rep;
		CHECK(bust_mod_check(dir, "scripts", &rep, count_errors, NULL) && rep.errors == 0 && rep.stages == 1 && rep.dancers == 1 && rep.files == 8
			&& rep.scripts == 1 && rep.other == 0 && !strcmp(rep.name, "Zipped"),
			"the mod checks clean: %d files, %d stages, %d dancers, %d scripts, %d unused, %d errors", rep.files, rep.stages, rep.dancers, rep.scripts, rep.other, rep.errors);
		/* a script calling the old flat tables or a name a table lacks: one warning each; the API's own names none */
		snprintf(p, sizeof p, "%s/stages/old_api.lua", dir);
		FILE *of = fopen(p, "w");
		if (of) {
			fputs("local S = bust.scene\nreturn { tick = function() bust.idiv(1, 2) bust.stage.clut_copy(0, 1, 0) bust.math.nope() bust.math.idiv(1, 2) S.quads(1) end }\n", of);
			fclose(of);
		}
		g_api_warnings = 0;
		bust_mod_check(dir, "scripts", &rep, count_api, NULL);
		CHECK(g_api_warnings == 3, "bust.idiv, bust.stage.clut_copy and bust.math.nope warn, bust.math.idiv and bust.scene do not (%d)", g_api_warnings);
		remove(p);
		int filled = -1;
		snprintf(p, sizeof p, "%s/tri.glb", dir);
		CHECK(bust_model_check(p, NULL, 0, NULL, NULL, &filled) && filled == 0, "its model reads as a dancer with no clip of its own (%d)", filled);
		char const rows[1][2][32] = { { "WAIT", "Nothing" } };
		g_errors = 0;
		CHECK(!bust_model_check(p, rows, 1, count_errors, NULL, NULL) && g_errors == 1, "a [clips] row naming an animation the model lacks is an error");
		/* packed again and installed elsewhere: the same seven files, a mod again */
		char err[300] = "", name[64] = "", top[64];
		CHECK(bust_mod_pack(dir, "build/test_mod_stage/repack.zip", err, sizeof err) == 8, "packed: eight files (%s)", err);
		CHECK(bust_zip_read("build/test_mod_stage/repack.zip", never, NULL, top, sizeof top, err, sizeof err) == 8 && !top[0], "the archive reads back, its files at its top");
		CHECK(bust_mod_install("build/test_mod_stage/repack.zip", "build/test_mod_stage/installed", name, sizeof name, err, sizeof err) && !strcmp(name, "repack.zip"),
			"installed into another mods' place (%s)", err);
		CHECK(!bust_mod_install("build/test_mod_stage/bad.zip", "build/test_mod_stage/installed", name, sizeof name, err, sizeof err), "an archive that is not a mod is not installed");
		/* without its behaviour's script the stage is an error */
		snprintf(p, sizeof p, "%s/stages/probe.lua", dir);
		remove(p);
		g_errors = 0;
		CHECK(bust_mod_check(dir, NULL, &rep, count_errors, NULL) && rep.errors == 1 && g_errors == 1, "a behaviour's missing script is the one error (%d)", rep.errors);
		remove("build/test_mod_stage/data/bust_a_groove/mods/pack.stamp");   /* unpacked whole again below */
		bust_modfiles_reset();
		CHECK(bust_modfiles_count() == 1, "the archive unpacks again");
	}

	printf("test: the authored chart\n");
	bust_assets *const as = bust_assets_open("build/test_mod_stage/nodisc");
	CHECK(as && bust_content_ensure_default(as), "the content loads with nothing");
	int ride = -1;
	for (int i = 0; i < bust_content_stage_count(); i++) {
		if (!strcmp(bust_stage_code(i), "RIDE")) {
			ride = i;
		}
	}
	bust_stage_def const *const sd = ride >= 0 ? bust_content_stage(ride) : NULL;
	CHECK(sd && sd->own, "the mod's stage is there (%d)", ride);
	if (!sd) {
		printf("%d failure(s)\n", failures); return 1;
	}
	(void)root; (void)p;
	bust_chart_def const *const ch = &bust_content_get()->chart[sd->chart], *const alt = &bust_content_get()->chart[sd->alt_chart];
	f64 const hz = bust_region_vblank_hz();
	CHECK(ch->beats == 40 && ch->start_tick == (int)(2.0 * hz + 0.5) && ch->total_ticks == (int)(40 * 0.4 * hz + 0.5),
		"150 bpm from 2 s in ticks: %d from %d (at %.4f Hz)", ch->total_ticks, ch->start_tick, hz);
	CHECK(ch->packed == 8 && ch->code_count == 3 && ch->codes[0] == 0x0108 && ch->codes[1] == 0x0204 && ch->codes[2] == 0x000c,
		"the sections as the stream's codes (%d: %04x %04x %04x)", ch->code_count, ch->codes[0], ch->codes[1], ch->codes[2]);
	CHECK(!strcmp(ch->names[0], "slow") && !strcmp(ch->names[2], "fast") && !ch->names[3][0], "their names");
	CHECK(!memcmp(ch, alt, sizeof *ch), "without an [alt_chart] the alternate chart is the same");
	CHECK(bust_chart_section_count(sd->chart) == 5 && bust_chart_section_start(sd->chart, 2) == 16 && bust_chart_section_beats(sd->chart, 4) == 8
		&& bust_chart_section_turn(sd->chart, 2) == 2 && bust_chart_section_turn(sd->chart, 4) == 0,
		"five sections with the tail (%d; the third from beat %d; the tail %d beats)", bust_chart_section_count(sd->chart),
		bust_chart_section_start(sd->chart, 2), bust_chart_section_beats(sd->chart, 4));

	printf("test: a round on it\n");
	int const tri = bust_roster_id("TRI");
	{
		bust_char_def const *const td = bust_content_character_id(tri);
		CHECK(td && !strcmp(td->author, "A Modder"), "the dancer's author is its mod's (%s)", td ? td->author : "?");
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start_free(&b, as, 7, tri, tri, 1);
	CHECK(b.stage == ride, "the dancer's stage (%d)", b.stage);
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	CHECK(bust_setup_load_round(&st, &b), "the round loads (%s)", st.load_error);
	CHECK(st.voice_count[0] == 1 && st.voice[0][0].cue_count == 1 && st.voice[0][0].cues[0].cue == 0x2001 && st.voice[0][0].cues[0].volume == 90
		&& st.voice[0][0].cues[0].rate == 11025, "the dancer's own sound is its voice bank (%d banks)", st.voice_count[0]);
	bust_stage_behaviours_init(&st, &b);
	CHECK(bust_stage_script_eval(0, "self.beats", 0) == 40 && bust_stage_script_eval(0, "self.count", 0) == 5
		&& bust_stage_script_eval(0, "self.third == 'fast'", 0) == 1 && bust_stage_script_eval(0, "self.third_at", 0) == 16
		&& bust_stage_script_eval(0, "self.bpm", 0) == 150, "bust.stage.chart(): %d beats, %d sections, %d bpm",
		(int)bust_stage_script_eval(0, "self.beats", 0), (int)bust_stage_script_eval(0, "self.count", 0), (int)bust_stage_script_eval(0, "self.bpm", 0));
	/* the round, tick by tick: the section the script sees is the one holding the beat last passed */
	int wrong = 0, seen[5] = { 0 }, fast_ticks = 0;
	for (int i = 0; i < 1100 && b.ctx.beat_counter < 40; i++) {
		bust_battle_tick(&b);
		bust_stage_behaviours_tick(&st, &b, r, 0);
		int const beat = b.ctx.beat_counter - 1;   /* the beat last passed (0-based), -1 before the first */
		int want = 0;
		for (int k = 1; k < 5; k++) {
			if (beat >= bust_chart_section_start(sd->chart, k)) {
				want = k;
			}
		}
		int const got = (int)bust_stage_script_eval(0, "self.section", 0) - 1, at = (int)bust_stage_script_eval(0, "self.beat", -1);
		if (b.phase != BUST_PHASE_PLAY) {
			continue;
		}
		if (got != want || at != (beat < 0 ? 0 : beat - bust_chart_section_start(sd->chart, want))) {
			wrong++;
		}
		if (got >= 0 && got < 5) {
			seen[got]++;
		}
		fast_ticks += (int)bust_stage_script_eval(0, "self.fast", 0);
	}
	CHECK(!wrong && seen[0] && seen[1] && seen[2] && seen[3] && seen[4], "the script's section and beat follow the chart (%d wrong; %d %d %d %d %d ticks)",
		wrong, seen[0], seen[1], seen[2], seen[3], seen[4]);
	CHECK(fast_ticks == seen[2] && fast_ticks > 0, "the section's name (%d ticks of 'fast')", fast_ticks);
	CHECK(bust_stage_script_eval(0, "self.bad", -1) == 0, "ctx.section indexes bust.stage.chart().sections, the turn is the section's");

	printf("test: the dancer offset\n");
	bust_setup_pose_dancers(&st, &b);
	CHECK(fabsf(sc.dancer_pos[0].x - ((f32)b.dancer[0].pos[0] + 10)) < 0.01f && fabsf(sc.dancer_pos[0].y - ((f32)b.dancer[0].pos[1] + 200)) < 0.01f
		&& fabsf(sc.dancer_pos[0].z - ((f32)b.dancer[0].pos[2] - 30)) < 0.01f && fabsf(sc.dancer_pos[1].y - (f32)b.dancer[1].pos[1]) < 0.01f,
		"player 1 drawn 200 up, player 2 where the battle has it (%.0f %.0f %.0f)", sc.dancer_pos[0].x, sc.dancer_pos[0].y, sc.dancer_pos[0].z);

	printf("test: a behaviour's draw hook\n");
	{
		/* the hook runs once a draw of the scene, between the ticks' hooks; what it draws with bust.immediate is in the
		 * frame; from tick the same call is an error */
		int const before = (int)bust_stage_script_eval(0, "self.draws or 0", -1);
		for (int k = 0; k < 3; k++) {
			bust_gfx_begin(r, 0);
			bust_scene_render(&sc, r);
			if (k == 2) {
				bust_stage_scripts_draw_late(&st, r);   /* the late draw, as the game makes it after the scene and the attacks */
			}
			bust_gfx_end(r);
		}
		u32 const *const px = bust_gfx_pixels(r);
		u32 const inside = px[45 * 512 + 60] & 0xffffff, out = px[45 * 512 + 20] & 0xffffff, late = px[45 * 512 + 220] & 0xffffff;
		CHECK(bust_stage_script_eval(0, "self.lates", -1) == 1 && late == 0x0000ff, "late_draw(self, ctx) runs in the late draw alone, its quad in the frame (%d calls, %06x)",
			(int)bust_stage_script_eval(0, "self.lates", -1), late);
		CHECK(before == 0 && bust_stage_script_eval(0, "self.draws", -1) == 3, "draw(self, ctx) is called once a draw (%d before, %d after three)",
			before, (int)bust_stage_script_eval(0, "self.draws", -1));
		CHECK(bust_stage_script_eval(0, "self.sub_ok", 0) == 1, "its ctx has the tick and the draw's place past it");
		CHECK(inside == 0x00ff00 && out != 0x00ff00, "bust.immediate.screen_poly's quad is in the frame (%06x inside, %06x beside)", inside, out);
		CHECK(bust_stage_script_eval(0, "self.tick_draws", 1) == 0, "outside a draw hook an immediate call is an error");
	}
	bust_setup_free(&st);
	bust_assets_close(as);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
