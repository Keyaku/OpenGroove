/* slots.c — the save slots. */
#include "slots.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../script/page.h"
#include "../util/bust_a_groove.h"
#include "../util/sink.h"
#include "paths.h"
#include "save_mark.h"
#include "translate.h"

/* The .keys file's tag for the actions' layout (an older file begins with a binding count, at most BUST_KEY_COUNT). */
#define BUST_SLOT_KEYS_ACTIONS 0x31544341u   /* "ACT1" */

/* The slot file's name in the directory. */
static void slot_path(char *const out, int const out_size, char const *const dir, int const slot)
{
	/* The directory is bounded by BUST_SLOT_DIR_MAX, so the copy cannot
	 * overrun the buffer. */
	snprintf(out, out_size, "%.*s/slot%d.bin", BUST_SLOT_DIR_MAX, dir, slot);
}

/* The shared settings' file in the directory. */
static void settings_path(char *const out, int const out_size, char const *const dir)
{
	snprintf(out, out_size, "%.*s/settings.txt", BUST_SLOT_DIR_MAX, dir);
}

/* The marker naming the slot used last: the engine loads it on start (the original loads nothing on a fresh start; here the
 * latest save is the one the player continues). */
static void last_path(char *const out, int const out_size, char const *const dir)
{
	snprintf(out, out_size, "%.*s/last", BUST_SLOT_DIR_MAX, dir);
}

/* The directory of the slots of the content played: the settings' own for the original content, else content/<its key>
 * under it (BUST_SLOT_DIR_MAX bounds the result). */
static void slot_dir(bust_slots const *const s, char *const out, int const out_size)
{
	if (s->content) {
		snprintf(out, (size_t)out_size, "%.*s/content/%016llx", BUST_SLOT_DIR_MAX - 30, s->dir, (unsigned long long)s->content);
	} else {
		snprintf(out, (size_t)out_size, "%.*s", BUST_SLOT_DIR_MAX - 1, s->dir);
	}
}

static void write_last(bust_slots const *const s)
{
	char sd[BUST_SLOT_DIR_MAX];
	slot_dir(s, sd, sizeof sd);
	if (s->current < 0 || !s->dir[0] || !bust_make_dirs(sd)) {
		return;
	}
	char p[BUST_SLOT_DIR_MAX + 64], tmp[BUST_SLOT_DIR_MAX + 72];
	last_path(p, sizeof(p), sd);
	FILE *const f = bust_atomic_open(p, tmp, sizeof tmp, "wb");
	if (!f) {
		return;
	}
	fprintf(f, "%d\n", s->current);
	bust_atomic_close(f, tmp, p, true);
}

/* A slot's progress before anything is written to it. */
static void progress_reset(bust_progress *const g)
{
	memset(g, 0, sizeof(*g));
	g->last_dancer = -1;
	g->last_stage = -1;
	g->difficulty = BUST_DIFFICULTY_DEFAULT;
	bust_mods_default(&g->mods);
}

/* The difficulty belongs to the slot, as the original keeps it in the card's
 * payload; the settings screen edits the shared settings' copy. Taking a slot
 * loads its value into the settings, as the card dialog does on a load
 * (DIFFICULTY = payload[0x28]). */
static void apply_slot_difficulty(bust_slots *const s)
{
	bust_slot const *const cur = bust_slots_current(s);
	if (cur && s->settings) {
		bust_settings_set_difficulty(s->settings, cur->progress.difficulty);
	}
}

bust_slots *bust_slots_create(void)
{
	bust_slots *const s = bust_calloc(1, sizeof(*s));
	if (!s) {
		return NULL;
	}
	s->settings = bust_settings_create();
	if (!s->settings) {
		bust_free(s); return NULL;
	}
	s->current = -1;
	s->run_projection = s->file_projection = -1;
	for (int i = 0; i < BUST_SLOT_COUNT; i++) {
		progress_reset(&s->slots[i].progress);
	}
	return s;
}

typedef struct bust_slots_job bust_slots_job;
static bool writer_wait(bust_slots *s);

void bust_slots_destroy(bust_slots *const s)
{
	if (!s) {
		return;
	}
	(void)writer_wait(s);
	bust_settings_destroy(s->settings);
	bust_free(s);
}

/* The slot's own state, written into the original's block shape.
 *
 * The block carries the signature, the master word, the fourteen per-dancer
 * progress bytes and the score totals. The input bindings are the slot's
 * own, so they are written beside the block rather than inside it - the
 * original's block had no room for them. */
/* The custom dancers' progress (ids from BUST_ROSTER_DISC: the block holds the disc's 14 by id), in the slot's own text
 * file beside the block, by dancer code so a changed roster keeps each dancer's line:
 *   <code> <cleared> <played> <best score> <total score>
 * A code the roster does not have now is kept as read (its mod may come back). */
enum { ROSTER_KEEP = 4096 };
typedef struct { char kept[ROSTER_KEEP]; } roster_extra;
static roster_extra g_roster_kept[BUST_SLOT_COUNT + 1];

static void roster_path(char *const out, size_t n, char const *const path) { snprintf(out, n, "%.*s.roster", (int)(n - 10), path); }

static bool roster_any(char const *const kept)
{
	bool any = kept && kept[0];
	for (int i = BUST_ROSTER_DISC; i < bust_roster_count(); i++) {
		any = any || bust_roster_has(i);
	}
	return any;
}

static void roster_emit(bust_slot const *const slot, char const *const kept, bust_sink *const o)
{
	bust_progress const *const g = &slot->progress;
	for (int i = BUST_ROSTER_DISC; i < bust_roster_count(); i++) {
		if (bust_roster_has(i)) {
			bust_sink_printf(o, "%s %d %d %d %d\n", bust_roster_codes[i], g->records.cleared[i], g->dancer[i].played, g->dancer[i].best_score, g->dancer[i].total_score);
		}
	}
	if (kept) {
		bust_sink_write(o, kept, strlen(kept));
	}
}

static bool roster_write(bust_slot const *const slot, char const *const path, char const *const kept)
{
	char rp[1500];
	roster_path(rp, sizeof rp, path);
	if (!roster_any(kept)) {
		remove(rp); return true;
	}
	FILE *const f = fopen(rp, "w");
	if (!f) {
		return false;
	}
	bust_sink o;
	bust_sink_init(&o, f);
	roster_emit(slot, kept, &o);
	if (fclose(f) != 0) {
		o.ok = false;
	}
	return o.ok;
}

