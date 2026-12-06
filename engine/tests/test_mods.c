/* test_mods.c — the cheats, handicaps and challenges (game/mods.h) and the page that sets them (app/option_page.h,
 * scripts/data/menus/cheats.bdat): the stock held at 2 or 0, the gauge started at the top level, kept from rising and capped, the
 * save's bytes, and the page's values, its unlock question and the unlock blocked once done. */
#include "../src/app/battle.h"
#include "../src/app/option_page.h"
#include "../src/app/page_values.h"
#include "../src/app/settings.h"
#include "../src/game/mods.h"
#include "../src/game/region.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static void check_rules(bust_data const *const d)
{
	static bust_battle_ctx c;
	bust_ctx_init(&c, d, NULL);
	bust_mods const m = { { BUST_MOD_ATTACKS_INFINITE, BUST_MOD_ATTACKS_NONE }, { 1, 0 }, { 0, 1 }, 0, 0, 0, BUST_FP_CURVE_STORY, 0, 0 };
	bust_mods_round_start(&c, &m, 0);
	CHECK(c.ps[0].energy == 2 && c.ps[1].energy == 0, "the stock at the start: %d %d", c.ps[0].energy, c.ps[1].energy);
	CHECK(c.ps[0].level == 6 && c.gauge[0] == d->level_thresh[6], "the player starts at the top level (%d)", c.ps[0].level);
	CHECK(c.ps[1].level == 0, "the CPU starts as usual (%d)", c.ps[1].level);

	/* a tick: the player spends an attack, the CPU scores; the stock comes back, the CPU's rise is undone */
	s32 before[2] = { c.gauge[0], c.gauge[1] };
	c.ps[0].energy = 1;
	c.gauge[1] += 0x5000;
	c.gauge[0] += 0x100;
	bust_mods_after_rules(&c, &m, 0, before);
	CHECK(c.ps[0].energy == 2, "infinite attacks: the stock stays 2 (%d)", c.ps[0].energy);
	CHECK(c.gauge[1] == before[1], "a frozen gauge does not rise (%d -> %d)", before[1], c.gauge[1]);
	CHECK(c.gauge[0] == before[0] + 0x100, "the player's gauge still rises");
	before[1] = c.gauge[1];
	c.gauge[1] -= 0x10;   /* a miss: held too (a fall at the top level could never be won back) */
	bust_mods_after_rules(&c, &m, 0, before);
	CHECK(c.gauge[1] == before[1], "a frozen gauge does not fall either (%d -> %d)", before[1], c.gauge[1]);

	/* the human on side 1: the sides follow the human, not the player number */
	bust_ctx_init(&c, d, NULL);
	bust_mods_round_start(&c, &m, 1);
	CHECK(c.ps[1].energy == 2 && c.ps[0].energy == 0 && c.ps[1].level == 6, "the human as player 2: %d %d %d", c.ps[1].energy,
		c.ps[0].energy, c.ps[1].level);

	/* the limit caps both */
	bust_mods const lim = { { 0, 0 }, { 1, 1 }, { 0, 0 }, 3, 0, 0, BUST_FP_CURVE_STORY, 0, 0 };
	bust_ctx_init(&c, d, NULL);
	bust_mods_round_start(&c, &lim, 0);
	CHECK(c.ps[0].level == 3 && c.ps[1].level == 3, "the limit holds the top start at level 3: %d %d", c.ps[0].level, c.ps[1].level);
	s32 const b2[2] = { c.gauge[0], c.gauge[1] };
	c.gauge[0] += 0x10000;
	bust_mods_after_rules(&c, &lim, 0, b2);
	CHECK(c.ps[0].level == 3 && c.gauge[0] == d->level_thresh[3], "the limit caps a rise (%d)", c.ps[0].level);
}

