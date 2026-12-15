/* touch_overlay.h — the port's on-screen buttons for a touch screen: in a
 * battle the d-pad, the four face buttons and PAUSE (shown only where a pause can open); a menu has none of its own, the
 * bottom bar is its CONFIRM / BACK (main.c touch_bar), but the context still decides the bar; a pick over a battle
 * (Practice's level select) has the battle's buttons it reads, in their places: the d-pad's LEFT and RIGHT, the confirm
 * face and PAUSE. The buttons press the pad bits the screens already read. Coordinates are the drawing space's
 * (bust_gfx_width x bust_gfx_height), the same as the menus' mouse targets. */
#ifndef BUST_APP_TOUCH_OVERLAY_H
#define BUST_APP_TOUCH_OVERLAY_H

#include "../gfx/gfx.h"
#include "../util/bust_a_groove.h"
#include "ascifont.h"

/* The TOUCH BUTTONS setting: AUTO shows them on a touch and hides them on another device's input; SHOW and HIDE always. */
typedef enum { BUST_TOUCH_AUTO = 0, BUST_TOUCH_SHOW, BUST_TOUCH_HIDE, BUST_TOUCH_MODE_COUNT } bust_touch_mode;

/* The screen's kind: no buttons (movies, loading), a menu, a battle, a pick over a battle (LEFT / RIGHT and confirm). */
typedef enum { BUST_TOUCH_CTX_NONE = 0, BUST_TOUCH_CTX_MENU, BUST_TOUCH_CTX_BATTLE, BUST_TOUCH_CTX_PICK } bust_touch_ctx;

/* One button: the pad bits it holds (0 for PAUSE, BUST_TOUCH_DPAD for the d-pad, whose bits follow the finger's angle). */
#define BUST_TOUCH_DPAD 0xffffffffu
#define BUST_TOUCH_PAUSE 0u
enum { BUST_TOUCH_BUTTONS_MAX = 8 };
/* `arms`: the d-pad's arms shown and pressed (0: all four; LEFT | RIGHT: its left half presses LEFT, its right half RIGHT). */
typedef struct { u32 bits; int x, y, w, h; int glyph; char const *label; u32 arms; } bust_touch_button;

/* A finger in drawing-space coordinates: down now, or lifted this frame after going down (a tap inside one frame). */
typedef struct { s64 id; int x, y; bool began; } bust_touch_finger;

typedef struct {
	bool shown;            /* AUTO's state: a touch shows the buttons, another device's input hides them */
	int ctx;               /* this frame's bust_touch_ctx */
	bool can_pause;        /* PAUSE is listed (a battle where a pause can open) */
	int w, h;              /* the drawing space the layout was made for */
	f32 xs;                /* a drawing unit's screen height over its screen width: the widths' factor, so the buttons keep
	                        * their shape on a stretched picture (bust_touch_overlay_set_shape; 0 reads as 1) */
	f32 text_xs;           /* the game's own drawing unit's screen height over its width (the fonts are made for it): on the
	                        * screen layer, whose units are square, a label's text is squeezed by it (0 reads as 1) */
	bool screen;           /* laid out and drawn on the renderer's screen layer (gfx.h bust_gfx_screen_begin): w x h units over the
	                        * whole window, whatever the picture's aspect, size or resolution; else in the drawing space */
	u32 held, prev_held;   /* the pad bits the fingers hold, this frame and the last */
	bool pause_held, pause_prev;
	int side;              /* the battle side whose icon set the face buttons show (hud.h bust_hud_face) */
	s64 ignored[10];       /* fingers that went down while the buttons were hidden: they only show them */
	int ignored_count;
} bust_touch_overlay;

void bust_touch_overlay_init(bust_touch_overlay *ov, bool has_touch);
/* The phone as the controller (DISPLAY OUT's EXTEND: the picture on an external display): the battle's buttons on every
 * screen, START in PAUSE's place, `scale` times their size (1 or more). */
void bust_touch_overlay_set_controller(bool on, f32 scale);
/* The screen's unsafe margins (a display cutout, rounded corners; the platform's safe area) in drawing units: the battle's
 * buttons keep off them. */
void bust_touch_overlay_set_insets(int left, int top, int right, int bottom);
/* The two blocks a player may place (the layout editor, bust_touch_edit): the d-pad, and the four face buttons as one.
 * A block is a square: its centre over the space's width and height, its side over the space's short side. A size of 0
 * is the default place (the corners; under a controller's area, the area's middle row). PAUSE stays where it is. */
