/* bust_a_groove.h — shared primitives for the Bust a Groove reimplementation. */
#ifndef BUST_A_GROOVE_H
#define BUST_A_GROOVE_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "machine.h"

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;
typedef float    f32;
typedef double   f64;

#define BUST_ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef struct { f32 x, y, z; } vec3;
typedef struct { f32 x, y; } vec2;
typedef struct { f32 m[4][4]; } mat4;

/* A function that formats as printf does: the format string is argument F, its values start at argument A. */
#if defined(__MINGW32__)
#define BUST_PRINTF(F, A) __attribute__((format(gnu_printf, F, A)))
#elif defined(__GNUC__)
#define BUST_PRINTF(F, A) __attribute__((format(printf, F, A)))
#else
#define BUST_PRINTF(F, A)
#endif

BUST_PRINTF(1, 2)
void bust_log(char const *fmt, ...);   /* an information line (a newline added) */
/* Every log line from now on also to PATH (truncated; NULL stops): a run started without a terminal (a launcher, Steam, a
 * phone) leaves its log there for a player to share. Every build writes it; at most 1 MB a run. */
void bust_log_to_file(char const *path);

/* A lock of a few statements between threads: an atomic flag, taken at once when free. A taker that finds it held sleeps
 * a millisecond between tries and never spins: where the threads share one processor by priority alone (a handheld's
 * kernel), a waiter above the holder would spin for ever, the holder never running to release it. */
void bust_flag_lock(atomic_flag *f);
static inline void bust_flag_unlock(atomic_flag *const f) { atomic_flag_clear(f); }
/* Whether a log file is open (a platform opened its own before the desktop's default). */
bool bust_log_has_file(void);

/* The engine's messages, each at a level its caller states. bust_log_at prints to stderr as fprintf does (no newline
 * added) and keeps each finished line: the last BUST_LOG_LINES, each at the heaviest level of the calls that wrote it. The
 * debug console lists them and the error line draws the heaviest recent one (.claude/docs/engine/TESTING.md "The log").
 *   bust_errorf   something failed or is missing: a file not read, a script's error, content left out
 *   bust_warnf    the engine goes on with a stand-in: a fallback, something cut or not used
 *   bust_infof    what happened: what was loaded, timings, traces
 *   bust_debugf   what the engine is doing, for who follows a run: the screen shown; nothing in a release build
 * Safe from any thread. */
enum {
	BUST_LOG_LINES = 128,
	BUST_LOG_LINE = 200,
};
enum { BUST_LOG_DEBUG, BUST_LOG_INFO, BUST_LOG_WARNING, BUST_LOG_ERROR };
BUST_PRINTF(2, 3)
void bust_log_at(int level, char const *fmt, ...);
#define bust_errorf(...) bust_log_at(BUST_LOG_ERROR, __VA_ARGS__)
#define bust_warnf(...) bust_log_at(BUST_LOG_WARNING, __VA_ARGS__)
#define bust_infof(...) bust_log_at(BUST_LOG_INFO, __VA_ARGS__)
#ifdef BUST_RELEASE
#define bust_debugf(...) ((void)0)
#else
#define bust_debugf(...) bust_log_at(BUST_LOG_DEBUG, __VA_ARGS__)
#endif
/* The lines finished so far, ever; line n of them (0 the first) into out with its level, false once it left the ring. */
u32 bust_log_count(void);
bool bust_log_get(u32 n, char *out, size_t size, int *level);
BUST_PRINTF(1, 2)
void bust_fatal(char const *fmt, ...);

void *bust_alloc(size_t n);
void *bust_calloc(size_t n, size_t sz);
void  bust_free(void *p);

/* FNV-1a over `n` bytes, folded into `h` (BUST_FNV_SEED to start): a cheap key of what something was read from. */
#define BUST_FNV_SEED 2166136261u
u32 bust_fnv(u32 h, void const *p, size_t n);
/* Once, at the start: a block of 128 KB or more is mapped on its own and goes back to the system when freed (glibc; the
 * others manage). glibc otherwise raises that size as large blocks are freed, and a load's archives and decoders' work then
 * stay inside the heap after it. */
