/* slow_io.h — a slower drive, simulated (debug): BUST_SLOW_IO=<MB/s>[,<ms a request>] makes every file read of the engine
 * (the unpacked tree's files, the pack's entries) take the time that drive would. The drive has a page cache: a 1 MiB block
 * read once is free after, as the operating system's cache makes a second read of the same bytes. Off when unset. */
#ifndef BUST_UTIL_SLOW_IO_H
#define BUST_UTIL_SLOW_IO_H

#include "bust_a_groove.h"

/* The wait for reading n bytes at offset of the file `name` (any stable key: its path); sleeps on the calling thread.
 * Thread-safe. */
void bust_slow_io(char const *name, u64 offset, u64 n);

#endif
