/* battle.h — the playable battle, on the original's model.
 *
 * A run is a ladder of opponents (game/ladder.c); a round is one song
 * against one opponent. During a round the beat clock and the stage's
 * stream give the gate (the confirm pulse and whose turn it is); each
 * frame the human's pad is sampled into the history ring, and on the
 * confirm pulse the matcher turns the history into a move code that the
 * scoring handlers apply (game/turn.c). The computer plays by the AI
 * counter. When the stream has ended and the dancers' last clips have
 * finished, the scores are compared and the ladder steps (or the run ends).
 *
 * Every sound goes out through bust_cue_play (game/cue.h). The state owned
 * here is the round's and the run's ladder; what is per run, per round and per
 * frame is tabulated in .claude/docs/engine/ARCHITECTURE.md.
 *
 * See .claude/docs/engine/BATTLE.md.
 */
#ifndef BUST_APP_BATTLE_H
#define BUST_APP_BATTLE_H

#include "../game/ambience.h"
#include "../game/beat.h"
#include "../game/chart.h"
#include "../game/cue.h"
#include "../game/fx.h"
#include "../game/ladder.h"
#include "../game/mods.h"
#include "../game/netsync.h"
#include "../game/records.h"
#include "../game/scoring.h"
#include "../game/tables.h"
#include "../model/model.h"
#include "scene.h"
#include "settings.h"

enum { BUST_BATTLE_PLAYERS = 2 };

/* The port's Tutorial: the round's part, and the HUD's parts it shows (the prompts always). */
enum { BUST_TUT_NONE = 0, BUST_TUT_SOLO, BUST_TUT_DUEL };
enum {
	BUST_TUT_HUD_BAR = 1,      /* practice's beat bar, a prompt row lower */
	BUST_TUT_HUD_GAUGE = 2,    /* the name and the level plate */
	BUST_TUT_HUD_STOCK = 4,    /* the attack icons */
	BUST_TUT_HUD_ENEMY = 8,    /* the opponent's side */
	BUST_TUT_HUD_ALL = 14      /* a battle's: everything but the bar */
};
/* The parts that fade into view: the human's gauge and name, the human's attack icons, the opponent's side. */
enum { BUST_TUT_SHADE_GAUGE = 0, BUST_TUT_SHADE_STOCK, BUST_TUT_SHADE_ENEMY, BUST_TUT_SHADES };

/* The dancer's clip: the animation id of the last command and the clip it
 * plays, stretched over `length` ticks from `start_tick`. */
typedef struct {
	int anim;            /* the dancer command's animation id */
	int clip;            /* the model clip, or BUST_CLIP_WAIT */
	u32 start_tick;
	u32 length;          /* ticks the clip takes */
	bool looping;        /* the idle loops; a move plays once */
	bool direct;               /* started with no duration: the direct rate (0.6 frames a tick), not the sync-point fit */
	bool finished;       /* the clip ran its length (raised once) */
	/* The crossfade (DancerCtrl.blend / blend_start / blend_step, decomp/e_8002f628_dancer_anim.c):
	 * a new clip starts at `blend_start` and gains `blend_step` per tick up to 0x1000. */
	int blend, blend_start, blend_step;
	int blend_cap;       /* the last command's mask: A_BLEND = min(blend, cap) (0x1000 normal, 0x100 hold, 0x200 cheer) */
	/* A two-part move (ids 200..299): the clip queued after the first and the ticks until it starts. */
	int pair_clip;
	int pending_ticks;
	/* The placement (dancer_ctrl_tick 0x800319c8): A_POS = xform_t + root x scale / 256; a new clip or a wrap rebases
	 * xform_t (x, z) so A_POS carries on, and beyond follow_radius of home xform_t is pulled back by 1/32 of the offset. */
	s32 xform_t[3];      /* A_XFORM_T */
	s32 pos[3];          /* A_POS, the dancer's world position */
	s32 pos_prev[3];     /* A_POS before its last step, and that step's tick (the smooth presets draw it half-way then) */
	u32 pos_tick;
	s32 home[3];         /* follow_pos, the start position (dancer_ctrl_setup 0x800308a4) */
	s32 follow_radius;
	s32 follow_radius2;  /* DancerCtrl + 0x38: the radius as set up, which the attacks' pins restore */
	int scale;           /* A_SCALE: the per-character scale (0x80055950) */
	int scale_z;         /* A_SCALE z when an attack deforms the dancer (HAM's prop flattens it to 0x18), else 0: the scale */
	u32 root_start;      /* the start tick and keyframe the last rebase saw */
	int root_kf;
	bool placed;
	bool pin_home;       /* the Dance View's idle (the port's): each start and loop rebases at home */
	u32 links;           /* the ids 0xa0 / 0xa1 played (dancer_cmd: SYOW's companion is put beside her) */
	bool flag5;          /* CharStruct + 5: the CPU opponent's slot (scene_start 0x8003a8ac; none in versus) */
	/* The giant (bust_battle_giant_rule): the dancer standing at a marker stage's origin at its full size. giant_slot is
	 * what the stage's flag-5 readers take (the camera director, the lights' second set, the stage scripts, the clip
	 * roots): flag5, or `giant` where the port's rule picks the giant. */
	bool giant;
	bool giant_slot;
} bust_battle_dancer;

