/* test_ground.c — the port's ground rule (scene.h bust_actor_ground_drop): a dancer whose wait pose stands its lowest
 * vertex more than BUST_GROUND_TOLERANCE above the floor is lowered onto it (SYOW: her home y 0x38 over a wait pose
 * whose feet are 988 model units under the root, 26.6 units up); every other dancer is left as the original places it. */
#include <stdio.h>
#include <string.h>

#include "../src/app/scene.h"
#include "../src/format/assets.h"
#include "../src/format/formats.h"
#include "../src/model/model.h"
#include "../src/script/content.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	bust_assets *a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	static char const *const codes[] = { "HEAT", "FRIE", "KITY", "HIRO", "PINK", "STRI", "SYOW", "KERY", "KAPO", "ROBO", "SHOP" };
	for (int c = 0; c < BUST_ARRAY_LEN(codes); c++) {
		char rel[64];
		snprintf(rel, sizeof rel, "PLAYER2/P_%sA2.DFS", codes[c]);
		size_t sz = 0;
		u8 const *cd = bust_assets_file(a, rel, &sz);
		dfs_archive ar;
		if (!cd || !dfs_open(&ar, cd, sz)) {
			printf("  %s: not on the disc\n", codes[c]); continue;
		}
		static bust_scene s;
		bust_scene_init(&s);
		bust_actor *const act = &s.actors[0];
		u32 e0s = 0, e1s = 0;
		u8 const *e0 = dfs_entry_data(&ar, 0, &e0s), *e1 = dfs_entry_data(&ar, 1, &e1s);
		CHECK(e0 && e1 && bust_mesh_load(&act->mesh, e0, e0s) && bust_anim_load(&act->anim, e1, e1s), "%s loads", codes[c]);
		snprintf(act->code, sizeof act->code, "%s", codes[c]);
		act->node_map = bust_char_node_map(codes[c], &act->node_map_count);
		bust_actor_rig_reset(act);
		bust_char_def const *const ch = bust_content_character(codes[c]);
		f32 const drop = bust_actor_ground_drop(act, ch ? (f32)ch->stand.y : 0.0f);
		printf("  %s: drop %.1f\n", codes[c], drop);
		if (!strcmp(codes[c], "SYOW")) {
			CHECK(drop > 25.0f && drop < 28.0f, "SYOW is lowered about 26.6 (%g)", drop);
		} else {
			CHECK(drop == 0.0f, "%s stays (%g)", codes[c], drop);
		}
		dfs_close(&ar);
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures ? 1 : 0;
}
