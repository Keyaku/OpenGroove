/* records.c — the clear and unlock record. */
#include "records.h"

#include <string.h>

#include "../script/content.h"
#include "roster.h"

void bust_records_init(bust_records *const r)
{
	memset(r, 0, sizeof(*r));
}

void bust_records_mark_clear(bust_records *const r, int const dancer, int const difficulty)
{
	if (dancer < 0 || dancer >= BUST_ROSTER_MAX) {
		return;
	}
	r->cleared[dancer] = 1;
	if (r->clear_a == 1 && r->clear_b == 1) {
		/* (u16)(a | b << 8) == 0x101 */
		bust_char_def const *const cd = bust_content_character_id(dancer);   /* data/dancers sets_unlock */
		if (cd && cd->sets_unlock == 0) {
			r->unlock5 = 1;
		}
		if (cd && cd->sets_unlock == 1) {
			r->unlock3 = 1;
		}
	} else if (difficulty > 0) {
		if (r->clear_a == 0) {
			r->clear_a = 1;
			return;
		}
		if (r->clear_b == 0) {
			r->clear_b = 1;
		}
	}
}

bool bust_records_all_cleared(bust_records const *const r)
{
	for (int i = 0; i < bust_roster_count(); i++) {
		if (bust_roster_has(i) && r->cleared[i] != 1) {
			return false;
		}
	}
	return true;
}

bool bust_records_dancer_unlocked(bust_records const *const r, int const dancer)
{
	if (dancer < 0 || dancer >= BUST_ROSTER_MAX) {
		return false;
	}
	bust_char_def const *const cd = bust_content_character_id(dancer);   /* data/dancers needs_unlock */
	int const need = cd ? cd->needs_unlock : -1;
	if (need == 0) {
		return r->unlock5 != 0;
	}
	if (need == 1) {
		return r->unlock3 != 0;
	}
	return true;
}

bool bust_records_clear_met(bust_records const *const r, int const need)
{
	if (need == 0) {
		return r && r->clear_a != 0;
	}
	if (need == 1) {
		return r && r->clear_b != 0;
	}
	return true;
}

bool bust_records_dancer_open(bust_records const *const r, int const dancer)
{
	bust_char_def const *const cd = bust_content_character_id(dancer);
	if (!bust_records_clear_met(r, cd ? cd->needs_clear : -1)) {
		return false;
	}
	return cd && cd->needs_unlock >= 0 ? r && bust_records_dancer_unlocked(r, dancer) : true;
}

void bust_records_pack(bust_records const *const r, u8 *const payload)
{
	u8 *const p = payload + BUST_RECORDS_OFFSET;
	p[0] = r->clear_a;
	p[1] = r->clear_b;
	p[2] = r->unlock5;
	p[3] = r->unlock3;
	memcpy(p + 4, r->cleared, BUST_ROSTER_DISC);   /* the block holds the disc's 14 (the others: the slot's .roster file, app/slots.c) */
}

void bust_records_unpack(bust_records *const r, u8 const *const payload)
{
	u8 const *const p = payload + BUST_RECORDS_OFFSET;
	r->clear_a = p[0] ? 1 : 0;
	r->clear_b = p[1] ? 1 : 0;
	r->unlock5 = p[2] ? 1 : 0;
	r->unlock3 = p[3] ? 1 : 0;
	for (int i = 0; i < BUST_ROSTER_DISC; i++) {
		r->cleared[i] = p[4 + i] ? 1 : 0;
	}
}