static void roster_read(bust_slot *const slot, char const *const path, char *const kept)
{
	bust_progress *const g = &slot->progress;
	char rp[1500], line[128];
	roster_path(rp, sizeof rp, path);
	if (kept) {
		kept[0] = 0;
	}
	FILE *const f = fopen(rp, "r");
	if (!f) {
		return;
	}
	while (fgets(line, sizeof line, f)) {
		char code[16];
		int cleared, played, best, total;
		if (sscanf(line, "%15s %d %d %d %d", code, &cleared, &played, &best, &total) != 5) {
			continue;
		}
		int const id = bust_roster_id(code);
		if (id >= BUST_ROSTER_DISC && id < BUST_ROSTER_MAX) {
			g->records.cleared[id] = cleared ? 1 : 0;
			g->dancer[id].played = played;
			g->dancer[id].best_score = best;
			g->dancer[id].total_score = total;
		} else if (id < 0 && kept && strlen(kept) + strlen(line) + 1 < ROSTER_KEEP) {
			strcat(kept, line);
		}
	}
	fclose(f);
}

static u64 slots_fingerprint(bust_slots const *s, bust_slot const *cur);

/* The slot's block as its file holds it. */
static void slot_pack(bust_slot const *const slot, bust_save *const out)
{
	bust_save s;
	bust_save_init(&s);
	bust_progress const *const g = &slot->progress;
	/* The original's own bytes: the clear/unlock record and the difficulty. */
	bust_records_pack(&g->records, s.payload);
	bust_save_set_difficulty(&s, (u8)g->difficulty);
	bust_mods_pack(&g->mods, s.payload + BUST_SAVE_MODS_OFFSET);
	bust_mods_pack_goofs(&g->mods, s.payload + BUST_SAVE_GOOFS_OFFSET);
	wr32(s.payload + BUST_SAVE_STORY_OFFSET, (u32)g->story_wins);
	wr32(s.payload + BUST_SAVE_STORY_OFFSET + 4, (u32)g->story_win_score);
	s.payload[BUST_SAVE_ORDER_OFFSET] = (u8)(g->mods.stage_order + 1);
	for (int i = 0; i < BUST_SAVE_NAME_LEN && slot->name[i]; i++) {
		s.payload[BUST_SAVE_NAME_OFFSET + i] = (u8)slot->name[i];
	}
	/* The marker that says the file carries the CRC-32 of the whole payload. */
	s.payload[BUST_SAVE_FORMAT_OFFSET] = BUST_SAVE_FORMAT_CRC;
	/* The port's counters, past the original's fields. */
	u8 *const counts = s.payload + 0xe0;
	wr32(counts + 0, (u32)g->songs_played);
	wr32(counts + 4, (u32)g->songs_cleared);
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		int played = g->dancer[i].played;
		if (played > 255) {
			played = 255;
		}
		if (played < 0) {
			played = 0;
		}
		counts[8 + i] = (u8)played;
	}
	/* The totals, past the original's fields: the block is 256 bytes, and
	 * the original used 48 of them. */
	u8 *const tail = s.payload + 0x50;
	wr32(tail + 0, (u32)g->best_score);
	wr32(tail + 4, (u32)g->best_combo);
	wr32(tail + 8, (u32)g->total_score);
	wr32(tail + 12, (u32)g->last_dancer);
	wr32(tail + 16, (u32)g->last_stage);
	/* The per-dancer scores, past the originals. */
	u8 *const dscores = tail + 32;
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		wr32(dscores + i * 8, (u32)g->dancer[i].best_score);
		wr32(dscores + i * 8 + 4, (u32)g->dancer[i].total_score);
	}
	*out = s;
}

/* The .keys file's bytes. */
static void keys_emit(bust_slot const *const slot, bust_sink *const o)
{
	/* The layout, little-endian: the u32 BUST_SLOT_KEYS_ACTIONS tag, a u32 action count, each action's BUST_ACTION_KEYS
	 * s32 keys (-1 an empty place), then BUST_FACE_COUNT (key, pad) s32 pairs for the face-button rebind. The older layout
	 * began with a u32 count (at most BUST_KEY_COUNT) of (key, pad button) u32 pairs. */
	u8 w[8];
	wr32(w, BUST_SLOT_KEYS_ACTIONS);
	wr32(w + 4, BUST_ACTION_COUNT);
	bust_sink_write(o, w, 8);
	for (int a = 0; a < BUST_ACTION_COUNT; a++) {
		for (int i = 0; i < BUST_ACTION_KEYS; i++) {
			wr32(w, (u32)bust_input_map_key(&slot->input, a, i));
			bust_sink_write(o, w, 4);
		}
	}
	for (int i = 0; i < BUST_FACE_COUNT; i++) {
		wr32(w, (u32)slot->rebind.key[i]);
		wr32(w + 4, (u32)slot->rebind.pad[i]);
		bust_sink_write(o, w, 8);
	}
}

static bool slot_write(bust_slot const *const slot, char const *const path)
{
	bust_save s;
	slot_pack(slot, &s);
	if (!bust_save_write(&s, path)) {
		return false;
	}

	/* The bindings, in the slot's own file beside the block. */
	char bpath[BUST_SLOT_DIR_MAX + 64], ktmp[BUST_SLOT_DIR_MAX + 72];
	snprintf(bpath, sizeof(bpath), "%.*s.keys", (int)(sizeof(bpath) - 8), path);
	/* written whole or not at all: a crash mid-write cannot leave a truncated bindings file */
	FILE *const f = bust_atomic_open(bpath, ktmp, sizeof ktmp, "wb");
	if (!f) {
		return false;
	}
	bust_sink o;
	bust_sink_init(&o, f);
	keys_emit(slot, &o);
	return bust_atomic_close(f, ktmp, bpath, o.ok);
}

