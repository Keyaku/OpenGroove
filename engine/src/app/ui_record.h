/* ui_record.h — what a list screen drew, as numbers: each text, plate, icon and mark with its box in drawing units, its role,
 * font, palette and row, and the pointer's targets; written as JSON for tools and checked by the tests (test_ui_layout.c).
 * .claude/docs/engine/MENUS.md "The UI record".
 *
 * Recording is off unless a buffer is given. A drawing site calls bust_ui_add with what it is about to draw and draws it only
 * when that returns true: a kind in bust_ui_hide is recorded and not drawn, so that two drawings of one frame, with and
 * without a kind, tell its pixels apart (a text's ink, a plate's visible part).
 *
 * bust_ui_link makes a tree of them: groups for the page, its list, each row and each part outside the rows (the bar, the
 * tabs, the legend), a node under the smallest plate of its group that holds its centre, else under the group itself; a
 * target under the plate or group its centre falls in. Each node holds its parent, first child and next sibling; siblings
 * go top to bottom, then left to right, so a node's next sibling is the one after it in reading order. */
#ifndef BUST_APP_UI_RECORD_H
#define BUST_APP_UI_RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "../util/bust_a_groove.h"

typedef enum {
	BUST_UI_TEXT,     /* a string in a font: its box is the cell (x, y, its width, the font's cell height) */
	BUST_UI_PLATE,    /* a plate or a pill (pieces side by side of one role are one plate) */
	BUST_UI_ICON,     /* a pad button's or a key's picture */
	BUST_UI_MARK,     /* a fill, an arrowhead, a slider's track or thumb: drawn, no text on it */
	BUST_UI_TARGET,   /* a pointer target (hit.h): `font` holds its kind, `pal` its index */
	BUST_UI_GROUP,    /* made by bust_ui_link: "page" (the root), "list", "row" (`row` its row), or a part ("bar", "tabs", "legend") */
	BUST_UI_KINDS
} bust_ui_kind;

/* How a node's width and its height are decided: a style or a drawing site says it for its plates and marks; a text is
 * CONTENT wide and FIXED high (its font's cell), an icon FIXED, a group CONTENT (its members' union), a target UNSET. */
typedef enum {
	BUST_UI_UNSET,     /* not said */
	BUST_UI_FIXED,     /* a constant: the art's size or a layout's number; the same at every size of the frame */
	BUST_UI_CONTENT,   /* its own content (words, an icon) and padding, at least a minimum: the same wherever its content is */
	BUST_UI_SHARED,    /* the widest content of a set it belongs to (a column of names, the legend's two buttons), within the room */
	BUST_UI_FILL,      /* a share of the room it is given: the row, a cell of it, a track's room */
	BUST_UI_SIZES
} bust_ui_size;
#define BUST_UI_SIZE(w, h) ((unsigned)(w) | (unsigned)(h) << 4)
#define BUST_UI_WIDTH(s) ((s) & 15u)
#define BUST_UI_HEIGHT(s) ((s) >> 4 & 15u)

/* A plate whose content (the texts and icons on it) is centred on it, both ways: buttons, tabs, headings, a choice's plate. */
#define BUST_UI_CENTRED 1u
/* Cut by the list's band (a row scrolled under the title or the bar): its box is what is left, nothing when it is empty. */
#define BUST_UI_CUT 2u

typedef struct {
	s16 x0, y0, x1, y1;   /* the box, x1 / y1 past its end */
	s16 row;              /* the list's row, -1 none (the title, the tabs, the bar) */
	s16 font;             /* TEXT: 0..3 the disc's fonts (ascifont.h), 4 the menus' lettering (art_font.h); TARGET: the hit kind */
	s16 pal;              /* TEXT: the palette row; TARGET: the hit index */
	s16 parent;           /* bust_ui_link's tree: the parent, the first child, the next sibling; -1 none */
	s16 child;
	s16 next;
	u8 kind;              /* bust_ui_kind */
	u8 flags;             /* BUST_UI_CENTRED, BUST_UI_CUT */
	u8 size;              /* BUST_UI_SIZE(width's bust_ui_size, height's) */
	char role[24];        /* what it is: "bar.confirm", "tabs.tab", "choices.name", "legend.play", ...; outside the rows the part
	                       * before the dot is its group */
	char text[40];        /* TEXT: the string (cut to fit here) */
} bust_ui_node;

/* Records into buf (at most max nodes, the count in *count, reset); NULL stops. */
void bust_ui_record(bust_ui_node *buf, int max, int *count);
bool bust_ui_recording(void);
/* The kinds not drawn (bit 1 << kind), recorded still. 0 draws everything. */
extern unsigned bust_ui_hide;

/* The band the next nodes are cut to (gfx.h bust_gfx_set_clip_y; y1 <= y0 none). */
void bust_ui_set_clip(int y0, int y1);
/* The columns the next nodes are cut to (gfx.h bust_gfx_set_clip_x; x1 <= x0 none). */
void bust_ui_set_clip_x(int x0, int x1);
/* The role the next nodes of a list's row take, under the row's widget (`choices.name`); NULL or "" the widget's own. `size`
 * (BUST_UI_SIZE) is their plates' and marks'. */
void bust_ui_set_role(char const *widget, char const *role, bool centred, unsigned size);

/* Records a node; false when its kind is hidden (the caller does not draw it). `role` NULL: the role set for the row (and its
 * size); a mark of a role of its own is FIXED. */
bool bust_ui_add(bust_ui_kind kind, char const *role, int row, int x0, int y0, int x1, int y1, int font, int pal, char const *text);
/* A plate of the role, its content centred on it or not, sized as `size` says (BUST_UI_SIZE). */
bool bust_ui_plate(char const *role, int row, int x0, int y0, int x1, int y1, bool centred, unsigned size);
/* Links the recorded nodes into a tree (above), adding its groups after them (*count grows; a group's box is its members'
 * union). The root's index, -1 when `max` leaves no room for the groups (nothing linked). */
int bust_ui_link(bust_ui_node *nodes, int *count, int max);
/* The node after i in a pre-order walk of under's subtree (under itself first: i = under), -1 past its end. */
int bust_ui_next(bust_ui_node const *nodes, int under, int i);
/* The first node in under's subtree after `after` (-1: from the start) of `kind` (-1 any) and `role` (NULL any; ending in a
 * dot, every role it starts: "bar."), -1 none. */
int bust_ui_find(bust_ui_node const *nodes, int under, int after, int kind, char const *role);
/* Row `row`'s group, -1 none (not drawn). */
int bust_ui_row(bust_ui_node const *nodes, int root, int row);

/* Node i's key (bust_ui_write_json) into out. */
void bust_ui_key(bust_ui_node const *nodes, int i, char *out, size_t n);
/* A size's name ("fixed", "content", "shared", "fill"; "" unset) and the size a name gives (BUST_UI_UNSET for another). */
char const *bust_ui_size_name(unsigned size);
unsigned bust_ui_size_of(char const *name);

/* The nodes as a JSON object: the frame's size, the root, then one object a node with its parent, its children and its key,
 * the path of names from the root that finds it again in another dump ("list/row3/plate:choices.choice/text:choices.choice";
 * a name repeated among siblings takes its place: "[1]") and its size ("size": [width's, height's]). `ink`, when given, is a box per node (x0 y0 x1 y1; x1 <= x0 none) of
 * the pixels it drew, written as "ink". */
void bust_ui_write_json(FILE *f, bust_ui_node const *nodes, int count, int root, int w, int h, s16 const (*ink)[4]);

#endif
