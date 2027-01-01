/* machine.h — what the general code asks about the machine it is built for (bust_a_groove.h includes it).
 *
 * A machine that is no desktop computer answers in a header of its port's own (ports/<machine>/src/), which its build
 * names (BUST_MACHINE_H: the header's name in quotes, found through the build's include path: android_machine.h,
 * ios_machine.h, psp_machine.h). Every question has a desktop's answer here. What a machine is like is
 * asked here and of no compiler's macro; a system's own interface (Windows', Linux's, Apple's, Android's) is another
 * matter, and the code that calls one tests the compiler's macro for it where it calls.
 * .claude/docs/engine/ARCHITECTURE.md "A machine's port".
 */
#ifndef BUST_UTIL_MACHINE_H
#define BUST_UTIL_MACHINE_H

#ifdef BUST_MACHINE_H
#include BUST_MACHINE_H
#endif

/* The machine's processors where the count is fixed; 0: the system is asked (util/pool.c bust_pool_processors). */
#ifndef BUST_MACHINE_PROCESSORS
#define BUST_MACHINE_PROCESSORS 0
#endif

/* 1: an absolute path is a device's name and its root (ms0:/), not a leading slash (app/packs.c). */
#ifndef BUST_MACHINE_DEVICE_PATHS
#define BUST_MACHINE_DEVICE_PATHS 0
#endif

/* A phone or a tablet: the touch screen first, a phone's layouts and its system's pages; which of the two systems, as
 * bust_platform_mobile gives it (platform/sdl.h): 1 Android's, 2 iOS's. 0: none (a desktop build plays one for the
 * layouts' tests, BUST_MOBILE_SIM). */
#ifndef BUST_MACHINE_PHONE
#define BUST_MACHINE_PHONE 0
#endif

/* 1: one window, the whole screen (platform/sdl.c). */
#ifndef BUST_MACHINE_ONE_WINDOW
#define BUST_MACHINE_ONE_WINDOW 0
#endif

/* 1: the keys are a keyboard on the screen, shown when a field asks for it (platform/sdl.c). */
#ifndef BUST_MACHINE_SCREEN_KEYBOARD
#define BUST_MACHINE_SCREEN_KEYBOARD 0
#endif

/* 1: no disc is read there: the game comes from packs alone (platform/sdl.c bust_platform_packs_only). */
#ifndef BUST_MACHINE_PACKS_ONLY
#define BUST_MACHINE_PACKS_ONLY 0
#endif

/* 1: the system has a dialog to choose a file or a folder, and a program can start another; 0: the game's data is the
 * packs in the program's own folders, and a pack chosen is the next start's (app/packs_page.h, app/main.c). */
#ifndef BUST_MACHINE_DIALOGS
#define BUST_MACHINE_DIALOGS 1
#endif

/* 1: the game's data can be brought in there, a disc image or a prepared package's pack made into the engine's own
 * (app/game_import.h, app/bundled_pack.h); 0: the build has none of it, and the packs are copied in from outside. */
#ifndef BUST_MACHINE_IMPORT
#define BUST_MACHINE_IMPORT 1
#endif

/* 1: the mods' tools are there (script/mod_check.h: a mod checked, packed, installed); 0: the build has none of them. */
#ifndef BUST_MACHINE_MOD_TOOLS
#define BUST_MACHINE_MOD_TOOLS 1
#endif

/* The reads of the events between two runs of the platform's pump, where the pump sleeps (platform/sdl.c). */
#ifndef BUST_PUMP_EVERY
#define BUST_PUMP_EVERY 1
#endif

/* 1: the system's sockets cannot carry the netplay links, and it has neither poll nor the interfaces' list: net/sock_none.c
 * is the socket layer (net/sock.h). */
#ifndef BUST_NET_NONE
#define BUST_NET_NONE 0
#endif

/* 1 (beside BUST_NET_NONE): the machine has no internet sockets, but a radio of its own from console to console. The port
 * defines the datagrams of net/sock.h over it, and bust_net_radio_on, bust_net_multicast and bust_net_wifi_awake
 * (net/discover.h); the NETWORK screen then has those games alone (app/netplay.c). */
#ifndef BUST_NET_ADHOC
#define BUST_NET_ADHOC 0
#endif

/* 1: the port defines where the netplay keys' randomness comes from (net/crypto.c). */
#ifndef BUST_MACHINE_RANDOM
#define BUST_MACHINE_RANDOM 0
#endif
#if BUST_MACHINE_RANDOM
bool bust_machine_random(void *out, size_t n);
#endif

/* BUST_NO_UPNP, defined: the build has no miniupnpc (net/portmap.c). */

/* 1: the machine has a main of its own, which sets it up and runs the engine's (app/main.c's, under this name). */
#ifndef BUST_MACHINE_MAIN
#define BUST_MACHINE_MAIN 0
#endif
#if BUST_MACHINE_MAIN
int bust_engine_main(int argc, char **argv);
#endif

/* 1: the processor's clock is the system's to grant, and the port defines the three functions. It is no setting: the
 * program asks for the lowest clock that holds what it shows (the battery lasts by it), a system that holds another
 * keeps its own, and a round's rate goes by the one in force (app/main.c clock_start, clock_follow, app/settings.h
 * bust_settings_set_clock). */
#ifndef BUST_MACHINE_CLOCK
#define BUST_MACHINE_CLOCK 0
#endif
#if BUST_MACHINE_CLOCK
/* The lowest clock (MHz) a round, the heaviest thing the loop shows, holds `rate` pictures a second at; and the lowest a
 * movie's frames are decoded in their time at. */
int bust_machine_clock_for(int rate);
int bust_machine_clock_movie(void);
/* Asks the system for `mhz`; the clock in force after it, as the system tells it. */
int bust_machine_set_clock(int mhz);
#endif

/* 1: the machine's SDL is built without its video subsystem, and platform/sdl.c names none of it (sdl_no_video.h): no
 * window is made, the machine's chip (BUST_MACHINE_CHIP) is the one renderer, and what needs a window (the software
 * renderer's, a screen keyboard, the clipboard) is not there. The machine then gives its one screen's size,
 * BUST_MACHINE_SCREEN_W and BUST_MACHINE_SCREEN_H, which stands for the display SDL would tell. */
#ifndef BUST_MACHINE_NO_VIDEO
#define BUST_MACHINE_NO_VIDEO 0
#endif

/* 1: the port has a driver of the fixed-function pipeline for the machine's graphics chip and defines
 * bust_ff_machine_chip (gfx/ff.h); 0: gfx/ff_machine.c does, with none. */
#ifndef BUST_MACHINE_CHIP
#define BUST_MACHINE_CHIP 0
#endif

#endif