enum { BUST_TOUCH_BLOCK_DPAD = 0, BUST_TOUCH_BLOCK_FACE, BUST_TOUCH_BLOCKS };
/* START (PAUSE in a battle) is placed too, but not sized, and so is SELECT (HELP on a menu), which only the controller
 * has (an upright phone, EXTEND's): the items a layout places are the two blocks and these. */
enum { BUST_TOUCH_BLOCK_START = BUST_TOUCH_BLOCKS, BUST_TOUCH_BLOCK_SELECT, BUST_TOUCH_ITEMS };
/* The face a pick shows: the pad's button that confirms in the menus (Cross, or Circle with the confirm swapped). */
void bust_touch_overlay_set_confirm(u32 face);
/* Whether a menu is up (the controller's SELECT reads HELP there). */
void bust_touch_overlay_set_on_menu(bool on);
typedef struct { f32 cx, cy, size; } bust_touch_block;
#define BUST_TOUCH_BLOCK_MIN (48.0f / 256.0f)   /* the smallest side over the short side */
/* The largest side in a space w x h: the short side (of the controller's area below an upright picture), and on a wide
 * screen no more than half its width. */
int bust_touch_block_max(int w, int h);
/* The items in force ([BUST_TOUCH_ITEMS]: the blocks, then START, whose size is 1 when placed; NULL: all at their default
 * places), for a space whose units are square. */
void bust_touch_overlay_set_blocks(bust_touch_block const *b);
/* The controller's own area: from `top` down (an upright phone: the picture above it, the buttons on an opaque ground);
 * 0 for none (the buttons over the picture). */
void bust_touch_overlay_set_area(int top);
/* The space's units a point of the screen takes (a point: about 1/160 inch, iOS's point or Android's dp); 0 for unknown.
 * Known, the blocks' default size is a size on the glass rather than a share of the screen: BUST_TOUCH_DPAD_PT points
 * for the d-pad, kept between a quarter and two fifths of the short side. */
void bust_touch_overlay_set_density(f32 units_per_point);
#define BUST_TOUCH_DPAD_PT 125.0f   /* about 20 mm */
/* A block's square in a space w x h as the layout places it: its corner and side. */
void bust_touch_overlay_block_rect(int which, int w, int h, int *x, int *y, int *side);
/* Any item's rectangle (a block's square, or START's label) as the layout places it. */
void bust_touch_overlay_item_rect(int which, int w, int h, int *x, int *y, int *rw, int *rh);

/* The layout editor: a finger on a block or on START drags it, two fingers resize the block picked (between BUST_TOUCH_BLOCK_MIN and
 * bust_touch_block_max; no turning). With SNAP on a dragged block catches the other's centre and sides and its edge
 * (lying beside it), a pinched one the other's size, and the two never overlap. RESET puts both blocks at their default
 * places, UNDO back where they were when the editor opened, DONE keeps the layout. It edits a copy (`b`); the caller
 * shows it (bust_touch_overlay_set_blocks) and stores it when `done` is set. */
typedef struct {
	bool open, done;
	int sel;                 /* the block picked, or -1 */
	bust_touch_block b[BUST_TOUCH_ITEMS];
	s64 drag_id;             /* the finger dragging the block */
	f32 grab_x, grab_y;      /* that finger's offset from the block's centre */
	bool pinching;
	f32 pinch0, side0;       /* the fingers' distance and the block's side when the pinch began */
	bool snap;               /* SNAP (on by default) */
	int snap_x, snap_y;      /* the lines the dragged block is held on this frame (drawn), -1 none */
	bool snap_size;          /* the pinched block is held at the other's size this frame */
	f32 pc_x, pc_y;          /* the pinched block's centre, kept while the pinch lasts */
	f32 side_f;              /* its side as the pinch has it (smoothed) */
	bust_touch_block saved[BUST_TOUCH_ITEMS];   /* the layout when the editor opened (UNDO) */
	int armed;               /* the button a finger went down on (it acts when that finger lifts inside it), -1 none */
	s64 armed_id;
} bust_touch_edit;
void bust_touch_edit_open(bust_touch_edit *e, bust_touch_block const *cur);
/* One frame's fingers in the space w x h. */
void bust_touch_edit_update(bust_touch_edit *e, bust_touch_finger const *f, int n, int w, int h);
/* The editor's buttons' rectangles (x, y, w, h) in the space: [0] DONE, [1] RESET, [2] SNAP, [3] UNDO; at the top of the
 * screen, out of the blocks' room (over the picture when the screen is upright), in one row or two. */