static bool slot_read(bust_slot *const slot, char const *const path)
{
	bust_save s;
	if (!bust_save_read(&s, path)) {
		return false;
	}
	bust_progress *const g = &slot->progress;
	u8 const format = s.payload[BUST_SAVE_FORMAT_OFFSET];
	/* The marker is 0 (the earlier port layout), BUST_SAVE_FORMAT, or
	 * BUST_SAVE_FORMAT_CRC (whose CRC bust_save_read has checked). Anything
	 * else is damage: refuse the block rather than reinterpret it. */
	if (format != 0 && format != BUST_SAVE_FORMAT && format != BUST_SAVE_FORMAT_CRC) {
		return false;
	}
	if (format != 0) {
		bust_records_unpack(&g->records, s.payload);
		g->difficulty = bust_save_difficulty(&s);
		bust_mods_unpack(&g->mods, s.payload + BUST_SAVE_MODS_OFFSET);
		bust_mods_unpack_goofs(&g->mods, s.payload + BUST_SAVE_GOOFS_OFFSET);
		g->story_wins = rds32(s.payload + BUST_SAVE_STORY_OFFSET);
		g->story_win_score = rds32(s.payload + BUST_SAVE_STORY_OFFSET + 4);
		if (g->story_wins < 0 || g->story_win_score < 0) {
			g->story_wins = g->story_win_score = 0;
		}
		{ u8 const o = s.payload[BUST_SAVE_ORDER_OFFSET]; g->mods.stage_order = o >= 1 && o <= BUST_STAGE_ORDER_COUNT ? (u8)(o - 1) : 0; }
		{   /* the name, as bust_slots_set_name would keep it (a damaged one is the default) */
			char nm[BUST_SAVE_NAME_LEN + 1];
			memcpy(nm, s.payload + BUST_SAVE_NAME_OFFSET, BUST_SAVE_NAME_LEN);
			nm[BUST_SAVE_NAME_LEN] = 0;
			slot->name[0] = 0;
			bool ok = true;
			for (int i = 0; nm[i]; i++) {
				ok = ok && bust_slot_name_char((u8)nm[i]) == (u8)nm[i];
			}
			if (ok) {
				snprintf(slot->name, sizeof slot->name, "%s", nm);
			}
		}
		u8 const *const counts = s.payload + 0xe0;
		g->songs_played = rds32(counts + 0);
		g->songs_cleared = rds32(counts + 4);
		for (int i = 0; i < BUST_ROSTER_DISC; i++) {
			g->dancer[i].played = counts[8 + i];
		}
	} else {
		/* The earlier port layout: the record and the difficulty are not in
		 * their places, so they stay at their defaults. */
		u16 const master = bust_save_master(&s);
		g->songs_played = master & 0xff;
		g->songs_cleared = master >> 8;
		for (int i = 0; i < BUST_SAVE_FLAG_COUNT && i < BUST_ROSTER_MAX; i++) {
			g->dancer[i].played = bust_save_dancer_flag(&s, i);
		}
	}
	u8 const *const tail = s.payload + 0x50;
	g->best_score = rds32(tail + 0);
	g->best_combo = rds32(tail + 4);
	g->total_score = rds32(tail + 8);
	g->last_dancer = (int)rds32(tail + 12);
	g->last_stage = (int)rds32(tail + 16);
	u8 const *const dscores = tail + 32;
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		g->dancer[i].best_score = rds32(dscores + i * 8);
		g->dancer[i].total_score = rds32(dscores + i * 8 + 4);
	}
	/* The bindings. */
	bust_input_map_default(&slot->input);
	char bpath[BUST_SLOT_DIR_MAX + 64];
	snprintf(bpath, sizeof(bpath), "%.*s.keys", (int)(sizeof(bpath) - 8), path);
	FILE *const f = fopen(bpath, "rb");
	if (f) {
		u8 w[8];
		u32 count = 0;
		bool ok = fread(w, 1, 4, f) == 4;
		if (ok && rd32(w) == BUST_SLOT_KEYS_ACTIONS) {
			ok = fread(w, 1, 4, f) == 4;
			if (ok) {
				count = rd32(w);
			}
			if (count > 64) {
				ok = false;
			}
			for (u32 a = 0; a < count; a++) {
				if (!ok) {
					break;
				}
				s32 k[BUST_ACTION_KEYS];
				for (int i = 0; i < BUST_ACTION_KEYS; i++) {
					if (!ok) {
						break;
					}
					if (fread(w, 1, 4, f) != 4) {
						ok = false; break;
					}
					k[i] = rds32(w);
				}
				if (ok) {
					bust_input_map_set(&slot->input, (int)a, k[0], k[1]);
				}
			}
			if (ok && count < BUST_ACTION_MENU_UP) {   /* saved before the menus' arrows: they follow the player's directions */
				for (int d = 0; d < 4; d++) {
					bust_input_map_set(&slot->input, BUST_ACTION_MENU_UP + d, BUST_INPUT_NONE, BUST_INPUT_NONE);
				}
			}
			if (ok) {
				bust_input_map_add_escape(&slot->input);   /* Esc ESCAPE's alone, whatever the file says */
			}
		} else if (ok) {
			s32 legacy[BUST_KEY_COUNT];
			for (int k = 0; k < BUST_KEY_COUNT; k++) {
				legacy[k] = BUST_INPUT_NONE;
			}
			count = rd32(w);
			if (count > BUST_KEY_COUNT) {
				ok = false;
			}
			for (u32 i = 0; i < count; i++) {
				if (!ok) {
					break;
				}
				if (fread(w, 1, 8, f) != 8) {
					ok = false; break;
				}
				u32 const key = rd32(w), btn = rd32(w + 4);
				if (key < (u32)BUST_KEY_COUNT) {
					legacy[key] = (s32)btn;
				}
			}
			bust_input_map_from_legacy(&slot->input, legacy);
		}
		/* The rebind, kept only when it passes the same validation as a
		 * live rebind (bust_rebind_valid). */
		bust_rebind rb;
		bust_rebind_default(&rb);
		for (int i = 0; i < BUST_FACE_COUNT; i++) {
			if (!ok) {
				break;
			}
			if (fread(w, 1, 8, f) != 8) {
				ok = false; break;
			}
			rb.key[i] = (int)rds32(w);
			rb.pad[i] = (int)rds32(w + 4);
		}
		if (ok && bust_rebind_valid(&rb)) {
			slot->rebind = rb;
		}
		fclose(f);
	}
	return true;
}

/* The autosave's copy of a slot file: slotN.bin.autosave, and its .keys beside it (slot_write's own pair). */
static void copy_path(char *const out, size_t const n, char const *const slot_file) { snprintf(out, n, "%.*s.autosave", (int)(n - 10), slot_file); }

/* A slot's block and bindings as its files hold them: two slots with the same hash write the same bytes. */
static u64 slot_hash(bust_slot const *const slot)
{
	bust_sink o;
	bust_sink_init(&o, NULL);
	bust_save b;
	slot_pack(slot, &b);
	bust_sink_write(&o, b.payload, BUST_SAVE_PAYLOAD_SIZE);
	keys_emit(slot, &o);
	return o.hash;
}

