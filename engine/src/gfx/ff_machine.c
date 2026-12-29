/* ff_machine.c — a machine without a graphics chip for the fixed-function pipeline (ff.h bust_ff_machine_chip): a port
 * that has a driver for its machine's defines the function itself (util/machine.h BUST_MACHINE_CHIP). */
#include "ff.h"

#if !BUST_MACHINE_CHIP
bust_ff_machine const *bust_ff_machine_chip(void)
{
	return NULL;
}
#endif
