/* sink.h — where a writer's bytes go: a file, a block of memory that grows, or only a running FNV-1a hash of them (to
 * tell whether a write would change anything without writing). */
#ifndef BUST_UTIL_SINK_H
#define BUST_UTIL_SINK_H

#include <stdio.h>

#include "bust_a_groove.h"

typedef struct {
	FILE *f;    /* NULL: no file */
	u8 *mem;    /* a memory sink's bytes so far (bust_sink_init_mem): the caller's to bust_free */
	size_t len, cap;
	bool keep;  /* a memory sink */
	u64 hash;   /* FNV-1a 64 of every byte passed */
	bool ok;    /* false once a file write failed or the memory ran out */
} bust_sink;

/* A sink to f (NULL for a hash only), its hash at the FNV-1a offset basis. */
void bust_sink_init(bust_sink *o, FILE *f);
/* A sink that keeps the bytes in `mem` (`len` of them). */
void bust_sink_init_mem(bust_sink *o);
void bust_sink_write(bust_sink *o, void const *p, size_t n);
BUST_PRINTF(2, 3)
void bust_sink_printf(bust_sink *o, char const *fmt, ...);

#endif
