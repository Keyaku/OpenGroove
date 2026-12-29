/* test_slots.c — the save slots.
 *
 * The slots hold the progression and the input bindings; the PC settings
 * are shared between them, because they belong to the machine and not to a
 * playthrough.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/app/save.h"
#include "../src/app/slots.h"
#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

static char const *DIR = "/tmp/bust-test-slots";
static char const *CDIR = "/tmp/bust-test-slots-copy";

/* CDIR's slot 1 (index 0) autosaved with `songs` played and, when `flag`, dancer 3's clear: the slot and its copy alike. */
static void autosaved(int const songs, bool const flag)
{
	bust_slots *const t = bust_slots_create();
	bust_slots_load(t, CDIR);
	bust_slots_select(t, 0);
	bust_slot *const sl = bust_slots_current(t);
	sl->used = true;
	sl->progress.songs_played = songs;
	sl->progress.records.cleared[3] = flag ? 1 : 0;
	bust_slots_autosave(t);
	bust_slots_destroy(t);
}

static int sh(char const *const fmt, char const *const a)
{
	char cmd[512];
	snprintf(cmd, sizeof cmd, fmt, a, a, a, a);
	return system(cmd);
}

/* A fresh load of CDIR: slot 1's songs, cleared flag and the conflict mark (-1 an empty slot). */
static int loaded(int *const flag, int *const conflict)
{
	bust_slots *const t = bust_slots_create();
	bust_slots_load(t, CDIR);
	int const songs = t->slots[0].used ? t->slots[0].progress.songs_played : -1;
	*flag = t->slots[0].progress.records.cleared[3];
	*conflict = bust_slots_conflict(t);
	bust_slots_destroy(t);
	return songs;
}

/* A slot with something in every file of an autosave, in use in `dir`. */
static bust_slots *writer_slots(char const *const dir)
{
	bust_slots *const t = bust_slots_create();
	bust_slots_load(t, dir);
	bust_slots_select(t, 2);
	bust_slot *const sl = bust_slots_current(t);
	sl->used = true;
	sl->progress.songs_played = 41;
	sl->progress.best_score = 31337;
	sl->progress.records.cleared[5] = 1;
	bust_slots_set_name(t, 2, "WRITER");
	bust_input_map_set(&sl->input, BUST_ACTION_PAUSE, 'k', BUST_INPUT_NONE);
	bust_settings_set_difficulty(t->settings, 2);
	return t;
}

/* The writer thread (slots.h bust_slots_autosave_begin): the files it writes are the ones the autosave in place writes,
 * every call that touches the folder ends it first, and a write that failed is due again. */
