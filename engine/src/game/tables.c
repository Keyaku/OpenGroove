/* tables.c — the rule tables, parsed from the EXE image. */
#include "tables.h"

#include <stdio.h>
#include <string.h>

#include "../format/lang.h"
#include "../util/math.h"
#include "region.h"

bool bust_steps_read(bust_exe const *const exe, u32 const vaddr, bust_steps *const out)
{
	memset(out, 0, sizeof(*out));
	if (!bust_exe_has(exe, vaddr, 2)) {
		return false;
	}
	out->n = bust_exe_u8(exe, vaddr);
	for (int i = 0; i < BUST_STEPS_MAX; i++) {
		if (!bust_exe_has(exe, vaddr + 1 + (u32)i, 1)) {
			return false;
		}
		u8 const b = bust_exe_u8(exe, vaddr + 1 + (u32)i);
		if (b == 0xff) {
			out->len = (u8)i; return true;
		}
		out->step[i] = b;
	}
	return false;
}

/* The ten list pointers at `base`, each to {u32 steps, s32 code} records
 * ending with a null steps pointer. */
static bool read_set(bust_exe const *const exe, u32 const base, bust_match_set *const set)
{
	memset(set, 0, sizeof(*set));
	for (int s = 0; s < BUST_MATCH_SLOTS; s++) {
		u32 p = bust_exe_ptr(exe, base + 4u * (u32)s);
		bust_match_slot *const sl = &set->slot[s];
		if (p == 0xffffffffu) {
			continue;
		}
		sl->present = true;
		for (;; p += 8) {
			u32 const sp = bust_exe_ptr(exe, p);
			if (sp == 0) {
				break;
			}
			if (sl->count >= BUST_MATCH_RECS) {
				return false;
			}
			bust_match_rec *r = &sl->rec[sl->count++];
			r->code = (s32)bust_exe_u32(exe, p + 4);
			if (!bust_steps_read(exe, sp, &r->steps)) {
				return false;
			}
		}
	}
	return true;
}

void bust_data_load_lang(bust_data *const d, bust_exe const *const exe)
{
	d->miss_x = 108;
	snprintf(d->miss, sizeof d->miss, "MISS");
	if (!exe || !bust_exe_has(exe, BUST_ADDR_MISS_TEXT, 12)) {
		return;
	}
	/* the Japanese hud_player places its messages itself (no x table): PAL's English x, the 2D layout being PAL's */
	d->miss_x = !bust_edition_get()->lang_tables ? bust_edition_get()->miss_x : bust_exe_u16(exe, BUST_ADDR_MISS_X + 2u * (u32)bust_lang());
	{
		u32 const mp = bust_exe_ptr(exe, BUST_ADDR_MISS_TEXT + 12u * (u32)bust_lang());
		size_t k = 0;
		while (k + 1 < sizeof(d->miss) && bust_exe_has(exe, mp + (u32)k, 1)) {
			char const ch = (char)bust_exe_u8(exe, mp + (u32)k);
			if (!ch) {
				break;
			}
			d->miss[k++] = ch;
		}
		d->miss[k] = 0;
	}
}