/* The song of the finale (DS_FINALE_OPEN starts it: song_request). */
enum { BUST_BATTLE_FINALE_SONG = 0xe };

typedef enum {
	BUST_PHASE_PLAY = 0,   /* the song plays */
	BUST_PHASE_SONG_END,   /* the stream ended; waiting for the last clips */
	BUST_PHASE_RESULT,     /* the end machine: the win reaction and the result clips */
	BUST_PHASE_DONE        /* the round is decided */
} bust_battle_phase;

/* A prompt the HUD shows: a move the player can play now. */
enum { BUST_HUD_PROMPTS = 4 };
typedef struct {
	int code;
	bust_steps steps;
} bust_battle_hud_prompt;

typedef struct {
	bool rules;                 /* the EXE's tables loaded; without them the battle only dances */
	bust_data data;
	bust_battle_ctx ctx;
	/* both PlayerStates as the stream's end found them: the original drops the combos a game frame after its last
	 * confirm, the engine on the confirm's own tick (app/cheevos_map.h serves the console's) */
	bust_player_state ps_at_end[2];
	bust_beat_clock clock;
	bust_chart_stream stream;
	bust_ladder ladder;
	int human;                  /* the human player (0) */
	int stage;                  /* the chart stage id = the opponent's id; -1 none */
	int beat_seen;              /* the last beat the stream was advanced to */
	u32 pad_held;               /* the logical buttons held now */
	bust_battle_phase phase;
	bust_round_result result;
	bust_battle_dancer dancer[BUST_BATTLE_PLAYERS];
	/* each dancer as its last placement step found it, and that step's tick + 1 (0: none), for a redo in the same game frame */
	bust_battle_dancer placed_from[BUST_BATTLE_PLAYERS];
	u32 placed_at[BUST_BATTLE_PLAYERS];
	bust_anim const *anim[BUST_BATTLE_PLAYERS];   /* the loaded clips, for lengths */
	int bar;
	bool running;
	/* The draw's place between the last tick and the next (0..1), set by the app before posing: the dancers' clips are
	 * sampled there so the motion is smooth at any frame rate. Drawing only, never the game's state; 0 under PS1 (ORIGINAL). */
	f32 render_sub;
	/* Set by the app with the smooth graphics types: a draw on a game frame's second tick (render_sub 0) shows the effects
	 * half-way to the next frame's, as the dancers' limbs move on every tick. */
	bool render_smooth;
	bust_battle_hud_prompt hud[BUST_BATTLE_PLAYERS][BUST_HUD_PROMPTS];   /* hud_player's rows, per player */
	int hud_count[BUST_BATTLE_PLAYERS];
	int reaction_pending;       /* 0x8006849a: the queued reaction cue id, 0xffff none */
	bool mods_started;          /* the round's mods (game/mods.h) are applied */
	u32 round_index;            /* rounds begun in this run (0 for the first) */
	/* Practice (mode 0x16, decomp/e_8002f628_practice_mode.c): one dancer on its own
	 * stage, no opponent; the counters feed the result screen. */
	bool practice;
	bool practice_select;       /* mode22_run phases 0 / 1: before the first beat (the turns, the bar and the prompt start after it) */
	bool practice_done;         /* practice_done 0x80069512: Cross confirmed the start level; the select is no longer drawn */
	bool versus;                /* two humans (mode 0x12): both sides use the human turn handler */
	bool free_play;             /* the port's Free Play: one round against a chosen CPU dancer, no continue, no ladder step */
	/* The port's Tutorial (game/tutorial.h directs it): a Free Play round on the human's own stage, in two parts. SOLO: the
	 * human alone in a free section that never ends (the beats loop, no turns, no stream end), the opponent standing by
	 * unseen. DUEL: the round from its start against the opponent. */
	u8 tutorial;                /* BUST_TUT_* */
	bool tut_level_pin;         /* SOLO: the gauge held under level 2's threshold (before the first Freeze) */
	bool tut_free;              /* DUEL: a free section whatever the stream says (the attack lesson's bars) */
	bool tut_attack_off[2];     /* the side's attacks are refused (its stock held at 0); the HUD shows two icons, the human's dimmed */
	s8 tut_attack_kept[2];      /* refused with a stock it keeps: the count the HUD shows and the side has again when they come on; -1 none */
	u8 tut_hud;                 /* BUST_TUT_HUD_*: the HUD's parts shown */
	bool tut_free_release;      /* tut_free ends at the stream's next code edge (the section starts as any other) */
	u8 tut_shade[BUST_TUT_SHADES];   /* the brightness (0..0x80) the HUD's parts are drawn at: their fade into view */
	bool tut_banner_off;        /* the intro's banners are not drawn (a lesson's text is up) */
	s32 tut_gauge_floor;        /* SOLO: the human's gauge never under this (level 2 from the first Freeze to the second row's lesson) */
	bool tut_prompts_show;      /* both sides' prompt rows are drawn whatever the turn's state (the opponent's lesson) */
	bool result_hidden;         /* the app's: the result banners are not drawn (Free Play's prompt is up) */
	int autoplay;               /* debug (F5): the human's side plays itself at every confirm, at a BUST_AUTO_* level (0 off) */
	/* stage 11 (ROBO's): the stage's marker vertices (its node 12, x 0x600 / 4096) the dancers home at, once the setup has
	 * loaded the stage */
	bool markers_on;
	bool dview;                 /* the round is the Dance View's (bust_battle_set_dview): its special dancer is the giant, on the ground */
	int lead;                   /* versus: the side that picked its dancer first (bust_battle_set_lead; 0 without) */
	s32 markers[2][3];
	bool demo;                  /* the attract battle (mode 7): both sides use the CPU turn handler */
	u32 pad_held2;              /* player 2's buttons in a versus round */
	s32 practice_total;         /* total_score: the sum of the turns' scores */
	s32 practice_hits;          /* hits_scored */
	s32 practice_finish;        /* finish_combos */
	s32 practice_turns;         /* turns_played: confirm beats seen */
	s32 levelup_timer;          /* frames of the LEVEL UP banner left, < 0 none */
	bool levelup_shown;         /* level_up_banner ran its timer this tick (it draws while the decremented timer is >= -1) */
	s32 practice_cursor;        /* beat_cursor 0x80069514: the beat closing the bar's window (4, +4 when passed) */
	s32 practice_mark;          /* bar_mark_x 0x80069520: the playhead's x at the last face button's press (pad word +2 & 0xf0) */
	s32 practice_msg;           /* hud_status's message: -1 none, 0 MISS, 1 DANCIN!, 2 INPUT MISS (0x80054fe8[lang][i]) */
	s32 practice_msg_timer;     /* 0x800684a4: 0x1e, the message is cleared once it goes below 0 */
	s32 practice_msg_show;      /* the message drawn this tick */
	u32 practice_pad_prev;      /* last tick's buttons, for the pad edge */
	bool miss_on[2], miss_show[2];  /* hud_player's MISS message (0x80068490 [p]): pending, and drawn this tick */
	s32 miss_timer[2];              /* 0x800684a4 [p] */
	int chart;                  /* the chart id: the stage, +12 for the alternate song */
	bool tie;                   /* the song ended level: end_machine state 0x14/0x15 */
	/* The 1P battle's end (dancer_state_machine 0x8001fb10, states 0..2; versus runs end_machine 0x800248c4 instead):
	 * per player 0 dancing out its last clip, 1 the active dancer's line (cue 0x11 ahead / 0x12 behind) and the idle,
	 * 2 the result clip; `voice_busy` is set by the app while the announcer's slot plays (the original waits for it). */
	s8 end_state[BUST_BATTLE_PLAYERS];
	bool end_turn[BUST_BATTLE_PLAYERS];
	bool end_banner;            /* the active dancer's banner shows (from state 1) */
	bool voice_busy;            /* set by the app each frame: the announcer's slot is playing */
	bool voice_reported;        /* the app reports the slot; without it the wait is the real line's 76 frames */
	u32 voice_tick;             /* when the line started */
	u32 result_tick;            /* the tick the result phase began */
	int music_fade_request;     /* ticks of music fade the rules asked for (0x8003cc0c), 0 none; the app consumes it */
	/* The continue countdown (dancer_state_machine states 0x14..0x16): the human behind at the
	 * round's end gets 499 ticks (digit = step / 50), then a 100-tick tail. 0 none, 1 run, 2 tail. */
	u8 cd_state;                /* also 4, the port's: the loss asks (loss_prompt) and waits for bust_battle_loss_answer */
	s32 cd_step;
	u32 cd_prev_pad;
	u32 cd_edges;   /* the countdown's pad presses since its last game frame */
	bool cd_quit;               /* Start during the countdown: the continue, the round is retried at once (beat_gate 0x800) */
	/* The bonus finale (states 0xa..0xf; score > 49999, level >= 6, ahead): song 0xe at 155/127 of
	 * the base volume, the cheer clip, a fade, then idle until the song ends. 0 none. */
	bust_fx fx[BUST_BATTLE_PLAYERS];                      /* the dancers' spark-burst effects (game/fx.h) */
	bust_fx_sprite fx_sprites[BUST_BATTLE_PLAYERS][BUST_FX_SPRITES];
	int fx_sprite_count[BUST_BATTLE_PLAYERS];
	/* Drawn between game frames: the effects' next frame, run ahead on a copy (its own generator, no cue, the root a step
	 * on), and the tick of the frame drawn (bust_battle_fx_sprite_at blends toward it). Drawing only. */
	bust_fx_sprite fx_next[BUST_BATTLE_PLAYERS][BUST_FX_SPRITES];
	int fx_next_count[BUST_BATTLE_PLAYERS];
	bool fx_ring_on[BUST_BATTLE_PLAYERS][2];
	bust_fx_ring fx_ring[BUST_BATTLE_PLAYERS][2];   /* [0] this frame's, [1] the next's */
	u32 fx_tick;
	bust_ambience amb;          /* the crowd's fader; the app writes its level to the two ambience voices */
	int amb_level;              /* the level to write now, -1 none (consumed by the app) */
	bool amb_start;             /* ambience_init ran: the app starts the two looping voices */
	u8 fin_state;               /* 0 none, 1..5 DS_FINALE_*, 6 over, 7 the port's skip fading out (BUST_FIN_SKIP_TICKS) */
	s32 fin_clock;
	bool fin_due;
	bool fin_skipped;           /* the finale was skipped: the picture stays black until the round is left */               /* the finale follows the result's reaction (a skip is taken from then on) */
	s32 fin_music_clock;        /* music_clock in the finale: 0 when its song starts (DS_FINALE_SYNC), +1 a tick (the camera's solo timeline) */
	bool fin_parked;            /* the other player is parked in DS_DONE (DS_FINALE_ENTER): it gets no more commands and is not drawn */
	int song_request;           /* a song the app should start (channel), -1 none: BUST_BATTLE_FINALE_SONG at the finale's opening */
	bool music_ended;           /* set by the app when the song stopped or ran out */
	u8 intro[BUST_BATTLE_PLAYERS];   /* dancer_intro_machine's state per player (PlayerState+0xa) */
	bool intro_cue;             /* the start cue and its fade played (at pre - the lead, whoever's ready clip starts when) */
	s32 intro_delay;            /* the port's: ticks the chart's first beat (and the song) waits for a ready clip too long for the
	                             * time before it (bust_battle_fit_intro); 0 for the disc's dancers */
	bool loss_prompt;           /* the port's ON LOSS PROMPT (set by the app): a lost ladder round asks RETRY / QUIT instead of counting down */
	bool no_finale;             /* the port's FEVER TIME SKIP: the bonus finale never due, the win ends as any other (the winner's
	                             * hold and its animation, then the round's end) */
	int roam;                   /* the port's DANCER WANDERING: the steering's radius halved this many times (0: the original's) */
	/* netplay (game/netsync.h): a versus round whose other side is played on another device; `human` is this device's side */
	bust_net_sync net;
} bust_battle_state;

