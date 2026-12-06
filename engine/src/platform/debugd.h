/* debugd.h — the debuggable build's hooks (make DEBUGD=1; tools/dev/build-frozen.sh builds with it). Linux / POSIX.
 *
 * - gdb attaches without root: the process names any process of the same user as its tracer (PR_SET_PTRACER), which the
 *   Yama setting ptrace_scope 1 otherwise refuses for a process that is not a child.
 * - A watchdog thread: when the main loop has not come round for BUST_DEBUGD_STALL_S seconds it writes a report (the
 *   loop's state, the frame wait's numbers, the main thread's backtrace) to $XDG_RUNTIME_DIR/bust_a_groove-<pid>.report
 *   (else /tmp) and says so on stderr. SIGUSR1 writes the same report on demand.
 * - A control socket, $XDG_RUNTIME_DIR/bust_a_groove-<pid>.sock (else /tmp): one command a line, answered on the same
 *   connection (tools/dev/bustctl.py is a client):
 *     loop         the loop's counters and the frame wait's numbers
 *     dump         the report (with the main thread's backtrace)
 *     lua <chunk>  runs the chunk on the main loop in the content scripts' Lua state, answers its results (tostring);
 *                  "main loop not responding" and the state when the loop does not take it within 3 s
 *     help
 *     anything else goes to the debug console on the main loop (app/console.h: dancers, hud, light, tier, cheat, step...)
 * Without DEBUGD the control socket alone is built for the POSIX builds (BUST_CONSOLE_SOCKET: the Makefile, CMake off
 * Windows) and opened by --console or the environment's BUST_CONSOLE (bust_debugd_start_socket): 1 the Unix socket,
 * a port number (1024..65535) a TCP listener on 127.0.0.1 (for a build without a command line or a writable runtime directory,
 * reached through an SSH tunnel); elsewhere every function is an empty inline. */
#ifndef BUST_PLATFORM_DEBUGD_H
#define BUST_PLATFORM_DEBUGD_H

#include "../util/bust_a_groove.h"

enum { BUST_DEBUGD_STALL_S = 5 };

struct lua_State;

/* A command line for the main loop's console: the answer into out (lines separated by '\n'). */
typedef void (*bust_debugd_cmd_fn)(void *user, char const *line, char *out, size_t out_size);

#if defined(BUST_DEBUGD) || defined(BUST_CONSOLE_SOCKET)
#define BUST_HAVE_CONTROL_SOCKET 1
/* The control socket alone (--console, BUST_CONSOLE); `port` 1024..65535 a TCP listener on 127.0.0.1, else the Unix socket.
 * bust_debugd_start opens it too. Once: a second call does nothing. */
void bust_debugd_start_socket(int port);
#else
static inline void bust_debugd_start_socket(int port) { (void)port; }
#endif

#ifdef BUST_DEBUGD
/* Starts the hooks (once, early in main). */
void bust_debugd_start(void);
/* The main loop came round; `phase` names where it is (a static string). */
void bust_debugd_beat(char const *phase);
/* The frame wait's numbers (platform/sdl.c): now, the deadline and the period, microseconds. */
void bust_debugd_wait(u64 now_us, u64 next_us, u64 period_us);
#else
static inline void bust_debugd_start(void) {}
static inline void bust_debugd_beat(char const *phase) { (void)phase; }
static inline void bust_debugd_wait(u64 now_us, u64 next_us, u64 period_us) { (void)now_us; (void)next_us; (void)period_us; }
#endif
#ifdef BUST_HAVE_CONTROL_SOCKET
/* Runs a pending command (the main loop, once an iteration): `lua <chunk>` in `L`, the rest through `fn`. */
void bust_debugd_poll(struct lua_State *L, bust_debugd_cmd_fn fn, void *user);
#else
static inline void bust_debugd_poll(struct lua_State *L, bust_debugd_cmd_fn fn, void *user) { (void)L; (void)fn; (void)user; }
#endif

#endif
