/* pool.c — the worker threads (pool.h): POSIX threads, a job counter taken atomically. */
#include "pool.h"

#include <stdatomic.h>

#include <pthread.h>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#else
#include <unistd.h>
#endif

struct bust_pool {
	int threads;                /* the caller included */
	pthread_t worker[BUST_POOL_MAX];
	int started;                /* workers created */
	pthread_mutex_t lock;
	pthread_cond_t go, done;
	u32 generation;             /* bumped for each run: a worker waits for a new one */
	bool quit;
	bust_pool_fn fn;
	void *ctx;
	int n;
	/* the run in the high half, its next job index in the low: a job is taken by raising the index while the run is
	 * still the taker's, so a worker that wakes late (the run over, another begun) takes nothing of a run it did not read */
	atomic_uint_fast64_t state;
	atomic_int finished;        /* jobs of the current run that have returned */
};

typedef struct { u32 gen; bust_pool_fn fn; void *ctx; int n; } pool_run;

/* Takes the run's jobs until none is left or the pool has gone on to another run; the one whose job is the run's last to
 * return wakes the caller. */
static void take_jobs(bust_pool *p, pool_run const *const r)
{
	for (;;) {
		uint_fast64_t v = atomic_load_explicit(&p->state, memory_order_acquire);
		if ((u32)(v >> 32) != r->gen || (int)(u32)v >= r->n) {
			return;
		}
		if (!atomic_compare_exchange_weak_explicit(&p->state, &v, v + 1, memory_order_acq_rel, memory_order_acquire)) {
			continue;
		}
		r->fn(r->ctx, (int)(u32)v);
		if (atomic_fetch_add_explicit(&p->finished, 1, memory_order_acq_rel) + 1 == r->n) {
			pthread_mutex_lock(&p->lock);
			pthread_cond_signal(&p->done);
			pthread_mutex_unlock(&p->lock);
		}
	}
}

static void *worker_main(void *const arg)
{
	bust_pool *const p = (bust_pool *)arg;
	u32 seen = 0;
	pthread_mutex_lock(&p->lock);
	for (;;) {
		while (!p->quit && p->generation == seen) {
			pthread_cond_wait(&p->go, &p->lock);
		}
		if (p->quit) {
			break;
		}
		pool_run const r = { p->generation, p->fn, p->ctx, p->n };
		seen = r.gen;
		pthread_mutex_unlock(&p->lock);
		take_jobs(p, &r);
		pthread_mutex_lock(&p->lock);
	}
	pthread_mutex_unlock(&p->lock);
	return NULL;
}

/* The logical processors: GetSystemInfo on Windows, the hw.logicalcpu sysctl on macOS (strict POSIX hides
 * _SC_NPROCESSORS_ONLN there), sysconf elsewhere; a PSP has one. */
int bust_pool_processors(void)
{
#if defined(_WIN32)
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	long n = (long)si.dwNumberOfProcessors;
#elif defined(__APPLE__)
	int c = 0;
	size_t len = sizeof c;
	long n = sysctlbyname("hw.logicalcpu", &c, &len, NULL, 0) == 0 ? c : 1;
#elif BUST_MACHINE_PROCESSORS
	long const n = BUST_MACHINE_PROCESSORS;
#else
	long const n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
	return n > 0 ? (int)n : 1;
}

bust_pool *bust_pool_create(int threads)
{
	if (threads <= 0) {
		threads = bust_pool_processors();
	}
	if (threads > BUST_POOL_MAX) {
		threads = BUST_POOL_MAX;
	}
	bust_pool *const p = bust_calloc(1, sizeof(*p));
	if (!p) {
		return NULL;
	}
	pthread_mutex_init(&p->lock, NULL);
	pthread_cond_init(&p->go, NULL);
	pthread_cond_init(&p->done, NULL);
	atomic_init(&p->state, 0);
	atomic_init(&p->finished, 0);
	for (int i = 0; i < threads - 1; i++) {
		if (pthread_create(&p->worker[i], NULL, worker_main, p) != 0) {
			break;
		}
		p->started++;
	}
	p->threads = p->started + 1;
	return p;
}

void bust_pool_destroy(bust_pool *const p)
{
	if (!p) {
		return;
	}
	pthread_mutex_lock(&p->lock);
	p->quit = true;
	pthread_cond_broadcast(&p->go);
	pthread_mutex_unlock(&p->lock);
	for (int i = 0; i < p->started; i++) {
		pthread_join(p->worker[i], NULL);
	}
	pthread_cond_destroy(&p->done);
	pthread_cond_destroy(&p->go);
	pthread_mutex_destroy(&p->lock);
	bust_free(p);
}

int bust_pool_threads(bust_pool const *const p) { return p ? p->threads : 1; }

void bust_pool_run(bust_pool *const p, bust_pool_fn const fn, void *const ctx, int const n)
{
	if (n <= 0) {
		return;
	}
	if (!p || p->started == 0 || n == 1) {
		for (int i = 0; i < n; i++) {
			fn(ctx, i);
		}
		return;
	}
	pthread_mutex_lock(&p->lock);
	p->fn = fn;
	p->ctx = ctx;
	p->n = n;
	p->generation++;
	pool_run const r = { p->generation, fn, ctx, n };
	atomic_store_explicit(&p->finished, 0, memory_order_release);
	atomic_store_explicit(&p->state, (uint_fast64_t)r.gen << 32, memory_order_release);
	pthread_cond_broadcast(&p->go);
	pthread_mutex_unlock(&p->lock);
	take_jobs(p, &r);
	/* every job is taken; the ones other threads hold are waited for (a worker still asleep is not) */
	pthread_mutex_lock(&p->lock);
	while (atomic_load_explicit(&p->finished, memory_order_acquire) < n) {
		pthread_cond_wait(&p->done, &p->lock);
	}
	pthread_mutex_unlock(&p->lock);
}