/* Starts a run: the tables come from the disc's executable. `human_dancer`
 * is the dancer id (0..13), `difficulty` 0..2. `forced_stage` >= 0 picks the
 * first opponent (a port convenience; the original draws it from the
 * ladder), -1 takes the ladder's. Without the executable the battle runs
 * without rules. */
void bust_battle_start(bust_battle_state *b, bust_assets *assets, u32 seed,
	int human_dancer, int difficulty, int forced_stage);

/* Versus (mode 0x12): two dancers on a chosen stage, both played by humans. The
 * first dancer is player 0. `stage` is the stage id (the song). */
/* Stage 11's markers (the stage's node 12 vertices x 0x600 / 4096) for players 0 / 1: the dancers are placed again. */
void bust_battle_set_markers(bust_battle_state *b, s32 const markers[2][3]);
/* Who stands as the giant. The original's rule: the CPU's dancer when it is the special one (data/dancers `special`), so
 * nobody in versus. The port's, on a marker stage: in versus and the Tutorial the lead's special dancer (versus: the first
 * to pick; else the human), else the other's; in the Dance View the dancer itself when it is the special one; under the
 * GIANT goof (game/mods.h) the lead's dancer whoever it is. */
bool bust_battle_giant_rule(bust_battle_state const *b, int p);
/* The round is the Dance View's, before its load; the dancers are placed again. */
void bust_battle_set_dview(bust_battle_state *b);
/* Versus: the side that picked its dancer first; the dancers are placed again. */
void bust_battle_set_lead(bust_battle_state *b, int side);
/* The world's divisor for the dancer (data/stages world_div): 1 for the giant and off a marker stage. */
int bust_battle_dancer_div(bust_battle_state const *b, int p);

