/* scoring.h — the per-player battle state and the two scoring handlers.
 *
 * Reconstructed from decomp/c_80022958_turn.c (score_active_turn,
 * 0x80022958), decomp/b_8001be08_turn.c (score_move_result, 0x80022204,
 * player_reset, the housekeeping) and decomp/b_8001be08_beat.c
 * (attack_promote, steal_transfer). The handlers never touch the audio or
 * the HUD: what the original does there (reaction cues, voices, ambience
 * fades) is appended to the context's event list, and the dancer command
 * the handler would issue is stored in `cmd[p]`.
 */
#ifndef BUST_GAME_SCORING_H
#define BUST_GAME_SCORING_H

#include "beat.h"
#include "matcher.h"
#include "tables.h"

/* PlayerState.flags (types.h PF_*). */
enum {
	BUST_PF_SPECIAL_DONE  = 0x0001,
	BUST_PF_RESET         = 0x0002,
	BUST_PF_SCORED        = 0x0004,
	BUST_PF_ATTACK_QUEUED = 0x0008,
	BUST_PF_STEAL_PENDING = 0x0010,
	BUST_PF_CHAIN_ACTIVE  = 0x0020,
	BUST_PF_HOLD_CLIP     = 0x0040,
	BUST_PF_WINDUP        = 0x0080,
	BUST_PF_REJECTED      = 0x0100,
	BUST_PF_AHEAD         = 0x0200,
	BUST_PF_TURN_DANCER   = 0x0400,
	BUST_PF_MOVE_ARMED    = 0x0800
};

/* The beat/confirm gate word (0x8006875c). */
enum {
	BUST_BG_BEAT       = 0x0001,
	BUST_BG_CONFIRM    = 0x0002,
	BUST_BG_TURN_MASK  = 0x000c,
	BUST_BG_BAR        = 0x0010,
	BUST_BG_CODE_EDGE  = 0x0020,
	BUST_BG_STREAM_END = 0x0040
};
#define BUST_BG_TURN(gate) (((gate) >> 2) & 3)

/* Special move codes. */
enum {
	BUST_CODE_ATTACK = 0x6e,   /* the attack bucket 0x6e..0x77 */
	BUST_CODE_STEAL = 0xaa,
	BUST_CODE_SPECIAL_FIRST = 0x1d,
	BUST_CODE_SPECIAL_COUNT = 7,
};

/* PlayerState: base 0x800687b0, stride 0x14. Byte offsets in the comments. */
typedef struct {
	u16 last_move;     /* +0x00 */
	u16 pad02;         /* +0x02 */
	s16 combo;         /* +0x04 */
	u16 flags;         /* +0x06 */
	u16 chain_state;   /* +0x08 */
	s16 countdown;     /* +0x0a */
	u16 timing_err;    /* +0x0c */
	s16 energy;        /* +0x0e */
	s16 level;         /* +0x10 */
	s16 attack_param;  /* +0x12 */
} bust_player_state;

#define BUST_PLAYER_STATE_BASE   0x800687b0u
#define BUST_PLAYER_STATE_STRIDE 0x14u

/* The PsyQ rand(): s = s*1103515245 + 12345; (s >> 16) & 0x7fff.
 * Inferred as the original's generator (.claude/docs/engine/BATTLE.md). */
typedef struct { u32 state; } bust_rng;
void bust_rng_seed(bust_rng *r, u32 seed);
s32  bust_rand(bust_rng *r);

/* What the original does besides scoring. */
typedef enum {
	BUST_EV_REACTION = 1,   /* reaction_queue(arg) */
	BUST_EV_OVERTAKE,       /* the player overtook the opponent (ambience_rise 0x14) */
	BUST_EV_COMBO_EXPR,     /* fn_80019f20(dancer p, arg) */
	BUST_EV_HEAT,           /* combo reached the heat threshold for p */
	BUST_EV_SPECIAL_VOICE,  /* special_move_voice(p) */
	BUST_EV_LEAD_CUE        /* attack_promote's code-edge cue: arg 1 = turn player leads strictly */
} bust_event_type;

typedef struct {
	int type;
	int player;
	int arg;
} bust_event;

enum { BUST_EVENTS_MAX = 32 };

