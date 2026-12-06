/* option_tables.h — the original option screen's pages: content (the language's frontend.bdat, from ADVER.DBI's page
 * handlers; src/extract/extract_ui.c). Zeroed until the content loads. */
#ifndef BUST_APP_OPTION_TABLES_H
#define BUST_APP_OPTION_TABLES_H

#include "../script/content.h"

#define bust_opt_prims      (bust_content_get()->ui.opt_prims)
#define bust_opt_texts      (bust_content_get()->ui.opt_texts)
#define bust_opt_page0      (bust_content_get()->ui.opt_page0)
#define bust_opt_page1      (bust_content_get()->ui.opt_page1)
#define bust_opt_page2      (bust_content_get()->ui.opt_page2)
#define bust_opt_tests      (bust_content_get()->ui.opt_tests)
#define bust_opt_test_count (bust_content_get()->ui.opt_test_count)

#endif
