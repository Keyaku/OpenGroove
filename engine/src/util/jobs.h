/* jobs.h — work done off the caller's thread, taken back when it is finished: a queue and a few worker threads.
 * (pool.h runs "job i of n" with the caller and waits; these run while the caller goes on.) */
#ifndef BUST_JOBS_H
#define BUST_JOBS_H

#include "bust_a_groove.h"

typedef struct bust_jobs bust_jobs;
typedef void (*bust_job_fn)(void *work);

/* threads: the workers (1..BUST_JOBS_MAX; 0 = the machine's processors less one, at least one, at most four). NULL when
 * out of memory or no thread starts. */
enum { BUST_JOBS_MAX = 8 };
bust_jobs *bust_jobs_create(int threads);
/* Waits for the work being run, then ends the workers. Work still queued is not run; what was queued and what was
 * finished and not taken is handed to `drop` (when given), which frees it. */
void bust_jobs_destroy(bust_jobs *j, bust_job_fn drop);

/* Queues `work`: a worker runs fn(work), after which bust_jobs_take hands it back. False when out of memory. */
bool bust_jobs_add(bust_jobs *j, bust_job_fn fn, void *work);
/* A finished work, in no fixed order, or NULL when none is. For the thread that queued them. */
void *bust_jobs_take(bust_jobs *j);
/* The works queued or being run (not the finished ones). */
int bust_jobs_busy(bust_jobs *j);
/* Returns once nothing is queued or being run. */
void bust_jobs_wait(bust_jobs *j);

#endif
