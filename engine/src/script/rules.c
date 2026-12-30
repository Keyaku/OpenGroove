/* rules.c — the rule tables as content (rules.h). */
#include "rules.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../util/math.h"
#include "mod_files.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum {
	CUT_ROW_SIZE = 194,
	CUT_ROWS = 7,
	LADDER_ROWS = 4,   /* mode13_init draws rand() % 4 */
};

typedef struct {
	bool present, camera;
	bust_data d;
	bool dancer[BUST_DANCERS];
	bool has_ratan;
	s16 ratan[1025];
	u16 tl_tab[BUST_CAM_TL_ENTRIES];
	u8 cut_rows[BUST_CAM_MAX_CUT_ROWS][CUT_ROW_SIZE];
	int cut_row_count;
	s32 neutral_eye[3], neutral_target[3];
	bool derive_free[BUST_DANCERS];   /* a dancer whose file has a [moveset] but no matcher lists: the free lists are derived */
	bool defaults;                    /* the shared tables are the engine's (data/rules_default.bdat) */
	bool has_template;                /* the defaults file's [moveset] and [dancer]: the rows of a dancer without its own */
	bust_move_entry t_set[BUST_SET_ENTRIES];
	bust_steps t_steps[BUST_SET_ENTRIES];
	s8 t_idle[8];
	u8 t_attack[2];
	u16 t_win;
} rules;

static rules g_rules, g_stage;

/* ---- writing ---------------------------------------------------------------------------------------------------- */

static void w_steps(FILE *const f, bust_steps const *s)
{
	fprintf(f, " %d", s->n);
	for (int i = 0; i < s->len; i++) {
		fprintf(f, " %d", s->step[i]);
	}
}

static void w_set(FILE *const f, char const *const name, char const *const note, bust_match_set const *const set)
{
	fprintf(f, "\n[%s]   # %s: rec[] = slot code n steps... (code -1: the decoy at a list's head)\nslots =", name, note);
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		if (set->slot[s].present) {
			fprintf(f, " %d", s);
		}
	}
	fprintf(f, "\n");
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		for (int k = 0; set->slot[s].present && k < set->slot[s].count; k++) {
			fprintf(f, "rec[] = %d %d", s, (int)set->slot[s].rec[k].code);
			w_steps(f, &set->slot[s].rec[k].steps);
			fprintf(f, "\n");
		}
	}
}

void bust_rules_extract_dancer(FILE *const f, bust_data const *const d, int const id)
{
	if (!d || id < 0 || id >= BUST_EXE_DANCERS) {
		return;
	}
	fprintf(f, "\n[rules]   # the EXE's per-dancer rule rows (game/tables.h)\nidle_anim =");
	for (int i = 0; i < 8; i++) {
		fprintf(f, " %d", d->idle_anim[id][i]);
	}
	fprintf(f, "   # the miss clips (0x80054d18)\nattack_anim = %d %d   # the attack's clip and effect, 0xff none (0x80054fcc)\n", d->attack_anim[id][0], d->attack_anim[id][1]);
	fprintf(f, "win_reaction = 0x%x   # 0x80054f90\nhud_name = \"%s\"   # the HUD's name plate (0x80054d98)\nname_x_p1 = %d   # 0x80054dd0\n",
		d->win_reaction[id], d->name[id], d->name_x_p1[id]);
	fprintf(f, "\n[moveset]   # 3 chain tiers x 4 (0x80056d64): entry[] = enth score n steps...\n");
	for (int i = 0; i < BUST_SET_ENTRIES; i++) {
		fprintf(f, "entry[] = %d %d", d->set[id][i].enth, d->set[id][i].score);
		w_steps(f, &d->set_steps[id][i]);
		fprintf(f, "\n");
	}
	w_set(f, "free_lists", "the free sections' matcher lists (0x80056cf4)", &d->free_lists[id]);
	w_set(f, "turn_lists", "the turns' matcher lists (0x80056d2c)", &d->turn_lists[id]);
}

