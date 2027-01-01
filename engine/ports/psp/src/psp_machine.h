/* psp_machine.h — the PSP's answers to the general code's questions (src/util/machine.h, which includes this through
 * BUST_MACHINE_H). .claude/docs/engine/PSP.md "Platform differences in the C code". */
#ifndef BUST_PSP_MACHINE_H
#define BUST_PSP_MACHINE_H

#define BUST_MACHINE_PROCESSORS 1        /* one processor, and the SDK has no sysconf to ask */
#define BUST_MACHINE_DEVICE_PATHS 1      /* ms0:/, umd0:/ */
#define BUST_MACHINE_ONE_WINDOW 1
#define BUST_MACHINE_SCREEN_KEYBOARD 1   /* SDL's text input is the system's keyboard dialog, which holds the program
                                          * until it closes */
#define BUST_MACHINE_PACKS_ONLY 1
#define BUST_MACHINE_IMPORT 0            /* a pack is made on a computer and copied to the memory stick */
#define BUST_MACHINE_MOD_TOOLS 0         /* no mod is checked, packed or installed there */
#define BUST_MACHINE_DIALOGS 0           /* no file dialog, and one program at a time */
#define BUST_PUMP_EVERY 64               /* SDL's pump ends with a turn of the scheduler (sceKernelDelayThread(0)), about
                                          * a quarter of a millisecond a read */
#define BUST_NET_NONE 1                  /* the SDK's sockets have no IPv6 and no resolver */
#define BUST_NET_ADHOC 1                 /* adhoc.c: the links' datagrams over the radio, from console to console */
#define BUST_MACHINE_RANDOM 1            /* random.c: the system gives no randomness */
#define BUST_NO_UPNP 1                   /* miniupnpc does not compile there (net/if.h, sys/un.h, poll.h) */
#define BUST_MACHINE_MAIN 1              /* main.c: the folder beside EBOOT.PBP, the clocks, env.txt's command line */
#define BUST_MACHINE_CHIP 1              /* gu.c: the graphics chip through sceGu */
#define BUST_MACHINE_NO_VIDEO 1          /* SDL without its video (build.sh builds it so): the chip is the one renderer */
#define BUST_MACHINE_SCREEN_W 480         /* the screen */
#define BUST_MACHINE_SCREEN_H 272
#define BUST_MACHINE_CLOCK 1             /* main.c: the processor's clock through scePower */

#endif
