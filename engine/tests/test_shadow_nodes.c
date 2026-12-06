/* test_shadow_nodes.c — the per-dancer shadow body-node lists (model/shadow_nodes.[ch], the content scripts' shadow_nodes and
 * shadow_writes) against the meshes and the real game: for each of the 14 dancers the list has one entry per shadow piece
 * (type-4 node), every entry names a body node of the mesh, and the list read from the live game (CharStruct + 0x36d2 of
 * player 1, tools/trace/dancer_probe.lua) is the extracted list (the init and the post-build hook), or that list after one hand command. */
#include <stdio.h>
#include <string.h>

#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/game/roster.h"
#include "../src/model/model.h"
#include "../src/model/shadow_nodes.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* CharStruct + 0x36d2 of player 1 in the real game */
static struct { char const *code; int count; u8 list[17]; } const RAM[] = {
	{ "HEAT", 14, { 0, 1, 2, 3, 4, 6, 8, 17, 14, 11, 15, 16, 18, 19 } },
	{ "STRI", 15, { 0, 1, 2, 3, 4, 6, 8, 18, 14, 11, 13, 15, 16, 19, 20 } },
	{ "FRIE", 16, { 0, 1, 2, 3, 4, 6, 8, 18, 15, 11, 13, 14, 16, 17, 19, 20 } },
	{ "HAM", 14, { 0, 1, 2, 3, 4, 6, 8, 16, 13, 11, 14, 15, 17, 18 } },
	{ "KERY", 14, { 0, 1, 2, 3, 5, 7, 9, 21, 18, 12, 19, 20, 22, 23 } },
	{ "SYOW", 14, { 0, 21, 3, 2, 6, 4, 22, 18, 15, 11, 13, 14, 16, 19 } },
	{ "PINK", 14, { 0, 1, 2, 3, 4, 6, 8, 16, 13, 11, 17, 18, 14, 15 } },
	{ "KITY", 17, { 0, 1, 2, 3, 6, 7, 9, 11, 13, 15, 23, 20, 18, 21, 22, 24, 25 } },
	{ "HIRO", 14, { 0, 1, 2, 3, 4, 6, 8, 16, 13, 11, 14, 15, 17, 24 } },
	{ "GAS", 14, { 0, 1, 2, 3, 4, 6, 8, 17, 14, 11, 15, 16, 18, 19 } },
	{ "KAPO", 14, { 0, 1, 2, 3, 4, 6, 8, 16, 13, 11, 14, 15, 17, 18 } },
	{ "ROBO", 14, { 0, 1, 2, 3, 4, 6, 8, 16, 13, 11, 14, 15, 17, 18 } },
	{ "PET", 8, { 0, 2, 3, 12, 13, 14, 5, 7 } },
	{ "SHOP", 6, { 0, 2, 3, 10, 9, 8 } },
};

static void check_ram(void)
{
	for (size_t i = 0; i < sizeof RAM / sizeof RAM[0]; i++) {
		int n = 0;
		u8 const *base = bust_shadow_nodes(RAM[i].code, &n);
		bust_char_def const *const c = bust_content_character(RAM[i].code);
		if (!base || !c) {
			CHECK(0, "%s: no list", RAM[i].code); continue;
		}
		CHECK(n == RAM[i].count, "%s: %d entries, the game has %d", RAM[i].code, n, RAM[i].count);
		bool match = !memcmp(base, RAM[i].list, (size_t)n);
		for (int w = 0; !match && w < c->shadow_write_count; w++) {
			u8 l[BUST_SHADOW_PIECES];
			memcpy(l, base, sizeof l);
			bust_shadow_apply(RAM[i].code, c->shadow_writes[w].cmd, l);
			match = !memcmp(l, RAM[i].list, (size_t)n);
		}
		CHECK(match, "%s: the game's list is neither the extracted one nor one command's", RAM[i].code);
	}
}

/* SYOW's release (her hook's 0x10001, 0x801dae50: `sb 1, 0x36d3`, `sb 8, 0x36d8`): the two pieces her carry chain held go back
 * to her body chain's nodes. */
static void check_release(void)
{
	int n = 0;
	u8 const *base = bust_shadow_nodes("SYOW", &n);
	bust_char_def const *const c = bust_content_character("SYOW");
	if (!base || !c) {
		CHECK(0, "SYOW: no list"); return;
	}
	u8 l[BUST_SHADOW_PIECES];
	memcpy(l, base, sizeof l);
	CHECK(l[1] == 21 && l[6] == 22, "SYOW carries: pieces 1 and 6 on nodes %d and %d", l[1], l[6]);
	bust_shadow_apply("SYOW", c->companion.release_rig, l);
	CHECK(l[1] == 1 && l[6] == 8, "SYOW's release: pieces 1 and 6 on nodes %d and %d", l[1], l[6]);
	for (int k = 0; k < n; k++) {
		if (k != 1 && k != 6) {
			CHECK(l[k] == base[k], "SYOW's release leaves piece %d", k);
		}
	}
	/* the next clip's start (commands 1 and 4) leaves them there: the release is for the round */
	bust_shadow_clip_start("SYOW", l);
	CHECK(l[1] == 1 && l[6] == 8, "after the release a clip's start keeps pieces 1 and 6 on nodes %d and %d", l[1], l[6]);
}