/* The stage a dancer's practice and Dance View use (mode22_init; data/dancers vs_stage, else its own id). */
int bust_battle_vs_stage(int dancer);
/* A round's first game ticks, which the loading page still covers (main.c round_covered; the port's): the HUD's gate below
 * opens two game frames into the round, and until then the dancers rise into their idle. The original shows them, the
 * stage alone for two game frames after two black ones (mechanics/FrontEnd.md "When the HUD is drawn"); here the round
 * appears whole. The clock and the song run as they would. */
enum { BUST_ROUND_COVERED_TICKS = 4, BUST_INTRO_HUD = 2 };

/* Whether hud_frame (0x800230e0) runs: mode13_run calls it in the play substate, and in the intro once player 1's intro
 * state (PlayerState +0xa) reaches 2; after the stream ends (the result, the end machine) it does not, so the plates, the
 * gauges, the stock icons, the prompts and the combo are gone. */
bool bust_battle_hud_on(bust_battle_state const *b);

/* Practice's start level select is drawn and takes the pad (phases 0 / 1 until Cross). */
bool bust_practice_select_shown(bust_battle_state const *b);
/* Practice's start level select (practice_level_select 0x80033bb0) while it is up: Left / Right the level 0..6, Cross keeps
 * it (the first beat keeps it too). Returns the cue to play (0x1f a change, 0x24 the confirm) or 0. */
