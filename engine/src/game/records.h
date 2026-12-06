/* records.h — the clear and unlock record.
 *
 * The original keeps a small record in the EXE's data segment at 0x80051c04
 * (the memory card's payload, loaded and saved whole): after the 16-byte
 * signature "BUST_A_GROOVE" come
 *
 *   +0x10  clear_flag_a   first clear above easy        (0x80051c14)
 *   +0x11  clear_flag_b   second clear above easy       (0x80051c15)
 *   +0x12  unlock_char5   set once both flags are set and dancer 5 clears
 *   +0x13  unlock_char3   the same for dancer 3          (0x80051c17)
 *   +0x14  char_cleared[14]  1 once that dancer has cleared a run (0x80051c18)
 *   ...
 *   +0x28  difficulty     0 / 1 / 2                      (0x80068762 in RAM)
 *
 * mode_record_clear (0x800212ac; decomp/b_8001be08_modes.c) is the only
 * writer in the EXE and its output is checked against the raw decompiler
 * listing. The readers of unlock_char5 / unlock_char3 are in overlays, so
 * what they unlock is not known: the two flags line up with the secret
 * dancers 12 and 13, which the ladder remaps to 5 and 3.
 */
#ifndef BUST_GAME_RECORDS_H
#define BUST_GAME_RECORDS_H

#include "../util/bust_a_groove.h"
#include "roster.h"


typedef struct {
	u8 clear_a;
	u8 clear_b;
	u8 unlock5;
	u8 unlock3;
	u8 cleared[BUST_ROSTER_MAX];
} bust_records;

/* The record's bytes inside the save payload (offsets from the payload). */
enum {
	BUST_RECORDS_OFFSET = 0x10,
	BUST_RECORDS_SIZE = 0x12,        /* +0x10 .. +0x21 */
};

void bust_records_init(bust_records *r);

/* mode_record_clear: the run was cleared by `dancer` (the active player's
 * moveset index) at `difficulty`. */
void bust_records_mark_clear(bust_records *r, int dancer, int difficulty);

/* all_chars_cleared (0x80021350): every dancer's byte is 1. */
bool bust_records_all_cleared(bust_records const *r);

/* Whether a secret dancer may be picked. Inferred: 12 needs unlock5 and 13
 * needs unlock3 (the flag-to-dancer pairing follows the ladder's remap, the
 * select screen that reads them is in an overlay). Dancers 0..11 are always
 * available. */
bool bust_records_dancer_unlocked(bust_records const *r, int dancer);

/* Whether a clear requirement (data/dancers or data/stages needs_clear: 0 clear_a, 1 clear_b, -1 none) is met. */
bool bust_records_clear_met(bust_records const *r, int need);

/* Whether the selects offer `dancer`: its needs_clear and needs_unlock met (NULL records: only the dancers that need
 * neither). */
bool bust_records_dancer_open(bust_records const *r, int dancer);

/* The record as the payload holds it (BUST_RECORDS_SIZE bytes). */
void bust_records_pack(bust_records const *r, u8 *payload);
void bust_records_unpack(bust_records *r, u8 const *payload);

#endif