bool bust_rules_extract(bust_exe const *const exe, bust_data const *const d, char const *const dir, char const (*codes)[8], int const ncodes)
{
	bust_camdir *const c = bust_calloc(1, sizeof *c);
	if (!c || !bust_camdir_load(c, exe)) {
		bust_free(c); return false;
	}
	char path[1200];
	snprintf(path, sizeof path, "%s/rules.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		bust_free(c); return false;
	}
	fprintf(f, "# Generated from the disc's EXE by bust_content_extract: game data, never commit.\n\n[rules]\nlevel_thresh =");
	for (int i = 0; i < 7; i++) {
		fprintf(f, " %d", d->level_thresh[i]);
	}
	fprintf(f, "   # the gauge thresholds (0x80054f80)\nslot_mask =");
	for (int i = 0; i < BUST_MATCH_SLOTS; i++) {
		fprintf(f, " 0x%x", d->slot_mask[i]);
	}
	fprintf(f, "   # the matcher's slot masks (0x80055024)\ncombo_effect =");
	for (int i = 0; i < 10; i++) {
		fprintf(f, " 0x%x", d->combo_effect[i]);
	}
	fprintf(f, "   # reaction ids (0x80054fac)\ndummy_steps =");
	w_steps(f, &d->dummy_steps);
	fprintf(f, "   # the free section's prompt with no last move (0x80055a98)\n");
	fprintf(f, "\n[ladder]   # the runs' opponent orders (0x80054ce8), one drawn at random: row[] = dancer codes\n");
	for (int r = 0; r < LADDER_ROWS; r++) {
		fprintf(f, "row[] =");
		for (int k = 0; k < BUST_LADDER_COLS; k++) {
			int const id = (s8)d->ladder[r][k];
			if (id >= 0 && id < ncodes) {
				fprintf(f, " %s", codes[id]);
			}
		}
		fprintf(f, "\n");
	}
	fprintf(f, "\n[signature: move_a move_b move_c]   # the signature moves' rows (0x80054e20; a dancer's signature_row)\n");
	for (int r = 0; r < 5; r++) {
		fprintf(f, "%d %d %d\n", d->signature[r][0], d->signature[r][1], d->signature[r][2]);
	}
	fprintf(f, "\n[moves]   # the plain move codes' records (0x80056754): move[] = code enth score n steps...\n");
	for (int k = 0; k < BUST_MOVE_CODES; k++) {
		fprintf(f, "move[] = %d %d %d", k, d->move[k].enth, d->move[k].score);
		w_steps(f, &d->move_steps[k]);
		fprintf(f, "\n");
	}
	fprintf(f, "\n[camera]   # the camera director's tables (game/camdir.h)\nneutral_eye = %d %d %d   # 0x80051ae0\nneutral_target = %d %d %d   # 0x80051af0\ntimeline =",
		(int)c->neutral_eye[0], (int)c->neutral_eye[1], (int)c->neutral_eye[2], (int)c->neutral_target[0], (int)c->neutral_target[1], (int)c->neutral_target[2]);
	for (int i = 0; i < BUST_CAM_TL_ENTRIES; i++) {
		fprintf(f, " 0x%x", c->tl_tab[i]);
	}
	fprintf(f, "   # 0x80051b00\n");
	for (int r = 0; r < c->cut_row_count; r++) {
		fprintf(f, "cut[] =");
		for (int k = 0; k < CUT_ROW_SIZE; k++) {
			fprintf(f, " %d", c->cut_rows[r][k]);
		}
		fprintf(f, r ? "\n" : "   # the cut rows (0x80051590), 194 bytes each\n");
	}
	fprintf(f, "\n[ratan: value]   # ratan2's arctangent of i / 1024, 4096 a turn (0x800608f8)\n");
	for (int i = 0; i < 1025; i++) {
		fprintf(f, "%d\n", bust_exe_s16(exe, BUST_ADDR_RATAN_TABLE + 2u * (u32)i));
	}
	bust_free(c);
	return fclose(f) == 0;
}

/* ---- deriving the matcher lists ----------------------------------------------------------------------------------- */

/* The single-button slots (slot_mask 0x4 0x1 0x8 0x2 at slots 6 .. 9): a record goes to the slot of its last face step,
 * which is the button whose press triggers the search. */
static int face_slot(u8 const face)
{
	switch (face) {
	case 4: return 6;
	case 1: return 7;
	case 8: return 8;
	case 2: return 9;
	default: return -1;
	}
}

