/* round_loader.h — the round's reads on a thread of their own (.claude/docs/engine/ARCHITECTURE.md "Loading"): while the loading page
 * draws, the worker reads the round's archives ahead (bust_assets_prefetch) and the song's file (bust_music_prepare); the
 * main thread then builds the round from memory (the texture uploads stay on the drawing thread) and starts the song at
 * once. Without SDL the reads run inline in bust_round_loader_start. */
#ifndef BUST_APP_ROUND_LOADER_H
#define BUST_APP_ROUND_LOADER_H

#include <stdatomic.h>

#include "../format/assets.h"
#include "../format/music.h"
#include "battle_setup.h"

enum { BUST_ROUND_FILES_MAX = 12 };

typedef struct {
	bust_assets *assets;
	bust_music *music;
	int song;                 /* the XA song to read ahead, -1 none */
	char files[BUST_ROUND_FILES_MAX][BUST_SETUP_PATH_MAX];
	int file_count;
	void *thread;             /* SDL_Thread */
	atomic_bool done;
	bool running;
	u64 started_us, took_us;  /* the reads' wall time (BUST_TIMING_LOG) */
} bust_round_loader;

/* Starts the reads; a loader still running is joined first. */
void bust_round_loader_start(bust_round_loader *l, bust_assets *assets, bust_music *music, int song,
	char files[][BUST_SETUP_PATH_MAX], int count);
/* Whether the reads are over (true when none was started). */
bool bust_round_loader_done(bust_round_loader const *l);
/* Waits for the reads to end. */
void bust_round_loader_join(bust_round_loader *l);

#endif