/* A dancer_cmd(start, anim, mask, tick_off) call (0x80030160). The sentinel
 * tick offset 0xf8000000 means "no beat sync". */
typedef struct {
	bool valid;
	int start;
	int anim;
	u32 mask;
	s32 tick_off;
} bust_dancer_cmd;

#define BUST_TICK_NONE ((s32)0xf8000000)

/* A confirm's scan of a side's pad (turn.c scan_press): the code found (-1 none), whether a face press armed a move, and the
 * press's timing error. */
typedef struct {
	s32 code;
	bool armed;
	u16 err;
} bust_scan;

typedef struct {
	bust_data const *data;
	bust_beat_clock *clock;       /* beat_times[k] = bust_beat_time(clock, k) */

	bust_player_state ps[2];
	s32 score[2];                 /* 0x80068798 */
	s32 gauge[2];                 /* 0x80068790 */
	s32 moveset[2];               /* 0x80068770 */
	int active_player;            /* 0x80068782 */

	u32 gate;                     /* 0x8006875c */
	s32 beat_counter;             /* 0x80068498 */
	s32 beat_countdown;           /* 0x80068740 */
	s32 snapshot;                 /* 0x8006878c */

	u8 ai_counter;                /* 0x80068751 */
	u32 ai_used[2];               /* 0x80068748 */
	int pad_scan_frames;          /* 0x800687a1 */
	int pad_scan_skip;            /* the port's PRESS TIMING: the face scan starts this many entries back (0: the original's) */
	s32 pad_match_param;          /* 0x800687a4 */
	bust_pad_history pad[2];

	bool self_attack;   /* the SELF ATTACK goof (game/mods.h): bust_attack_promote hands an attack to its own dancer */
	/* the port's Tutorial: a side's next decision at a confirm is `script_code` (-1 nothing), not the pad's or the AI's;
	 * taken once */
	bool script_on[2];
	s32 script_code[2];
	/* netplay (game/netsync.h): a side's scan made on the other device, taken by the side's next human update at a confirm in
	 * scan_press's place; and the scan the last confirm's human update made or took (scan_out_on false: it scanned none) */
	bool scan_in_on[2];
	bust_scan scan_in[2];
	bool scan_out_on[2];
	bust_scan scan_out[2];
	bust_rng rng;
	bust_dancer_cmd cmd[2];
	bust_event ev[BUST_EVENTS_MAX];
	int ev_count;
} bust_battle_ctx;

/* Clears the state and binds the tables and the clock. */
void bust_ctx_init(bust_battle_ctx *c, bust_data const *data, bust_beat_clock *clock);

void bust_ctx_event(bust_battle_ctx *c, int type, int player, int arg);

/* beat_times[counter + k] - snapshot + 5. */
s32 bust_ctx_ticks_to_beat(bust_battle_ctx const *c, int k);

/* 0x800221c8: a miss or rejection drops the combo, the last move and the chain. */
void bust_player_reset(bust_battle_ctx *c, int p);

/* The step-0 blocks of both player updates: clears RESET/SCORED/REJECTED and,
 * on a stream-code edge, the combo and the chain. */
void bust_beat_housekeeping(bust_battle_ctx *c, int p);

/* Level = highest i in 6..0 whose threshold is <= the gauge. */
void bust_refresh_level(bust_battle_ctx *c, int p);

/* battle_prep's pad_match_param: (t[4]-t[3])/2 + (t[3]-t[0]), the history
 * window of a match, in ticks. */
s32 bust_ctx_match_param(bust_beat_clock const *clock);

/* 0x80024468 / 0x800244c8, the move-id helpers. */
s32 bust_move_row_index(s32 move);
s32 bust_move_level_info(s32 move);

/* 0x80022958: the active player's handler. `code` is -1 for no input. */
void bust_score_active_turn(bust_battle_ctx *c, int p, s32 code);

/* 0x80022204: every other case (the off-turn player, and both in a free section). */
void bust_score_move_result(bust_battle_ctx *c, int p, s32 code);

/* 0x8002171c / 0x80021858: queued attacks land, stolen gauge moves. */
void bust_attack_promote(bust_battle_ctx *c);
void bust_steal_transfer(bust_battle_ctx *c);

#endif
