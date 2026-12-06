/*
 * c_80022958_moves.c - move-id helpers (0x80024468, 0x800244c8) and two
 * per-move audio cues (0x80026ae4, 0x80026bdc).
 *
 * The 28 plain moves (ids 1..0x1c) are arranged in 7 rows of 1, 2, ... 7
 * moves (1+2+...+7 = 28): row n holds the ids T(n-1)+1 .. T(n) with T(n) =
 * n(n+1)/2.  The seven specials (0x1d..0x23) follow.  The row structure is inferred from the triangular numbers.
 */
#include "c_80022958.h"

extern s32  rand_(void);						/* 0x80050250 */
extern void fn_80035204(s32 a, s32 b, s32 c, s32 d);			/* sound cue */
extern void reaction_queue(u16 id);					/* 0x800261c4 */

#define SIGNATURE_MOVES 0x80054e20u	/* u8[5][3]: per-dancer move ids that trigger reaction 0x19 */

/*
 * 0x80024468 - move id (1..0x1c) -> the move-table record index of its prompt.
 * result = id + n where n is the row of the id (smallest n with T(n) >= id),
 * i.e. one extra record per row.  Ids outside 1..0x1c return -10.
 */
s32 move_row_index(s32 move)
{
	s32 row, tri;

	if ((u32)(move - 1) < 0x1c) {
		if (move < 0x16) {
			row = 1;
			tri = 1;
			do {
				if (move <= tri)
					return row + move;
				row = row + 1;
				tri = tri + row;
			} while (row < 0x16);
			move = row + move;
		} else {
			move = move + 7;	/* rows 7 only: T(6) = 21 < id <= 28 */
		}
	} else {
		move = -10;
	}
	return move;
}

/*
 * 0x800244c8 - move info for ids 1..0x23: (row - 1) << 8 | (T(row) - id) for the
 * plain moves, 0x723 - id for the specials (0x706..0x700), -1 otherwise.  The
 * low byte is the minimum enthusiasm LEVEL a player needs to play the move
 * (callers compare it with PlayerState.level: hud_player 0x8002313c, the
 * move-result handler); the first move of row n needs level n-1, the last needs 0.
 * Role inferred from the callers.
 */
s32 move_level_info(s32 move)
{
	s32 row, tri;

	if ((u32)(move - 1) > 0x23)
		return -1;
	if (move > 0x1c)
		return 0x723 - move;
	row = 1;
	tri = 1;
	do {
		if (move <= tri)
			goto found;
		row = row + 1;
		tri = tri + row;
	} while (row < 0x1d);
	tri = tri - row;
found:
	return (row - 1) * 0x100 + (tri - move);
}

/*
 * 0x80026ae4 - called by the move-result handler (0x80022204) with
 * (dancer, move id): one time in ten, if the dancer is one of five (move-sets
 * 2, 4, 6, 7, 0xb) and the move is one of that dancer's three signature moves
 * (table at 0x80054e20), queue reaction 0x19.  Role inferred.
 */
void signature_move_cue(u32 dancer, u32 move)
{
	s32 r = rand_();
	s32 row, i;

	if (r != (r / 10) * 10)
		return;
	switch (dancer) {
	case 2:
		row = 0;
		break;
	case 4:
		row = 1;
		break;
	case 6:
		row = 2;
		break;
	case 7:
		row = 3;
		break;
	case 0xb:
		row = 4;
		break;
	default:
		return;
	}
	for (i = 0; i < 3; i++) {
		if (move == MEM8(SIGNATURE_MOVES + (u32)(row * 3 + i))) {
			reaction_queue(0x19);
			return;
		}
	}
}

/*
 * 0x80026bdc - special-move voice: for move-set 8 (HIRO in the name table at
 * 0x80054d98) play one of six cues 0x1707..0x170c at random.  Role inferred.
 */
void special_move_voice(s32 p)
{
	if (moveset_index[p] == 8)
		fn_80035204((rand_() % 6 + 0x1707) & 0xffff, -1, -1, -1);
}
