/* test_region.c — the edition and the PAL -> NTSC-U address translation (game/region.h, .claude/docs/decomp/ntsc.md).
 *
 * Without a disc: the translation of addresses read off the NTSC-U binary by hand, the inverse, the slot / stage
 * overlays' shift, a mode overlay's table and BSS, the regional clock. With an NTSC-U disc tree in BUST_NTSC_DISC: the
 * edition is detected, and the EXE's tables read through the PAL addresses come out as the NTSC-U values. The Japanese
 * edition (.claude/docs/engine/REGIONS.md "The Japanese edition"): its paths, overlay bases, anchors and native pointers; with its
 * tree in BUST_JA_DISC, detection and the charts through PAL addresses. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/battle.h"
#include "../src/app/icons.h"
#include "../src/extract/extract.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/format/lang.h"
#include "../src/format/xa.h"
#include "../src/game/beat.h"
#include "../src/game/exe.h"
#include "../src/game/frontend.h"
#include "../src/game/region.h"
#include "../src/game/tables.h"
#include "../src/game/vs_intro.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	printf("test: the edition and its addresses\n");
	bust_region_set(BUST_REGION_PAL);
	CHECK(bust_ra(0x80068752u) == 0x80068752u, "PAL addresses are their own");
	CHECK(bust_region_hz() == 50, "PAL's nominal rate 50");
	f64 const pal_hz = BUST_TICKS_PER_SECOND;
	CHECK(pal_hz > 49.7467 && pal_hz < 49.7469, "PAL ticks at the console's vblank, 49.7468 a second (got %.5f)", pal_hz);

	/* the edition records (region.h bust_edition): the values the callers tested the region for */
	for (int r = 0; r < BUST_REGION_COUNT; r++) {
		bust_region_set((bust_region)r);
		bust_edition const *const ed = bust_edition_get();
		bool const ja = r == BUST_REGION_JA;
		CHECK(bust_art_ja() == ja && ed->lang_tables == !ja, "%s: art set and language tables", bust_region_name((bust_region)r));
		CHECK(ed->logos == (ja ? 4 : 5) && ed->option_page0_rows == (ja ? 3 : 4), "%s: logos and option page 0 rows", bust_region_name((bust_region)r));
		CHECK(ed->menu_song == (ja ? 0x1c : 0x1e) && ed->select_song == (ja ? 0x1d : 0x1f), "%s: the menu / select songs", bust_region_name((bust_region)r));
		CHECK(ed->confirm_circle == ja && ed->late_move_armed == !ja, "%s: confirm button and the late move's arming", bust_region_name((bust_region)r));
		CHECK(ed->credits_tick_div == (ja ? 2 : 1) && (!ja || ed->miss_x == 108), "%s: credits speed and MISS x", bust_region_name((bust_region)r));
	}
	bust_region_set(BUST_REGION_PAL);

	bust_region_set(BUST_REGION_NTSC_U);
	/* globals and tables (.claude/docs/decomp/ntsc.md "Address map"; decomp/map_ntsc/globals.tsv) */
	static u32 const pairs[][2] = {
		{ 0x80068752u, 0x800686fau },   /* stage_id */
		{ 0x80051530u, 0x800513dcu },   /* the chart pointer table */
		{ 0x80056754u, 0x80056700u },   /* the move records */
		{ 0x80077540u, 0x800774e8u },   /* frame_dt */
		{ 0x80051c48u, 0x80051af4u },   /* the mode table */
		{ 0x80061498u, 0x80061440u },   /* language */
		{ 0x80051b00u, 0x800519acu },   /* the camera's solo timeline */
		{ 0x800ae7fcu, 0x800ae6e4u },   /* the card dialog's atlas record (ui_draw_frame's lui / addiu) */
		{ 0x8002ad70u, 0x8002aca0u },   /* scene_lights_set */
		{ 0x80054558u, 0x80054404u },   /* the font glyph tables */
		{ 0x801e182cu, 0x801e17b4u },   /* a stage overlay's code: -0x78 */
		{ 0x801da7e4u, 0x801da76cu },   /* the slot overlay (A1): -0x78 */
	};
	for (size_t i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
		CHECK(bust_ra(pairs[i][0]) == pairs[i][1], "0x%08x -> 0x%08x (got 0x%08x)", pairs[i][0], pairs[i][1], bust_ra(pairs[i][0]));
		CHECK(bust_ra_pal(pairs[i][1]) == pairs[i][0], "0x%08x <- 0x%08x (got 0x%08x)", pairs[i][0], pairs[i][1], bust_ra_pal(pairs[i][1]));
	}
	CHECK(bust_ra(0x80001000u) == 0x80001000u && bust_ra(0x80200000u) == 0x80200000u, "constants outside the image unchanged");
	CHECK(bust_region_mode_overlay_base() == 0x8009cc50u, "the mode overlays install at 0x8009cc50");
	CHECK(bust_ra_ovl(BUST_OVL_ENDING, 0x8009e71cu) == 0x8009e9c8u, "ENDING's credits table");
	CHECK(bust_ra_ovl(BUST_OVL_ENDING, 0x80193168u) == 0x8019357cu, "ENDING's BSS moves with its image end");
	CHECK(bust_ra_ovl(BUST_OVL_ADVER, 0x800a3570u) == 0x800a3494u, "ADVER's option update (a changed function's entry)");
	CHECK(bust_ra_ovl_pal(BUST_OVL_ENDING, 0x8009e9c8u) == 0x8009e71cu, "ENDING's inverse");
	CHECK(bust_region_hz() == 60, "NTSC-U's nominal rate 60");
	f64 const ntsc_hz = BUST_TICKS_PER_SECOND;
	CHECK(ntsc_hz > 59.8172 && ntsc_hz < 59.8174, "NTSC-U ticks at the console's vblank, 59.8173 a second (got %.5f)", ntsc_hz);
	/* the two editions' charts span the same song time at these rates: NTSC M / PAL M is 1.2024..1.2026 for all 24 */
	CHECK(ntsc_hz / pal_hz > 1.2023 && ntsc_hz / pal_hz < 1.2027, "the vblank ratio is the charts' (%.5f)", ntsc_hz / pal_hz);
	CHECK(BUST_BY_REGION(0x2e9, 0x37f) == 0x37f, "BUST_BY_REGION picks NTSC-U's");
	/* INTRO POSES: 0x1db vblanks of the chosen edition, in this disc's ticks (the ready clip's lead) */
	bust_battle_set_intro_poses(BUST_INTRO_POSES_PAL);
	CHECK(bust_battle_intro_ticks(0x1db) == 571, "PAL poses on NTSC-U: 9.55 s = 571 ticks (got %d)", bust_battle_intro_ticks(0x1db));
	bust_battle_set_intro_poses(BUST_INTRO_POSES_NTSC);
	CHECK(bust_battle_intro_ticks(0x1db) == 0x1db, "NTSC poses on NTSC-U: 0x1db");
	bust_region_set(BUST_REGION_PAL);
	CHECK(bust_battle_intro_ticks(0x1db) == 395, "NTSC poses on PAL: 7.94 s = 395 ticks (got %d)", bust_battle_intro_ticks(0x1db));
	bust_battle_set_intro_poses(-1);
	CHECK(bust_battle_intro_ticks(0x1db) == 0x1db, "unset: the disc's own");
	bust_region_set(BUST_REGION_NTSC_U);
	/* one 2D layout for both editions (scripts/data/layout, .claude/docs/engine/LAYOUT.md): PAL's, on NTSC-U too */
	CHECK(BUST_FE_SEL_PITCH == 21 && bust_vs_cell_y(0) == 49 && bust_vs_cell_y(7) == 91, "NTSC-U lays out as PAL (pitch %d, rows %d / %d)",
		BUST_FE_SEL_PITCH, bust_vs_cell_y(0), bust_vs_cell_y(7));
	CHECK(bust_region_has_lang(0) && bust_region_has_lang(1) && bust_region_has_lang(3) && bust_region_has_lang(4)
		&& !bust_region_has_lang(5), "NTSC-U carries all five languages");

	char const *const disc = getenv("BUST_NTSC_DISC");
	if (disc && *disc) {
		bust_assets *const a = bust_assets_open(disc);
		CHECK(a && bust_region_get() == BUST_REGION_NTSC_U, "the NTSC-U disc is detected");
		bust_exe e;
		CHECK(a && bust_exe_open(&e, a), "SCUS_942.63 opens");
		if (a && e.data) {
			u32 const chart = bust_exe_ptr(&e, 0x80051530u + 4u * 2u);   /* stage 2's chart, read through PAL addresses */
			CHECK(bust_exe_s16(&e, chart) == 625 && bust_exe_s16(&e, chart + 2) == 7896 && bust_exe_s16(&e, chart + 4) == 264,
				"stage 2's chart: start 625, span 7896, 264 beats (got %d %d %d)", bust_exe_s16(&e, chart),
				bust_exe_s16(&e, chart + 2), bust_exe_s16(&e, chart + 4));
			CHECK(bust_exe_u16(&e, 0x80051b00u) == 113 && bust_exe_u16(&e, 0x80051b02u) == 120, "the camera timeline starts 113, 120");
			bust_data d;
			CHECK(bust_data_load(&d, &e), "the rules' tables load");
			bust_data_free(&d);
		}
		/* the save's icon: three frames, the second PAL's one (with the PAL tree in argv[1]) */
		CHECK(bust_icon_save_frames(a) == 3, "NTSC-U's save header has three frames (got %d)", bust_icon_save_frames(a));
		bust_icon_image f1;
		bool const have = bust_icon_save_frame(a, 1, &f1);
		CHECK(have, "NTSC-U's frame 1 reads");
		/* the logos and the title are 240 lines; the last logo (NTSC-U's own panel) is 8 bpp */
		bust_archive *const ml = bust_assets_archive(a, "DFS1/M_LOGO.BPE"), *const ti = bust_assets_archive(a, "DFS1/TITLE.DFS");
		bust_texture t;
		CHECK(ml && bust_archive_texture(ml, 0, &t) && t.w == 256 && t.h == 240, "NTSC-U's first logo half is 256 x 240");
		if (ml && bust_archive_texture(ml, 8, &t)) {
			CHECK(t.w == 256 && t.h == 240, "the last logo's half is 256 x 240 (got %u x %u)", t.w, t.h);
		} else {
			CHECK(false, "the last logo's half decodes");
		}
		CHECK(ti && bust_archive_texture(ti, 0, &t) && t.w == 256 && t.h == 240, "NTSC-U's title half is 256 x 240");
		bust_assets_close(a);
		bust_assets *const pa = argc > 1 && argv[1][0] ? bust_assets_open(argv[1]) : NULL;
		if (pa && bust_region_get() == BUST_REGION_PAL) {
			bust_icon_image p0;
			CHECK(bust_icon_save_frames(pa) == 1 && bust_icon_save_frame(pa, 0, &p0), "PAL's save header has one frame");
			CHECK(have && p0.rgba && !memcmp(p0.rgba, f1.rgba, 16 * 16 * 4), "NTSC-U's frame 1 is PAL's frame 0");
			bust_free(p0.rgba);
		}
		bust_assets_close(pa);
		bust_free(f1.rgba);
		bust_region_set(BUST_REGION_NTSC_U);
	} else {
		printf("  (no BUST_NTSC_DISC: the disc checks skipped)\n");
	}
	/* the Japanese edition */
	bust_region_set(BUST_REGION_JA);
	CHECK(bust_region_is_ntsc() && bust_region_hz() == 60 && bust_region_has_lang(0) && !bust_region_has_lang(4),
		"JA is a 60 Hz edition with one language");
	{
		char buf[64];
		CHECK(!strcmp(bust_lang_path(buf, sizeof buf, "PLAYER1E/P_FRIEA1.DFS"), "PLAYER1/P_FRIEA1.DFS"), "JA: PLAYER1E -> PLAYER1");
		CHECK(!strcmp(bust_lang_path(buf, sizeof buf, "DFS1/G_COMM_E.DFS"), "DFS1/G_COMMON.DFS"), "JA: G_COMM_E -> G_COMMON");
		CHECK(!strcmp(bust_lang_path(buf, sizeof buf, "stage/ST_FRIE.DFS"), "STAGE/ST_FRIE.DFS"), "JA: the EXE's lower-case paths");
	}
	CHECK(bust_ra(0x801e1828u) == 0x801dcdf8u && bust_ra(0x801da7f0u) == 0x801d5888u, "JA's stage and slot overlay bases");
	/* player 2's slot: PAL 0x801de00c is the second entry of the EXE's table at 0x80010d24 (0x801d9340), and an address in
	 * it moves as its first-slot copy does, plus the edition's spacing; the inverse comes back */
	CHECK(bust_ra(0x801de00cu) == 0x801d9340u, "JA's second slot base (got 0x%08x)", bust_ra(0x801de00cu));
	CHECK(bust_ra(0x801da7f0u + 0x100u + 0x381cu) == bust_ra(0x801da7f0u + 0x100u) + 0x3ab8u, "JA: an address in player 2's slot");
	CHECK(bust_ra_pal(0x801d9340u) == 0x801de00cu && bust_ra_pal(bust_ra(0x801de10cu)) == 0x801de10cu, "JA: the second slot's inverse (got 0x%08x)",
		bust_ra_pal(0x801d9340u));
	CHECK(bust_region_mode_overlay_base() == 0x80098758u, "JA's mode overlay base");
	CHECK(bust_ra(0x8004d198u) == 0x80049adcu && bust_ra(0x80051530u) == 0x8004d980u, "JA anchors: MoveImage, the chart table");
	CHECK(bust_ra(bust_ra_pal(0x80011914u)) == 0x80011914u, "a JA pointer the inverse lacks comes back unchanged (got 0x%08x)",
		bust_ra(bust_ra_pal(0x80011914u)));
	char const *const jdisc = getenv("BUST_JA_DISC");
	if (jdisc && *jdisc) {
		bust_assets *const a = bust_assets_open(jdisc);
		CHECK(a && bust_region_get() == BUST_REGION_JA, "the Japanese disc is detected");
		bust_exe e;
		if (a && bust_exe_open(&e, a)) {
			u32 const c2 = bust_exe_ptr(&e, 0x80051530u + 4u * 2u), c1 = bust_exe_ptr(&e, 0x80051530u + 4u);
			CHECK(bust_exe_s16(&e, c2) == 625 && bust_exe_s16(&e, c2 + 2) == 7896, "JA stage 2's chart is NTSC-U's");
			CHECK(bust_exe_s16(&e, c1) == 920, "JA stage 1's chart starts at 920 (got %d)", bust_exe_s16(&e, c1));
			bust_xa_song songs[BUST_XA_SONGS];
			int const n = bust_content_read_songs(&e, songs, BUST_XA_SONGS);
			CHECK(n == 32 && songs[1].duration == 129 && songs[10].duration == 164 && songs[30].duration == 10 && songs[31].file == 3
				&& songs[31].channel == 7, "JA's songs from its EXE (0x800553f4): 32, its own lengths (%d, song 1 %d s)", n,
				n > 1 ? songs[1].duration : -1);
		} else {
			CHECK(false, "SLPS_012.32 opens");
		}
		bust_assets_close(a);
	} else {
		printf("  (no BUST_JA_DISC: the Japanese disc checks skipped)\n");
	}
	bust_region_set(BUST_REGION_PAL);
	CHECK(bust_xa_song_of(39) && bust_xa_song_of(1)->duration == 130, "PAL's songs: 40");
	{   /* a content table replaces the built-in one, NULL brings it back */
		bust_xa_song const two[2] = { { 0, 0, 7 }, { 0, 1, 9 } };
		bust_xa_set_songs(two, 2);
		CHECK(bust_xa_song_of(1) && bust_xa_song_of(1)->duration == 9 && !bust_xa_song_of(2), "the content's songs");
		bust_xa_set_songs(NULL, 0);
		CHECK(bust_xa_song_of(39) && bust_xa_song_of(1)->duration == 130, "the built-in songs again");
	}

	/* The serial a disc boots (bust_region_from_system_cnf): only a BOOT line naming one edition's executable exactly */
	{
		static struct { char const *cnf; int want; } const cases[] = {
			{ "BOOT = cdrom:\\SCES_013.13;1\r\nTCB = 4\r\n", BUST_REGION_PAL },
			{ "BOOT=cdrom:SCUS_942.63;1\n", BUST_REGION_NTSC_U },
			{ "TCB = 4\nBOOT\t=\tcdrom:\\SLPS_012.32;1  \n", BUST_REGION_JA },
			{ "BOOT = cdrom:\\SCES_013.14;1\n", BUST_REGION_COUNT },     /* another serial */
			{ "BOOT = cdrom:\\sces_013.13;1\n", BUST_REGION_COUNT },     /* not as the disc writes it */
			{ "BOOT = cdrom:\\SCES_013.13\n", BUST_REGION_COUNT },       /* no version */
			{ "BOOT = cdrom:\\SCES_013.13;1X\n", BUST_REGION_COUNT },
			{ "BOOT = cdrom:\\XSCES_013.13;1\n", BUST_REGION_COUNT },
			{ "BOOT2 = cdrom:\\SCES_013.13;1\n", BUST_REGION_COUNT },    /* another key */
			{ "BOOT = host:\\SCES_013.13;1\n", BUST_REGION_COUNT },
			{ "SCES_013.13\n", BUST_REGION_COUNT },
			{ "", BUST_REGION_COUNT },
		};
		for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
			int const got = (int)bust_region_from_system_cnf(cases[i].cnf, strlen(cases[i].cnf));
			CHECK(got == cases[i].want, "SYSTEM.CNF case %zu: edition %d, expected %d", i, got, cases[i].want);
		}
		CHECK(bust_region_from_system_cnf(NULL, 0) == BUST_REGION_COUNT, "no SYSTEM.CNF: no edition");
		static char const cut[] = "BOOT = cdrom:\\SCES_013.13;1";
		CHECK(bust_region_from_system_cnf(cut, sizeof cut - 3) == BUST_REGION_COUNT, "a BOOT line cut short: no edition");
	}

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("ok\n");
	return 0;
}
