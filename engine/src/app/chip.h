/* chip.h — the machine's own graphics chip as the application drives it (gfx/ff.h bust_ff_machine_chip): the
 * fixed-function pipeline over its driver in the place of a window's renderer, its frames on its screen, and the
 * screen's blanks as the loop's clock. No chip is named here.
 * .claude/docs/engine/ARCHITECTURE.md "The fixed-function pipeline", the machine's chip and the screen's blanks.
 */
#ifndef BUST_APP_CHIP_H
#define BUST_APP_CHIP_H

#include "../gfx/ff.h"
#include "../gfx/gfx.h"
#include "../platform/sdl.h"

/* A machine of one graphics set (settings.h bust_settings_set_fixed_set): one whose own graphics chip draws one picture
 * only (bust_ff_machine.one_set). BUST_FIXED_SET=1 gives the set to another machine's build, 0 lifts it where it is the
 * machine's (a frame measured at another depth or size). */
bool bust_chip_one_set(void);

/* The window (w x h, without video of SDL's) with the machine's chip drawing into it: the pipeline over the chip's
 * driver, attached to r. NULL, and nothing open: a machine without one, BUST_RENDERER=software, or a chip that does not
 * start. bust_ff_destroy ends it. */
bust_ff *bust_chip_open(bust_platform *plat, bust_renderer *r, char const *title, int w, int h);

/* Before a pass of the loop (chip NULL: nothing). A chip whose screen has a fixed rate and counts its blanks
 * (bust_ff_caps.screen_hz), with VSYNC on and the rate not locked to the game's: the pass waits for the blank it may
 * begin at and the platform's deadlines are off (bust_platform.blank_paced). */
void bust_chip_pace(bust_ff *chip, bust_platform *plat);

/* The chip's frame, or the picture given since the last show (bust_ff_picture), on its screen: a present's other work
 * (the events, the picture's place), the frame handed over or shown, and the place the next one goes to. */
void bust_chip_show(bust_ff *chip, bust_platform *plat);

#endif
