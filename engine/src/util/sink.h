/* sink.h — where a writer's bytes go: a file, or a running FNV-1a hash of them (to tell whether a write would change
 * anything without writing). */
#ifndef BUST_UTIL_SINK_H
#define BUST_UTIL_SINK_H

#include <stdio.h>

#include "bust_a_groove.h"

typedef struct {
	FILE *f;    /* NULL: hash only */
	u64 hash;   /* FNV-1a 64 of every byte passed */
	bool ok;    /* false once a file write failed */
} bust_sink;

/* A sink to f (NULL for a hash only), its hash at the FNV-1a offset basis. */
void bust_sink_init(bust_sink *o, FILE *f);
void bust_sink_write(bust_sink *o, void const *p, size_t n);
BUST_PRINTF(2, 3)
void bust_sink_printf(bust_sink *o, char const *fmt, ...);

#endif
