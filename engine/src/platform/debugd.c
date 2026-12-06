/* debugd.c — the debuggable build's hooks and the control socket (debugd.h). */
#if defined(BUST_DEBUGD) || defined(BUST_CONSOLE_SOCKET)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "debugd.h"

#include <errno.h>

#include "lauxlib.h"
#include "lua.h"
#ifdef BUST_DEBUGD
#include <execinfo.h>
#include <sys/prctl.h>
#endif
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifdef BUST_DEBUGD
#ifndef PR_SET_PTRACER
#define PR_SET_PTRACER 0x59616d61
#endif
#ifndef PR_SET_PTRACER_ANY
#define PR_SET_PTRACER_ANY ((unsigned long)-1)
#endif
#endif

/* The loop's state, written by the main thread, read by the others (single words: a torn read only blurs a report). */
static volatile u64 beats, beat_us, wait_now, wait_next, wait_period, wait_count;
static char const *volatile beat_phase = "start";
#ifdef BUST_DEBUGD
static pthread_t main_thread;
static char report_path[256];
#endif
static char sock_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
static int tcp_port;   /* > 0: a TCP listener on 127.0.0.1 instead of the Unix socket */

/* the command line handed to the main loop (lua, or the console's) */
static pthread_mutex_t lua_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t lua_cv = PTHREAD_COND_INITIALIZER;
static char *lua_chunk, lua_reply[4096];
static bool lua_done;

#ifdef BUST_DEBUGD
/* the main thread's backtrace, taken in its own SIGUSR2 handler into `bt_fd` */
static volatile int bt_fd = -1;
static volatile sig_atomic_t bt_taken;
#endif

static u64 mono_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (u64)t.tv_sec * 1000000u + (u64)t.tv_nsec / 1000u;
}

static void runtime_path(char *const out, size_t const n, char const *const ext)
{
	char const *const d = getenv("XDG_RUNTIME_DIR");
	snprintf(out, n, "%s/bust_a_groove-%d.%s", d && *d ? d : "/tmp", (int)getpid(), ext);
}

#ifdef BUST_DEBUGD
static void on_backtrace(int const sig)
{
	(void)sig;
	void *frames[64];
	int const n = backtrace(frames, 64);
	if (bt_fd >= 0) {
		backtrace_symbols_fd(frames, n, bt_fd);
	}
	bt_taken = 1;
}

#endif

BUST_PRINTF(2, 3)
static void fdprintf(int const fd, char const *const fmt, ...)
{
	char b[1024];
	va_list ap;
	va_start(ap, fmt);
	int const n = vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	if (n > 0) {
		ssize_t const w = write(fd, b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1); (void)w;
	}
}

static void write_state(int const fd)
{
	u64 const now = mono_us(), b = beat_us;
	fdprintf(fd, "pid %d\nloop iterations %llu\nlast iteration %.3f s ago (phase %s)\n", (int)getpid(), (unsigned long long)beats,
		b ? (double)(now - b) / 1e6 : -1.0, beat_phase);
	fdprintf(fd, "frame wait #%llu: now %llu us, deadline %llu us (%+.3f s), period %llu us\n", (unsigned long long)wait_count,
		(unsigned long long)wait_now, (unsigned long long)wait_next, ((double)wait_next - (double)wait_now) / 1e6,
		(unsigned long long)wait_period);
}

#ifdef BUST_DEBUGD
/* The state and the main thread's backtrace into `fd`. */
static void write_report(int const fd)
{
	write_state(fd);
	fdprintf(fd, "main thread backtrace:\n");
	bt_taken = 0;
	bt_fd = fd;
	if (pthread_kill(main_thread, SIGUSR2) == 0) {
		for (int i = 0; i < 200 && !bt_taken; i++) {
			usleep(5000);
		}
	}
	bt_fd = -1;
	if (!bt_taken) {
		fdprintf(fd, "  (no answer from the main thread)\n");
	}
	fdprintf(fd, "attach: gdb -p %d\n", (int)getpid());
}

static void report_to_file(char const *const why)
{
	FILE *const f = fopen(report_path, "w");
	if (!f) {
		return;
	}
	int const fd = fileno(f);
	fdprintf(fd, "%s\n", why);
	write_report(fd);
	fclose(f);
	bust_infof("debugd: %s; report in %s\n", why, report_path);
}

