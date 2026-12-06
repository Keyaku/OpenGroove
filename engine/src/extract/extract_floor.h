/* extract_floor.h — a stage's floor computed from its overlay (extract_floor.c). */
#ifndef BUST_SCRIPT_EXTRACT_FLOOR_H
#define BUST_SCRIPT_EXTRACT_FLOOR_H

#include "../script/content.h"

/* `exe` the PS-X EXE file, `dbi` the stage DFS's DBI_ entry (entry 0); false with `err` set when the code cannot be
 * run or its packets are not a single floor grid. */
bool bust_extract_floor(u8 const *exe, size_t exe_size, u8 const *dbi, size_t dbi_size, int stage_id, bust_floor_def *out,
	char *err, size_t err_size);

#endif