static void put_rec(bust_match_set *const set, s32 const code, s16 const score, bust_steps const *const st, s16 *const scores)
{
	if (!st->len) {
		return;
	}
	int const sl = face_slot(st->step[st->len - 1]);
	if (sl < 0 || set->slot[sl].count >= BUST_MATCH_RECS) {
		return;
	}
	bust_match_slot *const m = &set->slot[sl];
	if (!m->present) {   /* the decoy first: the button alone pressed three times (the triangle four), code -1 */
		m->present = true;
		bust_match_rec *const dr = &m->rec[m->count++];
		memset(dr, 0, sizeof *dr);
		dr->code = -1;
		dr->steps.len = dr->steps.n = st->step[st->len - 1] == 1 ? 4 : 3;
		memset(dr->steps.step, st->step[st->len - 1], dr->steps.len);
	}
	if (m->count >= BUST_MATCH_RECS) {
		return;
	}
	scores[sl * BUST_MATCH_RECS + m->count] = score;
	m->rec[m->count].code = code;
	m->rec[m->count].steps = *st;
	m->count++;
}

/* Every slot after its decoy: the longer records first (a record that holds a shorter one in order is tried before it),
 * then the higher score, then the lower code. */
static void sort_set(bust_match_set *const set, s16 *const scores)
{
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		bust_match_slot *const m = &set->slot[s];
		s16 *const sc = scores + s * BUST_MATCH_RECS;
		for (int i = 2; i < m->count; i++) {
			for (int k = i; k > 1; k--) {
				bust_match_rec const *const a = &m->rec[k - 1], *const b = &m->rec[k];
				bool const swap = b->steps.len != a->steps.len ? b->steps.len > a->steps.len : sc[k] != sc[k - 1] ? sc[k] > sc[k - 1] : b->code < a->code;
				if (!swap) {
					break;
				}
				bust_match_rec const t = m->rec[k]; m->rec[k] = m->rec[k - 1]; m->rec[k - 1] = t;
				s16 const u = sc[k]; sc[k] = sc[k - 1]; sc[k - 1] = u;
			}
		}
	}
}

void bust_rules_derive_free(bust_data const *const d, bust_match_set *const out)
{
	static s16 scores[BUST_MATCH_SLOTS * BUST_MATCH_RECS];
	memset(out, 0, sizeof *out);
	for (int k = 1; k < BUST_MOVE_CODES; k++) {
		put_rec(out, k, d->move[k].score, &d->move_steps[k], scores);
	}
	static bust_steps const attack = { 1, { 1 }, 1 }, steal = { 1, { 8 }, 1 };   /* the attack (110): triangle; the steal (170): square */
	put_rec(out, 110, 0, &attack, scores);
	put_rec(out, 170, 0, &steal, scores);
	sort_set(out, scores);
}

void bust_rules_derive_turn(bust_data const *const d, int const id, bust_match_set *const out)
{
	static s16 scores[BUST_MATCH_SLOTS * BUST_MATCH_RECS];
	memset(out, 0, sizeof *out);
	if (id < 0 || id >= BUST_DANCERS) {
		return;
	}
	for (int i = 0; i < BUST_SET_ENTRIES; i++) {
		put_rec(out, 50 + 10 * (i / 4) + i % 4, d->set[id][i].score, &d->set_steps[id][i], scores);
	}
	sort_set(out, scores);
}

/* ---- loading ---------------------------------------------------------------------------------------------------- */

static bool rfail(bdat const *const f, int const line, char *const err, size_t const es, char const *const msg) { bdat_fail(f, line, err, es, msg); return false; }

/* Line i of a key = values section when its key is `key` (with or without the []): its integers, the count; -2 another key. */
static int line_ints(bdat const *const f, int sec, int i, char const *const key, s64 *const out, int const max)
{
	char name[32];
	if (!bdat_key_name(f, sec, i, name, sizeof name)) {
		return -2;
	}
	size_t const n = strlen(key);
	if (strncmp(name, key, n) || (name[n] && strcmp(name + n, "[]"))) {
		return -2;
	}
	return bdat_key_ints(f, sec, i, out, max);
}

static bool r_steps(s64 const *const v, int n, bust_steps *const s)
{
	memset(s, 0, sizeof *s);
	if (n < 1 || n - 1 > BUST_STEPS_MAX || v[0] < 0 || v[0] > 255) {
		return false;
	}
	s->n = (u8)v[0];
	s->len = (u8)(n - 1);
	for (int i = 1; i < n; i++) {
		if (v[i] < 0 || v[i] > 254) {
			return false;
		}
		s->step[i - 1] = (u8)v[i];
	}
	return true;
}

