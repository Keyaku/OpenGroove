/* ios_machine.h — iOS's answers to the general code's questions (src/util/machine.h; the build names this header as
 * BUST_MACHINE_H). .claude/docs/engine/IOS.md "Platform differences in the C code". */
#ifndef BUST_IOS_MACHINE_H
#define BUST_IOS_MACHINE_H

#define BUST_MACHINE_PHONE 2
#define BUST_MACHINE_ONE_WINDOW 1
#define BUST_MACHINE_SCREEN_KEYBOARD 1
#define BUST_MACHINE_PACKS_ONLY 1
#define BUST_MACHINE_MAIN 1   /* platform/ios.c: the app's container, then the engine on the main thread */

#endif
