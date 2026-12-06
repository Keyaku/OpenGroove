/* round_loader.c — the round's reads on their own thread (round_loader.h). */
#include "round_loader.h"

#include <string.h>

#include <SDL3/SDL.h>

static u64 now_us(void)
{
	return SDL_GetTicksNS() / 1000u;   /* the counter times 10^6 overflowed (platform/sdl.c bust_platform_micros) */
}

static int work(void *const user)
{
	bust_round_loader *const l = (bust_round_loader *)user;
	if (l->song >= 0) {
		bust_music_prepare(l->music, l->song);   /* the largest read first: 43-58 MB */
	}
	for (int i = 0; i < l->file_count; i++) {
		bust_assets_prefetch(l->assets, l->files[i]);
	}
	l->took_us = now_us() - l->started_us;
	atomic_store(&l->done, true);
	return 0;
}

void bust_round_loader_start(bust_round_loader *const l, bust_assets *const assets, bust_music *const music, int const song,
	char files[][BUST_SETUP_PATH_MAX], int const count)
{
	bust_round_loader_join(l);
	l->assets = assets;
	l->music = music;
	l->song = music ? song : -1;
	l->file_count = count < BUST_ROUND_FILES_MAX ? count : BUST_ROUND_FILES_MAX;
	for (int i = 0; i < l->file_count; i++) {
		memcpy(l->files[i], files[i], BUST_SETUP_PATH_MAX);
	}
	atomic_store(&l->done, false);
	l->started_us = now_us();
	l->running = true;
	l->thread = SDL_CreateThread(work, "round loader", l);
	if (l->thread) {
		return;
	}
	work(l);
}

bool bust_round_loader_done(bust_round_loader const *const l)
{
	return !l->running || atomic_load(&l->done);
}

void bust_round_loader_join(bust_round_loader *const l)
{
	if (!l->running) {
		return;
	}
	if (l->thread) {
		SDL_WaitThread((SDL_Thread *)l->thread, NULL);
	}
	l->thread = NULL;
	l->running = false;
}