/* A clip's start puts the hand pieces back on the default hands and nothing else: for every dancer, the list after each
 * command that moves a piece and then a clip's start is the start list, but for the pieces only a command other than
 * the six hand commands moves (SYOW's release). */
static void check_clip_start(void)
{
	for (int id = 0; id < 14; id++) {
		char const *code = bust_roster_codes[id];
		bust_char_def const *const c = code ? bust_content_character(code) : NULL;
		int n = 0;
		u8 const *base = code ? bust_shadow_nodes(code, &n) : NULL;
		if (!c || !base) {
			continue;
		}
		for (int w = 0; w < c->shadow_write_count; w++) {
			u32 const cmd = c->shadow_writes[w].cmd;
			u8 l[BUST_SHADOW_PIECES];
			memcpy(l, base, sizeof l);
			bust_shadow_apply(code, cmd, l);
			bust_shadow_clip_start(code, l);
			bool hand_piece = false;   /* a piece commands 1 or 4 write */
			for (int q = 0; q < c->shadow_write_count; q++) {
				hand_piece = hand_piece || ((c->shadow_writes[q].cmd == 1 || c->shadow_writes[q].cmd == 4) && c->shadow_writes[q].piece == c->shadow_writes[w].piece);
			}
			int const p = c->shadow_writes[w].piece;
			if (hand_piece) {
				CHECK(l[p] == base[p], "%s: a clip's start puts piece %d back after command 0x%x (%d, not %d)", code, p, (unsigned)cmd, l[p], base[p]);
			} else {
				CHECK(l[p] == c->shadow_writes[w].node, "%s: a clip's start leaves piece %d where command 0x%x put it", code, p, (unsigned)cmd);
			}
		}
	}
}

int main(int const argc, char **const argv)
{
	{
		/* the dancers' files and scales are content scripts (CONTENT.md) */
		bust_assets *const ca = bust_assets_open(argc > 1 ? argv[1] : ".");
		if (!ca || !bust_content_ensure_default(ca)) {
			printf("no disc or content; skipped\nOK\n"); return 0;
		}
	}
	bust_assets *a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc\n"); return 1;
	}
	int checked = 0;
	for (int id = 0; id < BUST_ROSTER_DISC; id++) {
		char path[64];
		if (!bust_roster_path(path, sizeof path, id, 1, 0, false)) {
			continue;
		}
		size_t sz = 0;
		u8 const *d = bust_assets_file(a, path, &sz);
		dfs_archive ar;
		if (!d || !dfs_open(&ar, d, sz)) {
			continue;
		}
		u32 e0s = 0;
		u8 const *e0 = dfs_entry_data(&ar, 0, &e0s);
		bust_mesh m;
		memset(&m, 0, sizeof m);
		if (!e0 || !bust_mesh_load(&m, e0, e0s)) {
			dfs_close(&ar); continue;
		}
		int pieces = 0;
		for (int n = 0; n < m.node_count; n++) {
			if (m.nodes[n].type == 4) {
				pieces++;
			}
		}
		int count = 0;
		u8 const *list = bust_shadow_nodes(bust_roster_codes[id], &count);
		CHECK(list != NULL, "%s: no shadow list", bust_roster_codes[id]);
		if (list) {
			CHECK(count == pieces, "%s: list has %d entries, the mesh has %d shadow pieces", bust_roster_codes[id], count, pieces);
			for (int k = 0; k < count; k++) {
				CHECK(list[k] < m.node_count && m.nodes[list[k]].type != 4, "%s: entry %d = %d is not a body node", bust_roster_codes[id], k, list[k]);
			}
			checked++;
		}
		bust_mesh_free(&m);
		dfs_close(&ar);
	}
	check_ram();
	check_release();
	check_clip_start();
	CHECK(checked == BUST_ROSTER_DISC, "only %d of %d dancers checked", checked, BUST_ROSTER_DISC);
	/* FRIE's list is the one read from the frozen RAM (CharStruct 0x801aec84 + 0x36d2) */
	static u8 const frie[16] = { 0, 1, 2, 3, 4, 6, 8, 18, 15, 11, 13, 14, 16, 17, 19, 20 };
	int fc = 0;
	u8 const *fl = bust_shadow_nodes("FRIE", &fc);
	CHECK(fl && fc == 16 && memcmp(fl, frie, 16) == 0, "FRIE's list differs from the RAM's");
	printf("%s\n", failures ? "FAILURES" : "OK");
	bust_assets_close(a);
	return failures ? 1 : 0;
}
