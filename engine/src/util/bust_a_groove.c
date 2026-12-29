/* fileno/fsync/_commit for the durable write below (the build is -std=c11). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L   /* before any header: the POSIX declarations */
#endif
#include "bust_a_groove.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif
#ifdef __ANDROID__
#include <android/log.h>
#endif

#include "slow_io.h"

void bust_flag_lock(atomic_flag *const f)
{
	while (atomic_flag_test_and_set(f)) {
#ifdef _WIN32
		Sleep(1);
#else
		struct timespec const ts = { 0, 1000000 };
		nanosleep(&ts, NULL);
#endif
	}
}

/* the kept lines: a ring, the line being written (its end not yet printed) and a lock for the threads that log */
static struct {
	char line[BUST_LOG_LINES][BUST_LOG_LINE];
	u8 level[BUST_LOG_LINES];
	u32 count;
	char open[BUST_LOG_LINE];
	size_t open_len;
	int open_level;   /* the heaviest level of the calls that wrote the open line */
	atomic_flag lock;
} g_log = { .lock = ATOMIC_FLAG_INIT };

/* text into the open line; each newline finishes a line into the ring */
static void log_keep(int const level, char const *text)
{
	bust_flag_lock(&g_log.lock);
	if (*text && level > g_log.open_level) {
		g_log.open_level = level;
	}
	for (; *text; text++) {
		if (*text != '\n') {
			/* a tab is kept as a space: a line starting with one continues the message before it */
			if (g_log.open_len < BUST_LOG_LINE - 1 && ((u8)*text >= 0x20 || *text == '\t')) {
				g_log.open[g_log.open_len++] = *text == '\t' ? ' ' : *text;
			}
			continue;
		}
		g_log.open[g_log.open_len] = 0;
		if (g_log.open_len) {
			u32 const at = g_log.count % BUST_LOG_LINES;
			memcpy(g_log.line[at], g_log.open, g_log.open_len + 1);
			g_log.level[at] = (u8)g_log.open_level;
			g_log.count++;
		}
		g_log.open_len = 0;
		g_log.open_level = text[1] ? level : BUST_LOG_DEBUG;   /* what follows in this call is the next line's */
	}
	atomic_flag_clear(&g_log.lock);
}

/* The run's log file, in every build: written over at each start, a line written and flushed as it comes (a run that
 * hangs or crashes keeps its last lines; a normal run writes a few KB), at most LOG_FILE_MAX bytes. */
enum { LOG_FILE_MAX = 1 << 20 };   /* bytes a run's log may take: a message repeated every frame cannot fill the disk */

static FILE *g_log_file;
static atomic_size_t g_log_written;

void bust_log_to_file(char const *const path)
{
	if (g_log_file) {
		fclose(g_log_file);
	}
	g_log_file = path ? fopen(path, "w") : NULL;
	atomic_store(&g_log_written, 0);
}

bool bust_log_has_file(void) { return g_log_file != NULL; }

/* flushed a call at a time: a hung run keeps its last lines */
static void log_file_text(char const *const text)
{
	if (!g_log_file) {
		return;
	}
	size_t const n = strlen(text), before = atomic_fetch_add(&g_log_written, n);
	if (before > LOG_FILE_MAX) {
		return;
	}
	fputs(before + n > LOG_FILE_MAX ? "(the log's size limit: nothing more is written here)\n" : text, g_log_file);
	fflush(g_log_file);
}

/* a message where the system keeps the program's output */
static void log_out(int const level, char const *const text)
{
#ifdef __ANDROID__
	__android_log_write(level == BUST_LOG_ERROR ? ANDROID_LOG_ERROR : level == BUST_LOG_WARNING ? ANDROID_LOG_WARN : level == BUST_LOG_DEBUG ? ANDROID_LOG_DEBUG
		: ANDROID_LOG_INFO, "bust", text);
#else
	(void)level;
#endif
	fputs(text, stderr);
	log_file_text(text);
}

static void log_va(int const level, char const *fmt, va_list ap, bool const newline)
{
	char buf[2048];
	vsnprintf(buf, sizeof buf - 1, fmt, ap);
	if (newline) {
		strcat(buf, "\n");
	}
	log_out(level, buf);
	log_keep(level, buf);
}

void bust_log(char const *const fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	log_va(BUST_LOG_INFO, fmt, ap, true);
	va_end(ap);
}

void bust_log_at(int const level, char const *const fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	log_va(level, fmt, ap, false);
	va_end(ap);
}

u32 bust_log_count(void) { return g_log.count; }

