/* test_jobs.c — the job queue (util/jobs.h): every work queued is run once and handed back once, on one worker and on
 * several, while the queuing thread goes on; a wait returns with nothing left; a destroy hands what was not taken to its
 * drop. */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/util/jobs.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { N = 500 };
typedef struct work { int id; atomic_int ran; int taken; } work;

static atomic_int g_dropped, g_spin;

static void run(void *const w)
{
	work *const k = (work *)w;
	for (int i = 0; i < 200 * (k->id % 7); i++) {   /* works of unlike lengths, so they finish out of order */
		atomic_fetch_add(&g_spin, 1);
	}
	atomic_fetch_add(&k->ran, 1);
}

static void drop(void *const w)
{
	(void)w;
	atomic_fetch_add(&g_dropped, 1);
}

static void check(int const threads)
{
	static work all[N];
	for (int i = 0; i < N; i++) {
		all[i].id = i; atomic_store(&all[i].ran, 0); all[i].taken = 0;
	}
	bust_jobs *const j = bust_jobs_create(threads);
	CHECK(j != NULL, "%d threads: created", threads);
	if (!j) {
		return;
	}
	CHECK(bust_jobs_busy(j) == 0 && bust_jobs_take(j) == NULL, "%d threads: a new queue is idle and empty", threads);
	int taken = 0;
	for (int i = 0; i < N; i++) {
		CHECK(bust_jobs_add(j, run, &all[i]), "%d threads: work %d queued", threads, i);
		for (work *w; i % 16 == 0 && (w = bust_jobs_take(j)) != NULL; ) {   /* taken back while more is queued */
			w->taken++; taken++;
		}
	}
	bust_jobs_wait(j);
	CHECK(bust_jobs_busy(j) == 0, "%d threads: nothing busy after the wait", threads);
	for (work *w; (w = bust_jobs_take(j)) != NULL; ) {
		w->taken++; taken++;
	}
	int bad = 0;
	for (int i = 0; i < N; i++) {
		bad += atomic_load(&all[i].ran) != 1 || all[i].taken != 1;
	}
	CHECK(bad == 0 && taken == N, "%d threads: %d works not run once and taken once, %d taken of %d", threads, bad, taken, N);
	/* a destroy with work left: every work either ran (and is dropped as finished) or is dropped unrun, none lost */
	for (int i = 0; i < N; i++) {
		atomic_store(&all[i].ran, 0);
		bust_jobs_add(j, run, &all[i]);
	}
	atomic_store(&g_dropped, 0);
	bust_jobs_destroy(j, drop);
	CHECK(atomic_load(&g_dropped) == N, "%d threads: the destroy dropped %d works of %d", threads, atomic_load(&g_dropped), N);
	bad = 0;
	for (int i = 0; i < N; i++) {
		bad += atomic_load(&all[i].ran) > 1;
	}
	CHECK(bad == 0, "%d threads: %d works ran twice", threads, bad);
}

int main(void)
{
	printf("test: the job queue\n");
	check(1);
	check(3);
	check(0);
	check(BUST_JOBS_MAX);
	bust_jobs_destroy(NULL, NULL);
	if (failures) {
		printf("test_jobs: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_jobs: ok\n");
	return 0;
}