static void check_names_and_save(void)
{
	bust_mods m;
	bust_mods_default(&m);
	CHECK(!bust_mods_any(&m), "the defaults change nothing");
	CHECK(bust_mods_set(&m, "cpu_attacks", BUST_MOD_ATTACKS_INFINITE) && m.attacks[1] == BUST_MOD_ATTACKS_INFINITE, "cpu_attacks");
	CHECK(bust_mods_set(&m, "player_growth", 1) && m.frozen[0] == 1, "player_growth");
	CHECK(bust_mods_set(&m, "limit", 6) && !bust_mods_set(&m, "limit", 7) && !bust_mods_set(&m, "nonsense", 0), "the ranges");
	CHECK(bust_mods_count("player_attacks") == 3 && bust_mods_count("cpu_start") == 2 && bust_mods_count("limit") == 7, "the counts");
	u8 b[8];
	bust_mods_pack(&m, b);
	bust_mods back;
	bust_mods_unpack(&back, b);
	CHECK(!memcmp(&back, &m, sizeof m), "the save's bytes round-trip");
	u8 const blank[8] = { 0 };
	bust_mods_unpack(&back, blank);
	CHECK(!bust_mods_any(&back), "an older save (no marker) reads as no mods");
}

static int row_of(bust_option_page const *const pg, char const *const label)
{
	for (int i = 0; i < pg->count; i++) {
		if (!strcmp(pg->rows[i].label, label)) {
			return i;
		}
	}
	return -1;
}

static void check_page(void)
{
	bust_mods m;
	bust_records rec;
	memset(&m, 0, sizeof m);
	memset(&rec, 0, sizeof rec);
	static bust_option_page pg;
	CHECK(bust_option_page_open(&pg, "cheats", &m, &rec), "the CHEATS page opens");
	if (!pg.open) {
		return;
	}
	int const unlock = row_of(&pg, "UNLOCK ALL DANCERS & STAGES"), patk = row_of(&pg, "PLAYER ATTACKS"), lim = row_of(&pg, "LIMIT (BOTH)");
	CHECK(unlock >= 0 && patk >= 0 && lim >= 0, "the rows: %d %d %d", unlock, patk, lim);
	CHECK(pg.cursor == unlock, "the cursor starts on the first selectable row (%d)", pg.cursor);
	CHECK(!pg.rows[row_of(&pg, "ATTACKS")].enabled, "a heading is not selectable");
	CHECK(pg.count > 0 && strcmp(pg.rows[pg.count - 1].action, "back"), "no BACK row (the bottom bar's button is the page's BACK)");

	/* down skips the heading */
	bust_option_page_input(&pg, BUST_PAD_DOWN, NULL, 0);
	CHECK(pg.cursor == patk, "down skips the heading to PLAYER ATTACKS (%d)", pg.cursor);
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	CHECK(m.attacks[0] == BUST_MOD_ATTACKS_INFINITE && pg.changed, "right steps to INFINITE");
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	CHECK(m.attacks[0] == BUST_MOD_ATTACKS_NORMAL, "the values loop round");
	bust_option_page_input(&pg, BUST_PAD_LEFT, NULL, 0);
	CHECK(m.attacks[0] == BUST_MOD_ATTACKS_NONE, "left steps back round to NONE");
	pg.cursor = lim;
	bust_option_page_input(&pg, BUST_PAD_LEFT, NULL, 0);
	CHECK(m.limit == 6, "the limit loops back from NONE to 6 (%d)", m.limit);

	/* the unlock asks first: NO keeps the record, YES unlocks and the row is blocked */
	pg.cursor = unlock;
	bust_option_page_input(&pg, BUST_PAD_CROSS, NULL, 0);
	CHECK(pg.asking && pg.sub == 0, "the unlock asks, NO first");
	bust_option_page_input(&pg, BUST_PAD_CROSS, NULL, 0);
	CHECK(!pg.asking && !rec.unlock5, "NO keeps everything locked");
	bust_option_page_input(&pg, BUST_PAD_CROSS, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_DOWN, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_CROSS, NULL, 0);
	CHECK(rec.clear_a && rec.clear_b && rec.unlock5 && rec.unlock3 && rec.cleared[0] && rec.cleared[13], "YES unlocks the dancers, the stages and the Dance View");
	CHECK(bust_option_page_all_unlocked(&rec) && !pg.rows[unlock].enabled && pg.cursor != unlock, "the unlock is then blocked");

	bust_option_page_input(&pg, BUST_PAD_BACK, NULL, 0);
	CHECK(!pg.open, "Circle closes the page");
}

/* The GAME page (scripts/data/menus/game.bdat): DIFFICULTY and PROMPTS step the shared settings, STAGE ORDER and CPU CURVE the
 * slot's mods. */