bool bust_data_load(bust_data *const d, bust_exe const *const exe)
{
	memset(d, 0, sizeof(*d));
	if (!exe || !bust_exe_has(exe, BUST_ADDR_MOVESETS, 4 * BUST_EXE_DANCERS)) {
		return false;
	}

	for (int r = 0; r < BUST_EXE_LADDER_ROWS; r++) {
		for (int c = 0; c < BUST_LADDER_COLS; c++) {
			d->ladder[r][c] = bust_exe_u8(exe, BUST_ADDR_LADDER + (u32)(r * BUST_LADDER_COLS + c));
		}
	}
	for (int r = 0; r < BUST_EXE_LADDER_ROWS; r++) {
		d->ladder_len[r] = BUST_LADDER_COLS;
	}
	d->ladder_rows = BUST_EXE_LADDER_ROWS;   /* mode13_init's rand() % 4 */
	if (bust_exe_has(exe, BUST_ADDR_RATAN_TABLE, 2 * 1025)) {
		s16 tab[1025];
		for (int i = 0; i < 1025; i++) {
			tab[i] = bust_exe_s16(exe, BUST_ADDR_RATAN_TABLE + 2u * (u32)i);
		}
		bust_ratan2_set_table(tab);
	}
	for (int i = 0; i < 7; i++) {
		d->level_thresh[i] = bust_exe_s16(exe, BUST_ADDR_LEVEL_THRESH + 2u * (u32)i);
	}
	for (int i = 0; i < BUST_MATCH_SLOTS; i++) {
		d->slot_mask[i] = bust_exe_u8(exe, BUST_ADDR_SLOT_MASK + (u32)i);
	}
	for (int c = 0; c < BUST_MOVE_CODES; c++) {
		u32 const a = BUST_ADDR_MOVE_RECORDS + 8u * (u32)c;
		d->move[c].enth = bust_exe_s16(exe, a);
		d->move[c].score = bust_exe_s16(exe, a + 2);
		d->move[c].prompt = bust_exe_ptr(exe, a + 4);
		bust_steps_read(exe, d->move[c].prompt, &d->move_steps[c]);   /* record 0 has none */
	}
	bust_steps_read(exe, 0x80055a98u, &d->dummy_steps);
	for (int m = 0; m < BUST_EXE_DANCERS; m++) {
		u32 const set = bust_exe_ptr(exe, BUST_ADDR_MOVESETS + 4u * (u32)m);
		if (!bust_exe_has(exe, set, 8 * BUST_SET_ENTRIES)) {
			return false;
		}
		for (int i = 0; i < BUST_SET_ENTRIES; i++) {
			u32 const a = set + 8u * (u32)i;
			d->set[m][i].enth = bust_exe_s16(exe, a);
			d->set[m][i].score = bust_exe_s16(exe, a + 2);
			d->set[m][i].prompt = bust_exe_ptr(exe, a + 4);
			bust_steps_read(exe, d->set[m][i].prompt, &d->set_steps[m][i]);
		}
		for (int i = 0; i < 8; i++) {
			d->idle_anim[m][i] = bust_exe_s8(exe, BUST_ADDR_IDLE_ANIM + 8u * (u32)m + (u32)i);
		}
		d->attack_anim[m][0] = bust_exe_u8(exe, BUST_ADDR_ATTACK_ANIM + 2u * (u32)m);
		d->attack_anim[m][1] = bust_exe_u8(exe, BUST_ADDR_ATTACK_ANIM + 2u * (u32)m + 1);
		d->win_reaction[m] = bust_exe_u16(exe, BUST_ADDR_WIN_REACTION + 2u * (u32)m);
		u32 const np = bust_exe_ptr(exe, BUST_ADDR_DANCER_NAMES + 4u * (u32)m);
		size_t k = 0;
		while (k + 1 < sizeof(d->name[m]) && bust_exe_has(exe, np + (u32)k, 1)) {
			char const ch = (char)bust_exe_u8(exe, np + (u32)k);
			if (!ch) {
				break;
			}
			d->name[m][k++] = ch;
		}
		d->name[m][k] = 0;
		d->name_x_p1[m] = bust_exe_s8(exe, BUST_ADDR_NAME_X_P1 + (u32)m);
	}
	bust_data_load_lang(d, exe);
	for (int i = 0; i < 15; i++) {
		d->signature[i / 3][i % 3] = bust_exe_u8(exe, BUST_ADDR_SIGNATURE + (u32)i);
	}
	for (int i = 0; i < 10; i++) {
		d->combo_effect[i] = bust_exe_u16(exe, BUST_ADDR_COMBO_EFFECT + 2u * (u32)i);
	}

	d->free_lists = bust_calloc(BUST_DANCERS, sizeof(bust_match_set));
	d->turn_lists = bust_calloc(BUST_DANCERS, sizeof(bust_match_set));
	if (!d->free_lists || !d->turn_lists) {
		bust_data_free(d); return false;
	}
	for (int m = 0; m < BUST_EXE_DANCERS; m++) {
		if (!read_set(exe, bust_exe_ptr(exe, BUST_ADDR_FREE_LISTS + 4u * (u32)m), &d->free_lists[m]) ||
			!read_set(exe, bust_exe_ptr(exe, BUST_ADDR_TURN_LISTS + 4u * (u32)m), &d->turn_lists[m])) {
			bust_data_free(d);
			return false;
		}
	}
	return true;
}

void bust_data_free(bust_data *const d)
{
	if (!d) {
		return;
	}
	bust_free(d->free_lists);
	bust_free(d->turn_lists);
	d->free_lists = d->turn_lists = NULL;
}
