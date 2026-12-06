/* pool.h — a fixed set of worker threads that run "job i of n" together with the caller. */
#ifndef BUST_POOL_H
#define BUST_POOL_H

#include "bust_a_groove.h"

typedef struct bust_pool bust_pool;

/* fn(ctx, i) for one job index i */
typedef void (*bust_pool_fn)(void *ctx, int i);

/* threads: the total, the caller included (1 = no workers: bust_pool_run runs the jobs in order on the caller).
 * 0 = the machine's online processors, at most BUST_POOL_MAX. NULL when out of memory. */
enum { BUST_POOL_MAX = 16 };
bust_pool *bust_pool_create(int threads);
void bust_pool_destroy(bust_pool *p);
int bust_pool_threads(bust_pool const *p);
/* The machine's online processors (1 when unknown). */
int bust_pool_processors(void);

/* Runs fn(ctx, 0..n-1) across the threads, the caller taking jobs too, and returns when all are done. Each index runs
 * once, in no fixed order and on no fixed thread. The caller waits for the jobs, not for the workers: one that wakes after the
 * last job was taken does nothing. Not reentrant. */
void bust_pool_run(bust_pool *p, bust_pool_fn fn, void *ctx, int n);

#endif
