/* extract_ui.h — the frontend's content: the UI fonts, the credits' font, the Dance View's tables and the option screen's
 * pages (extract_ui.c). */
#ifndef BUST_SCRIPT_EXTRACT_UI_H
#define BUST_SCRIPT_EXTRACT_UI_H

#include "../format/assets.h"
#include "../script/content.h"

/* Reads the EXE and BIN1/{ADVER,VIEW,ENDING}.DBI from `assets`; false if a file is missing or a run faults.
 * `out`'s option tables (opt_prims, opt_texts) are the caller's, of BUST_OPT_PRIMS and BUST_OPT_TEXTS entries. */
bool bust_extract_ui(bust_assets *assets, bust_ui_def *out);

#endif