/* What each of two progresses holds that the other lacks: the counters and the best scores only grow, the clear and unlock
 * record only gains flags, so the one further along holds more of them and nothing less. */
enum { AHEAD_SLOT = 1, AHEAD_COPY = 2, AHEAD_BOTH = AHEAD_SLOT | AHEAD_COPY };

static int order(int const a, int const b) { return a > b ? AHEAD_SLOT : a < b ? AHEAD_COPY : 0; }
static int order_flags(u8 const a, u8 const b) { return ((a & ~b) ? AHEAD_SLOT : 0) | ((b & ~a) ? AHEAD_COPY : 0); }

static int progress_order(bust_progress const *const a, bust_progress const *const b)
{
	int r = order(a->songs_played, b->songs_played) | order(a->songs_cleared, b->songs_cleared) | order(a->best_score, b->best_score)
		| order(a->best_combo, b->best_combo) | order(a->total_score, b->total_score) | order(a->story_wins, b->story_wins)
		| order(a->story_win_score, b->story_win_score);
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		r |= order(a->dancer[i].played, b->dancer[i].played) | order(a->dancer[i].best_score, b->dancer[i].best_score)
			| order(a->dancer[i].total_score, b->dancer[i].total_score);
	}
	bust_records const *const ra = &a->records, *const rb = &b->records;
	r |= order_flags(ra->clear_a, rb->clear_a) | order_flags(ra->clear_b, rb->clear_b) | order_flags(ra->unlock5, rb->unlock5)
		| order_flags(ra->unlock3, rb->unlock3);
	for (int i = 0; i < BUST_ROSTER_MAX; i++) {
		r |= order_flags(ra->cleared[i], rb->cleared[i]);
	}
	return r;
}

/* A slot read from `path` into a fresh state: the defaults first, so a damaged file leaves nothing stale. */
static bool slot_read_fresh(bust_slot *const slot, char const *const path)
{
	progress_reset(&slot->progress);
	bust_input_map_default(&slot->input);
	bust_rebind_default(&slot->rebind);
	slot->name[0] = 0;
	return slot_read(slot, path);
}

/* Slot i (its file `p`, read or not: `ok`) against its autosave copy, at load. The copy repairs or replaces a slot that is
 * damaged, missing or behind it; a copy missing, damaged or behind is written again; a slot and a copy each holding progress
 * the other lacks are left for the player (conflict). Returns whether the slot holds a save. */
static bool check_copy(bust_slots *const s, int const i, char const *const p, bool ok)
{
	bust_slot *const slot = &s->slots[i];
	char cp[1300];
	copy_path(cp, sizeof cp, p);
	bust_slot c = *slot;
	bool const copy_ok = slot_read_fresh(&c, cp);
	if (!ok && !copy_ok) {
		return false;
	}
	if (!ok) {
		*slot = c;
		bust_log("slots: slot %d was damaged or missing, restored from its autosave copy", i + 1);
		slot_write(slot, p);   /* restored in memory even when the file cannot be written now */
		return true;
	}
	if (!copy_ok) {
		slot_write(slot, cp);   /* none yet (a save from before the copies), or a damaged one */
		return true;
	}
	if (slot_hash(slot) == slot_hash(&c)) {
		return true;
	}
	int const ahead = progress_order(&slot->progress, &c.progress);
	if (ahead == AHEAD_BOTH) {
		s->conflict[i] = true;
		bust_log("slots: slot %d and its autosave copy each hold progress the other lacks: the player chooses", i + 1);
		return true;
	}
	if (ahead == AHEAD_COPY) {
		*slot = c;
		bust_log("slots: slot %d was behind its autosave copy, the copy taken", i + 1);
		slot_write(slot, p);
		return true;
	}
	slot_write(slot, cp);   /* the slot further along, or the same progress with other settings: the slot's are kept */
	return true;
}

/* Writes the shared settings, with a one-run projection replaced by the file's own. */
static void save_settings(bust_slots const *const s, char const *const path)
{
	bust_settings *const view = bust_settings_saved_view(s->settings);   /* the console's changes for the run left out */
	bust_settings const *const src = view ? view : s->settings;
	if (s->run_projection >= 0 && bust_settings_projection(src) == s->run_projection
		&& bust_settings_preset(src) == s->run_preset) {
		bust_settings_save_with_projection(src, path, s->file_projection, s->file_preset);
	} else {
		bust_settings_save(src, path);
	}
	bust_settings_destroy(view);
}

void bust_slots_run_projection(bust_slots *const s, int const kind)
{
	if (!s) {
		return;
	}
	if (s->run_projection < 0) {
		s->file_projection = bust_settings_projection(s->settings);
		s->file_preset = bust_settings_preset(s->settings);
	}
	s->run_projection = kind;
	bust_settings_set_projection(s->settings, kind);
	s->run_preset = bust_settings_preset(s->settings);
}

static void load_slot_files(bust_slots *s);

bool bust_slots_load(bust_slots *const s, char const *const dir)
{
	if (!s || !dir) {
		return false;
	}
	(void)writer_wait(s);
	snprintf(s->dir, sizeof(s->dir), "%s", dir);
	bust_save_mark_begin();
	/* The shared settings. */
	char spath[BUST_SLOT_DIR_MAX + 64];
	settings_path(spath, sizeof(spath), dir);
	bust_settings_load(s->settings, spath);
	load_slot_files(s);
	bust_save_mark_end();
	return true;
}

/* A hash of what slot_write and roster_write write for slot i. */
static u64 slot_files_fingerprint(bust_slot const *const slot, int const i)
{
	bust_sink o;
	bust_sink_init(&o, NULL);
	bust_save b;
	slot_pack(slot, &b);
	bust_sink_write(&o, b.payload, BUST_SAVE_PAYLOAD_SIZE);
	keys_emit(slot, &o);
	char const *const kept = g_roster_kept[i].kept;
	if (roster_any(kept)) {
		roster_emit(slot, kept, &o);
	}
	return o.hash;
}

