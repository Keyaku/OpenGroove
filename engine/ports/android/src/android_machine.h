/* android_machine.h — Android's answers to the general code's questions (src/util/machine.h; the build names this header as
 * BUST_MACHINE_H). .claude/docs/engine/ANDROID.md "Platform differences in the C code". */
#ifndef BUST_ANDROID_MACHINE_H
#define BUST_ANDROID_MACHINE_H

#define BUST_MACHINE_PHONE 1
#define BUST_MACHINE_ONE_WINDOW 1
#define BUST_MACHINE_SCREEN_KEYBOARD 1
#define BUST_MACHINE_PACKS_ONLY 1
#define BUST_MACHINE_MAIN 1   /* platform/android.c: the storage, the scripts out of the APK, the engine on a large stack */

#endif
