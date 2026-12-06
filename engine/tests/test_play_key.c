/* test_play_key.c — the content's save slots (script/play_key.h, app/slots.h bust_slots_set_content): what in a mod's file
 * counts as play (a dancer's unlocks and rules, a stage's chart, a whole roster) and what does not (a dancer's looks); and
 * each content's own six slots, the original's beside the settings, a modded content's under content/<key>. */
#include <stdlib.h>

#include "../src/app/slots.h"
#include "../src/script/play_key.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static u64 key(char const *const rel, char const *const text) { return bust_play_key_bdat(rel, text, strlen(text)); }

static bool exists(char const *const path)
{
	FILE *const f = fopen(path, "rb");
	if (f) {
		fclose(f);
	}
	return f != NULL;
}

int main(void)
{
	printf("test: the content's save slots\n");
	/* a dancer's looks are no play; its unlocks, stage and rules are */
	CHECK(key("data/dancers/frie.bdat", "[dancer]\nscale = 140\nmodel = \"a.glb\"\n") == 0, "a dancer's looks alone: no play");
	u64 const lock = key("data/dancers/frie.bdat", "[dancer]\nscale = 140\nneeds_clear = 1\n");
	CHECK(lock != 0, "a dancer's unlock is play");
	CHECK(key("data/dancers/frie.bdat", "[dancer]\nscale = 90\nneeds_clear = 1\n") == lock, "its looks do not change the key");
	CHECK(key("data/dancers/frie.bdat", "[dancer]\nneeds_clear = 0\n") != lock, "another unlock, another key");
	CHECK(key("data/dancers/frie.bdat", "[moveset]\nlevel = 1 2 3\n") != 0, "a dancer's moveset is play");
	/* a stage's chart and unlock are play, its looks are not */
	CHECK(key("data/stages/heat.bdat", "[stage]\nshadows = soft\n") == 0, "a stage's looks alone: no play");
	CHECK(key("data/stages/heat.bdat", "[stage]\nversus = 0\n") != 0, "a stage out of the versus select is play");
	CHECK(key("data/stages/heat.bdat", "[chart]\nbpm = 120\n") != key("data/stages/heat.bdat", "[chart]\nbpm = 121\n"), "a chart's timing is play");
	/* a roster, a ladder or an order: the whole file */
	CHECK(key("data/ladder.bdat", "[ladder]\n") != 0 && key("data/ladder.bdat", "") == 0, "an order file is play whole");

	/* the slots: the original's in the directory, a modded content's under content/<key>, each its own six */
	char const *const dir = "build/test_play_key_dir";
	char cmd[128];
	snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
	CHECK(system(cmd) == 0, "a clean directory");
	bust_slots *const s = bust_slots_create();
	CHECK(bust_slots_load(s, dir) && s->content == 0, "the original's slots load");
	bust_slots_select(s, 1);
	bust_slots_set_name(s, 1, "ORIGINAL");
	CHECK(bust_slots_autosave(s), "the original's slot written");
	char path[256];
	snprintf(path, sizeof path, "%s/slot1.bin", dir);
	CHECK(exists(path), "beside the settings (%s)", path);
	u64 const modded = 0x123456789abcdef0ull;
	CHECK(bust_slots_set_content(s, modded), "the modded content's slots");
	CHECK(!s->slots[1].used && !s->slots[1].name[0] && s->current < 0, "none of the original's shows");
	bust_slots_select(s, 0);
	bust_slots_set_name(s, 0, "MODDED");
	CHECK(bust_slots_autosave(s), "the modded content's slot written");
	snprintf(path, sizeof path, "%s/content/123456789abcdef0/slot0.bin", dir);
	CHECK(exists(path), "under content/<key> (%s)", path);
	CHECK(!bust_slots_set_content(s, modded), "the same content: nothing to read");
	CHECK(bust_slots_set_content(s, 0) && s->current == 1 && s->slots[1].used && !strcmp(s->slots[1].name, "ORIGINAL") && !s->slots[0].used,
		"back to the original: its slots and the one used last");
	CHECK(bust_slots_set_content(s, modded) && s->current == 0 && !strcmp(s->slots[0].name, "MODDED") && !s->slots[1].used, "the modded one's again");
	bust_slots_destroy(s);
	CHECK(system(cmd) == 0, "the directory removed");
	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
