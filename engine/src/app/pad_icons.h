/* pad_icons.h — the controller icons (.claude/docs/engine/CONTROLLERS.md): the brands and layouts of scripts/assets/icons/icons.bdat,
 * their pictures, and the set in force.
 *
 * A layout names fourteen buttons by position (BUST_BTN_*): what a pad of that layout prints there, a picture and a text
 * (the full name, and a short one where room is tight); each face button also has its bare symbol for the battle's
 * prompts. The brands and layouts are data: a new one is a manifest entry and its pictures. Two choices are the engine's
 * own: AUTO (the pad in hand, or the keyboard's keys when it was used last) and ORIGINAL (the disc's prompt art and the
 * engine's drawn PlayStation shapes). */
#ifndef BUST_APP_PAD_ICONS_H
#define BUST_APP_PAD_ICONS_H

#include "../game/rebind.h"
#include "../platform/pad.h"
#include "../util/bust_a_groove.h"
#include "settings.h"

typedef struct bust_renderer bust_renderer;

/* The buttons, by position (the manifest's keys in this order). */
enum {
	BUST_BTN_BOTTOM, BUST_BTN_RIGHT, BUST_BTN_LEFT, BUST_BTN_TOP, BUST_BTN_START, BUST_BTN_SELECT,
	BUST_BTN_L1, BUST_BTN_R1, BUST_BTN_L2, BUST_BTN_R2, BUST_BTN_UP, BUST_BTN_DOWN, BUST_BTN_DLEFT, BUST_BTN_DRIGHT,
	BUST_BTN_COUNT
};

/* The settings' words for the engine's own choices (the manifest's brands are their keys). */
#define BUST_ICON_BRAND_AUTO "auto"
#define BUST_ICON_BRAND_ORIGINAL "original"

/* The manifest (read on first use; a mod's copy wins). Brand / layout indices are the manifest's order; -1 is none. */
int bust_padicons_brands(void);
char const *bust_padicons_brand_key(int brand);
char const *bust_padicons_brand_name(int brand);
int bust_padicons_brand_find(char const *key);
int bust_padicons_layouts(int brand);                 /* the brand's layout count */
int bust_padicons_layout_at(int brand, int k);        /* its k-th layout's index */
int bust_padicons_layout_find(char const *key);
int bust_padicons_layout_brand(int layout);
char const *bust_padicons_layout_key(int layout);
char const *bust_padicons_layout_name(int layout);
/* The layout a connected pad is, by the pad rules (scripts/assets/icons/pads.bdat: the first rule its facts match, else
 * [default]); -1 when the files name none. */
int bust_padicons_layout_for_pad(bust_pad const *pad);
/* A button's text in a layout: the full name, and the short one (never NULL; "" for a bad index). */
char const *bust_padicons_text(int layout, int btn);
char const *bust_padicons_short(int layout, int btn);
/* Forgets the manifest and the pictures (tests; a mod change). */
void bust_padicons_reset(void);

/* The set in force. */
typedef enum {
	BUST_ICONS_ORIGINAL = 0,   /* the disc's prompt art, the engine's PlayStation shapes in the menus */
	BUST_ICONS_PAD,            /* `layout`'s pictures */
	BUST_ICONS_KEYBOARD        /* the keys bound (AUTO, the keyboard used last) */
} bust_icons_kind;
typedef struct {
	bust_icons_kind kind;
	int layout;     /* BUST_ICONS_PAD's (and the layout AUTO would show for a pad, under KEYBOARD) */
	bool text;      /* the buttons as text, not pictures (the ICONS AS TEXT row) */
	bool touch;     /* the touch screen is the device in hand: the menus show no button icons but the CONFIRM BUTTON row's */
} bust_icons_scheme;

/* The set the settings choose: AUTO follows the device used last (`keyboard_last`: the keyboard; else `pad`, the pad in
 * hand, NULL without one: the keyboard); a brand its layout chosen on the settings (none chosen: the pad in hand's when it
 * is that brand's, else the brand's first). A mouse or a touch never changes it (the caller does not count them). */
bust_icons_scheme bust_padicons_resolve(bust_settings const *s, bool keyboard_last, bust_pad const *pad);
/* The device in hand (main.c, every pass): the keyboard used last, or the pad (copied; NULL none), or the touch screen
 * (`touch`: a touch device whose screen was used last, no pad pressed since). bust_padicons_resolve_now resolves against it
 * (the settings screen's staged choices): under touch AUTO is ORIGINAL (the console's own symbols, no keys), a chosen brand
 * stays, and the scheme says touch. */
void bust_padicons_set_hand(bool keyboard_last, bust_pad const *pad, bool touch);
bust_icons_scheme bust_padicons_resolve_now(bust_settings const *s);
/* Whether the device in hand is the keyboard alone: no pad connected, no touch screen in use. */
bool bust_padicons_keyboard_only(void);
/* The set the screens draw with this frame (main.c sets it every pass). */
void bust_padicons_set_scheme(bust_icons_scheme const *sc);
bust_icons_scheme const *bust_padicons_scheme(void);

/* The position a pad bit (game/matcher.h BUST_PAD_*: the faces, Start, Select, the shoulders, the D-pad) is pressed at,
 * by the rebind's face positions (NULL: the default); -1 for a bit no button gives. The game's cross is the position the
 * rebind leaves free. */
int bust_padicons_button_of(u32 pad_bit, bust_rebind const *rb);

/* Draws button `btn` of `layout` `h` units high at (x, y), its width the picture's at the console's pixel shape (1.5 units
 * a line); `symbol` the bare face symbol (a face button only). Returns the width, 0 when there is no picture (the caller
 * draws the text); `draw` false measures only. `depth` is the sort depth the screens draw at, `shade` the colour scale
 * (0x80 as it is). */
int bust_padicons_draw(bust_renderer *r, int layout, int btn, bool symbol, int x, int y, int h, u16 depth, int shade, bool draw);
/* The same picture made ready for a draw `h` units high and nothing drawn: its file read and decoded, its texture sent.
 * A picture's first draw does that work itself (a file's read in the middle of a pass); a screen that knows its icons
 * asks for them where a wait is not seen. */
void bust_padicons_warm(bust_renderer *r, int layout, int btn, bool symbol, int h);

#endif