/* The slots of the content played: a missing slot is unused; a damaged one is reported and left unused. */
static void load_slot_files(bust_slots *const s)
{
	char dir[BUST_SLOT_DIR_MAX];
	slot_dir(s, dir, sizeof dir);
	for (int i = 0; i < BUST_SLOT_COUNT; i++) {
		char p[1200];
		slot_path(p, sizeof(p), dir, i);
		bust_slot *const slot = &s->slots[i];
		/* Start from the defaults, so a damaged file does not leave
		 * stale state behind. */
		progress_reset(&slot->progress);
		bust_input_map_default(&slot->input);
		bust_rebind_default(&slot->rebind);
		slot->used = false;
		slot->name[0] = 0;   /* not another content's */
		bool ok = slot_read(slot, p);
		bool const from_file = ok;
		if (!ok) {
			/* No file, or a damaged one: an interrupted autosave may have
			 * left the complete new block beside it. */
			char tp[1300];
			snprintf(tp, sizeof(tp), "%s.tmp", p);
			progress_reset(&slot->progress);
			ok = slot_read(slot, tp);
		}
		s->conflict[i] = false;
		ok = check_copy(s, i, p, ok);
		if (ok) {
			roster_read(slot, p, g_roster_kept[i].kept);
		} else {
			g_roster_kept[i].kept[0] = 0;
		}
		/* Neither validates: the slot stays empty. */
		if (!ok) {
			progress_reset(&slot->progress);
			bust_input_map_default(&slot->input);
			bust_rebind_default(&slot->rebind);
		}
		slot->used = ok;
		/* check_copy rewrote a slot it restored; one taken from an interrupted autosave's leftovers is not in its file yet */
		s->file_valid[i] = ok && from_file;
		s->file_hash[i] = s->file_valid[i] ? slot_files_fingerprint(slot, i) : 0;
	}
	/* The slot in use: the one used last (the marker), else the first written one. */
	s->current = -1;
	{
		char lp[BUST_SLOT_DIR_MAX + 64];
		last_path(lp, sizeof(lp), dir);
		FILE *lf = fopen(lp, "rb");
		int n = -1;
		if (lf) {
			if (fscanf(lf, "%d", &n) != 1) {
				n = -1;
			}
			fclose(lf);
		}
		if (n >= 0 && n < BUST_SLOT_COUNT && s->slots[n].used) {
			s->current = n;
		}
	}
	for (int i = 0; s->current < 0 && i < BUST_SLOT_COUNT; i++) {
		if (s->slots[i].used) {
			s->current = i;
		}
	}
	apply_slot_difficulty(s);
	/* what the files hold now: bust_slots_changed is false until something changes */
	bust_slot const *const cur = bust_slots_current(s);
	s->saved_valid = cur && cur->used;
	if (s->saved_valid) {
		s->saved_hash = slots_fingerprint(s, cur);
	}
}

bool bust_slots_set_content(bust_slots *const s, u64 const key)
{
	if (!s || s->content == key) {
		return false;
	}
	(void)writer_wait(s);
	s->content = key;
	if (s->dir[0]) {
		bust_save_mark_begin();
		load_slot_files(s);
		bust_save_mark_end();
	} else {
		for (int i = 0; i < BUST_SLOT_COUNT; i++) {
			progress_reset(&s->slots[i].progress);
			bust_input_map_default(&s->slots[i].input);
			bust_rebind_default(&s->slots[i].rebind);
			s->slots[i].used = false;
			s->slots[i].name[0] = 0;
		}
		s->current = -1;
		s->saved_valid = false;
	}
	return true;
}

/* Writes slot i's block, its copy and its roster into the slot directory sd, recording what its files hold. */
static bool slot_files_write(bust_slots *const s, int const i, char const *const sd)
{
	char p[1200];
	slot_path(p, sizeof(p), sd, i);
	char cp[1300];
	copy_path(cp, sizeof cp, p);
	bust_slot const *const slot = &s->slots[i];
	return slot_write(slot, p) && slot_write(slot, cp) && roster_write(slot, p, g_roster_kept[i].kept);
}

static bool slots_save(bust_slots *const s, char const *const dir)
{
	if (!s || !dir) {
		return false;
	}
	(void)writer_wait(s);
	bust_slot *const cur = bust_slots_current(s);
	if (cur && s->dir[0] && !strcmp(dir, s->dir)) {
		/* the directory loaded: only what differs from its files */
		bool ok = bust_slots_autosave(s);
		char sd[BUST_SLOT_DIR_MAX];
		slot_dir(s, sd, sizeof sd);
		for (int i = 0; i < BUST_SLOT_COUNT; i++) {
			if (i == s->current || !s->slots[i].used) {
				continue;
			}
			u64 const fp = slot_files_fingerprint(&s->slots[i], i);
			if (s->file_valid[i] && fp == s->file_hash[i]) {
				continue;
			}
			bool const w = bust_make_dirs(sd) && slot_files_write(s, i, sd);
			s->file_valid[i] = w;
			s->file_hash[i] = fp;
			ok = ok && w;
		}
		return ok;
	}
	if (!bust_make_dirs(dir)) {
		return false;   /* the first save makes the configuration directory */
	}
	/* The slot in use takes the difficulty the settings screen set. */
	if (cur) {
		cur->progress.difficulty = bust_settings_difficulty(s->settings);
	}
	/* The shared settings, in one file beside the slots. */
	char spath[BUST_SLOT_DIR_MAX + 64];
	settings_path(spath, sizeof(spath), dir);
	save_settings(s, spath);
	/* The slots, in the content's directory (beside the settings when the dir is theirs). */
	bool ok = true;
	char sd[BUST_SLOT_DIR_MAX];
	if (strcmp(dir, s->dir)) {
		snprintf(sd, sizeof sd, "%.*s", BUST_SLOT_DIR_MAX - 1, dir);
	} else {
		slot_dir(s, sd, sizeof sd);
	}
	if (!bust_make_dirs(sd)) {
		return false;
	}
	for (int i = 0; i < BUST_SLOT_COUNT; i++) {
		if (s->slots[i].used && !slot_files_write(s, i, sd)) {
			ok = false;
		}
	}
	write_last(s);
	return ok;
}

/* A hash of what bust_slots_autosave writes: the shared settings as save_settings writes them, the slot in use's block, its
 * bindings and roster files, and which slot is in use. */
static u64 slots_fingerprint(bust_slots const *const s, bust_slot const *const cur)
{
	bust_sink o;
	bust_sink_init(&o, NULL);
	u64 h[2];
	bust_settings *const view = bust_settings_saved_view(s->settings);   /* what save_settings writes */
	bust_settings const *const src = view ? view : s->settings;
	bool const run = s->run_projection >= 0 && bust_settings_projection(src) == s->run_projection
		&& bust_settings_preset(src) == s->run_preset;
	h[0] = bust_settings_fingerprint(src, run ? s->file_projection : -1, run ? s->file_preset : -1);
	bust_settings_destroy(view);
	h[1] = (u64)(s64)s->current;
	bust_sink_write(&o, h, sizeof h);
	bust_save b;
	slot_pack(cur, &b);
	bust_sink_write(&o, b.payload, BUST_SAVE_PAYLOAD_SIZE);
	keys_emit(cur, &o);
	char const *const kept = g_roster_kept[s->current].kept;
	if (roster_any(kept)) {
		roster_emit(cur, kept, &o);
	}
	return o.hash;
}

