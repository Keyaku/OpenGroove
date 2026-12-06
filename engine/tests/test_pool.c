/* test_pool.c — the worker pool (util/pool.h): every job index runs exactly once, on any thread count, across repeated runs. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "../src/util/pool.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { N_MAX = 4096 };
static atomic_int hits[N_MAX];
static atomic_int total;

static void job(void *const ctx, int i)
{
	(void)ctx;
	atomic_fetch_add(&hits[i], 1);
	atomic_fetch_add(&total, 1);
}

static void job_sum(void *const ctx, int i) { atomic_fetch_add((atomic_long *)ctx, i); }

static void run_check(bust_pool *const p, int const n, char const *const what)
{
	for (int i = 0; i < N_MAX; i++) {
		atomic_store(&hits[i], 0);
	}
	atomic_store(&total, 0);
	bust_pool_run(p, job, NULL, n);
	int bad = 0;
	for (int i = 0; i < n; i++) {
		if (atomic_load(&hits[i]) != 1) {
			bad++;
		}
	}
	for (int i = n; i < N_MAX; i++) {
		if (atomic_load(&hits[i]) != 0) {
			bad++;
		}
	}
	CHECK(bad == 0 && atomic_load(&total) == n, "%s: n %d, %d indices ran not exactly once, %d calls", what, n, bad, atomic_load(&total));
}

int main(void)
{
	printf("test: the worker pool\n");
	CHECK(bust_pool_processors() >= 1, "at least one processor");
	CHECK(bust_pool_threads(NULL) == 1, "no pool: one thread");

	/* one thread: no workers, the jobs in order on the caller */
	bust_pool *const p1 = bust_pool_create(1);
	CHECK(p1 && bust_pool_threads(p1) == 1, "a one-thread pool");
	run_check(p1, 10, "one thread");
	bust_pool_destroy(p1);

	/* more threads than the cap is cut to it, and the count is what started */
	bust_pool *const pm = bust_pool_create(BUST_POOL_MAX + 40);
	CHECK(pm && bust_pool_threads(pm) >= 1 && bust_pool_threads(pm) <= BUST_POOL_MAX, "the cap (%d threads)", pm ? bust_pool_threads(pm) : -1);
	bust_pool_destroy(pm);

	/* 0 takes the machine's processors, up to the cap */
	bust_pool *const p0 = bust_pool_create(0);
	int const want = bust_pool_processors() > BUST_POOL_MAX ? BUST_POOL_MAX : bust_pool_processors();
	CHECK(p0 && bust_pool_threads(p0) <= want && bust_pool_threads(p0) >= 1, "0 asks for the processors: %d of %d", p0 ? bust_pool_threads(p0) : -1, want);
	run_check(p0, 1000, "all processors");
	bust_pool_destroy(p0);

	/* several sizes on a four-thread pool, the pool reused between runs */
	bust_pool *p4 = bust_pool_create(4);
	CHECK(p4 != NULL, "a four-thread pool");
	static int const sizes[] = { 1, 2, 3, 4, 5, 7, 64, 255, 1000, N_MAX };
	for (int k = 0; k < BUST_ARRAY_LEN(sizes); k++) {
		run_check(p4, sizes[k], "four threads");
	}
	for (int rep = 0; rep < 200; rep++) {
		run_check(p4, 1 + rep % 40, "repeated");
	}
	/* n <= 0 runs nothing */
	atomic_store(&total, 0);
	bust_pool_run(p4, job, NULL, 0);
	bust_pool_run(p4, job, NULL, -3);
	CHECK(atomic_load(&total) == 0, "n <= 0 runs no job");
	/* the context reaches every job */
	atomic_long sum = 0;
	bust_pool_run(p4, job_sum, &sum, 1001);
	CHECK(atomic_load(&sum) == 1000L * 1001 / 2, "the context's sum %ld", (long)atomic_load(&sum));
	bust_pool_destroy(p4);

	/* a NULL pool runs the jobs on the caller */
	atomic_store(&total, 0);
	for (int i = 0; i < N_MAX; i++) {
		atomic_store(&hits[i], 0);
	}
	bust_pool_run(NULL, job, NULL, 9);
	CHECK(atomic_load(&total) == 9 && atomic_load(&hits[8]) == 1, "a NULL pool: the caller runs all 9");
	bust_pool_destroy(NULL);

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
