/* extract_tables.h — the named arrays of overlay data a stage's code reads (extract_tables.c). */
#ifndef BUST_SCRIPT_EXTRACT_TABLES_H
#define BUST_SCRIPT_EXTRACT_TABLES_H

#include "../script/content.h"

/* The tables of stage `code` read from its overlay (`dbi` the DFS's DBI_ entry); returns their count. */
int bust_extract_stage_tables(u8 const *dbi, size_t dbi_size, char const *code, bust_table_def *out, int max);

#endif