static void test_writer(void)
{
	static char const *const SYNC = "/tmp/bust-test-slots-sync", *const THREAD = "/tmp/bust-test-slots-thread";
	static char const *const BLOCKED = "/tmp/bust-test-slots-blocked";
	char cmd[512];
	snprintf(cmd, sizeof cmd, "rm -rf %s %s %s && mkdir -p %s %s && : > %s", SYNC, THREAD, BLOCKED, SYNC, THREAD, BLOCKED);
	CHECK(system(cmd) == 0, "clean directories");

	bust_slots *const a = writer_slots(SYNC);
	CHECK(bust_slots_autosave(a), "the autosave in place");
	CHECK(a->job == NULL, "which leaves no job behind");
	bust_slots *const b = writer_slots(THREAD);
	bust_slots_autosave_begin(b);
	CHECK(!bust_slots_changed(b), "a save in flight is not a change to save");
	CHECK(bust_slots_flush(b), "the writer's save");
	CHECK(b->job == NULL && !bust_slots_changed(b), "ended, and nothing is due");
	snprintf(cmd, sizeof cmd, "diff -r %s %s > /dev/null", SYNC, THREAD);
	CHECK(system(cmd) == 0, "the writer's files are the autosave's, byte for byte");

	/* a second save while the first is in flight waits for it; so does the end of the slots */
	for (int i = 0; i < 20; i++) {
		bust_slots_current(b)->progress.songs_played = 100 + i;
		bust_slots_autosave_begin(b);
	}
	bust_slots_destroy(b);
	bust_slots_current(a)->progress.songs_played = 119;
	CHECK(bust_slots_autosave(a), "the same state in place");
	CHECK(system(cmd) == 0, "the last of a run of saves is what the files hold");
	snprintf(cmd, sizeof cmd, "ls %s | grep -c tmp > /dev/null", THREAD);
	CHECK(system(cmd) != 0, "no temporary file is left");

	/* deleting the slot ends its save first: the files stay gone */
	bust_slots *const c = bust_slots_create();
	bust_slots_load(c, THREAD);
	CHECK(c->current == 2 && c->slots[2].progress.songs_played == 119, "the slot comes back (%d)", c->slots[2].progress.songs_played);
	bust_slots_current(c)->progress.songs_played = 7;
	bust_slots_autosave_begin(c);
	CHECK(bust_slots_delete(c, 2), "the slot deleted");
	bust_slots_destroy(c);
	snprintf(cmd, sizeof cmd, "test ! -e %s/slot2.bin", THREAD);
	CHECK(system(cmd) == 0, "and its file is gone");

	/* a folder that cannot be made: the save fails, and is due again */
	bust_slots_destroy(a);
	char under[256];
	snprintf(under, sizeof under, "%s/config", BLOCKED);
	bust_slots *const d = writer_slots(under);
	bust_slots_autosave_begin(d);
	CHECK(!bust_slots_flush(d), "a save that cannot be written fails");
	CHECK(bust_slots_changed(d), "and is due again");
	bust_slots_autosave_begin(d);
	while (d->job) {
		bust_slots_poll(d);
	}
	CHECK(bust_slots_changed(d), "found by the poll too");
	CHECK(!bust_slots_autosave(d), "as in place");
	bust_slots_destroy(d);
	snprintf(cmd, sizeof cmd, "rm -rf %s %s %s", SYNC, THREAD, BLOCKED);
	if (system(cmd) != 0) { /* the directories go on their own */ }
}

/* A save into the directory loaded writes only what changed (slots.h bust_slots_save): an unchanged run leaves the files of
 * a second instance on the same directory alone. */
static void test_unchanged(void)
{
	sh("rm -rf %s && mkdir -p %s", CDIR);
	bust_slots *t = bust_slots_create();
	bust_slots_load(t, CDIR);
	for (int i = 1; i >= 0; i--) {   /* slots 1 and 2 written, slot 1 in use */
		bust_slots_select(t, i);
		bust_slots_current(t)->used = true;
		bust_slots_current(t)->progress.songs_played = 4 + i;
		bust_slots_autosave(t);
	}
	bust_slots_destroy(t);

	t = bust_slots_create();
	bust_slots_load(t, CDIR);
	sh("rm %s/settings.txt %s/slot0.bin %s/slot1.bin %s/last", CDIR);
	CHECK(bust_slots_save(t, CDIR), "an unchanged save succeeds");
	CHECK(sh("test ! -e %s/settings.txt && test ! -e %s/slot0.bin && test ! -e %s/slot1.bin && test ! -e %s/last", CDIR) == 0,
		"and writes nothing");

	bust_slots_set_name(t, 1, "TWO");   /* a slot other than the one in use */
	CHECK(bust_slots_save(t, CDIR), "a save after a rename");
	CHECK(sh("test -e %s/slot1.bin && test ! -e %s/slot0.bin && test ! -e %s/settings.txt", CDIR) == 0,
		"writes the renamed slot alone");

	bust_settings_set_music_volume(t->settings, 12);
	CHECK(bust_slots_save(t, CDIR), "a save after a settings change");
	CHECK(sh("test -e %s/settings.txt && test -e %s/slot0.bin && test -e %s/last", CDIR) == 0,
		"writes the settings with the slot in use");
	bust_slots_destroy(t);

	t = bust_slots_create();
	bust_slots_load(t, CDIR);
	char name[32];
	bust_slots_slot_name(t, 1, name, sizeof name);
	CHECK(t->slots[1].used && !strcmp(name, "TWO") && bust_settings_music_volume(t->settings) == 12
		&& t->slots[0].progress.songs_played == 4, "and every change reads back (%s)", name);
	bust_slots_destroy(t);
	sh("rm -rf %s", CDIR);
}