static void *watchdog(void *const arg)
{
	(void)arg;
	u64 seen = (u64)-1;
	bool reported = false;
	for (;;) {
		sleep(1);
		u64 const b = beats;
		if (b != seen) {
			seen = b; reported = false; continue;
		}
		if (!reported && beat_us && mono_us() - beat_us > (u64)BUST_DEBUGD_STALL_S * 1000000u) {
			report_to_file("the main loop has stalled");
			reported = true;
		}
	}
	return NULL;
}

static volatile sig_atomic_t usr1;
static void on_usr1(int const sig) { (void)sig; usr1 = 1; }

#endif

static void answer_lua(int const fd, char const *const chunk)
{
	pthread_mutex_lock(&lua_mx);
	free(lua_chunk);
	lua_chunk = strdup(chunk);
	lua_done = false;
	struct timespec dl;
	clock_gettime(CLOCK_REALTIME, &dl);
	dl.tv_sec += 3;
	while (!lua_done && pthread_cond_timedwait(&lua_cv, &lua_mx, &dl) != ETIMEDOUT) {
		/* wait for the reply or the deadline */
	}
	if (lua_done) {
		fdprintf(fd, "%s\n", lua_reply);
	} else {
		free(lua_chunk);   /* still pending (NULL when the loop took it and is running it) */
		lua_chunk = NULL;
		fdprintf(fd, "main loop not responding\n");
		write_state(fd);
	}
	pthread_mutex_unlock(&lua_mx);
}

static void serve(int c)
{
	char line[4096];
	size_t n = 0;
	for (;;) {
		ssize_t r = read(c, line + n, sizeof line - 1 - n);
		if (r <= 0) {
			return;
		}
		n += (size_t)r;
		line[n] = 0;
		char *nl;
		while ((nl = strchr(line, '\n')) != NULL) {
			*nl = 0;
			if (!strcmp(line, "loop")) {
				write_state(c);
			}
#ifdef BUST_DEBUGD
			else if (!strcmp(line, "dump")) {
				write_report(c);
			}
#endif
			else if (!line[0]) {
				fdprintf(c, "commands: loop, dump (debuggable build), lua <chunk>, help, and the console's\n");
			} else {
				answer_lua(c, line);   /* lua <chunk> and the console's commands (help among them), on the main loop */
			}
			fdprintf(c, ".\n");   /* the end of an answer */
			n -= (size_t)(nl + 1 - line);
			memmove(line, nl + 1, n + 1);
		}
		if (n >= sizeof line - 1) {
			n = 0;
		}
	}
}

static void *control(void *const arg)
{
	(void)arg;
	int s = socket(tcp_port ? AF_INET : AF_UNIX, SOCK_STREAM, 0);
	if (s < 0) {
		char eb[128]; bust_warnf("debugd: no control socket (%s)\n", bust_strerror(errno, eb, sizeof eb)); return NULL;
	}
	int bound;
	if (tcp_port) {
		int const one = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		struct sockaddr_in a;
		memset(&a, 0, sizeof a);
		a.sin_family = AF_INET;
		a.sin_port = htons((unsigned short)tcp_port);
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   /* loopback only: from another machine through an SSH tunnel */
		bound = bind(s, (struct sockaddr *)&a, sizeof a);
	} else {
		struct sockaddr_un a;
		memset(&a, 0, sizeof a);
		a.sun_family = AF_UNIX;
		snprintf(a.sun_path, sizeof a.sun_path, "%s", sock_path);
		unlink(sock_path);
		bound = bind(s, (struct sockaddr *)&a, sizeof a);
	}
	if (bound < 0 || listen(s, 2) < 0) {
		{ char eb[128]; bust_warnf("debugd: no control socket (%s)\n", bust_strerror(errno, eb, sizeof eb)); }
		close(s);
		return NULL;
	}
	if (tcp_port) {
		bust_infof("debugd: control socket 127.0.0.1:%d (tools/dev/bustctl.py --port %d)\n", tcp_port, tcp_port);
	} else {
		bust_infof("debugd: control socket %s (tools/dev/bustctl.py)\n", sock_path);
	}
	for (;;) {
#ifdef BUST_DEBUGD
		if (usr1) {
			usr1 = 0; report_to_file("SIGUSR1");
		}
#endif
		struct timeval tv = { 1, 0 };
		fd_set fs;
		FD_ZERO(&fs);
		FD_SET(s, &fs);
		if (select(s + 1, &fs, NULL, NULL, &tv) <= 0) {
			continue;
		}
		int const c = accept(s, NULL, NULL);
		if (c < 0) {
			continue;
		}
		serve(c);
		close(c);
	}
	return NULL;
}