int bust_battle_practice_input(bust_battle_state *b, u32 pressed);

/* The port's Free Play (not in the original): the human on `dancer0` against the CPU on `dancer1`, on dancer1's stage
 * (bust_battle_vs_stage); one round, decided by the scores (BUST_ROUND_NEXT the human won). */
void bust_battle_start_free(bust_battle_state *b, bust_assets *assets, u32 seed, int dancer0, int dancer1, int difficulty);
/* The port's Tutorial: the human on `dancer0` on its own stage with `dancer1` standing by, its first part (BUST_TUT_SOLO).
 * bust_battle_tutorial_duel starts the round again as the second (BUST_TUT_DUEL): a Free Play round against dancer1 at
 * the lowest AI level, the whole HUD shown. */
void bust_battle_start_tutorial(bust_battle_state *b, bust_assets *assets, u32 seed, int dancer0, int dancer1);
void bust_battle_tutorial_duel(bust_battle_state *b);
/* Whether the HUD draws `part` (BUST_TUT_HUD_*; 0: the prompts) of side `p`: always outside the Tutorial. */
static inline bool bust_battle_hud_part(bust_battle_state const *b, int part, int p)
{
	if (!b->tutorial) {
		return part != BUST_TUT_HUD_BAR;
	}
	if (p != b->human && !(b->tut_hud & BUST_TUT_HUD_ENEMY)) {
		return false;
	}
	return part == 0 || (b->tut_hud & part) != 0;
}
/* The brightness side `p`'s gauge and name (`stock` false) or attack icons are drawn at (0x80: as they are). */
static inline int bust_battle_hud_shade(bust_battle_state const *b, int p, bool stock)
{
	if (!b->tutorial) {
		return 0x80;
	}
	return b->tut_shade[p != b->human ? BUST_TUT_SHADE_ENEMY : stock ? BUST_TUT_SHADE_STOCK : BUST_TUT_SHADE_GAUGE];
}
/* The round's stage replaced before its first tick (the round loader's fallback to the debug stage): its chart bound again. */
void bust_battle_set_stage(bust_battle_state *b, int stage);
/* The port's STAGE ORDER WEIGHTED: the run's opponents from `order`, its custom venues from `venue` (NULL: none), `len`
 * rounds (game/ladder.h); at the run's start the first round is set up again on its first entry. */