enum { BUST_TOUCH_EDIT_DONE = 0, BUST_TOUCH_EDIT_RESET, BUST_TOUCH_EDIT_SNAP, BUST_TOUCH_EDIT_UNDO, BUST_TOUCH_EDIT_BUTTONS };
void bust_touch_edit_buttons(int w, int h, int q[BUST_TOUCH_EDIT_BUTTONS][4]);
/* How near (units of the space) a dragged block's centre or side has to come to the other block's to be held there. */
enum { BUST_TOUCH_SNAP = 4 };
/* Under the buttons: the screen dimmed and the guide, a rectangle's outline (gx, gy, gw, gh: where the picture's 4:3
 * middle is) in half-transparent lines. Over them: the picked block's frame, DONE and RESET. On the screen layer. */
void bust_touch_edit_draw_under(bust_touch_edit const *e, bust_renderer *r, int w, int h, int gx, int gy, int gw, int gh);
void bust_touch_edit_draw_over(bust_touch_edit const *e, bust_renderer *r, bust_ascifont const *font, int w, int h, f32 text_xs);

/* The debug tools' touch buttons (EXTRA > DEBUG > DEBUG BUTTONS: main.c debug_touch): CONSOLE (the console, with the
 * system's keyboard), FREEZE (F9), A/B (console.h bust_console_ab) and METHOD (the console's `upscale method next`), in a row at
 * the top left inside the safe area, PAUSE
 * staying at the top right. Their rectangles (x, y, w, h) in a space w x h, the one under a point (-1 none), and their
 * drawing on the screen layer, a button lit where its state is on. */
enum { BUST_TOUCH_DEBUG_CONSOLE = 0, BUST_TOUCH_DEBUG_FREEZE, BUST_TOUCH_DEBUG_AB, BUST_TOUCH_DEBUG_METHOD, BUST_TOUCH_DEBUG_BUTTONS };
/* Which are shown, a bit a button (all at first): a desktop, which has the keys, leaves CONSOLE and FREEZE out. One left out
 * has no width. */
void bust_touch_debug_show(u32 buttons);
void bust_touch_debug_rects(int w, int h, int q[BUST_TOUCH_DEBUG_BUTTONS][4]);
int bust_touch_debug_hit(int w, int h, int x, int y);
/* `line` (NULL none): a button's answer (A/B's, METHOD's), in a box under the row's start: there no button of the game and no
 * thumb covers it. Its rectangle: bust_touch_debug_line_rect. */
void bust_touch_debug_line_rect(char const *line, int q[4]);
void bust_touch_debug_draw(bust_renderer *r, bust_ascifont const *font, int w, int h, f32 text_xs, bool const lit[BUST_TOUCH_DEBUG_BUTTONS],
	char const *line);

/* The layout for a context and a drawing space; returns the count. */
int bust_touch_overlay_layout(int ctx, bool can_pause, int w, int h, bust_touch_button *out);
/* The same with the widths and the horizontal offsets times xs (a unit's screen height over its screen width). */
int bust_touch_overlay_layout_xs(int ctx, bool can_pause, int w, int h, f32 xs, bust_touch_button *out);
/* The picture's shape on the screen: pic_w x pic_h screen pixels show the w x h drawing space. */
static inline void bust_touch_overlay_set_shape(bust_touch_overlay *ov, int pic_w, int pic_h, int w, int h)
{
	ov->xs = pic_w > 0 && h > 0 ? (f32)pic_h * (f32)w / ((f32)pic_w * (f32)h) : 1.0f;
}
/* The pad bits of a point on button b (the d-pad's from the angle, a dead centre none). */
u32 bust_touch_button_bits(bust_touch_button const *b, int x, int y);
/* One frame: the fingers, whether a finger went down, whether another device (a pad, a key) gave input. */
void bust_touch_overlay_update(bust_touch_overlay *ov, int mode, bust_touch_finger const *f, int n, bool touched, bool other_input,
	int ctx, bool can_pause, int w, int h);
bool bust_touch_overlay_visible(bust_touch_overlay const *ov, int mode);
/* The bits held, and the ones that went down this frame; PAUSE's press. */
static inline u32 bust_touch_overlay_held(bust_touch_overlay const *ov) { return ov->held; }
static inline u32 bust_touch_overlay_pressed(bust_touch_overlay const *ov) { return ov->held & ~ov->prev_held; }
static inline bool bust_touch_overlay_pause(bust_touch_overlay const *ov) { return ov->pause_held && !ov->pause_prev; }
/* Whether a point lies on a shown button (the menus' mouse path then leaves it alone). */
bool bust_touch_overlay_covers(bust_touch_overlay const *ov, int mode, int x, int y);
/* Draws the shown buttons (font: font 2 for the labels, NULL for the HUD's text). */
void bust_touch_overlay_draw(bust_touch_overlay const *ov, int mode, bust_renderer *r, bust_ascifont const *font);

#endif