static bool r_set(bdat const *const f, char const *const name, bust_match_set *const set, char *const err, size_t const es)
{
	memset(set, 0, sizeof *set);
	int sec = bdat_section(f, name);
	if (sec < 0) {
		return rfail(f, 0, err, es, "[free_lists] and [turn_lists] are required with [rules]");
	}
	s64 v[BUST_STEPS_MAX + 8];
	int n = bdat_ints(f, sec, "slots", v, BUST_MATCH_SLOTS);
	for (int i = 0; i < n; i++) {
		if (v[i] < 0 || v[i] >= BUST_MATCH_SLOTS) {
			return rfail(f, bdat_key_line(f, sec, "slots"), err, es, "slots: 0 .. 9");
		}
		set->slot[v[i]].present = true;
	}
	for (int i = 0; i < bdat_keys(f, sec); i++) {
		n = line_ints(f, sec, i, "rec", v, BUST_STEPS_MAX + 8);
		if (n == -2) {
			continue;
		}
		if (n < 3 || v[0] < 0 || v[0] >= BUST_MATCH_SLOTS || !set->slot[v[0]].present) {
			return rfail(f, bdat_item_line(f, sec, i), err, es, "rec[]: a listed slot, a code and the steps");
		}
		bust_match_slot *const sl = &set->slot[v[0]];
		if (sl->count >= BUST_MATCH_RECS) {
			return rfail(f, bdat_item_line(f, sec, i), err, es, "rec[]: too many in the slot");
		}
		bust_match_rec *r = &sl->rec[sl->count++];
		r->code = (s32)v[1];
		if (!r_steps(v + 2, n - 2, &r->steps)) {
			return rfail(f, bdat_item_line(f, sec, i), err, es, "rec[]: n and at most 24 steps 0 .. 254");
		}
	}
	return true;
}

void bust_rules_begin(void)
{
	bust_data_free(&g_stage.d);
	memset(&g_stage, 0, sizeof g_stage);
	bust_data_alloc_lists(&g_stage.d, BUST_DANCERS);   /* without them no dancer's rules load */
}

bool bust_rules_load_dancer(bdat const *const f, int const id, char *const err, size_t const es)
{
	rules *const R = &g_stage;
	int sec = bdat_section(f, "rules");
	if (sec < 0 || id < 0 || id >= BUST_DANCERS || !R->d.free_lists || !R->d.turn_lists) {
		return true;
	}
	bust_data *const d = &R->d;
	s64 v[BUST_STEPS_MAX + 8];
	if (bdat_ints(f, sec, "idle_anim", v, 9) != 8) {
		return rfail(f, bdat_key_line(f, sec, "idle_anim"), err, es, "[rules] idle_anim: 8 clips");
	}
	for (int i = 0; i < 8; i++) {
		d->idle_anim[id][i] = (s8)v[i];
	}
	if (bdat_ints(f, sec, "attack_anim", v, 3) != 2) {
		return rfail(f, bdat_key_line(f, sec, "attack_anim"), err, es, "[rules] attack_anim: a clip and an effect");
	}
	d->attack_anim[id][0] = (u8)v[0]; d->attack_anim[id][1] = (u8)v[1];
	d->win_reaction[id] = (u16)bdat_int(f, sec, "win_reaction", 0);
	bdat_text(f, sec, "hud_name", d->name[id], sizeof d->name[id]);
	d->name_x_p1[id] = (s8)bdat_int(f, sec, "name_x_p1", 0);
	int ms = bdat_section(f, "moveset"), k = 0;
	if (ms < 0) {
		return rfail(f, 0, err, es, "[moveset] is required with [rules]");
	}
	for (int i = 0; i < bdat_keys(f, ms); i++) {
		int n = line_ints(f, ms, i, "entry", v, BUST_STEPS_MAX + 8);
		if (n == -2) {
			continue;
		}
		if (n < 3 || k >= BUST_SET_ENTRIES || !r_steps(v + 2, n - 2, &d->set_steps[id][k])) {
			return rfail(f, bdat_item_line(f, ms, i), err, es, "[moveset] entry[]: 12 of enth score n steps...");
		}
		d->set[id][k].enth = (s16)v[0];
		d->set[id][k].score = (s16)v[1];
		k++;
	}
	if (k != BUST_SET_ENTRIES) {
		return rfail(f, 0, err, es, "[moveset]: 12 entries are required");
	}
	/* without its matcher lists a dancer's are derived: the turns' from its [moveset] now, the free sections' from the shared
	 * [moves] once they are read (bust_rules_load_shared) */
	if (bdat_section(f, "free_lists") < 0 && bdat_section(f, "turn_lists") < 0) {
		bust_rules_derive_turn(d, id, &d->turn_lists[id]);
		R->derive_free[id] = true;
	} else if (!r_set(f, "free_lists", &d->free_lists[id], err, es) || !r_set(f, "turn_lists", &d->turn_lists[id], err, es)) {
		return false;
	}
	R->dancer[id] = true;
	return true;
}

