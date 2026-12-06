/* ai.h — the computer opponent.
 *
 * decomp/b_8001be08_turn.c: ai_decide_move (0x80020b50), ai_continue_move
 * (0x80020ee4), ai_pick_chain_move (0x8002102c), ai_try_attack_easy
 * (0x800210d4), ai_try_attack_hard (0x800211cc). The state is one byte, the
 * aggression counter (0x80068751), plus `ai_used` (0x80068748) per player.
 */
#ifndef BUST_GAME_AI_H
#define BUST_GAME_AI_H

#include "scoring.h"

/* The counter's tiers: <0x1e easy (segment 0), <0x32 mid (1), <0x50 hard (2),
 * else hardest (3). Returns the segment. */
int bust_ai_segment(u32 counter);

/* A free-section decision: a plain move code, the steal marker, or -1. */
s32 bust_ai_decide_move(bust_battle_ctx *c, int p);

/* The continuation of an own-turn move: a chain code, or -1 to stop. */
s32 bust_ai_continue_move(bust_battle_ctx *c, int p);

s32 bust_ai_pick_chain_move(bust_battle_ctx const *c, int p, int hard);
s32 bust_ai_try_attack_easy(bust_battle_ctx *c, int p);
s32 bust_ai_try_attack_hard(bust_battle_ctx *c, int p);

#endif