bool bust_log_get(u32 const n, char *const out, size_t const size, int *const level)
{
	bool ok = false;
	bust_flag_lock(&g_log.lock);
	if (n < g_log.count && g_log.count - n <= BUST_LOG_LINES) {
		snprintf(out, size, "%s", g_log.line[n % BUST_LOG_LINES]);
		if (level) {
			*level = g_log.level[n % BUST_LOG_LINES];
		}
		ok = true;
	}
	atomic_flag_clear(&g_log.lock);
	return ok;
}

void bust_fatal(char const *const fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char buf[2048], line[2064];
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	snprintf(line, sizeof line, "fatal: %s\n", buf);
	log_out(BUST_LOG_ERROR, line);
	exit(1);
}

void *bust_alloc(size_t const n) { return malloc(n ? n : 1); }
void *bust_calloc(size_t const n, size_t const sz) { return calloc(n ? n : 1, sz ? sz : 1); }
void bust_free(void *const p) { free(p); }

u32 bust_fnv(u32 h, void const *const p, size_t const n)
{
	u8 const *const b = p;
	for (size_t i = 0; b && i < n; i++) {
		h = (h ^ b[i]) * 16777619u;
	}
	return h;
}
#ifdef __GLIBC__
void bust_heap_setup(void) { mallopt(M_MMAP_THRESHOLD, 128 * 1024); }
void bust_heap_trim(void) { malloc_trim(0); }
#else
void bust_heap_setup(void) {}
void bust_heap_trim(void) {}
#endif
void *bust_realloc(void *const p, size_t const n) { return realloc(p, n ? n : 1); }

bool blob_read_file(blob *const out, char const *const path)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f); return false;
	}
	long const sz = ftell(f);
	if (sz < 0) {
		fclose(f); return false;
	}
	rewind(f);
	u8 *const data = bust_alloc((size_t)sz + 1);
	if (!data) {
		fclose(f); return false;
	}
	size_t const got = fread(data, 1, (size_t)sz, f);
	bust_slow_io(path, 0, got);   /* BUST_SLOW_IO: the simulated slow drive */
	bool const bad = got != (size_t)sz || ferror(f);
	fclose(f);
	if (bad) {
		bust_free(data); return false;
	}
	data[got] = 0;
	out->data = data;
	out->size = got;
	return true;
}

void blob_free(blob *const b)
{
	if (!b) {
		return;
	}
	bust_free(b->data);
	b->data = NULL;
	b->size = 0;
}

bool bust_flush_sync(FILE *const f)
{
	if (fflush(f) != 0) {
		return false;
	}
#ifdef _WIN32
	return _commit(_fileno(f)) == 0;
#else
	return fsync(fileno(f)) == 0;
#endif
}

bool bust_replace_file(char const *const tmp, char const *const path)
{
#ifdef _WIN32
	/* MoveFileEx replaces an existing file in one step, and write-through
	 * returns once the move reached the disk. */
	return MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
	/* rename() over an existing file is atomic on POSIX: the path always names
	 * either the old file or the new one, never neither. */
	return rename(tmp, path) == 0;
#endif
}

FILE *bust_atomic_open(char const *const path, char *const tmp, size_t const n, char const *const mode)
{
	int const k = snprintf(tmp, n, "%s.tmp", path);
	if (k < 0 || (size_t)k >= n) {
		return NULL;
	}
	return fopen(tmp, mode);
}

bool bust_atomic_close(FILE *const f, char const *const tmp, char const *const path, bool ok)
{
	if (ferror(f) || !bust_flush_sync(f)) {
		ok = false;
	}
	if (fclose(f) != 0) {
		ok = false;
	}
	if (!ok || !bust_replace_file(tmp, path)) {
		remove(tmp);
		return false;
	}
	return true;
}

char *bust_strerror(int const err, char *const buf, size_t const n)
{
	if (!buf || n == 0) {
		return buf;
	}
	buf[0] = 0;
#if defined(_WIN32)
	if (strerror_s(buf, n, err) != 0) {
		snprintf(buf, n, "error %d", err);
	}
#else
	if (strerror_r(err, buf, n) != 0) {
		snprintf(buf, n, "error %d", err);
	}
#endif
	buf[n - 1] = 0;
	return buf;
}

char *bust_strtok(char *s, char const *const delim, char **const save)
{
	if (!s) {
		s = *save;
	}
	if (!s) {
		return NULL;
	}
	s += strspn(s, delim);
	if (!*s) {
		*save = NULL; return NULL;
	}
	char *end = s + strcspn(s, delim);
	if (*end) {
		*end++ = 0;
	}
	*save = end;
	return s;
}