void bust_rules_share(int const id, int const from)
{
	rules *const R = &g_stage;
	if (id < 0 || id >= BUST_DANCERS || from < 0 || from >= BUST_DANCERS || id == from || !R->dancer[from] || !R->d.free_lists || !R->d.turn_lists) {
		return;
	}
	bust_data *const d = &R->d;
	char name[sizeof d->name[0]];
	memcpy(name, d->name[id], sizeof name);
	memcpy(d->set[id], d->set[from], sizeof d->set[0]);
	memcpy(d->set_steps[id], d->set_steps[from], sizeof d->set_steps[0]);
	memcpy(d->idle_anim[id], d->idle_anim[from], sizeof d->idle_anim[0]);
	memcpy(d->attack_anim[id], d->attack_anim[from], sizeof d->attack_anim[0]);
	d->win_reaction[id] = d->win_reaction[from];
	d->name_x_p1[id] = d->name_x_p1[from];
	memcpy(d->name[id], name[0] ? name : d->name[from], sizeof name);
	d->free_lists[id] = d->free_lists[from];
	d->turn_lists[id] = d->turn_lists[from];
	R->dancer[id] = true;
}

void bust_rules_set_name(int const id, char const *const name)
{
	rules *const R = &g_stage;
	if (id < 0 || id >= BUST_DANCERS || !R->dancer[id] || !name || !name[0]) {
		return;
	}
	snprintf(R->d.name[id], sizeof R->d.name[id], "%.*s", (int)sizeof R->d.name[id] - 1, name);
}

/* [ladder] row[] = dancer codes: the runs' rows (at most 4 of at most 12; a dancer the content lacks leaves its row shorter,
 * an empty row is dropped). Nothing changes when the file has no row. */
static void r_ladder(bdat const *const f, bust_data *const d, int (*code_id)(char const *code, void *user), void *const user)
{
	int sec = bdat_section(f, "ladder"), row = 0;
	u8 rows[LADDER_ROWS][BUST_LADDER_COLS], len[LADDER_ROWS];
	int const nkeys = sec >= 0 ? bdat_keys(f, sec) : 0;
	for (int i = 0; i < nkeys; i++) {
		if (row >= LADDER_ROWS) {
			break;
		}
		char name[16], code[16];
		if (!bdat_key_name(f, sec, i, name, sizeof name) || strncmp(name, "row", 3)) {
			continue;
		}
		int n = 0;
		for (int k = 0; k < bdat_key_count(f, sec, i); k++) {
			if (n >= BUST_LADDER_COLS) {
				break;
			}
			s64 num;
			if (bdat_key_value(f, sec, i, k, &num, code, sizeof code) == BDAT_NONE) {
				break;
			}
			int const id = code_id ? code_id(code, user) : -1;
			if (id >= 0) {
				rows[row][n++] = (u8)id;
			}
		}
		len[row] = (u8)n;
		if (n) {
			row++;
		}
	}
	if (!row) {
		return;
	}
	memset(d->ladder, 0, sizeof d->ladder);
	memset(d->ladder_len, 0, sizeof d->ladder_len);
	for (int r = 0; r < row; r++) {
		memcpy(d->ladder[r], rows[r], len[r]); d->ladder_len[r] = len[r];
	}
	d->ladder_rows = (u8)row;
}

/* The defaults file's [moveset] and [dancer]: the rows given to a dancer that has none (bust_rules_default_dancer). */
static void r_template(bdat const *f, rules *const R)
{
	s64 v[BUST_STEPS_MAX + 8];
	int ms = bdat_section(f, "moveset"), k = 0, ds = bdat_section(f, "dancer");
	for (int i = 0; ms >= 0 && i < bdat_keys(f, ms); i++) {
		int const n = line_ints(f, ms, i, "entry", v, BUST_STEPS_MAX + 8);
		if (n == -2) {
			continue;
		}
		if (n < 3 || k >= BUST_SET_ENTRIES || !r_steps(v + 2, n - 2, &R->t_steps[k])) {
			return;
		}
		R->t_set[k].enth = (s16)v[0];
		R->t_set[k].score = (s16)v[1];
		k++;
	}
	if (k != BUST_SET_ENTRIES) {
		return;
	}
	memset(R->t_idle, 0, sizeof R->t_idle);
	R->t_attack[0] = 0; R->t_attack[1] = 0xff;
	R->t_win = 0;
	if (ds >= 0) {
		if (bdat_ints(f, ds, "idle_anim", v, 9) == 8) {
			for (int i = 0; i < 8; i++) {
				R->t_idle[i] = (s8)v[i];
			}
		}
		if (bdat_ints(f, ds, "attack_anim", v, 3) == 2) {
			R->t_attack[0] = (u8)v[0]; R->t_attack[1] = (u8)v[1];
		}
		R->t_win = (u16)bdat_int(f, ds, "win_reaction", 0);
	}
	R->has_template = true;
}