void bust_battle_set_order(bust_battle_state *b, s8 const *order, s8 const *venue, int len);
/* The AI counter (0x80068751) from now on, both copies (the ladder's and the rules'): Free Play's curve. */
void bust_battle_set_ai_level(bust_battle_state *b, u8 level);
void bust_battle_start_versus(bust_battle_state *b, bust_assets *assets, u32 seed,
	int dancer0, int dancer1, int costume0, int costume1, int stage);

/* The attract battle (mode7_init 0x8001d14c, decomp/b_8001be08_boot.c): the stage is the first byte of the chart row
 * `demo_round % 4` (`0x80054ce8[row * 12]`) and player 1 dances it; player 0 is rand() % 10 drawn until it differs; both
 * are CPU driven at the AI level 0x32. */
void bust_battle_start_demo(bust_battle_state *b, bust_assets *assets, u32 seed, int demo_round);

/* The debug console's `end win|lose`: the scores set so the human leads or trails, and the song's end now. */
void bust_battle_force_end(bust_battle_state *b, bool win);
/* Starts effect `kind` (game/fx.h) on player `p`'s dancer, as the rules' event does (the debug console's `fx`). */
void bust_battle_fx_start(bust_battle_state *b, int p, int kind);

/* The human's costume (the select's costume B), and the mirror rule's costume for the opponent already picked: a mirror
 * opponent wears the other one (Runs.md "Costume B"). */
void bust_battle_set_human_costume(bust_battle_state *b, bool costume_b);

/* The debug autoplay's levels (F6 cycles them): LOW the prompted paths that score the least (the first row, the weaker
 * prompted chain), GOOD the prompted paths that score the most, BEST GOOD plus the hidden chain in the solos. */
enum { BUST_AUTO_OFF = 0, BUST_AUTO_LOW, BUST_AUTO_GOOD, BUST_AUTO_BEST };

/* Player 2's buttons held now (versus only). */
void bust_battle_set_pad2(bust_battle_state *b, u32 held);

/* Netplay (game/netsync.h, .claude/docs/engine/NETPLAY.md "The round"): the versus round's side `local` is this device's
 * (set_pad's buttons), the other side's judgements come from the other device. Call after bust_battle_start_versus; a
 * restart keeps it (its pulses start again). False without memory: the round would run on its own. */
bool bust_battle_net_begin(bust_battle_state *b, int local);
/* A spectator's round (bust_battle_net_begin with side -1): the host's resolved pulses, and how far its round has run
 * (bust_battle_net_waits holds past it). The host's side: the tick up to which every pulse is resolved (its WATCH items
 * out), for its spectators' PROGRESS; all ticks once the stream is over; 0 for no host. */
/* Side p's score and flags as the presentation shows them (the camera's lead): in a network round the local side's stay as
 * they were before a pulse until the other side's decision for it is in, so both change on the same tick, as on one device
 * (the camera swung to the local side and back at every pulse). The rules read the live ones. */
s32 bust_battle_shown_score(bust_battle_state const *b, int p);
u16 bust_battle_shown_flags(bust_battle_state const *b, int p);
/* The other device plays the other edition (PAL against NTSC-U): its checks are compared without the fields in ticks. */
void bust_battle_net_mixed(bust_battle_state *b, bool mixed);
void bust_battle_net_watch(bust_battle_state *b, bust_net_watch const *w);
void bust_battle_net_progress(bust_battle_state *b, u32 tick);
u32 bust_battle_net_ready(bust_battle_state const *b);
/* The other side's next pad sample (its ring: the HUD's ENTERED STEPS), its decision for a pulse, its check after one. */
void bust_battle_net_pad(bust_battle_state *b, u16 held);
void bust_battle_net_decision(bust_battle_state *b, bust_net_decision const *d);
void bust_battle_net_check(bust_battle_state *b, bust_net_check const *c);
/* What this device has to send, in order; false when nothing is left. */
bool bust_battle_net_out(bust_battle_state *b, bust_net_out *o);
/* Whether the next tick must wait for the other side's decision: the pulse it judged must end before the next beat. */
bool bust_battle_net_waits(bust_battle_state const *b);

/* Practice: as bust_battle_start for the dancer on its own stage, with the
 * start level (0..6) the player chose; there is no opponent and the rules are
 * the practice turn handler's (the result screen's counters in the struct). */
void bust_battle_start_practice(bust_battle_state *b, bust_assets *assets, u32 seed,
	int dancer, int start_level);

/* The practice result's three numbers (result_screen 0x800340f8): the dance
 * rate, and the total score derived from it. Division by zero is guarded
 * here, which the original does not. */