static void check_game_page(void)
{
	bust_mods m;
	bust_records rec;
	bust_mods_default(&m);
	memset(&rec, 0, sizeof rec);
	bust_settings *const st = bust_settings_create();
	bust_settings_set_difficulty(st, 1);
	bust_settings_set_show_prompt(st, 1);
	bust_page_values_set_settings(st);
	static bust_option_page pg;
	CHECK(bust_option_page_open(&pg, "game", &m, &rec), "the GAME page opens");
	if (!pg.open) {
		bust_settings_destroy(st); return;
	}
	int const diff = row_of(&pg, "DIFFICULTY"), order = row_of(&pg, "STAGE ORDER");
	CHECK(diff >= 0 && order >= 0 && row_of(&pg, "CPU CURVE") < 0 && pg.cursor == diff, "STORY's rows, the cursor on DIFFICULTY (%d)", pg.cursor);
	CHECK(pg.tab_count == 4 && !strcmp(pg.tabs[0], "STORY"), "four tabs, STORY first (%d)", pg.tab_count);
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	CHECK(bust_settings_difficulty(st) == 2 && pg.changed, "right: NORMAL -> HARD in the settings");
	pg.cursor = order;
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	CHECK(m.stage_order == BUST_STAGE_ORDER_WEIGHTED, "STAGE ORDER: ORIGINAL -> WEIGHTED");
	bust_option_page_input(&pg, BUST_PAD_R1, NULL, 0);
	CHECK(pg.tab == 1 && row_of(&pg, "DIFFICULTY") < 0, "R1 opens FREE PLAY");
	pg.cursor = row_of(&pg, "CPU CURVE");
	bust_option_page_input(&pg, BUST_PAD_LEFT, NULL, 0);
	CHECK(m.free_play_curve == BUST_FP_CURVE_OFF, "CPU CURVE: STORY CURVE -> OFF (%d)", m.free_play_curve);
	bust_option_page_input(&pg, BUST_PAD_L1, NULL, 0);
	bust_option_page_input(&pg, BUST_PAD_L1, NULL, 0);
	CHECK(pg.tab == 3 && pg.cursor == row_of(&pg, "PRESS TIMING"), "L1 wraps from the first tab to the last (%d)", pg.tab);
	CHECK(row_of(&pg, "RESET TO DEFAULTS") == pg.count - 1, "the reset is under every tab");
	pg.cursor = row_of(&pg, "PROMPTS");
	bust_option_page_input(&pg, BUST_PAD_RIGHT, NULL, 0);
	CHECK(!bust_settings_show_prompt(st), "PROMPTS: ON -> OFF");
	CHECK(!bust_mods_any(&m), "and the battle's rules see no cheat");
	bust_page_values_set_settings(NULL);
	bust_settings_destroy(st);
}

/* A real battle: the mods apply at the first play tick against the CPU, and not between two humans. */
static void check_battle(bust_assets *const as)
{
	bust_mods const m = { { BUST_MOD_ATTACKS_NONE, BUST_MOD_ATTACKS_INFINITE }, { 0, 1 }, { 0, 0 }, 0, 0, 0, BUST_FP_CURVE_STORY, 0, 0 };
	bust_battle_set_mods(&m);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 2, 1, 2);
	for (int t = 0; t < 400 && !b.mods_started; t++) {
		bust_battle_tick(&b);
	}
	int const cpu = 1 - b.human;
	CHECK(b.mods_started, "the ladder battle applies the mods");
	CHECK(b.ctx.ps[b.human].energy == 0 && b.ctx.ps[cpu].energy == 2 && b.ctx.ps[cpu].level == 6,
		"the human's stock 0, the CPU's 2 at the top level: %d %d %d", b.ctx.ps[b.human].energy, b.ctx.ps[cpu].energy, b.ctx.ps[cpu].level);
	static bust_battle_state v;
	bust_battle_start_versus(&v, as, 7, 2, 3, 0, 0, 2);
	for (int t = 0; t < 400; t++) {
		bust_battle_tick(&v);
	}
	CHECK(!v.mods_started && v.ctx.ps[0].energy == 2 && v.ctx.ps[1].energy == 2, "versus keeps the original's rules");
	bust_battle_set_mods(NULL);
}

/* The 1P mode's level skip (mode13_skip_check 0x80021390): L2 held with Select pressed wins the round once every dancer is
 * cleared, and only then; the pad word carries the two bits; the keyboard's default L2 is 1. */