/* Reads the sections of the rules file `f` into the stage rules; false with `err` set when one is missing or malformed. */
static bool read_rules(bdat const *const f, rules *const R, int (*const code_id)(char const *code, void *user), void *const user, char *const err, size_t const es)
{
	bust_data *const d = &R->d;
	static s64 v[256];
	int sec = bdat_section(f, "rules");
	if (sec < 0) {
		rfail(f, 0, err, es, "a [rules] section is required");
		return false;
	}
	if (bdat_ints(f, sec, "level_thresh", v, 8) != 7) {
		rfail(f, bdat_key_line(f, sec, "level_thresh"), err, es, "level_thresh: 7 values");
		return false;
	}
	for (int i = 0; i < 7; i++) {
		d->level_thresh[i] = (s16)v[i];
	}
	if (bdat_ints(f, sec, "slot_mask", v, 11) != BUST_MATCH_SLOTS) {
		rfail(f, bdat_key_line(f, sec, "slot_mask"), err, es, "slot_mask: 10 values");
		return false;
	}
	for (int i = 0; i < BUST_MATCH_SLOTS; i++) {
		d->slot_mask[i] = (u8)v[i];
	}
	if (bdat_ints(f, sec, "combo_effect", v, 11) != 10) {
		rfail(f, bdat_key_line(f, sec, "combo_effect"), err, es, "combo_effect: 10 values");
		return false;
	}
	for (int i = 0; i < 10; i++) {
		d->combo_effect[i] = (u16)v[i];
	}
	{
		int const n = bdat_ints(f, sec, "dummy_steps", v, BUST_STEPS_MAX + 2);
		if (n > 0 && !r_steps(v, n, &d->dummy_steps)) {
			rfail(f, bdat_key_line(f, sec, "dummy_steps"), err, es, "dummy_steps: n and the steps");
			return false;
		}
	}
	r_ladder(f, d, code_id, user);
	{   /* the engine's or a mod's own ladder (data/ladder.bdat [ladder] row[]) replaces the generated rows */
		char lp[1200], lerr[200] = "";
		bust_engine_file("data/ladder.bdat", lp, sizeof lp);
		bdat *const lf = bdat_load(lp, lerr, sizeof lerr);
		if (lf) {
			r_ladder(lf, d, code_id, user); bdat_free(lf);
		} else if (lerr[0]) {
			bust_errorf("content: %s\n", lerr);
		}
	}
	sec = bdat_section(f, "signature");
	for (int r = 0; sec >= 0 && r < bdat_rows(f, sec) && r < 5; r++) {
		if (bdat_row_ints(f, sec, r, v, 3) == 3) {
			for (int k = 0; k < 3; k++) {
				d->signature[r][k] = (u8)v[k];
			}
		}
	}
	sec = bdat_section(f, "moves");
	if (sec < 0) {
		rfail(f, 0, err, es, "a [moves] section is required");
		return false;
	}
	for (int i = 0; i < bdat_keys(f, sec); i++) {
		int const n = line_ints(f, sec, i, "move", v, BUST_STEPS_MAX + 8);
		if (n == -2) {
			continue;
		}
		if (n < 3 || v[0] < 0 || v[0] >= BUST_MOVE_CODES) {
			rfail(f, bdat_item_line(f, sec, i), err, es, "move[]: code 0 .. 35, enth, score, n and the steps");
			return false;
		}
		d->move[v[0]].enth = (s16)v[1];
		d->move[v[0]].score = (s16)v[2];
		if (n > 3 && !r_steps(v + 3, n - 3, &d->move_steps[v[0]])) {
			rfail(f, bdat_item_line(f, sec, i), err, es, "move[]: at most 24 steps 0 .. 254");
			return false;
		}
	}
	sec = bdat_section(f, "camera");
	if (sec >= 0) {
		bool cam = bdat_ints(f, sec, "neutral_eye", v, 3) == 3;
		for (int i = 0; cam && i < 3; i++) {
			R->neutral_eye[i] = (s32)v[i];
		}
		cam = cam && bdat_ints(f, sec, "neutral_target", v, 3) == 3;
		for (int i = 0; cam && i < 3; i++) {
			R->neutral_target[i] = (s32)v[i];
		}
		cam = cam && bdat_ints(f, sec, "timeline", v, BUST_CAM_TL_ENTRIES + 1) == BUST_CAM_TL_ENTRIES;
		for (int i = 0; cam && i < BUST_CAM_TL_ENTRIES; i++) {
			R->tl_tab[i] = (u16)v[i];
		}
		for (int i = 0; cam && i < bdat_keys(f, sec); i++) {
			int n = line_ints(f, sec, i, "cut", v, CUT_ROW_SIZE + 1);
			if (n == -2) {
				continue;
			}
			if (n != CUT_ROW_SIZE || R->cut_row_count >= BUST_CAM_MAX_CUT_ROWS) {
				rfail(f, bdat_item_line(f, sec, i), err, es, "cut[]: 194 bytes, at most 8 rows");
				return false;
			}
			for (int k = 0; k < CUT_ROW_SIZE; k++) {
				R->cut_rows[R->cut_row_count][k] = (u8)v[k];
			}
			R->cut_row_count++;
		}
		if (!cam || !R->cut_row_count) {
			rfail(f, 0, err, es, "[camera]: neutral_eye, neutral_target, timeline (162) and cut[] rows");
			return false;
		}
		R->camera = true;
	}
	sec = bdat_section(f, "ratan");
	if (sec >= 0 && bdat_rows(f, sec) == 1025) {
		R->has_ratan = true;
		for (int i = 0; i < 1025; i++) {
			bdat_row_ints(f, sec, i, v, 1); R->ratan[i] = (s16)v[0];
		}
	}
	{   /* the free sections' lists of the dancers whose files have none, from the plain moves just read */
		bool any = false;
		for (int i = 0; i < BUST_DANCERS; i++) {
			any = any || R->derive_free[i];
		}
		if (any) {
			static bust_match_set free_set;
			bust_rules_derive_free(d, &free_set);
			for (int i = 0; i < BUST_DANCERS; i++) {
				if (R->derive_free[i]) {
					d->free_lists[i] = free_set;
				}
			}
		}
	}
	R->present = true;
	return true;
}