s32 bust_practice_rate(bust_battle_state const *b);
/* The beat bar's playhead x (0..0xaa) this tick (beat_bar_hud 0x80032964). */
s32 bust_practice_playhead(bust_battle_state const *b);
s32 bust_practice_playhead_at(bust_battle_state const *b, f32 sub);
s32 bust_practice_total(bust_battle_state const *b);

/* Frees the tables. */
/* The alternate-song flag (0x800615d4: the option SOUND page's VOCAL / INSTRUMENTAL): read when a round begins. */
void bust_battle_set_alt_song(bool alt);
/* The cheats / handicaps / challenges (game/mods.h) the next battles against the computer use; NULL none (a copy is kept). */
void bust_battle_set_mods(bust_mods const *m);
/* The save's record the 1P mode's level skip reads (mode13_skip_check 0x80021390: L2 held with Select pressed wins the round
 * once every dancer has cleared a run; .claude/docs/mechanics/Runs.md); NULL none. The pointer is kept. */
void bust_battle_set_records(bust_records const *r);
bool bust_battle_alt_song(void);
void bust_battle_free(bust_battle_state *b);
/* How many steps of player p's prompt row `row` the next confirm's match will find already entered: the matcher's own scan
 * (game/matcher.h bust_match_progress) over the part of that confirm's window already held (the presses that will still be
 * in it at the confirm), the confirm's own step left out. The port's ENTERED STEPS mark. 0 without that row. */
int bust_battle_steps_entered(bust_battle_state const *b, int p, int row);
/* The face nibble (1 triangle, 2 circle, 4 cross, 8 square) whose confirm yields `code` in side p's free list: the lowest face of
 * the slot holding it (the slot mask). 0 when no slot holds it. */
int bust_battle_code_face(bust_battle_state const *b, int p, s32 code);
/* Whether side p's attack would be taken at a confirm with the battle as it stands: a free section (the human turn handler
 * matches the free list only there), stock left and room before the section's end (the scoring's apply_move_code, 0x80022204),
 * no wind-up or finished special; never in practice or while the Tutorial holds the side's attacks off. The port's ATTACK
 * BUTTON lights by it. */
bool bust_battle_attack_ready(bust_battle_state const *b, int p);
/* Whether side p shows the ATTACK BUTTON: a side played on a pad (the human's; both in versus), not in practice. */
bool bust_battle_attack_button_side(bust_battle_state const *b, int p);

/* Binds the loaded animations, so the clips' lengths are known. */
void bust_battle_bind_anims(bust_battle_state *b, bust_anim const *p0, bust_anim const *p1);

/* Sets the buttons held now (logical, BUST_PAD_*); the next tick samples them. */
void bust_battle_set_pad(bust_battle_state *b, u32 held);
/* An attack's deformation of dancer P: its A_SCALE z (0: the dancer's scale). SAME_FRAME: the attacker's per-frame code runs
 * before P's placement in the original's game frame (player 1's on player 2: render_driver runs player 1's frame callback
 * before player 2 is placed), so P's placement of this game frame is done again with it. */
void bust_battle_set_scale_z(bust_battle_state *b, int p, int z, bool same_frame);

/* The tick the round's intro runs to: the first beat (bt[0]). The extrapolated
 * time of the beat before it is `pre = 2*bt[0] - bt[1]`. */
s32 bust_battle_intro_pre(bust_battle_state const *b);
/* The intro poses' edition (BUST_INTRO_POSES_*, from the settings; main.c sets it) and a span of that edition's vblanks in
 * this disc's ticks: the ready clip's lead before `pre` and the round banner's window (dancer_intro_machine). */
void bust_battle_set_intro_poses(int edition);
s32 bust_battle_intro_ticks(s32 vblanks);
/* The intro's banner at this tick (dancer_intro_machine): STAGE N on a ladder round (the port's SINGLE STAGE in Free Play
 * when the caller can write it, `single_word`) or READY from the ready clip's start to pre + 5, then GO! until the first beat. */
typedef enum { BUST_INTRO_BANNER_NONE, BUST_INTRO_BANNER_STAGE, BUST_INTRO_BANNER_SINGLE, BUST_INTRO_BANNER_READY, BUST_INTRO_BANNER_GO } bust_intro_banner;
bust_intro_banner bust_battle_intro_banner(bust_battle_state const *b, bool single_word);

/* The answer to the loss's prompt (cd_state 4): RETRY is the countdown's continue (Start: the round again at once), QUIT its
 * running out (the GAME OVER tail, then the run's end). */
void bust_battle_loss_answer(bust_battle_state *b, bool retry);

