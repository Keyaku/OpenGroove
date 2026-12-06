/* tutorial.h — the port's Tutorial: the director of a Tutorial round (app/battle.h BUST_TUT_*).
 *
 * The round is a Free Play round on the human's own stage in two parts. The director watches the battle a tick at a time
 * and stops it for a lesson: the round stands (no game frames pass, the music held), a text fades in, and a press takes
 * it away and lets the round go on. It decides what the HUD shows, what each side may do and what the opponent plays; the
 * app draws the lesson (app/tutorial_draw.h) and does what an event asks for.
 *
 * First part (BUST_TUT_SOLO): the human alone, the camera fixed, the prompts and practice's beat bar.
 *   HUD      one bar before the first beat: the prompt bar, the confirm box, the beat bar
 *   FREEZE   the confirm after the first Freeze: the Freeze; then the gauge fades in at level 2, which it keeps until
 *            the second prompt row's lesson
 *   SECOND   the second prompt row has come up
 *   ATTACKS  another Freeze, or a miss once six moves were tried: the attack icons, off; then the opponent comes in
 *            with its HUD; then the round starts again as the second part
 * Second part (BUST_TUT_DUEL): the round from its start against the opponent, the turns held back for the lesson.
 *   DODGE    the opponent attacks on bar 4, 5 or 6; on the next fourth beat the round waits for the dodge button
 *   ATTACK   the fourth beat after: it waits for the attack button; the opponent does not dodge
 *   SOLO     the human's first solo turn; then a last page: nothing more to teach
 *   SECRET   once each, after a solo of the human's danced along the hidden route to its end: a long solo's page, and a
 *            short solo's, where the route is the worst choice
 * then the round plays to its end.
 *
 * See .claude/docs/engine/TUTORIAL.md.
 */
#ifndef BUST_APP_TUTORIAL_H
#define BUST_APP_TUTORIAL_H

#include "battle.h"

/* The lessons' pages (the texts are app/tutorial_draw.c's). */
typedef enum {
	BUST_TUT_PAGE_NONE = -1,
	BUST_TUT_PAGE_HUD = 0,     /* the prompt bar, the confirm box, the beat bar */
	BUST_TUT_PAGE_FREEZE,      /* the Freeze and its score */
	BUST_TUT_PAGE_GAUGE,       /* the gauge, at level 2 */
	BUST_TUT_PAGE_SECOND,      /* the second prompt row */
	BUST_TUT_PAGE_ATTACKS,     /* the attack icons, off for now */
	BUST_TUT_PAGE_ENEMY,       /* the opponent and its HUD */
	BUST_TUT_PAGE_RESET,       /* the round starts again, without the beat bar */
	BUST_TUT_PAGE_DODGE,       /* the opponent's attack: dodge */
	BUST_TUT_PAGE_ATTACK,      /* the human's attack */
	BUST_TUT_PAGE_SOLO,        /* the solos */
	BUST_TUT_PAGE_FINAL,       /* nothing more to teach */
	BUST_TUT_PAGE_SECRET,      /* a long solo danced along the hidden route to its end */
	BUST_TUT_PAGE_SECRET_SHORT, /* the same in a short solo, where the route scores least */
	BUST_TUT_PAGE_COUNT
} bust_tut_page;

/* What takes a page away. */
typedef enum { BUST_TUT_NEED_CONFIRM = 0, BUST_TUT_NEED_DODGE, BUST_TUT_NEED_ATTACK } bust_tut_need;

/* What the director asks of the app (bust_tutorial_frame). */
typedef enum {
	BUST_TUT_EV_NONE = 0,
	BUST_TUT_EV_RELEASE,     /* the press that ends the lesson: its page fades out and the round goes on after it (the music's vamp is let go) */
	BUST_TUT_EV_RESUME,      /* the page is gone: the round goes on once the music is back where it stood */
	BUST_TUT_EV_ENEMY,       /* the opponent comes in: both dancers are drawn */
	BUST_TUT_EV_DUEL         /* the second part: the round is started again (bust_battle_tutorial_duel, its song, its scene) */
} bust_tut_event;

enum {
	BUST_TUT_FADE = 15,          /* ticks a page takes to fade in or out */
	BUST_TUT_SHADE_STEP = 4,     /* a HUD part's fade into view, a tick (to 0x80) */
	BUST_TUT_SECOND_HOLD = 12,   /* ticks the second row is shown before its lesson */
	BUST_TUT_MISS_HOLD = 24,     /* ticks after the miss that ends the free bars */
	BUST_TUT_TRIED_MIN = 6,      /* the moves tried before a miss ends them */
	BUST_TUT_SECOND_GATES = 6,   /* confirms without a second row before the gauge is raised a level */
	BUST_TUT_SOLO_HOLD = 10      /* ticks into the first solo turn before its lesson */
};

typedef struct {
	bool on;
	int step;                 /* the script's place (tutorial.c) */
	/* the lesson up */
	bool frozen;              /* the round stands */
	int page;                 /* BUST_TUT_PAGE_*, NONE between lessons */
	int fade;                 /* the page's brightness, 0..BUST_TUT_FADE */
	int fade_dir;             /* 1 fading in, -1 out, 0 steady */
	int next_page;            /* the page that follows the one fading out; NONE: the round goes on */
	bust_tut_need need;
	bool cam_fixed;           /* the first part's camera stands in front of the human's dancer (after the intro) */
	bool cam_pair;            /* it shows both dancers (the opponent has come in) */
	/* the script's counters */
	int hold;                 /* ticks to the step's lesson */
	int gates;                /* confirms counted in the step */
	int tried;                /* moves tried in the free bars */
	int attack_gate;          /* the second part: the confirm (counted from 1) the opponent attacks at */
	u32 due_tick;             /* the tick the step's lesson is due at */
	bool solo_on;             /* the second part: the human's solo turn runs */
	int solo_moves, solo_secret;   /* its confirms, and those that landed a move of the hidden route */
	bool solo_whole;          /* every confirm of it so far landed one */
	bool secret_told, secret_short_told;   /* the hidden route's pages were shown (a long solo's, a short solo's) */
	u16 flags_prev[BUST_BATTLE_PLAYERS];   /* the sides' flags a tick ago */
	u32 seed;
} bust_tutorial;

/* Starts the director on a round begun with bust_battle_start_tutorial. */
void bust_tutorial_start(bust_tutorial *t, bust_battle_state *b, u32 seed);
/* After bust_battle_tutorial_duel: the second part's script. */
void bust_tutorial_duel(bust_tutorial *t, bust_battle_state *b);
/* After each tick of the round (bust_battle_tick): the script's step; it may stop the round (frozen). */
void bust_tutorial_tick(bust_tutorial *t, bust_battle_state *b);
/* Once a pass with the game ticks it spans and the buttons pressed in it (BUST_PAD_*; `confirm`: the menus' confirm was
 * pressed, whatever button it is): the page's fade, the HUD parts' fades, the press that takes the page away. */
bust_tut_event bust_tutorial_frame(bust_tutorial *t, bust_battle_state *b, int ticks, u32 pressed, bool confirm);

/* The face button (the step nibble: 1 triangle, 2 circle, 4 cross, 8 square) a dancer's attack or dodge is entered with, from
 * its free list (the record that yields BUST_CODE_ATTACK / BUST_CODE_STEAL); 0 when the tables have none. */
int bust_tutorial_face(bust_battle_state const *b, s32 code);
/* The pad bit (BUST_PAD_*) of a face nibble. */
u32 bust_tutorial_face_pad(int nibble);

#endif