void  bust_heap_setup(void);
/* Gives the pages of the heap's free blocks back to the system (glibc; nothing elsewhere): after many small blocks were
 * freed at once, which otherwise stay the heap's. */
void  bust_heap_trim(void);
void *bust_realloc(void *p, size_t n);

/* Flushes a stdio stream and forces its data to the disk (fsync / _commit).
 * Call it on a temporary before bust_replace_file. */
bool bust_flush_sync(FILE *f);

/* Moves `tmp` over `path`, replacing it atomically (rename on POSIX,
 * MoveFileEx on Windows): there is no moment at which `path` does not exist. */
bool bust_replace_file(char const *tmp, char const *path);
/* A file written whole or not at all: bust_atomic_open opens `path`.tmp (its name in `tmp`, n bytes) for writing in
 * `mode`; bust_atomic_close syncs and closes it and, when `ok` and every step held, puts it in place of `path`
 * (bust_replace_file), else removes it. True when `path` now holds the new file. */
FILE *bust_atomic_open(char const *path, char *tmp, size_t n, char const *mode);
bool bust_atomic_close(FILE *f, char const *tmp, char const *path, bool ok);

/* strtok with its position kept in *save instead of a hidden static, so it is safe from any thread and nestable. Same
 * semantics: pass the string on the first call and NULL after, with the same `save`; the delimiters may change per call; a
 * separator run is skipped, the token is ended in place, and NULL means no token is left. */
char *bust_strtok(char *s, char const *delim, char **save);

/* The message for an errno value, written into buf (n bytes, always terminated) instead of strerror's shared buffer:
 * POSIX's strerror_r (the XSI form, under _POSIX_C_SOURCE), Windows' strerror_s. Returns buf. */
char *bust_strerror(int err, char *buf, size_t n);

typedef struct { u8 *data; size_t size; } blob;
bool blob_read_file(blob *out, char const *path);
void blob_free(blob *b);

/* Little-endian accessors. They assemble and split the bytes explicitly, so
 * they are correct on any host byte order and on any alignment. */
/* 5-bit RGB555 channel -> 8-bit, by bit replication (the PS1's own expansion). */
static inline u8 bust_expand5(u32 v)
{
	v &= 0x1f;
	return (u8)((v << 3) | (v >> 2));
}

static inline u16 rd16(void const *p)
{
	u8 const *b = (u8 const *)p;
	return (u16)(b[0] | (b[1] << 8));
}
static inline u32 rd32(void const *p)
{
	u8 const *b = (u8 const *)p;
	return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
}
static inline s16 rds16(void const *p) { return (s16)rd16(p); }
static inline s32 rds32(void const *p) { return (s32)rd32(p); }
static inline void wr16(void *p, u16 v)
{
	u8 *b = (u8 *)p;
	b[0] = (u8)v; b[1] = (u8)(v >> 8);
}
static inline void wr32(void *p, u32 v)
{
	u8 *b = (u8 *)p;
	b[0] = (u8)v; b[1] = (u8)(v >> 8); b[2] = (u8)(v >> 16); b[3] = (u8)(v >> 24);
}

static inline u16 bswap16(u16 v) { return (u16)((v >> 8) | (v << 8)); }
static inline u32 bswap32(u32 v) {
	return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) |
		((v >> 8) & 0xff00u) | (v >> 24);
}

static inline u16 le16(void const *p) { return rd16(p); }
static inline u32 le32(void const *p) { return rd32(p); }
static inline s16 le16s(void const *p) { return rds16(p); }
static inline s32 le32s(void const *p) { return rds32(p); }

/* Big-endian reads (OpenType fonts, format/font.c). */
static inline u16 be16(void const *p)
{
	u8 const *b = (u8 const *)p;
	return (u16)((b[0] << 8) | b[1]);
}
static inline u32 be32(void const *p)
{
	u8 const *b = (u8 const *)p;
	return ((u32)b[0] << 24) | ((u32)b[1] << 16) | ((u32)b[2] << 8) | (u32)b[3];
}
static inline s16 be16s(void const *p) { return (s16)be16(p); }

static inline f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline s32 clampi(s32 v, s32 lo, s32 hi) { return v < lo ? lo : (v > hi ? hi : v); }

#endif