bool bust_slots_changed(bust_slots const *const s)
{
	if (!s || !s->dir[0]) {
		return false;
	}
	bust_slot const *const cur = bust_slots_current((bust_slots *)s);
	if (!cur) {
		return false;
	}
	bust_slot c = *cur;
	c.progress.difficulty = bust_settings_difficulty(s->settings);
	return !s->saved_valid || slots_fingerprint(s, &c) != s->saved_hash;
}

/* ---- an autosave's files ---- */

/* An autosave is a list of file operations with their bytes, made from what is to be saved (job_make) and run in order
 * (job_run): where it was made for bust_slots_autosave, by a thread of its own for bust_slots_autosave_begin. The thread
 * reads its job alone. One job at a time: writer_wait ends the one in flight, and every function here that reads or
 * writes the save folder calls it first. */
typedef enum { OP_DIRS, OP_WRITE, OP_ATOMIC, OP_REPLACE, OP_REMOVE } op_kind;
/* What an operation that fails does to its job: nothing, mark it failed, or mark it and end it there. */
typedef enum { FAIL_PASSES, FAIL_MARKS, FAIL_ENDS } op_fail;

typedef struct {
	u8 kind, fail;
	bool needs_ok;   /* skipped once the job is marked failed */
	bool text;       /* OP_WRITE: the file is opened as text, as the settings' and the roster's are */
	char *path;
	char *to;        /* OP_REPLACE: the file `path` becomes */
	u8 *data;        /* OP_WRITE, OP_ATOMIC: the file's bytes */
	size_t size;
} save_op;

enum { SAVE_OPS = 12 };
struct bust_slots_job {
	save_op ops[SAVE_OPS];
	int count;
	int slot;          /* the slot written */
	bool built;        /* every path and block was allocated */
	bool ok;           /* the result, the caller's to read once the job has run */
	bool threaded;
	atomic_bool done;  /* the thread has run the job */
	pthread_t thread;
};

/* A copy of a path for the job to keep. */
static char *job_path(bust_slots_job *const j, char const *const path)
{
	size_t const n = strlen(path) + 1;
	char *const copy = bust_alloc(n);
	if (!copy) {
		j->built = false;
		return NULL;
	}
	memcpy(copy, path, n);
	return copy;
}

/* The job's next operation, on `path`. job_make's list is fixed and fits SAVE_OPS. */
static save_op *job_op(bust_slots_job *const j, op_kind const kind, op_fail const fail, bool const needs_ok, char const *const path)
{
	save_op *const op = &j->ops[j->count < SAVE_OPS ? j->count++ : SAVE_OPS - 1];
	op->kind = (u8)kind;
	op->fail = (u8)fail;
	op->needs_ok = needs_ok;
	bust_free(op->path);
	op->path = job_path(j, path);
	return op;
}

/* The operation's bytes: a copy of p, or (take) p itself, a block from a memory sink. */
static void op_bytes(bust_slots_job *const j, save_op *const op, void const *const p, size_t const n, bool const take)
{
	if (!p && n) {
		j->built = false;
		return;
	}
	op->size = n;
	if (take) {
		op->data = (u8 *)p;
		return;
	}
	op->data = bust_alloc(n ? n : 1);
	if (!op->data) {
		j->built = false;
		return;
	}
	if (n) {
		memcpy(op->data, p, n);
	}
}

static void job_free(bust_slots_job *const j)
{
	if (!j) {
		return;
	}
	for (int i = 0; i < j->count; i++) {
		bust_free(j->ops[i].path);
		bust_free(j->ops[i].to);
		bust_free(j->ops[i].data);
	}
	bust_free(j);
}

/* The files of the slot in use and of the shared settings, as a job: the settings, then the slot's block and bindings
 * beside it under temporary names and renamed over the slot's, its roster, its copy, and the slot to load next start. */
static bust_slots_job *job_make(bust_slots const *const s, bust_slot const *const cur)
{
	bust_slots_job *const j = bust_calloc(1, sizeof *j);
	if (!j) {
		return NULL;
	}
	j->built = true;
	j->slot = s->current;
	char spath[BUST_SLOT_DIR_MAX + 64], sd[BUST_SLOT_DIR_MAX], lp[BUST_SLOT_DIR_MAX + 64];
	char path[1200], tmp[1300], keys[1300], tmpkeys[1400], cp[1300], cpkeys[1400], rp[1500];
	settings_path(spath, sizeof spath, s->dir);
	slot_dir(s, sd, sizeof sd);
	slot_path(path, sizeof path, sd, s->current);
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	snprintf(keys, sizeof keys, "%.*s.keys", (int)(sizeof keys - 8), path);
	snprintf(tmpkeys, sizeof tmpkeys, "%s.keys", tmp);
	copy_path(cp, sizeof cp, path);
	snprintf(cpkeys, sizeof cpkeys, "%s.keys", cp);
	roster_path(rp, sizeof rp, path);
	last_path(lp, sizeof lp, sd);

	/* the bytes: the settings' text with a one-run projection replaced by the file's own (save_settings), the block, the
	 * bindings, the roster's text */
	bust_settings *const view = bust_settings_saved_view(s->settings);
	bust_settings const *const src = view ? view : s->settings;
	bool const run = s->run_projection >= 0 && bust_settings_projection(src) == s->run_projection && bust_settings_preset(src) == s->run_preset;
	size_t settings_n = 0;
	u8 *const settings = bust_settings_file_bytes(src, run ? s->file_projection : -1, run ? s->file_preset : -1, &settings_n);
	bust_settings_destroy(view);
	bust_save b;
	slot_pack(cur, &b);
	u8 block[BUST_SAVE_FILE_SIZE_CRC];
	size_t const block_n = bust_save_file_bytes(&b, block);
	bust_sink k;
	bust_sink_init_mem(&k);
	keys_emit(cur, &k);
	char const *const kept = g_roster_kept[s->current].kept;
	char last[16];
	int const last_n = snprintf(last, sizeof last, "%d\n", s->current);

	(void)job_op(j, OP_DIRS, FAIL_ENDS, false, s->dir);
	save_op *op = NULL;
	if (settings) {   /* no memory for its text: the file stays as it is */
		op = job_op(j, OP_WRITE, FAIL_PASSES, false, spath);
		op->text = true;
		op_bytes(j, op, settings, settings_n, true);
	}
	(void)job_op(j, OP_DIRS, FAIL_ENDS, false, sd);
	op_bytes(j, job_op(j, OP_ATOMIC, FAIL_ENDS, false, tmp), block, block_n, false);
	u8 const *const bindings = k.ok ? k.mem : NULL;
	if (!k.ok) {   /* no memory for the bindings' text: no file is written empty over the player's */
		j->built = false;
	}
	op_bytes(j, job_op(j, OP_ATOMIC, FAIL_ENDS, false, tmpkeys), bindings, k.len, false);
	char const *const from[2] = { tmp, tmpkeys }, *const onto[2] = { path, keys };
	for (int i = 0; i < 2; i++) {
		op = job_op(j, OP_REPLACE, FAIL_MARKS, true, from[i]);
		op->to = job_path(j, onto[i]);
	}
	if (roster_any(kept)) {
		bust_sink r;
		bust_sink_init_mem(&r);
		roster_emit(cur, kept, &r);
		op = job_op(j, OP_WRITE, FAIL_MARKS, true, rp);
		op->text = true;
		op_bytes(j, op, r.ok ? r.mem : NULL, r.len, true);
		if (!r.ok) {
			bust_free(r.mem);
			j->built = false;
		}
	} else {
		(void)job_op(j, OP_REMOVE, FAIL_PASSES, true, rp);
	}
	/* the copy, after the slot: the next start checks one against the other */
	op_bytes(j, job_op(j, OP_ATOMIC, FAIL_MARKS, true, cp), block, block_n, false);
	op_bytes(j, job_op(j, OP_ATOMIC, FAIL_MARKS, true, cpkeys), bindings, k.len, false);
	bust_free(k.mem);
	if (last_n > 0) {
		op_bytes(j, job_op(j, OP_ATOMIC, FAIL_PASSES, false, lp), last, (size_t)last_n, false);
	}
	if (!j->built) {
		job_free(j);
		return NULL;
	}
	return j;
}

