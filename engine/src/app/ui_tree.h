/* ui_tree.h — the screens' container layout: boxes declared each frame as a tree, then measured and arranged in two passes,
 * the boxes read back for drawing. Integer units (the drawing space's), every rounding said, so a screen keeps the
 * original's pixels. .claude/docs/engine/MENUS.md "The layout tree".
 *
 * A box's width and height each follow a rule (ui_record.h bust_ui_size): FIXED its min, CONTENT its children's extent and
 * padding (at least its min), SHARED as CONTENT and as wide as the widest of its set, FILL as CONTENT and then a share of the
 * room its parent's direction leaves (the children that fill are evened out, the narrowest first; with too little room the
 * widest give way first, down to their min), across its parent's direction the parent's inner size. Children go one after
 * another in their parent's direction, `gap` apart, inside its padding; the room left places them as `align_*` says. A
 * floating box is out of the flow: its anchor point on its parent's box (or the root's) and its own, plus (fx, fy). (dx, dy)
 * moves a box and what is in it after the layout (an animation). */
#ifndef BUST_APP_UI_TREE_H
#define BUST_APP_UI_TREE_H

#include "ui_record.h"

/* A container's direction. */
enum { BUST_UI_ROW, BUST_UI_COLUMN };

/* Where children sit in the room left (free = inner size - content), and the rounding: START; CENTRE free / 2; CENTRE_UP
 * (free + 1) / 2; MIDDLE inner / 2 - content / 2 (each halved alone); END free. */
enum { BUST_UI_START, BUST_UI_CENTRE, BUST_UI_CENTRE_UP, BUST_UI_MIDDLE, BUST_UI_END };

/* A floating box's anchor: its parent's (BUST_UI_ON_PARENT) or the root's (BUST_UI_ON_ROOT) point and its own, the same
 * one: x (0 left, 1 centre, 2 right) + 3 y (0 top, 1 centre, 2 bottom). */
enum { BUST_UI_IN_FLOW, BUST_UI_ON_PARENT, BUST_UI_ON_ROOT };
#define BUST_UI_ANCHOR(ax, ay) ((ax) + 3 * (ay))

/* Children cut to the box's inner part when drawn (the caller's clip), shifted back by `scroll` along the direction. */
#define BUST_UI_CLIP 1u

typedef struct {
	s16 x, y, w, h;           /* the box, after bust_ui_tree_run */
	s16 min_w, min_h;         /* FIXED: the size; the other rules: at least this */
	s16 pad[4];               /* inside: left, right, top, bottom */
	s16 gap;                  /* between children */
	s16 fx, fy;               /* a floating box's offset */
	s16 dx, dy;               /* moved after the layout, with its children */
	s16 scroll;               /* its children moved back this far along its direction */
	s16 parent, child, next, last;
	u8 size;                  /* BUST_UI_SIZE(width's rule, height's) */
	u8 dir;                   /* BUST_UI_ROW, BUST_UI_COLUMN */
	u8 align_x, align_y;      /* where its children sit */
	u8 floating, anchor;      /* BUST_UI_IN_FLOW or where it floats, BUST_UI_ANCHOR */
	u8 share;                 /* SHARED: its set, 1..255 */
	u8 flags;                 /* BUST_UI_CLIP */
	char const *role;         /* what it is, for the record (not copied) */
} bust_ui_box;

typedef struct {
	bust_ui_box *box;
	int max, count, open;
	int lost;                 /* boxes opened past `max` and not closed yet */
	bool full;                /* a box did not fit in `max`: the tree is cut, run lays out none of it */
} bust_ui_tree;

/* Starts a tree in buf (at most max boxes). */
void bust_ui_tree_begin(bust_ui_tree *t, bust_ui_box *buf, int max);
/* Opens a box as the open one's last child (the first: the root); returns its index, -1 when full. Close each one. */
int bust_ui_open(bust_ui_tree *t, bust_ui_box cfg);
void bust_ui_close(bust_ui_tree *t);
/* A box without children (a word, an icon): open and closed. */
int bust_ui_leaf(bust_ui_tree *t, bust_ui_box cfg);
/* Measures and arranges the tree in the room (x, y, w, h), the root filling it; false when it was cut. */
bool bust_ui_tree_run(bust_ui_tree *t, int x, int y, int w, int h);

/* The box opened next with BUST_UI_BOX(t, { ... }) { children } is closed after its braces. */
#define BUST_UI_BOX(t, ...) BUST_UI_BOX_(BUST_UI_CAT_(bust_ui_once_, __LINE__), t, __VA_ARGS__)
/* The loop's counter is named by the line, so that a box nested in another (on another line) does not shadow it. */
#define BUST_UI_CAT2_(a, b) a##b
#define BUST_UI_CAT_(a, b) BUST_UI_CAT2_(a, b)
#define BUST_UI_BOX_(once, t, ...) for (int once = (bust_ui_open((t), (bust_ui_box)__VA_ARGS__), 0); once < 1; once = 1, bust_ui_close(t))

#endif
