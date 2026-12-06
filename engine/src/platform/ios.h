/* ios.h — the iOS start-up (ios.c). */
#ifndef BUST_PLATFORM_IOS_H
#define BUST_PLATFORM_IOS_H

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
/* The engine's main (app/main.c, renamed there). */
int bust_engine_main(int argc, char **argv);

/* Points HOME's XDG_*, BUST_DISC / BUST_PACK, BUST_SCRIPTS and BUST_ENGINE_SCRIPTS at the app's container (the game data in
 * Documents, which the Files app shows; the engine's own files in Library) and sends the log to Documents. Called by
 * ios.c's SDL_main before the engine starts. */
void bust_ios_setup(void);
#endif
#endif

#endif
