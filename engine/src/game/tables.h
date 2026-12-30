/* tables.h — the rule tables, parsed from the EXE image.
 *
 * Addresses are EXE virtual addresses (see docs/decomp and docs/mechanics in the parent repo).
 * The structures are the engine's own; the byte layouts they are read from
 * are in the comments.
 */
#ifndef BUST_GAME_TABLES_H
#define BUST_GAME_TABLES_H

#include "exe.h"
#include "roster.h"

enum {
	BUST_LADDER_ROWS = 7,   /* the rows content may give (data/rules); the EXE has BUST_EXE_LADDER_ROWS */
	BUST_EXE_LADDER_ROWS = 4,
	BUST_LADDER_COLS = 12,
	BUST_EXE_DANCERS = 14,     /* the EXE's per-dancer tables have 14 entries */
};
#define BUST_DANCERS       BUST_ROSTER_MAX   /* the per-dancer rows' capacity */
enum {
	BUST_SET_ENTRIES = 12,     /* a move set: 3 chain tiers x 4 */
	BUST_MOVE_CODES = 36,     /* plain codes 1..35; record 0 is a sentinel */
	BUST_MATCH_SLOTS = 10,
	BUST_MATCH_RECS = 32,     /* the longest list has 23 */
	BUST_STEPS_MAX = 24,
};

/* EXE addresses. */
#define BUST_ADDR_LADDER        0x80054ce8u  /* u8[4][12] next-opponent ids (the miss-clip table 0x80054d18 follows) */
#define BUST_ADDR_IDLE_ANIM     0x80054d18u  /* s8[14][8] miss clips of a move set */
#define BUST_ADDR_LEVEL_THRESH  0x80054f80u  /* s16[7] gauge thresholds */
#define BUST_ADDR_WIN_REACTION  0x80054f90u  /* u16[14] */
#define BUST_ADDR_DANCER_NAMES  0x80054d98u  /* u32[14]: pointers to the name strings (hud_portrait) */
#define BUST_ADDR_NAME_X_P1     0x80054dd0u  /* s8[14]: x offset of player 1's name per dancer */
#define BUST_ADDR_MISS_X        0x80054d88u  /* u16[5]: hud_player's reset message x per language */
#define BUST_ADDR_MISS_TEXT     0x80054fe8u  /* u32[5][3]: the message strings per language (MISS, DANCIN!, INPUT MISS) */
#define BUST_ADDR_COMBO_EFFECT  0x80054facu  /* u16[] reaction ids */
#define BUST_ADDR_ATTACK_ANIM   0x80054fccu  /* u8[14][2]: clip id, effect (0xff none) */
#define BUST_ADDR_SIGNATURE     0x80054e20u  /* u8[5][3] signature move ids of 5 dancers */
#define BUST_ADDR_SLOT_MASK     0x80055024u  /* u8[10] matcher slot masks */
#define BUST_ADDR_MOVE_RECORDS  0x80056754u  /* record c at +8c: s16 enth, s16 score, u32 prompt */
#define BUST_ADDR_RATAN_TABLE   0x800608f8u  /* s16[1025]: ratan2's arctangent of i / 1024 (4096 a turn) */
#define BUST_ADDR_FREE_LISTS    0x80056cf4u  /* u32[14] -> u32[10] list pointers */
#define BUST_ADDR_TURN_LISTS    0x80056d2cu  /* u32[14] -> u32[10] list pointers */
#define BUST_ADDR_MOVESETS      0x80056d64u  /* u32[14] -> 12 x {s16 enth, s16 score, u32 prompt} */

/* One move record: a code's gauge and score bases and its step record. */
typedef struct {
	s16 enth;      /* gauge gain base (x 0x100 in 8.8) */
	s16 score;     /* score gain base */
	u32 prompt;    /* EXE address of the step record */
} bust_move_entry;

/* A step record {n, step[n], 0xff}, copied out. */
typedef struct {
	u8 n;                  /* the header byte */
	u8 step[BUST_STEPS_MAX];
	u8 len;                /* steps before the 0xff terminator */
} bust_steps;

/* A matcher list entry: the steps of one move and the code it yields. */
typedef struct {
	bust_steps steps;
	s32 code;          /* -1 for the decoy entry at the head of a list */
} bust_match_rec;

typedef struct {
	bool present;      /* false for the 0xffffffff slots */
	int count;
	bust_match_rec rec[BUST_MATCH_RECS];
} bust_match_slot;

typedef struct {
	bust_match_slot slot[BUST_MATCH_SLOTS];
} bust_match_set;

typedef struct {
	u8 ladder[BUST_LADDER_ROWS][BUST_LADDER_COLS];
	u8 ladder_len[BUST_LADDER_ROWS];   /* a row's opponents (the EXE's: 12; content rows drop the dancers it lacks) */
	u8 ladder_rows;                    /* the rows a run draws from (the EXE's: 4, mode13_init's rand() % 4) */
	s16 level_thresh[7];
	u8 slot_mask[BUST_MATCH_SLOTS];
	bust_move_entry move[BUST_MOVE_CODES];
	bust_move_entry set[BUST_DANCERS][BUST_SET_ENTRIES];
	bust_steps move_steps[BUST_MOVE_CODES];                 /* the step records the entries point at */
	bust_steps dummy_steps;                                 /* the free section's prompt with no last move (0x80055a98) */
	bust_steps set_steps[BUST_DANCERS][BUST_SET_ENTRIES];
	bust_match_set *free_lists;   /* [list_count]: read through bust_data_free_list */
	bust_match_set *turn_lists;   /* [list_count] */
	int list_count;               /* the dancers the two lists hold (BUST_DANCERS at most); one past it has empty sets */
	void *list_share;             /* NULL: the lists are this record's own. Else several records read the same two
	                               * (bust_data_share_lists), none writes them, and the last one freed frees them */
	s8 idle_anim[BUST_DANCERS][8];
	u8 attack_anim[BUST_DANCERS][2];
	u16 combo_effect[10];
	u16 win_reaction[BUST_DANCERS];
	char name[BUST_DANCERS][16];      /* the HUD's name plates (text read from the EXE) */
	s8 name_x_p1[BUST_DANCERS];
	u16 miss_x;                       /* hud_player's MISS x (language 0) */
	char miss[16];                    /* its string */
	u8 signature[5][3];
} bust_data;

/* Reads every table from the image. Returns false if the image is too
 * short or a pointer leaves it. Free with bust_data_free. */
bool bust_data_load(bust_data *d, bust_exe const *exe);
void bust_data_free(bust_data *d);
/* The two lists allocated zeroed for `count` dancers (the record's own); false: no memory, and the record has none. */
bool bust_data_alloc_lists(bust_data *d, int count);
/* `out` reads the lists `from` holds, which from then on no record writes; each is freed with bust_data_free, in any
 * order and from any thread. False (out without lists): no memory. */
bool bust_data_share_lists(bust_data *out, bust_data *from);
/* The dancer's matcher sets; an empty one for a dancer the lists do not hold. */
bust_match_set const *bust_data_free_list(bust_data const *d, int dancer);
bust_match_set const *bust_data_turn_list(bust_data const *d, int dancer);
/* The language's part (hud_player's reset message and its x) from the EXE; "MISS" at 108 without it. */
void bust_data_load_lang(bust_data *d, bust_exe const *exe);

/* Copies the step record at `vaddr`. */
bool bust_steps_read(bust_exe const *exe, u32 vaddr, bust_steps *out);

#endif
