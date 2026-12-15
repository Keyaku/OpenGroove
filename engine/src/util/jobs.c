/* jobs.c — see jobs.h: POSIX threads, one lock over two lists. */
#include "jobs.h"

#include <pthread.h>

#include "pool.h"

typedef struct job {
	struct job *next;
	bust_job_fn fn;
	void *work;
} job;

struct bust_jobs {
	pthread_t worker[BUST_JOBS_MAX];
	int started;
	pthread_mutex_t lock;
	pthread_cond_t go, idle;
	job *queue, *queue_end;   /* waiting, oldest first */
	job *finished;
	int busy;                 /* queued or being run */
	bool quit;
};

static void *worker_main(void *const arg)
{
	bust_jobs *const j = (bust_jobs *)arg;
	pthread_mutex_lock(&j->lock);
	for (;;) {
		while (!j->queue && !j->quit) {
			pthread_cond_wait(&j->go, &j->lock);
		}
		if (j->quit) {
			break;
		}
		job *const w = j->queue;
		j->queue = w->next;
		if (!j->queue) {
			j->queue_end = NULL;
		}
		pthread_mutex_unlock(&j->lock);
		w->fn(w->work);
		pthread_mutex_lock(&j->lock);
		w->next = j->finished;
		j->finished = w;
		if (--j->busy == 0) {
			pthread_cond_broadcast(&j->idle);
		}
	}
	pthread_mutex_unlock(&j->lock);
	return NULL;
}

bust_jobs *bust_jobs_create(int threads)
{
	if (threads <= 0) {
		threads = bust_pool_processors() - 1;
		threads = threads < 1 ? 1 : threads > 4 ? 4 : threads;
	}
	if (threads > BUST_JOBS_MAX) {
		threads = BUST_JOBS_MAX;
	}
	bust_jobs *const j = bust_calloc(1, sizeof *j);
	if (!j) {
		return NULL;
	}
	pthread_mutex_init(&j->lock, NULL);
	pthread_cond_init(&j->go, NULL);
	pthread_cond_init(&j->idle, NULL);
	for (int i = 0; i < threads; i++) {
		if (pthread_create(&j->worker[j->started], NULL, worker_main, j) == 0) {
			j->started++;
		}
	}
	if (!j->started) {
		bust_jobs_destroy(j, NULL);
		return NULL;
	}
	return j;
}

void bust_jobs_destroy(bust_jobs *const j, bust_job_fn const drop)
{
	if (!j) {
		return;
	}
	pthread_mutex_lock(&j->lock);
	j->quit = true;
	pthread_cond_broadcast(&j->go);
	pthread_mutex_unlock(&j->lock);
	for (int i = 0; i < j->started; i++) {
		pthread_join(j->worker[i], NULL);
	}
	job *lists[2] = { j->queue, j->finished };
	for (int k = 0; k < 2; k++) {
		for (job *w = lists[k]; w;) {
			job *const next = w->next;
			if (drop) {
				drop(w->work);
			}
			bust_free(w);
			w = next;
		}
	}
	pthread_cond_destroy(&j->idle);
	pthread_cond_destroy(&j->go);
	pthread_mutex_destroy(&j->lock);
	bust_free(j);
}

bool bust_jobs_add(bust_jobs *const j, bust_job_fn const fn, void *const work)
{
	job *const w = bust_alloc(sizeof *w);
	if (!w) {
		return false;
	}
	w->next = NULL;
	w->fn = fn;
	w->work = work;
	pthread_mutex_lock(&j->lock);
	if (j->queue_end) {
		j->queue_end->next = w;
	} else {
		j->queue = w;
	}
	j->queue_end = w;
	j->busy++;
	pthread_cond_signal(&j->go);
	pthread_mutex_unlock(&j->lock);
	return true;
}

void *bust_jobs_take(bust_jobs *const j)
{
	pthread_mutex_lock(&j->lock);
	job *const w = j->finished;
	if (w) {
		j->finished = w->next;
	}
	pthread_mutex_unlock(&j->lock);
	if (!w) {
		return NULL;
	}
	void *const work = w->work;
	bust_free(w);
	return work;
}

int bust_jobs_busy(bust_jobs *const j)
{
	pthread_mutex_lock(&j->lock);
	int const n = j->busy;
	pthread_mutex_unlock(&j->lock);
	return n;
}

void bust_jobs_wait(bust_jobs *const j)
{
	pthread_mutex_lock(&j->lock);
	while (j->busy) {
		pthread_cond_wait(&j->idle, &j->lock);
	}
	pthread_mutex_unlock(&j->lock);
}