/* The autosave copy (slots.h): written with every autosave, checked against the slot at load. */
static void test_copy(void)
{
	int flag = 0, conflict = 0, songs = 0;
	sh("rm -rf %s && mkdir -p %s", CDIR);
	autosaved(5, false);
	CHECK(sh("cmp -s %s/slot0.bin %s/slot0.bin.autosave && cmp -s %s/slot0.bin.keys %s/slot0.bin.autosave.keys", CDIR) == 0,
		"the autosave writes the slot's copy, the same bytes");
	sh("cp %s/slot0.bin %s/older.bin", CDIR);
	autosaved(10, false);
	songs = loaded(&flag, &conflict);
	CHECK(songs == 10 && conflict < 0, "slot and copy alike: loaded as they are (%d, conflict %d)", songs, conflict);

	sh("cp %s/older.bin %s/slot0.bin", CDIR);   /* the slot behind its copy */
	songs = loaded(&flag, &conflict);
	CHECK(songs == 10 && conflict < 0, "a slot behind its copy takes it (%d)", songs);
	CHECK(sh("cmp -s %s/slot0.bin %s/slot0.bin.autosave", CDIR) == 0, "and the slot's file is written again from it");

	sh("cp %s/older.bin %s/slot0.bin.autosave", CDIR);   /* the copy behind */
	songs = loaded(&flag, &conflict);
	CHECK(songs == 10 && conflict < 0, "a copy behind its slot: the slot stays (%d)", songs);
	CHECK(sh("cmp -s %s/slot0.bin %s/slot0.bin.autosave", CDIR) == 0, "and the copy is written again from it");

	sh("printf 'damaged' > %s/slot0.bin", CDIR);
	songs = loaded(&flag, &conflict);
	CHECK(songs == 10, "a damaged slot is restored from its copy (%d)", songs);
	CHECK(sh("cmp -s %s/slot0.bin %s/slot0.bin.autosave", CDIR) == 0, "and its file written again");

	sh("rm %s/slot0.bin %s/slot0.bin.keys", CDIR);
	CHECK(loaded(&flag, &conflict) == 10, "a missing slot is restored from its copy");

	sh("rm %s/slot0.bin.autosave %s/slot0.bin.autosave.keys", CDIR);   /* a save from before the copies */
	CHECK(loaded(&flag, &conflict) == 10, "a slot without a copy loads");
	CHECK(sh("cmp -s %s/slot0.bin %s/slot0.bin.autosave", CDIR) == 0, "and its copy is written");

	/* each holds progress the other lacks: more songs in the slot, a clear in the copy */
	autosaved(3, true);
	sh("cp %s/slot0.bin %s/flagged.bin", CDIR);
	autosaved(10, false);
	sh("cp %s/flagged.bin %s/slot0.bin.autosave", CDIR);
	songs = loaded(&flag, &conflict);
	CHECK(songs == 10 && !flag && conflict == 0, "a conflict: the slot loaded as it is (%d, %d) and marked (%d)", songs, flag, conflict);
	CHECK(loaded(&flag, &conflict) == 10 && conflict == 0, "unanswered, it is asked again at the next start");
	{
		bust_slots *const t = bust_slots_create();
		bust_slots_load(t, CDIR);
		bust_slots_select(t, 0);
		CHECK(bust_slots_resolve(t, 0, true), "YES takes the copy");
		CHECK(t->slots[0].progress.songs_played == 3 && t->slots[0].progress.records.cleared[3] == 1 && bust_slots_conflict(t) < 0,
			"the slot holds the copy's progress");
		CHECK(!bust_slots_changed(t), "the slot in use is saved as it stands");
		bust_slots_destroy(t);
	}
	songs = loaded(&flag, &conflict);
	CHECK(songs == 3 && flag && conflict < 0, "after YES the files agree (%d, %d, %d)", songs, flag, conflict);

	autosaved(10, false);
	sh("cp %s/flagged.bin %s/slot0.bin.autosave", CDIR);
	{
		bust_slots *const t = bust_slots_create();
		bust_slots_load(t, CDIR);
		CHECK(bust_slots_resolve(t, 0, false), "NO keeps the slot");
		CHECK(!bust_slots_resolve(t, 0, false), "a slot answered is no longer marked");
		bust_slots_destroy(t);
	}
	songs = loaded(&flag, &conflict);
	CHECK(songs == 10 && !flag && conflict < 0, "after NO the copy follows the slot (%d, %d, %d)", songs, flag, conflict);

	{
		bust_slots *const t = bust_slots_create();
		bust_slots_load(t, CDIR);
		bust_slots_delete(t, 0);
		bust_slots_destroy(t);
	}
	CHECK(loaded(&flag, &conflict) == -1, "ERASE removes the copy too: the slot stays empty");
	sh("rm -rf %s", CDIR);
}