static bool op_run(save_op const *const op)
{
	switch (op->kind) {
	case OP_DIRS:
		return bust_make_dirs(op->path);
	case OP_WRITE: {
		FILE *const f = fopen(op->path, op->text ? "w" : "wb");
		if (!f) {
			return false;
		}
		bool ok = fwrite(op->data, 1, op->size, f) == op->size;
		if (fclose(f) != 0) {
			ok = false;
		}
		return ok;
	}
	case OP_ATOMIC: {   /* whole or not at all: a temporary beside it, flushed to the disk, renamed over it */
		char tmp[1500];
		FILE *const f = bust_atomic_open(op->path, tmp, sizeof tmp, "wb");
		if (!f) {
			return false;
		}
		return bust_atomic_close(f, tmp, op->path, fwrite(op->data, 1, op->size, f) == op->size);
	}
	case OP_REPLACE:
		return bust_replace_file(op->path, op->to);
	case OP_REMOVE:
		remove(op->path);
		return true;
	default:
		return false;
	}
}

static void job_run(bust_slots_job *const j)
{
	static char const *const verb[] = { "make", "write", "write", "replace", "remove" };
	j->ok = true;
	bust_save_mark_begin();
	for (int i = 0; i < j->count; i++) {
		save_op const *const op = &j->ops[i];
		if (op->needs_ok && !j->ok) {
			continue;
		}
		if (op_run(op) || op->fail == FAIL_PASSES) {
			continue;
		}
		bust_errorf("autosave: could not %s %s\n", verb[op->kind], op->kind == OP_REPLACE ? op->to : op->path);
		j->ok = false;
		if (op->fail == FAIL_ENDS) {
			break;
		}
	}
	bust_save_mark_end();
}

static void *job_thread(void *const arg)
{
	bust_slots_job *const j = arg;
	job_run(j);
	atomic_store(&j->done, true);
	return NULL;
}

/* The job in flight ended and its result taken: false when it failed, and its files are then due again. */
static bool writer_wait(bust_slots *const s)
{
	bust_slots_job *const j = s->job;
	if (!j) {
		return true;
	}
	if (j->threaded) {
		pthread_join(j->thread, NULL);
	}
	bool const ok = j->ok;
	if (!ok) {
		s->saved_valid = false;
		s->file_valid[j->slot] = false;
	}
	job_free(j);
	s->job = NULL;
	return ok;
}

/* The autosave's job made and started, on a thread when asked and there is one; false when nothing could be started.
 * What the files hold is recorded as written here, and taken back by writer_wait when the job fails. */
static bool autosave_start(bust_slots *const s, bool const threaded)
{
	if (!s || !s->dir[0]) {
		return false;
	}
	bust_slot *const cur = bust_slots_current(s);
	if (!cur) {
		return false;
	}
	(void)writer_wait(s);
	cur->used = true;
	cur->progress.difficulty = bust_settings_difficulty(s->settings);
	u64 const fp = slots_fingerprint(s, cur);
	if (s->saved_valid && fp == s->saved_hash) {
		return true;   /* nothing to write: the files hold this already */
	}
	bust_slots_job *const j = job_make(s, cur);
	if (!j) {
		bust_errorf("autosave: no memory for the files of %s\n", s->dir);
		return false;
	}
	s->conflict[s->current] = false;
	s->saved_valid = true;
	s->saved_hash = fp;
	s->file_valid[s->current] = true;
	s->file_hash[s->current] = slot_files_fingerprint(cur, s->current);
	s->job = j;
	j->threaded = threaded && pthread_create(&j->thread, NULL, job_thread, j) == 0;
	if (!j->threaded) {
		job_run(j);
	}
	return true;
}

bool bust_slots_autosave(bust_slots *const s)
{
	return autosave_start(s, false) && writer_wait(s);
}

void bust_slots_autosave_begin(bust_slots *const s)
{
	(void)autosave_start(s, true);
}

bool bust_slots_flush(bust_slots *const s)
{
	return !s || writer_wait(s);
}

void bust_slots_poll(bust_slots *const s)
{
	if (s && s->job && (!s->job->threaded || atomic_load(&s->job->done))) {
		(void)writer_wait(s);
	}
}