bool bust_rules_load_shared(char const *const dir, int (*code_id)(char const *code, void *user), void *const user, char *const err, size_t const es)
{
	rules *const R = &g_stage;
	char path[1200], dpath[1200], derr[300] = "";
	snprintf(path, sizeof path, "%s/rules.bdat", dir);
	err[0] = 0;
	/* the engine's own rule set (data/rules_default.bdat, a mod's first): the shared tables when the content has none, and
	 * always the rows of a dancer without its own */
	bust_engine_file("data/rules_default.bdat", dpath, sizeof dpath);
	bdat *const df = bdat_load(dpath, derr, sizeof derr);
	if (df) {
		r_template(df, R);
	} else if (derr[0]) {
		bust_errorf("content: %s\n", derr);
	}
	bdat *f = bdat_load(path, err, es);
	if (!f && err[0]) {
		bdat_free(df); return false;
	}
	if (f) {
		bdat_free(df);
	} else if (df) {
		f = df; R->defaults = true; snprintf(path, sizeof path, "%s", dpath);
	} else {
		return true;   /* neither: no rules, not an error */
	}
	bool const ok = read_rules(f, R, code_id, user, err, es);
	bdat_free(f);
	return ok;
}

bool bust_rules_defaults(void) { return g_rules.present && g_rules.defaults; }
bool bust_rules_staged_dancer(int const id) { return id >= 0 && id < BUST_DANCERS && g_stage.dancer[id]; }

void bust_rules_default_dancer(int const id)
{
	rules *const R = &g_stage;
	if (id < 0 || id >= BUST_DANCERS || R->dancer[id] || !R->present || !R->has_template || !R->d.free_lists || !R->d.turn_lists) {
		return;
	}
	bust_data *const d = &R->d;
	memcpy(d->set[id], R->t_set, sizeof R->t_set);
	memcpy(d->set_steps[id], R->t_steps, sizeof R->t_steps);
	memcpy(d->idle_anim[id], R->t_idle, sizeof R->t_idle);
	memcpy(d->attack_anim[id], R->t_attack, sizeof R->t_attack);
	d->win_reaction[id] = R->t_win;
	d->name_x_p1[id] = 0;
	bust_rules_derive_free(d, &d->free_lists[id]);
	bust_rules_derive_turn(d, id, &d->turn_lists[id]);
	R->dancer[id] = true;
}

