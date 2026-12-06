/* roster.h — the dancers, and the disc files a dancer's id selects.
 *
 * The dancer id (0..13) is the original's `moveset_index` value, the ladder's
 * opponent id, the stage id, the music channel and the low nibble of the
 * loader's selector byte, all at once. Its order is the EXE's own name tables:
 * the character file tables at 0x80059510 /
 * 0x80059548 (PLAYER1E and PLAYER3E trees) and 0x80059970 / 0x800599a8
 * (PLAYER2 and PLAYER4), and the stage table at 0x80059a50, all list
 * HEAT, STRI, FRIE, HAM, KERY, SYOW, PINK, KITY, HIRO, GAS, KAPO, ROBO,
 * PET, SHOP. Ids 12 and 13 have no stage (the stage table has 12 entries);
 * they are the secret dancers.
 *
 * The loader's selector byte (0x80097a84 player 0, 0x80097a85 player 1) is
 * `id | (costume B ? 0x10 : 0)`. Player 0's files are the "A" column of the
 * tables (P_<code>A1 / A2 / A3 / A4), player 1's the "B" column; the high
 * nibble picks the tree: 0 = PLAYER1E (textures) + PLAYER2 (mesh and
 * animation), 1 = PLAYER3E + PLAYER4, which is costume B.
 */
#ifndef BUST_GAME_ROSTER_H
#define BUST_GAME_ROSTER_H

#include "../util/bust_a_groove.h"

/* The roster is content (.claude/docs/engine/CONTENT.md "The roster"): the disc's dancers keep their EXE ids 0..13 (the save's
 * block and the EXE's tables are in that order; an id the content lacks is a hole), the custom dancers follow from 14.
 * Arrays by dancer id are sized BUST_ROSTER_MAX; loops run to bust_roster_count(). */
enum {
	BUST_ROSTER_MAX = 64,
	BUST_ROSTER_DISC = 14,       /* the ids the disc's dancers have, and the original save block's */
};

/* The dancers' codes by id, from the content ("" for a hole and until it loads). */
extern char bust_roster_codes_store[BUST_ROSTER_MAX][8];
#define bust_roster_codes ((char const (*)[8])bust_roster_codes_store)
/* Sets dancer `id`'s code (the content load; "" removes it). */
void bust_roster_set_code(int id, char const *code);
/* One past the highest id with a code (0 until the content loads). */
int bust_roster_count(void);
/* Whether `id` is a dancer of the roster. */
bool bust_roster_has(int id);

/* The dancer id of a code ("FRIE", "GAS"), or -1. */
int bust_roster_id(char const *code);

/* The loader's selector byte for a dancer id and costume (0 = A, 1 = B). */
int bust_roster_selector(int id, int costume);

/* The disc path of one of a dancer's files, as the loader names it
 * (`lang` is the E tree; the path uses '/'). `side` is 0 for player 0, 1 for
 * player 1; `texture` selects the PLAYER1E/PLAYER3E file (the body atlas)
 * rather than the PLAYER2/PLAYER4 one (mesh and animation). Returns false for
 * an id out of range. */
bool bust_roster_path(char *out, size_t out_size, int id, int side, int costume,
	bool texture);

#endif
