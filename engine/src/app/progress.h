/* progress.h — what the player has achieved, as the save slot keeps it (app/slots.h). */
#ifndef BUST_APP_PROGRESS_H
#define BUST_APP_PROGRESS_H

#include "../game/mods.h"
#include "../game/records.h"
#include "../game/roster.h"
#include "settings.h"

/* One dancer's progress. */
typedef struct {
	int played;          /* the times the dancer has been played */
	int cleared;         /* the songs cleared with them */
	int best_score;      /* the best single-song score */
	int best_combo;      /* the best combo */
	int total_score;     /* the score summed over every song */
} bust_dancer_progress;

/* The progress the game keeps. */
typedef struct {
	int songs_played;          /* the songs played in total */
	int songs_cleared;         /* the songs cleared in total */
	int best_score;            /* the best single-song score */
	int best_combo;            /* the best combo */
	int total_score;           /* the score summed over every song */
	int last_dancer;           /* the dancer last played, -1 if none */
	int last_stage;            /* the stage last played, -1 if none */
	int story_wins;            /* the Story (ladder) rounds won */
	int story_win_score;       /* their scores summed (Free Play's PAST SCORES curve) */
	bust_dancer_progress dancer[BUST_ROSTER_MAX];
	/* The original's clear and unlock record (game/records.h), saved in the
	 * block's own bytes +0x10..+0x21. */
	bust_records records;
	/* The slot's difficulty (0..2): the block's byte +0x28. */
	int difficulty;
	/* The port's cheats / handicaps / challenges (game/mods.h): the block's bytes +0x38..+0x3f. */
	bust_mods mods;
} bust_progress;

#endif