void bust_rules_default_ladder(int const *const ids, int n)
{
	bust_data *const d = &g_stage.d;
	if (!g_stage.present || d->ladder_rows || n <= 0) {
		return;
	}
	if (n > BUST_LADDER_COLS) {
		n = BUST_LADDER_COLS;
	}
	memset(d->ladder, 0, sizeof d->ladder);
	memset(d->ladder_len, 0, sizeof d->ladder_len);
	for (int i = 0; i < n; i++) {
		d->ladder[0][i] = (u8)ids[i];
	}
	d->ladder_len[0] = (u8)n;
	d->ladder_rows = 1;
}

/* The staged lists, which hold every dancer the roster can, cut to the dancers that have a set: the sets past the last
 * one are empty, as a reader finds them (bust_data_free_list). Left whole when there is no memory for the copy. */
static void lists_trim(bust_data *const d)
{
	if (!d->free_lists || !d->turn_lists || d->list_share) {
		return;
	}
	bust_match_set const *const none = bust_data_free_list(d, -1);
	int count = d->list_count;
	while (count > 1 && !memcmp(&d->free_lists[count - 1], none, sizeof *none) && !memcmp(&d->turn_lists[count - 1], none, sizeof *none)) {
		count--;
	}
	if (count == d->list_count) {
		return;
	}
	bust_match_set *const free_lists = bust_alloc((size_t)count * sizeof *none);
	bust_match_set *const turn_lists = bust_alloc((size_t)count * sizeof *none);
	if (!free_lists || !turn_lists) {
		bust_free(free_lists); bust_free(turn_lists);
		return;
	}
	memcpy(free_lists, d->free_lists, (size_t)count * sizeof *none);
	memcpy(turn_lists, d->turn_lists, (size_t)count * sizeof *none);
	bust_free(d->free_lists); bust_free(d->turn_lists);
	d->free_lists = free_lists; d->turn_lists = turn_lists;
	d->list_count = count;
}

void bust_rules_commit(void)
{
	bust_data_free(&g_rules.d);
	lists_trim(&g_stage.d);
	g_rules = g_stage;
	memset(&g_stage, 0, sizeof g_stage);
	if (g_rules.has_ratan) {
		bust_ratan2_set_table(g_rules.ratan);
	}
}

bool bust_rules_present(void) { return g_rules.present; }
bool bust_rules_dancer(int const id) { return g_rules.present && id >= 0 && id < BUST_DANCERS && g_rules.dancer[id]; }

bool bust_rules_data(bust_data *const out)
{
	memset(out, 0, sizeof *out);
	if (!g_rules.present || !g_rules.d.free_lists || !g_rules.d.turn_lists) {
		return false;
	}
	*out = g_rules.d;
	/* the committed lists are written by nothing: the copy reads the same two */
	return bust_data_share_lists(out, &g_rules.d);
}

bool bust_rules_camdir(bust_camdir *const c)
{
	memset(c, 0, sizeof *c);
	/* the sine table (0x80051cc8, a turn and a quarter of 4096 steps) is round(4096 sin): every entry equals the EXE's */
	for (int i = 0; i < BUST_CAM_SIN_ENTRIES; i++) {
		c->sin_table[i] = (s16)lround(sin((f64)i * (2.0 * M_PI / 4096.0)) * 4096.0);
	}
	if (!g_rules.camera) {   /* rules without camera tables (no disc): the neutral pose shipped, the timeline timed per round */
		static s32 const eye[3] = { 0, 752, 4000 }, target[3] = { 0, 752, 0 };   /* 0x80051ae0 / 0x80051af0 */
		memcpy(c->neutral_eye, eye, sizeof eye);
		memcpy(c->neutral_target, target, sizeof target);
		c->tl_from_beats = true;
		return true;
	}
	memcpy(c->tl_tab, g_rules.tl_tab, sizeof c->tl_tab);
	memcpy(c->cut_rows, g_rules.cut_rows, sizeof c->cut_rows);
	c->cut_row_count = g_rules.cut_row_count;
	memcpy(c->neutral_eye, g_rules.neutral_eye, sizeof c->neutral_eye);
	memcpy(c->neutral_target, g_rules.neutral_target, sizeof c->neutral_target);
	return true;
}