bool bust_slots_select(bust_slots *const s, int const slot)
{
	if (!s || slot < 0 || slot >= BUST_SLOT_COUNT) {
		return false;
	}
	(void)writer_wait(s);
	/* Leaving a slot keeps the difficulty the player set on it. */
	bust_slot *const prev = bust_slots_current(s);
	if (prev) {
		prev->progress.difficulty = bust_settings_difficulty(s->settings);
	}
	s->current = slot;
	write_last(s);
	/* A slot that has been written brings its difficulty; a fresh one keeps
	 * what is set. */
	if (s->slots[slot].used) {
		apply_slot_difficulty(s);
	}
	return true;
}

bust_slot *bust_slots_current(bust_slots *const s)
{
	if (!s || s->current < 0 || s->current >= BUST_SLOT_COUNT) {
		return NULL;
	}
	return &s->slots[s->current];
}

static bool slots_delete(bust_slots *const s, int const slot)
{
	if (!s || slot < 0 || slot >= BUST_SLOT_COUNT) {
		return false;
	}
	(void)writer_wait(s);
	/* The slot's files go, and the slot becomes empty again. */
	if (s->dir[0]) {
		char p[BUST_SLOT_DIR_MAX + 64], sd[BUST_SLOT_DIR_MAX];
		slot_dir(s, sd, sizeof sd);
		slot_path(p, sizeof(p), sd, slot);
		remove(p);
		char bpath[BUST_SLOT_DIR_MAX + 64];
		snprintf(bpath, sizeof(bpath), "%.*s.keys", (int)(sizeof(bpath) - 8), p);
		remove(bpath);
		/* An interrupted autosave's leftovers would bring the slot back
		 * at the next load. */
		char tp[BUST_SLOT_DIR_MAX + 80];
		snprintf(tp, sizeof(tp), "%s.tmp", p);
		remove(tp);
		snprintf(tp, sizeof(tp), "%s.tmp.keys", p);
		remove(tp);
		char rp[BUST_SLOT_DIR_MAX + 80];
		roster_path(rp, sizeof rp, p);
		remove(rp);
		char cp[BUST_SLOT_DIR_MAX + 80], ck[BUST_SLOT_DIR_MAX + 90];
		copy_path(cp, sizeof cp, p);
		snprintf(ck, sizeof ck, "%s.keys", cp);
		remove(cp);
		remove(ck);   /* the autosave copy would bring the slot back at the next load */
		s->conflict[slot] = false;
		g_roster_kept[slot].kept[0] = 0;
	}
	bust_slot *const sl = &s->slots[slot];
	progress_reset(&sl->progress);
	bust_input_map_default(&sl->input);
	bust_rebind_default(&sl->rebind);
	sl->used = false;
	sl->name[0] = 0;
	s->file_valid[slot] = false;
	if (s->current == slot) {
		s->saved_valid = false;   /* its files are gone */
		s->current = -1;
		for (int i = 0; i < BUST_SLOT_COUNT; i++) {
			if (s->slots[i].used) {
				s->current = i; break;
			}
		}
	}
	return true;
}

int bust_slots_conflict(bust_slots const *const s)
{
	for (int i = 0; s && i < BUST_SLOT_COUNT; i++) {
		if (s->conflict[i]) {
			return i;
		}
	}
	return -1;
}

static bool slots_resolve(bust_slots *const s, int const slot, bool const use_copy)
{
	if (!s || slot < 0 || slot >= BUST_SLOT_COUNT || !s->conflict[slot] || !s->dir[0]) {
		return false;
	}
	(void)writer_wait(s);
	s->conflict[slot] = false;
	char sd[BUST_SLOT_DIR_MAX], p[BUST_SLOT_DIR_MAX + 64], cp[BUST_SLOT_DIR_MAX + 80];
	slot_dir(s, sd, sizeof sd);
	slot_path(p, sizeof p, sd, slot);
	copy_path(cp, sizeof cp, p);
	bust_slot *const sl = &s->slots[slot];
	bool ok;
	if (use_copy) {
		bust_slot c = *sl;
		if (!slot_read_fresh(&c, cp)) {
			return false;
		}
		*sl = c;
		ok = slot_write(sl, p);
	} else {
		ok = slot_write(sl, cp);
	}
	bust_log("slots: slot %d %s", slot + 1, use_copy ? "takes its autosave copy" : "kept, its autosave copy written again");
	if (slot == s->current) {
		apply_slot_difficulty(s);
		s->saved_valid = ok;
		s->saved_hash = slots_fingerprint(s, sl);
	}
	return ok;
}

void bust_slots_slot_name(bust_slots const *const s, int const slot, char *const out, int const out_size)
{
	if (!out || out_size <= 0) {
		return;
	}
	out[0] = 0;
	if (!s || slot < 0 || slot >= BUST_SLOT_COUNT) {
		return;
	}
	if (s->slots[slot].name[0]) {
		snprintf(out, (size_t)out_size, "%s", s->slots[slot].name);
	} else {
		snprintf(out, (size_t)out_size, "%s %d", bust_tr_text("slots.slot"), slot + 1);
	}
}

int bust_slot_name_char(int c)
{
	if (c >= 'a' && c <= 'z') {
		c -= 'a' - 'A';
	}
	if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '.' || c == '!' || c == '?') {
		return c;
	}
	return 0;
}

bool bust_slots_set_name(bust_slots *const s, int const slot, char const *const name)
{
	if (!s || slot < 0 || slot >= BUST_SLOT_COUNT) {
		return false;
	}
	char *const out = s->slots[slot].name;
	int n = 0;
	char const *p = name;
	while (p && *p && n < BUST_SLOT_NAME_MAX) {
		int const c = bust_slot_name_char((u8)*p);
		if (c && !(c == ' ' && n == 0)) {
			out[n++] = (char)c;
		}
		p++;
	}
	while (n > 0 && out[n - 1] == ' ') {
		n--;
	}
	out[n] = 0;
	return true;
}

/* The entries that read or write the save folder themselves, under the saves' mark (save_mark.h); the writer's job and
 * the loads mark their own. */
bool bust_slots_save(bust_slots *const s, char const *const dir)
{
	bust_save_mark_begin();
	bool const ok = slots_save(s, dir);
	bust_save_mark_end();
	return ok;
}

bool bust_slots_delete(bust_slots *const s, int const slot)
{
	bust_save_mark_begin();
	bool const ok = slots_delete(s, slot);
	bust_save_mark_end();
	return ok;
}

bool bust_slots_resolve(bust_slots *const s, int const slot, bool const use_copy)
{
	bust_save_mark_begin();
	bool const ok = slots_resolve(s, slot, use_copy);
	bust_save_mark_end();
	return ok;
}
