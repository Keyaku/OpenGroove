/* test_dancer_pos.c — the dancers' placement against a real battle: HEAT (player 1) vs HIRO (player 2) on stage 8, A_POS
 * and A_XFORM_T read from RAM captures at music_clock 376 (both on the ready clip, frame 152), 676 and 976 (HEAT on the
 * default clip 0, nothing armed). A versus battle with no input plays the same clips for HEAT; HIRO is checked at 376 only
 * (the CPU chose its own moves later). */
#include <stdio.h>
#include <stdlib.h>

#include "../src/app/battle.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/model/model.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static bool load_anim(bust_assets *const a, char const *const path, bust_anim *const out)
{
	size_t sz;
	u8 const *const cd = bust_assets_file(a, path, &sz);
	dfs_archive ar;
	u32 n;
	if (!cd || !dfs_open(&ar, cd, sz)) {
		return false;
	}
	u8 const *const e1 = dfs_entry_data(&ar, 1, &n);
	return e1 && bust_anim_load(out, e1, n);
}

static int dist(s32 const *const a, s32 const *const b) { return abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]); }

int main(int const argc, char **const argv)
{
	bust_assets *const a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a) {
		printf("no disc; skipped\nOK\n"); return 0;
	}
	static bust_anim heat, hiro;
	if (!load_anim(a, "PLAYER2/P_HEATA2.DFS", &heat) || !load_anim(a, "PLAYER2/P_HIROA2.DFS", &hiro)) {
		printf("FAIL: the dancers' clips\n");
		return 1;
	}
	static bust_battle_state b;
	bust_battle_start_versus(&b, a, 7, 0, 8, 0, 0, 8);
	bust_battle_bind_anims(&b, &heat, &hiro);
	CHECK(b.dancer[0].home[0] == -0x310 && b.dancer[1].home[0] == 0x310, "homes x %d / %d", b.dancer[0].home[0], b.dancer[1].home[0]);

	static struct { u32 tick; int p; s32 pos[3], t[3]; int tol_pos, tol_t; } const want[] = {
		{ 376, 0, { -878, 763, 8 }, { -786, 0, 8 }, 24, 12 },
		{ 376, 1, { 645, 838, -133 }, { 778, 0, 16 }, 24, 16 },
		{ 676, 0, { -1139, 749, 127 }, { -957, 0, 197 }, 64, 24 },
		{ 976, 0, { -1214, 769, 111 }, { -970, 0, 205 }, 48, 32 },
	};
	int next = 0;
	while (b.clock.tick < 1000 && next < (int)(sizeof want / sizeof want[0])) {
		bust_battle_set_pad(&b, 0);
		bust_battle_tick(&b);
		while (next < (int)(sizeof want / sizeof want[0]) && b.clock.tick == want[next].tick) {
			bust_battle_dancer const *const d = &b.dancer[want[next].p];
			int const dp = dist(d->pos, want[next].pos), dt = dist(d->xform_t, want[next].t);
			printf("  tick %u player %d: pos (%d %d %d) vs (%d %d %d), T (%d %d %d) vs (%d %d %d)\n", want[next].tick, want[next].p + 1,
				d->pos[0], d->pos[1], d->pos[2], want[next].pos[0], want[next].pos[1], want[next].pos[2],
				d->xform_t[0], d->xform_t[1], d->xform_t[2], want[next].t[0], want[next].t[1], want[next].t[2]);
			CHECK(dp <= want[next].tol_pos && dt <= want[next].tol_t, "tick %u player %d: |pos| %d, |T| %d", want[next].tick,
				want[next].p + 1, dp, dt);
			next++;
		}
	}
	CHECK(next == (int)(sizeof want / sizeof want[0]), "every sample reached (%d)", next);
	bust_battle_free(&b);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