static void check_skip(bust_assets *const as)
{
	CHECK(bust_pad_to_psx(BUST_PAD_L2 | BUST_PAD_SELECT) == (BUST_PSX_L2 | BUST_PSX_SELECT), "the pad word carries L2 and Select");
	bust_input_map map;
	bust_input_map_default(&map);
	CHECK(bust_input_map_has(&map, BUST_ACTION_L2, '1') && bust_input_map_has(&map, BUST_ACTION_SELECT, BUST_KEY_TAB), "1 is L2 and Tab Select by default");

	bust_records rec;
	memset(&rec, 0, sizeof rec);
	bust_battle_set_records(&rec);
	for (int pass = 0; pass < 2; pass++) {
		if (pass) {
			for (int i = 0; i < BUST_ROSTER_DISC; i++) {
				rec.cleared[i] = 1;
			}
		}
		static bust_battle_state b;
		bust_battle_start(&b, as, 7, 2, 1, 2);
		for (int t = 0; t < 300; t++) {
			bust_battle_tick(&b);   /* into the play */
		}
		int const cursor = b.ladder.cursor;
		b.pad_held = BUST_PAD_L2;
		bust_battle_tick(&b);
		b.pad_held = BUST_PAD_L2 | BUST_PAD_SELECT;
		bust_battle_tick(&b);
		b.pad_held = 0;
		bust_battle_tick(&b);
		if (!pass) {
			CHECK(b.phase == BUST_PHASE_PLAY, "no skip before every dancer is cleared (phase %d)", b.phase);
		} else {
			CHECK(b.phase == BUST_PHASE_DONE && b.result == BUST_ROUND_NEXT && b.ladder.cursor == cursor + 1 &&
				(b.ctx.ps[b.human].flags & BUST_PF_AHEAD), "L2 + Select wins the round (phase %d, result %d, cursor %d -> %d)", b.phase,
				b.result, cursor, b.ladder.cursor);
		}
	}
	static bust_battle_state b;   /* Select alone does nothing */
	bust_battle_start(&b, as, 7, 2, 1, 2);
	for (int t = 0; t < 300; t++) {
		bust_battle_tick(&b);
	}
	b.pad_held = BUST_PAD_SELECT;
	bust_battle_tick(&b);
	CHECK(b.phase == BUST_PHASE_PLAY, "Select without L2 does not skip");
	bust_battle_set_records(NULL);
}

