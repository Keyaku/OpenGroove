/* ui_probe.h — a settings page drawn off screen and read back as numbers (app/ui_record.h): every node with the box of the
 * pixels it drew. Used by the tests (test_ui_layout.c, test_list_fit.c) and by `bust_a_groove --ui-dump`.
 * .claude/docs/engine/MENUS.md "The UI record". */
#ifndef BUST_APP_UI_PROBE_H
#define BUST_APP_UI_PROBE_H

#include "netplay.h"
#include "option_page.h"
#include "shader_test.h"
#include "ui_record.h"

/* Draws the open page once into r (a software renderer, the drawing space its whole frame) and records it in nodes (at most
 * max), linked into a tree (bust_ui_link; its root in *root, -1 when the groups found no room); returns the count, the groups
 * with it. With `ink`, the page is drawn twice more, without its texts and icons, then without its plates too, and ink[i] is
 * node i's own pixels' box (x0 y0 x1 y1, x1 <= x0 when it drew none): a text's or an icon's from the first difference, a
 * plate's from the second, a group's its members' union. */
int bust_ui_probe_page(bust_option_page *pg, bust_renderer *r, bust_fe_art const *art, bust_ui_node *nodes, int max, s16 (*ink)[4], int *root);
/* The same for the SHADERS page's BENCHMARK screen (app/shader_test.h) in the state t holds. */
int bust_ui_probe_shader_test(bust_shader_test *t, bust_renderer *r, bust_fe_art const *art, bust_ui_node *nodes, int max, s16 (*ink)[4], int *root);
/* The same for the NETWORK screen (app/netplay.h) as np holds it. */
int bust_ui_probe_netplay(bust_netplay *np, bust_renderer *r, bust_fe_art const *art, bust_ui_node *nodes, int max, s16 (*ink)[4], int *root);

/* `shader_test:STAGE` in place of a page dumps the BENCHMARK's screen at that stage.
 * `bust_a_groove --ui-dump PAGE[:TAB] [--size WxH] [--touch] [--phone] [--fixed-set] [--cursor N] [--lang L] [--png FILE] [--bench N]`: the
 * page's record as JSON on stdout (bust_ui_write_json), with --png the frame too (written by `png`), with --bench what one
 * draw of the page costs, over N of them, on stderr; argv the arguments after the option. 0 on success. */
typedef bool (*bust_ui_png_fn)(char const *path, u32 const *pixels, int w, int h);
int bust_ui_dump_main(bust_assets *a, int argc, char **argv, bust_ui_png_fn png);

#endif
