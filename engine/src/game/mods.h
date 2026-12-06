/* mods.h — the port's cheats, handicaps and challenges: per-side changes to the attack stock and the enthusiasm gauge in a
 * battle against the computer (not in the original; the EXTRA list's CHEATS page, engine/scripts/data/menus/cheats.bdat).
 *
 * Side 0 is the human, side 1 the computer. Each setting is one stat of one side, so settings never conflict: the attack
 * stock is normal, held at 2 (it never goes down) or held at 0 (the side cannot attack); the gauge may start at the top
 * level and may be kept from rising; the level may be capped for both sides. The original's stock is PlayerState +0xe
 * (2 at the round's start, an attack spends it: game/scoring.c), its gauge 0x80068790 and its level PlayerState +0x10. */
#ifndef BUST_GAME_MODS_H
#define BUST_GAME_MODS_H

#include "scoring.h"

enum { BUST_MOD_ATTACKS_NORMAL = 0, BUST_MOD_ATTACKS_INFINITE, BUST_MOD_ATTACKS_NONE, BUST_MOD_ATTACKS_COUNT };

/* Free Play's opponent: at the Story run's first stage (OFF), where a run with typical wins would meet it, or with the
 * slot's own average Story win (.claude/docs/mechanics/Runs.md). */
enum { BUST_FP_CURVE_OFF = 0, BUST_FP_CURVE_STORY, BUST_FP_CURVE_PAST, BUST_FP_CURVE_COUNT };
/* Story's stage order: the original's four lists, or the port's weighted shuffle (scripts/data/story_order.bdat). */
enum { BUST_STAGE_ORDER_ORIGINAL = 0, BUST_STAGE_ORDER_WEIGHTED, BUST_STAGE_ORDER_COUNT };

typedef struct {
	u8 attacks[2];     /* BUST_MOD_ATTACKS_* */
	u8 start_max[2];   /* the gauge starts at the top level */
	u8 frozen[2];      /* the gauge is held: it neither rises nor falls (scored moves, misses, steals) */
	u8 limit;          /* 0 none, 1..6: the highest level either side may reach */
	u8 broken;         /* goof: the dancers drawn unlit in their rest pose (no game effect; not in bust_mods_any) */
	u8 self_attack;    /* goof: an attack hits its own dancer (both sides) */
	u8 free_play_curve;   /* Free Play's CPU difficulty: BUST_FP_CURVE_* (not a cheat: not in bust_mods_any) */
	u8 stage_order;       /* Story's stage order: BUST_STAGE_ORDER_* (not a cheat) */
	u8 giant;             /* goof: on a marker stage the lead's dancer is the giant whoever it is (app/battle.h bust_battle_giant_rule; no game effect; not in bust_mods_any) */
} bust_mods;

/* The named settings the page scripts change (bust_mods_get / set): "player_attacks", "cpu_attacks", "player_start",
 * "cpu_start", "player_growth", "cpu_growth", "limit", "broken", "self_attack", "giant", "free_play_curve", "stage_order"; -1 / false for an unknown name or value. */
int bust_mods_get(bust_mods const *m, char const *name);
bool bust_mods_set(bust_mods *m, char const *name, int value);
/* How many values the setting has (attacks 3, start and growth 2, limit 7); 0 for an unknown name. */
int bust_mods_count(char const *name);

/* Whether any setting that changes the game differs from the original's (the goofs do not count). */
bool bust_mods_any(bust_mods const *m);

/* The save's 8 bytes (slot block +0x38: a marker, then the values) and back; unpack leaves the defaults without the marker. */
void bust_mods_pack(bust_mods const *m, u8 out[8]);
void bust_mods_unpack(bust_mods *m, u8 const in[8]);
/* The goofs' 4 bytes (slot block +0x40: a marker, BROKEN MODE, SELF ATTACK in bit 0 with GIANT in bit 1, then FREE PLAY's curve + 1); unpack leaves the
 * goofs off without the marker and the curve at STORY CURVE when its byte is 0 (a block written before it). */
void bust_mods_pack_goofs(bust_mods const *m, u8 out[4]);
void bust_mods_unpack_goofs(bust_mods *m, u8 const in[4]);
/* The defaults: everything the original's, Free Play's curve STORY CURVE. */
void bust_mods_default(bust_mods *m);

/* The round's start, after the battle state is built: the stock and the starting gauge. `human` is the human's player. */
void bust_mods_round_start(bust_battle_ctx *c, bust_mods const *m, int human);

/* After the rules of a tick: the stock held, the gauge's rise undone (against `gauge_before`, the gauges before the tick's
 * rules) and capped, the level recomputed. */
void bust_mods_after_rules(bust_battle_ctx *c, bust_mods const *m, int human, s32 const gauge_before[2]);

#endif