int main(void)
{
	/* A clean directory. The test removes the slot files it writes. */
	char cmd[256];
	snprintf(cmd, sizeof(cmd), "rm -rf %s && mkdir -p %s", DIR, DIR);
	if (system(cmd) != 0) {
		printf("cannot make %s\n", DIR); return 1;
	}

	bust_slots *const s = bust_slots_create();
	CHECK(s != NULL, "the slots are created");
	CHECK(s->settings != NULL, "the slots have the shared settings");
	CHECK(s->current < 0, "no slot is in use yet");

	/* The load of an empty directory leaves every slot empty. */
	CHECK(bust_slots_load(s, DIR), "the slots load");
	CHECK(s->current < 0, "an empty directory has no slot in use");
	for (int i = 0; i < BUST_SLOT_COUNT; i++) {
		CHECK(!s->slots[i].used, "slot %d is empty", i);
	}

	/* Select a slot and give it some state. */
	CHECK(bust_slots_select(s, 2), "slot 2 is selected");
	CHECK(s->current == 2, "slot 2 is the one in use");
	bust_slot *const slot = bust_slots_current(s);
	CHECK(slot != NULL, "the slot in use is there");
	slot->used = true;
	slot->progress.songs_played = 11;
	slot->progress.songs_cleared = 7;
	slot->progress.best_score = 123456;
	slot->progress.last_dancer = 4;
	slot->progress.last_stage = 9;
	CHECK(bust_slots_set_name(s, 2, " my-save.1! extra"), "a name is set");
	CHECK(!strcmp(slot->name, "MY-SAVE.1!"), "the name kept as names hold it (%s)", slot->name);
	{
		char nm[32];
		bust_slots_slot_name(s, 2, nm, sizeof nm);
		CHECK(!strcmp(nm, "MY-SAVE.1!"), "the slot's name is the player's (%s)", nm);
		bust_slots_slot_name(s, 1, nm, sizeof nm);
		CHECK(!strcmp(nm, "SLOT 2"), "an unnamed slot's is the default (%s)", nm);
	}
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		slot->progress.dancer[i].played = i * 3;
		slot->progress.dancer[i].best_score = 1000 * (i + 1);
	}
	/* The slot's own bindings, different from the shared ones. */
	bust_input_map map;
	bust_input_map_default(&map);
	bust_input_map_assign(&map, 'v', BUST_ACTION_CIRCLE);
	bust_input_map_assign(&map, 'w', BUST_ACTION_TRIANGLE);
	slot->input = map;

	/* The shared settings. */
	bust_settings_set_render_scale(s->settings, 4);
	bust_settings_set_music_volume(s->settings, 33);
	bust_settings_set_show_fps(s->settings, 1);

	CHECK(bust_slots_save(s, DIR), "the slots are written");

	/* Read them back. */
	bust_slots *const t = bust_slots_create();
	CHECK(bust_slots_load(t, DIR), "the slots load back");
	CHECK(t->slots[2].used, "slot 2 is still written");
	CHECK(!t->slots[0].used, "slot 0 is still empty");
	CHECK(t->current == 2, "slot 2 is the one in use again");

	bust_slot *const back = &t->slots[2];
	CHECK(back->progress.songs_played == 11, "the songs played round-trip");
	CHECK(!strcmp(back->name, "MY-SAVE.1!"), "the name round-trips (%s)", back->name);
	CHECK(!t->slots[0].name[0], "an empty slot has no name");
	{   /* a name byte names cannot hold (a damaged or hand-edited block): the default name */
		char sp[300];
		bust_save b;
		snprintf(sp, sizeof sp, "%s/slot2.bin", DIR);
		CHECK(bust_save_read(&b, sp), "the block reads");
		b.payload[BUST_SAVE_NAME_OFFSET] = 'm';
		CHECK(bust_save_write(&b, sp), "the block written with a bad name");
		bust_slots *d = bust_slots_create();
		bust_slots_load(d, DIR);
		CHECK(d->slots[2].used && !d->slots[2].name[0], "a bad name reads as the default (%s)", d->slots[2].name);
		bust_slots_destroy(d);
		b.payload[BUST_SAVE_NAME_OFFSET] = 'M';
		bust_save_write(&b, sp);
	}
	CHECK(back->progress.songs_cleared == 7, "the songs cleared round-trip");
	CHECK(back->progress.best_score == 123456, "the best score round-trips");
	CHECK(back->progress.last_dancer == 4, "the last dancer round-trips");
	CHECK(back->progress.last_stage == 9, "the last stage round-trips");
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		CHECK(back->progress.dancer[i].played == i * 3,
			"the dancer %d's plays round-trip", i);
		CHECK(back->progress.dancer[i].best_score == 1000 * (i + 1),
			"the dancer %d's best score round-trips", i);
	}
	/* The bindings are the slot's own. */
	CHECK(!memcmp(&back->input, &map, sizeof map), "the slot's bindings round-trip");
	CHECK(bust_input_map_key(&back->input, BUST_ACTION_TRIANGLE, 0) == 'w',
		"the slot's second binding round-trips");
	/* And the shared settings are shared. */
	int const w = 0, h = 0;
	(void)w; (void)h;
	CHECK(bust_settings_render_scale(t->settings) == 4, "the shared render scale round-trips");
	CHECK(bust_settings_music_volume(t->settings) == 33,
		"the shared music volume round-trips");
	CHECK(bust_settings_show_fps(t->settings) == 1,
		"the shared frame counter round-trips");

	/* The bindings are per-slot: a second slot has its own. */
	CHECK(bust_slots_select(t, 3), "slot 3 is selected");
	bust_slot *const s3 = bust_slots_current(t);
	CHECK(s3 != NULL, "slot 3 is there");
	CHECK(!bust_input_map_bound(&s3->input, 'v'),
		"another slot does not have the first slot's bindings");
	s3->used = true;
	bust_input_map_assign(&s3->input, 'b', BUST_ACTION_SQUARE);
	bust_slots_save(t, DIR);

	bust_slots *const u = bust_slots_create();
	bust_slots_load(u, DIR);
	CHECK(bust_input_map_has(&u->slots[2].input, BUST_ACTION_CIRCLE, 'v'),
		"the first slot keeps its bindings");
	CHECK(bust_input_map_has(&u->slots[3].input, BUST_ACTION_SQUARE, 'b'),
		"the second slot keeps its own");

	/* A deleted slot is empty again, and its files go. */
	CHECK(bust_slots_delete(u, 2), "slot 2 is deleted");
	CHECK(!u->slots[2].used, "the deleted slot is empty");
	CHECK(u->current == 3, "the slot in use moved to the next written one");
	CHECK(bust_slots_delete(u, 3), "slot 3 is deleted");
	CHECK(u->current < 0, "no slot is in use when they are all gone");

	bust_slots_destroy(u);
	bust_slots_destroy(t);
	bust_slots_destroy(s);
	snprintf(cmd, sizeof(cmd), "rm -rf %s", DIR);
	if (system(cmd) != 0) { /* the directory goes on its own */ }
	/* A configuration directory that does not exist yet is made by the first save (a fresh install). */
	{
		char cmd3[256], nd[256];
		snprintf(nd, sizeof nd, "%s/fresh/config", DIR);
		snprintf(cmd3, sizeof(cmd3), "rm -rf %s", DIR);
		CHECK(system(cmd3) == 0, "no directory");
		bust_slots *const a = bust_slots_create();
		bust_slots_load(a, nd);
		bust_slots_select(a, 1);
		CHECK(bust_slots_autosave(a), "the autosave makes the directory");
		bust_slots_destroy(a);
		bust_slots *const b = bust_slots_create();
		CHECK(bust_slots_load(b, nd) && b->current == 1 && b->slots[1].used, "and the slot comes back (%d)", b->current);
		CHECK(bust_slots_save(b, nd), "a save there too");
		bust_slots_destroy(b);
	}
	/* Autosave and auto-load (the original saves only from Options and loads nothing on a fresh start). */
	{
		char cmd2[256];
		snprintf(cmd2, sizeof(cmd2), "rm -rf %s && mkdir -p %s", DIR, DIR);
		CHECK(system(cmd2) == 0, "clean directory");
		bust_slots *const a = bust_slots_create();
		CHECK(bust_slots_load(a, DIR), "load an empty directory");
		bust_slots_select(a, 0);
		a->slots[0].used = true;
		CHECK(bust_slots_autosave(a), "autosave slot 0");
		bust_slots_select(a, 3);
		a->slots[3].used = true;
		a->slots[3].progress.best_score = 777;
		CHECK(bust_slots_autosave(a), "autosave slot 3");
		bust_slots_destroy(a);
		bust_slots *const b = bust_slots_create();
		CHECK(bust_slots_load(b, DIR), "reload");
		CHECK(b->current == 3, "the latest save (slot 3) is loaded, not the first written (%d)", b->current);
		CHECK(b->slots[3].progress.best_score == 777, "slot 3's progress came back (%d)", b->slots[3].progress.best_score);
		bust_slots_destroy(b);
		/* no temporary file is left behind */
		char tmp[300];
		snprintf(tmp, sizeof(tmp), "%s/slot3.bin.tmp", DIR);
		FILE *const tf = fopen(tmp, "rb");
		CHECK(tf == NULL, "a temporary slot file was left behind");
		if (tf) {
			fclose(tf);
		}
		/* a marker naming an empty slot falls back to the first written one */
		char lp[300];
		snprintf(lp, sizeof(lp), "%s/last", DIR);
		FILE *const lf = fopen(lp, "wb");
		if (lf) {
			fputs("5\n", lf); fclose(lf);
		}
		bust_slots *const c = bust_slots_create();
		bust_slots_load(c, DIR);
		CHECK(c->current == 0, "a marker naming an empty slot falls back to the first written (%d)", c->current);
		bust_slots_destroy(c);

		/* An interrupted autosave leaves only the complete .tmp: the slot loads from it. */
		char f3[300], f3k[300], t3[300], t3k[300];
		snprintf(f3, sizeof(f3), "%s/slot3.bin", DIR);
		snprintf(f3k, sizeof(f3k), "%s/slot3.bin.keys", DIR);
		snprintf(t3, sizeof(t3), "%s/slot3.bin.tmp", DIR);
		snprintf(t3k, sizeof(t3k), "%s/slot3.bin.tmp.keys", DIR);
		CHECK(rename(f3, t3) == 0 && rename(f3k, t3k) == 0, "move slot 3 to its .tmp");
		bust_slots *d = bust_slots_create();
		bust_slots_load(d, DIR);
		CHECK(d->slots[3].used, "slot 3 recovers from its .tmp");
		CHECK(d->slots[3].progress.best_score == 777, "the recovered slot's progress (%d)", d->slots[3].progress.best_score);
		/* Deleting the slot takes the leftovers too. */
		bust_slots_delete(d, 3);
		bust_slots_destroy(d);
		d = bust_slots_create();
		bust_slots_load(d, DIR);
		CHECK(!d->slots[3].used, "a deleted slot does not come back from a .tmp");
		bust_slots_destroy(d);

		/* A file in the earlier format (marker 2, no CRC) still loads. */
		bust_save old;
		bust_save_init(&old);
		old.payload[BUST_SAVE_FORMAT_OFFSET] = BUST_SAVE_FORMAT;
		wr32(old.payload + 0x50, 555);
		char f1[300];
		snprintf(f1, sizeof(f1), "%s/slot1.bin", DIR);
		CHECK(bust_save_write(&old, f1), "write an old-format slot");
		/* An unknown marker is damage, not an old layout. */
		bust_save bad;
		bust_save_init(&bad);
		bad.payload[BUST_SAVE_FORMAT_OFFSET] = 7;
		wr32(bad.payload + 0x50, 999);
		char f2[300];
		snprintf(f2, sizeof(f2), "%s/slot2.bin", DIR);
		CHECK(bust_save_write(&bad, f2), "write an unknown-marker slot");
		bust_slots *e = bust_slots_create();
		bust_slots_load(e, DIR);
		CHECK(e->slots[1].used && e->slots[1].progress.best_score == 555, "the old-format slot loads (%d)", e->slots[1].progress.best_score);
		CHECK(!e->slots[2].used, "an unknown marker refuses the block");
		/* A flipped marker byte of a CRC file is caught. */
		e->slots[2].used = true;
		e->slots[2].progress.best_score = 42;
		CHECK(bust_slots_select(e, 2) && bust_slots_autosave(e), "autosave slot 2");
		bust_slots_destroy(e);
		FILE *const cf = fopen(f2, "r+b");
		CHECK(cf != NULL, "open slot 2");
		if (cf) {
			fseek(cf, 0xff, SEEK_SET);
			fputc(BUST_SAVE_FORMAT, cf);   /* the CRC marker becomes the old one */
			fclose(cf);
		}
		char f2c[320];
		snprintf(f2c, sizeof f2c, "%s.autosave", f2);
		CHECK(rename(f2c, "/tmp/bust-test-slots-copy.bin") == 0, "set the autosave copy aside");
		e = bust_slots_create();
		bust_slots_load(e, DIR);
		CHECK(!e->slots[2].used, "a flipped marker byte is detected");
		bust_slots_destroy(e);
		/* with its autosave copy back (the slot's file still damaged: nothing wrote it), the slot is restored from it */
		CHECK(rename("/tmp/bust-test-slots-copy.bin", f2c) == 0, "put the copy back");
		e = bust_slots_create();
		bust_slots_load(e, DIR);
		CHECK(e->slots[2].used && e->slots[2].progress.best_score == 42, "a damaged slot comes back from its autosave copy (%d)", e->slots[2].progress.best_score);
		bust_slots_destroy(e);
	}

	/* Only a change is written: a loaded slot is unchanged, an autosave of it writes nothing, a change is seen. */
	{
		bust_slots *e = bust_slots_create();
		bust_slots_load(e, DIR);
		CHECK(e->current >= 0, "a slot is in use after the load");
		CHECK(!bust_slots_changed(e), "a loaded slot is unchanged");
		char f[256];
		snprintf(f, sizeof(f), "%s/slot%d.bin", DIR, e->current);
		remove(f);
		CHECK(bust_slots_autosave(e), "an unchanged autosave succeeds");
		FILE *g = fopen(f, "rb");
		CHECK(g == NULL, "an unchanged autosave writes nothing");
		if (g) {
			fclose(g);
		}
		bust_slots_current(e)->progress.songs_played++;
		CHECK(bust_slots_changed(e), "a progress change is seen");
		CHECK(bust_slots_autosave(e), "the change is written");
		CHECK(!bust_slots_changed(e), "unchanged after the write");
		g = fopen(f, "rb");
		CHECK(g != NULL, "the slot file is back");
		if (g) {
			fclose(g);
		}
		bust_settings_set_difficulty(e->settings, (bust_settings_difficulty(e->settings) + 1) % 3);
		CHECK(bust_slots_changed(e), "a settings change is seen");
		bust_slots_autosave(e);
		bust_input_map_set(&bust_slots_current(e)->input, BUST_ACTION_PAUSE, 'k', BUST_INPUT_NONE);
		CHECK(bust_slots_changed(e), "a binding change is seen");
		bust_slots_autosave(e);
		bust_slots_destroy(e);
	}

	/* A one-run projection is not saved; a projection the player picks afterwards is. */
	{
		bust_slots *e = bust_slots_create();
		bust_slots_load(e, DIR);
		bust_settings_set_preset(e->settings, BUST_PRESET_ORIGINAL);
		bust_slots_save(e, DIR);
		bust_slots_run_projection(e, BUST_PROJECTION_ENHANCED);
		CHECK(bust_settings_projection(e->settings) == BUST_PROJECTION_ENHANCED, "the run's projection is in force");
		CHECK(bust_slots_save(e, DIR), "save with a run projection");
		bust_slots_destroy(e);
		e = bust_slots_create();
		bust_slots_load(e, DIR);
		CHECK(bust_settings_projection(e->settings) == BUST_PROJECTION_ORIGINAL
			&& bust_settings_preset(e->settings) == BUST_PRESET_ORIGINAL, "the file keeps its projection and preset");
		bust_slots_run_projection(e, BUST_PROJECTION_ENHANCED);
		bust_settings_set_preset(e->settings, BUST_PRESET_ENHANCED);
		bust_slots_save(e, DIR);
		bust_slots_destroy(e);
		e = bust_slots_create();
		bust_slots_load(e, DIR);
		CHECK(bust_settings_preset(e->settings) == BUST_PRESET_ENHANCED
			&& bust_settings_projection(e->settings) == BUST_PROJECTION_ENHANCED, "the player's own change is saved");
		bust_slots_destroy(e);
	}

	test_copy();
	test_unchanged();
	test_writer();

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
