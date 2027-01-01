/* cheevos_badge.c — see cheevos_badge.h. */
#include "cheevos_badge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../pack/png.h"
#include "paths.h"

enum {
	BADGE_NAME = 24, BADGE_URL = 256,
	BADGE_AT_ONCE = 2,
	BADGE_QUEUE = 512,              /* the most wanted in a run: a set has a few dozen */
	BADGE_FILE_MAX = 512 << 10      /* the longest answer taken for a picture */
};

typedef struct {
	char name[BADGE_NAME];
	char url[BADGE_URL];
} wanted;

struct bust_cheevos_badges {
	bust_cheevos_http *http;
	char agent[128], host[128];
	wanted *list;
	int count, room, next;   /* `next`: the first not asked for */
	int out;                 /* requests without their answer */
	int kept;                /* fetched and kept in this run */
};

/* A name that is a file's and nothing else. */
static bool name_ok(char const *const name)
{
	size_t const n = name ? strlen(name) : 0;
	return n > 0 && n < BADGE_NAME && strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == n;
}

/* Where the picture is kept; false when the path does not fit. */
static bool kept_path(char const *const name, char *const out, size_t const size)
{
	int const n = snprintf(out, size, "%sbadges/%s.png", bust_cache_dir(), name);
	return n > 0 && (size_t)n < size;
}

static bool is_kept(char const *const name)
{
	char path[1200];
	FILE *const f = kept_path(name, path, sizeof path) ? fopen(path, "rb") : NULL;
	if (!f) {
		return false;
	}
	fclose(f);
	return true;
}

bust_cheevos_badges *bust_cheevos_badges_open(bust_cheevos_http *const http, char const *const user_agent, char const *const host)
{
	bust_cheevos_badges *const b = calloc(1, sizeof *b);
	if (b) {
		b->http = http;
		snprintf(b->agent, sizeof b->agent, "%s", user_agent);
		snprintf(b->host, sizeof b->host, "%s", host ? host : "");
	}
	return b;
}

void bust_cheevos_badges_close(bust_cheevos_badges *const b)
{
	if (b) {
		free(b->list);
		free(b);
	}
}

void bust_cheevos_badges_want(bust_cheevos_badges *const b, char const *const name, char const *const url)
{
	if (!b || !name_ok(name) || !url || strlen(url) >= BADGE_URL || b->count >= BADGE_QUEUE) {
		return;
	}
	/* over https alone, a test's own server apart: the address is the server's text */
	if (strncmp(url, "https://", 8) && !(b->host[0] && !strncmp(url, b->host, strlen(b->host)))) {
		return;
	}
	for (int i = 0; i < b->count; i++) {
		if (!strcmp(b->list[i].name, name)) {
			return;
		}
	}
	if (is_kept(name)) {
		return;
	}
	if (b->count == b->room) {
		int const room = b->room ? b->room * 2 : 32;
		wanted *const list = realloc(b->list, (size_t)room * sizeof *list);
		if (!list) {
			return;
		}
		b->list = list;
		b->room = room;
	}
	wanted *const w = &b->list[b->count++];
	snprintf(w->name, sizeof w->name, "%s", name);
	snprintf(w->url, sizeof w->url, "%s", url);
}

/* A PNG's number: its highest byte first. */
static u32 png_u32(u8 const *const p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

/* A picture the engine reads, of a size a badge has. The size is read from the file's first chunk (IHDR: the width at byte
 * 16, the height at 20) before the rest is unpacked: a small file can claim, and unpack to, a picture of gigabytes. */
static bool picture(u8 const *const data, size_t const n, bust_image *const im)
{
	if (n < 24 || memcmp(data + 12, "IHDR", 4) != 0) {
		return false;
	}
	u32 const w = png_u32(data + 16), h = png_u32(data + 20);
	if (!w || !h || w > BUST_CHEEVOS_BADGE_MOST || h > BUST_CHEEVOS_BADGE_MOST || !bust_png_decode(data, n, im)) {
		return false;
	}
	if (im->channels >= 3) {
		return true;
	}
	bust_free(im->pixels);
	return false;
}

/* An answer: kept when it is a picture. */
static void arrived(void *const ctx, u32 const at, int const status, char const *const body, size_t const size)
{
	bust_cheevos_badges *const b = ctx;
	char const *const name = b->list[at].name;
	b->out--;
	bust_image im;
	if (status != 200 || !body || size > BADGE_FILE_MAX || !picture((u8 const *)body, size, &im)) {
		bust_log("ra: no badge %s (status %d)", name, status);
	} else {
		bust_free(im.pixels);
		char path[1200];
		b->kept += kept_path(name, path, sizeof path) && bust_write_file(path, body, size, true);
	}
	if (!b->out && b->next == b->count) {
		bust_log("ra: %d of %d badges fetched", b->kept, b->count);
	}
}

void bust_cheevos_badges_pass(bust_cheevos_badges *const b)
{
	while (b && b->next < b->count && b->out < BADGE_AT_ONCE) {
		int const at = b->next++;
		b->out++;
		if (!bust_cheevos_http_fetch(b->http, b->list[at].url, b->agent, arrived, b, (u32)at)) {
			arrived(b, (u32)at, 0, NULL, 0);
		}
	}
}

u8 *bust_cheevos_badge_read(char const *const name, bool const grey, int *const w, int *const h)
{
	char path[1200];
	FILE *const f = name_ok(name) && kept_path(name, path, sizeof path) ? fopen(path, "rb") : NULL;
	if (!f) {
		return NULL;
	}
	u8 *const file = bust_alloc(BADGE_FILE_MAX);
	size_t const n = file ? fread(file, 1, BADGE_FILE_MAX, f) : 0;
	fclose(f);
	bust_image im;
	bool const ok = n && picture(file, n, &im);
	bust_free(file);
	if (!ok) {
		remove(path);   /* cut short by a full disk or a crash: fetched again by the next run */
		return NULL;
	}
	size_t const count = (size_t)im.width * im.height;
	u8 *const out = bust_alloc(count * 4);
	for (size_t i = 0; out && i < count; i++) {
		u8 const *const p = im.pixels + i * (size_t)im.channels;
		u8 *const o = out + i * 4;
		u8 const y = (u8)((77 * p[0] + 150 * p[1] + 29 * p[2]) >> 9);   /* half as bright as it is */
		o[0] = grey ? y : p[0];
		o[1] = grey ? y : p[1];
		o[2] = grey ? y : p[2];
		o[3] = im.channels == 4 && p[3] < 128 ? 0 : 255;
	}
	*w = (int)im.width;
	*h = (int)im.height;
	bust_free(im.pixels);
	return out;
}