/* One game tick (one vblank, 20 ms). */
void bust_battle_tick(bust_battle_state *b);
/* Whether the bonus finale (Fever Time, fin_state 1..5, or due after the result's reaction) is on. Skipping it in a run
 * (a stage follows) fades the picture and the sound out over BUST_FIN_SKIP_TICKS (fin_state 7), then ends it as Cross
 * does there (fin_state 6); in Free Play, versus, practice and the demo (no stage follows) it ends at once, no fade. */
enum { BUST_FIN_SKIP_TICKS = 25 };
bool bust_battle_in_finale(bust_battle_state const *b);
/* Whether the player's score and level would bring the finale if the round ended now (and it has not started): the
 * app opens the finale's song then, ahead of its start, and never in a round that does not get there. */
bool bust_battle_finale_near(bust_battle_state const *b);
void bust_battle_skip_finale(bust_battle_state *b);
/* The skip's fade to black, 0 (none) .. 255 (black): the app subtracts it from the whole frame. */
int bust_battle_skip_fade(bust_battle_state const *b);

/* The pose a dancer shows at the clock's tick: the clip, the two keyframes the
 * sample blends, the fraction between them and the crossfade weight (0x1000 = none). */
void bust_battle_dancer_pose(bust_battle_state const *b, int player, int *clip, int *f0, int *f1,
	f32 *frac, int *blend);
/* The effect sprite `i` of player `p` as drawn at render_sub past the clock's tick: between this game frame's and the
 * next's when the two lists match (same count, same cell), else this frame's. */
bust_fx_sprite bust_battle_fx_sprite_at(bust_battle_state const *b, int p, int i);
/* The burst ring of player `p` as drawn at render_sub; false when none. */
bool bust_battle_fx_ring_at(bust_battle_state const *b, int p, bust_fx_ring *out);
/* The same at `at` (0..1) of the way from the clock's tick to the next: the clip sampled between ticks, for drawing. */
void bust_battle_dancer_pose_at(bust_battle_state const *b, int player, f32 at, int *clip, int *f0, int *f1,
	f32 *frac, int *blend);

/* Where the clip a dancer plays is at tick `tick` (in its frames, as its events' are), should it go on as it is. */
f32 bust_battle_clip_frame(bust_battle_state const *b, int player, u32 tick);

/* The same `ticks` whole ticks past the clock's, should the clip go on as it is, with the crossfade's weight then: what
 * a look ahead poses (the attacks' next frame, battle_setup.c). */
void bust_battle_dancer_pose_ahead(bust_battle_state const *b, int player, u32 ticks, int *clip, int *f0, int *f1,
	f32 *frac, int *blend);

/* The clip and keyframe a dancer shows at the clock's tick. */
/* The Dance View (app/dance_view): plays move `anim` on a dancer outside a round, stretched over `length` ticks (0 = its natural
 * length), and advances the dancers' clip state `dt` ticks (the queued second clip of a two-part move, the crossfade, the
 * `finished` flag of the dancer, which `bust_battle_dview_move` clears). `idle`: the move is the idle, kept at home (the
 * port's). */
void bust_battle_dview_move(bust_battle_state *b, int player, int anim, u32 length, bool idle);
/* The Dance View's start position (scene kind 4). */
void bust_battle_dview_place(bust_battle_state *b);
void bust_battle_dview_step(bust_battle_state *b, int dt);

int bust_battle_dancer_clip(bust_battle_state const *b, int player);
/* The dancer's clip frame (A_FRAME, the clip's own frames, not its stored keys). */
int bust_battle_dancer_keyframe(bust_battle_state const *b, int player);

/* The ticks the battle's clock has fallen behind the music at `seconds` (after a stall), 0 within the drift: the caller
 * runs them, so the round is the same whatever the machine's stalls. */
int bust_battle_music_behind(bust_battle_state const *b, double seconds);
/* The port's, for a dancer of the content's own: a ready clip longer than the time before the first dance clip moves the
 * chart's first beat (and with it every beat) later by the difference, at most INTRO_MAX_S seconds; the song is held as long
 * (main.c). Called when the dancers' clips are bound and when a round begins; idempotent. */
void bust_battle_fit_intro(bust_battle_state *b);

/* Starts the round again on the same opponent (the debug reset / a retry). */
void bust_battle_restart(bust_battle_state *b);

/* After a won round: moves to the next opponent of the ladder and starts
 * its round (the same reset as mode 13's chart_move_build step 0 and
 * beat_table_build). Returns the new opponent's id, or -1 if the run is
 * over. The caller reloads the stage, the dancers and the song for the new
 * opponent (app/battle_setup.h). */
int bust_battle_next_round(bust_battle_state *b);

#endif