int main(int const argc, char **const argv)
{
	bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!ca || !bust_content_ensure_default(ca)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	check_names_and_save();
	check_page();
	check_game_page();
	bust_exe exe;
	blob eb;
	if (bust_test_exe_load(&exe, &eb, argc > 1 ? argv[1] : NULL)) {
		static bust_data d;
		CHECK(bust_data_load(&d, &exe), "tables load");
		check_rules(&d);
		check_battle(ca);
		check_skip(ca);
		{   /* scripts/data/menus/help.bdat: a row's text, a screen's "*", nothing for an unknown screen */
			char t[512];
			CHECK(bust_script_help("page:game", "STAGE ORDER", t, (int)sizeof t) && strstr(t, "WEIGHTED"), "help: GAME's STAGE ORDER");
			CHECK(bust_script_help("controls", "NO SUCH ROW", t, (int)sizeof t) && strstr(t, "new key"), "help: a row without its own text takes the screen's *");
			CHECK(bust_script_help("controls", "UP", t, (int)sizeof t) && strstr(t, "Up"), "help: UP has its own");
			CHECK(bust_script_help("main", "ladder", t, (int)sizeof t), "help: the main menu by action");
			CHECK(!bust_script_help("nowhere", "X", t, (int)sizeof t), "help: none for an unknown screen");
			char const *const every[] = { "GRAPHICS TYPE", "FRAME RATE", "MENU LETTERING", "LANGUAGE", "SHOW SCORE", NULL };
			for (int k = 0; every[k]; k++) {
				CHECK(bust_script_help("system", every[k], t, (int)sizeof t) && strcmp(t, "A system setting of this port."),
					"help: SYSTEM's %s has its own text", every[k]);
			}
		}
		{   /* scripts/data/story_order.bdat through the content runtime */
			f32 place[BUST_ROSTER_MAX] = { 0 }, spread = -1, weight = -1;
			CHECK(bust_script_story_order(place, &spread, &weight) && spread == 3.0f && weight == 3.0f && place[1] == 10.25f
				&& place[11] == 12.0f, "story_order.bdat: spread %.2f, custom weight %.2f, STRI %.2f, ROBO %.2f", spread, weight,
				place[1], place[11]);
		}
		{   /* scripts/assets/art: the set's own key, intl's for a key the set lacks, `none` */
			char ar[64];
			u32 e[16];
			CHECK(bust_art_entries("vs_stage", ar, sizeof ar, e, 16) == 11 && e[0] == 23 && !strcmp(ar, "DFS1/ST_SEL.BPE"), "art: intl's vs_stage");
			bust_region_set(BUST_REGION_JA);
			CHECK(bust_art_entries("vs_stage", ar, sizeof ar, e, 16) == 11 && e[0] == 20, "art: ja's own vs_stage");
			CHECK(bust_art_entries("title", ar, sizeof ar, e, 16) == 2 && e[1] == 1, "art: ja reads intl's title");
			CHECK(bust_art_entries("option_labels", ar, sizeof ar, e, 16) == 0, "art: ja's option_labels is none");
			bust_region_set(BUST_REGION_PAL);
			int cut[5];
			CHECK(bust_art_ints("icon_logo_cut", cut, 5) == 5 && cut[0] == 4 && cut[4] == 28, "art: the icon's cut");
		}
	} else {
		printf("no SCES_013.13; the rules' checks are skipped\n");
	}
	{   /* the goofs: BROKEN MODE is a setting with its own save bytes, and not a game change */
		bust_mods g;
		memset(&g, 0, sizeof g);
		CHECK(bust_mods_count("broken") == 2 && bust_mods_set(&g, "broken", 1) && bust_mods_get(&g, "broken") == 1, "BROKEN MODE is a setting");
		CHECK(!bust_mods_any(&g), "BROKEN MODE does not count as a cheat");
		{ bust_mods sa = g; sa.self_attack = 1; CHECK(bust_mods_any(&sa), "SELF ATTACK changes the game"); }
		CHECK(bust_mods_set(&g, "self_attack", 1), "SELF ATTACK is a setting");
		u8 b8[8], b2[4];
		bust_mods_pack(&g, b8);
		bust_mods_pack_goofs(&g, b2);
		bust_mods back;
		bust_mods_unpack(&back, b8);
		bust_mods_unpack_goofs(&back, b2);
		CHECK(back.broken == 1 && back.self_attack == 1 && back.giant == 0, "the goofs round-trip the save");
		{   /* GIANT shares SELF ATTACK's byte (bit 1), each kept apart; a setting, not a cheat */
			bust_mods gi;
			bust_mods_default(&gi);
			CHECK(bust_mods_count("giant") == 2 && bust_mods_set(&gi, "giant", 1) && bust_mods_get(&gi, "giant") == 1 && !bust_mods_any(&gi), "GIANT is a setting and not a cheat");
			u8 gb[4];
			bust_mods_pack_goofs(&gi, gb);
			bust_mods gback;
			bust_mods_default(&gback);
			bust_mods_unpack_goofs(&gback, gb);
			CHECK(gback.giant == 1 && gback.self_attack == 0 && gback.broken == 0, "GIANT round-trips the save alone");
			gi.self_attack = 1;
			bust_mods_pack_goofs(&gi, gb);
			bust_mods_unpack_goofs(&gback, gb);
			CHECK(gback.giant == 1 && gback.self_attack == 1, "and beside SELF ATTACK");
		}
		CHECK(back.free_play_curve == BUST_FP_CURVE_OFF, "Free Play's curve round-trips (OFF, the memset's)");
		{ bust_mods c; bust_mods_default(&c); CHECK(bust_mods_set(&c, "free_play_curve", BUST_FP_CURVE_PAST) && !bust_mods_any(&c), "the curve is a setting, not a cheat"); }
		bust_mods_set(&g, "free_play_curve", BUST_FP_CURVE_PAST);
		bust_mods_pack_goofs(&g, b2);
		bust_mods_unpack_goofs(&back, b2);
		CHECK(back.free_play_curve == BUST_FP_CURVE_PAST, "PAST SCORES round-trips");
		u8 const none[4] = { 0, 1, 1, 0 };
		bust_mods_unpack_goofs(&back, none);
		CHECK(back.broken == 0, "a block without the goofs' marker leaves it off");
		CHECK(back.free_play_curve == BUST_FP_CURVE_STORY, "a block written before the curve gets STORY CURVE");
	}
	if (failures) {
		printf("%d failure(s)\nFAILURES\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