static void cleanup(void)
{
	if (!tcp_port) {
		unlink(sock_path);
	}
}

void bust_debugd_start_socket(int const port)
{
	static bool started;
	if (started) {
		return;
	}
	started = true;
	tcp_port = port >= 1024 && port < 65536 ? port : 0;   /* 1, on: the Unix socket */
	runtime_path(sock_path, sizeof sock_path, "sock");
	pthread_t t;
	if (pthread_create(&t, NULL, control, NULL) == 0) {
		pthread_detach(t);
	}
	atexit(cleanup);
}

#ifdef BUST_DEBUGD
void bust_debugd_start(void)
{
	static bool started;
	if (started) {
		return;
	}
	started = true;
	prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0);
	main_thread = pthread_self();
	runtime_path(report_path, sizeof report_path, "report");
	{ void *f[2]; backtrace(f, 2); }   /* loads the unwinder now, not inside the signal handler */
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_backtrace;
	sa.sa_flags = SA_RESTART;
	sigaction(SIGUSR2, &sa, NULL);
	sa.sa_handler = on_usr1;
	sigaction(SIGUSR1, &sa, NULL);
	/* the helper threads take no signals of the main thread's */
	sigset_t block, old;
	sigemptyset(&block);
	sigaddset(&block, SIGUSR2);
	pthread_sigmask(SIG_BLOCK, &block, &old);
	pthread_t t;
	if (pthread_create(&t, NULL, watchdog, NULL) == 0) {
		pthread_detach(t);
	}
	bust_debugd_start_socket(0);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	bust_infof("debugd: pid %d; gdb -p %d attaches; kill -USR1 %d writes %s\n", (int)getpid(), (int)getpid(), (int)getpid(), report_path);
}

void bust_debugd_beat(char const *const phase)
{
	beat_phase = phase;
	beat_us = mono_us();
	beats = beats + 1;
}

void bust_debugd_wait(u64 const now_us, u64 const next_us, u64 const period_us)
{
	wait_now = now_us;
	wait_next = next_us;
	wait_period = period_us;
	wait_count = wait_count + 1;
}
#endif

void bust_debugd_poll(struct lua_State *const L, bust_debugd_cmd_fn const fn, void *const user)
{
	/* the chunk is taken under the lock and run outside it: a chunk that never returns leaves the control thread free to
	 * answer "main loop not responding" (and the watchdog to report) */
	if (!lua_chunk || pthread_mutex_trylock(&lua_mx) != 0) {
		return;
	}
	char *const chunk = lua_chunk;
	lua_chunk = NULL;
	pthread_mutex_unlock(&lua_mx);
	if (!chunk) {
		return;
	}
	static char reply[sizeof lua_reply];
	reply[0] = 0;
	bool const is_lua = !strncmp(chunk, "lua ", 4);
	if (!is_lua && fn) {
		fn(user, chunk, reply, sizeof reply);
	} else if (!is_lua) {
		snprintf(reply, sizeof reply, "unknown command (help)");
	} else if (!L) {
		snprintf(reply, sizeof reply, "no Lua state");
	} else {
		int const top = lua_gettop(L);
		if (luaL_loadstring(L, chunk + 4) != LUA_OK || lua_pcall(L, 0, LUA_MULTRET, 0) != LUA_OK) {
			snprintf(reply, sizeof reply, "error: %s", lua_tostring(L, -1));
		} else {
			size_t n = 0;
			for (int i = top + 1; i <= lua_gettop(L); i++) {
				if (n >= sizeof reply - 1) {
					break;
				}
				char const *const v = luaL_tolstring(L, i, NULL);
				n += (size_t)snprintf(reply + n, sizeof reply - n, "%s%s", i > top + 1 ? "\t" : "", v);
				lua_pop(L, 1);
			}
			if (!n) {
				snprintf(reply, sizeof reply, "(no results)");
			}
		}
		lua_settop(L, top);
	}
	free(chunk);
	pthread_mutex_lock(&lua_mx);
	memcpy(lua_reply, reply, sizeof lua_reply);
	lua_done = true;
	pthread_cond_signal(&lua_cv);
	pthread_mutex_unlock(&lua_mx);
}
#endif
