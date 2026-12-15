/* options.h — the settings a page's rows show: one table, each with its name, its values and their text, when it is listed,
 * when it is locked and why. A page (option_page.h) asks for everything by row and knows no setting of its own.
 *
 * A setting's values are numbered from 0 in the order the player steps them, whatever is stored; stepping wraps and passes
 * over the values it may not take now. A row without values is an action or a key (option_page.c). */
#ifndef BUST_APP_OPTIONS_H
#define BUST_APP_OPTIONS_H

#include "../game/rebind.h"
#include "settings.h"

/* The rows (ids; the pages list them under their headings: menus/system.bdat, controls.bdat). */
typedef enum {
	BUST_SETTING_ROW_PRESET = 0,     /* GRAPHICS TYPE */
	BUST_SETTING_ROW_WINDOW_TYPE,
	BUST_SETTING_ROW_WINDOW_RES,
	BUST_SETTING_ROW_DISPLAY_ASPECT,
	BUST_SETTING_ROW_FRAME_RATE,
	BUST_SETTING_ROW_VSYNC,
	BUST_SETTING_ROW_RESOLUTION,     /* RENDER RESOLUTION: the render scale */
	BUST_SETTING_ROW_ASPECT,         /* RENDER ASPECT */
	BUST_SETTING_ROW_RENDERER,
	BUST_SETTING_ROW_FILTER,
	BUST_SETTING_ROW_PRESENT,        /* FIT MODE */
	BUST_SETTING_ROW_PROJECTION,     /* VERTEX PRECISION */
	BUST_SETTING_ROW_TEXTURING,
	BUST_SETTING_ROW_DEPTH,
	BUST_SETTING_ROW_PS1_COLOUR,     /* COLOUR DEPTH */
	BUST_SETTING_ROW_LIGHTING,
	BUST_SETTING_ROW_FOG,
	BUST_SETTING_ROW_DITHER,         /* DITHERING: after the graphics rows, so the PS1 type neither stages nor locks it */
	BUST_SETTING_ROW_TEX_UPSCALE,    /* TEXTURE UPSCALING: OFF, AUTO, 2X..4X; applied at once, on a phone too */
	BUST_SETTING_ROW_FONT_SMOOTH,    /* FONT SMOOTHING: AUTO, ON, OFF; applied at once, on a phone too */
	BUST_SETTING_ROW_ICON_SET,       /* CONTROLLER ICONS: AUTO, ORIGINAL, the manifest's brands (app/pad_icons.h) */
	BUST_SETTING_ROW_ICON_LAYOUT,    /* ICON LAYOUT: the brand's pad; under AUTO the pad in hand, locked */
	BUST_SETTING_ROW_ICON_TEXT,      /* ICONS AS TEXT: the buttons' names in place of their pictures */
	BUST_SETTING_ROW_HUD,
	BUST_SETTING_ROW_SCORE,
	BUST_SETTING_ROW_FPS,
	BUST_SETTING_ROW_TOUCH,          /* TOUCH BUTTONS: listed with a touch screen */
	BUST_SETTING_ROW_TOUCH_LAYOUT,   /* TOUCH LAYOUT: opens the layout editor (main.c), with a touch screen */
	BUST_SETTING_ROW_MENU_CONFIRM,
	BUST_SETTING_ROW_MENU_LETTERING,
	BUST_SETTING_ROW_BG_ACTIVE,
	BUST_SETTING_ROW_BG_MUTE,
	BUST_SETTING_ROW_LOGOS,
	BUST_SETTING_ROW_INTRO,
	BUST_SETTING_ROW_ANNOUNCE,
	BUST_SETTING_ROW_ORIENTATION,    /* ORIENTATION (a phone): LANDSCAPE / PORTRAIT */
	BUST_SETTING_ROW_DISPLAY_OUT,    /* DISPLAY OUT (Android): MIRROR / EXTEND, locked without an external display */
	BUST_SETTING_ROW_OUTPUT_RES,     /* OUTPUT RESOLUTION (Android): the external display's mode under EXTEND */
	BUST_SETTING_ROW_IMPORT,         /* IMPORT GAME DATA (Android): the system's picker for the player's disc image or pack */
	BUST_SETTING_ROW_DISC,           /* GAME DATA's CHANGE DISC: the edition played; Cross asks, then the disc window (main.c) */
	BUST_SETTING_ROW_LANGUAGE,       /* the first row of SYSTEM: applied in place on APPLY */
	/* The keyboard's actions, one row each, in bust_action's order (row - BUST_SETTING_ROW_KEY_CONFIRM is the action). */
	BUST_SETTING_ROW_KEY_CONFIRM,
	BUST_SETTING_ROW_KEY_BACK,
	BUST_SETTING_ROW_KEY_PAUSE,
	BUST_SETTING_ROW_KEY_UP,
	BUST_SETTING_ROW_KEY_DOWN,
	BUST_SETTING_ROW_KEY_LEFT,
	BUST_SETTING_ROW_KEY_RIGHT,
	BUST_SETTING_ROW_KEY_SQUARE,
	BUST_SETTING_ROW_KEY_CIRCLE,
	BUST_SETTING_ROW_KEY_TRIANGLE,
	BUST_SETTING_ROW_KEY_CROSS,
	BUST_SETTING_ROW_KEY_L1,
	BUST_SETTING_ROW_KEY_R1,
	BUST_SETTING_ROW_KEY_L2,
	BUST_SETTING_ROW_KEY_SELECT,
	BUST_SETTING_ROW_KEY_ESCAPE,
	BUST_SETTING_ROW_KEY_MENU_UP,   /* the menus' arrows: the actions' order (bust_option_action) */
	BUST_SETTING_ROW_KEY_MENU_DOWN,
	BUST_SETTING_ROW_KEY_MENU_LEFT,
	BUST_SETTING_ROW_KEY_MENU_RIGHT,
	/* The three face buttons, each with its own row: the player picks
	 * the physical button for each. */
	BUST_SETTING_ROW_FACE_SQUARE,
	BUST_SETTING_ROW_FACE_CIRCLE,
	BUST_SETTING_ROW_FACE_TRIANGLE,
	/* The GAME, SOUND and DEBUG pages': a page's file gives them their labels and, for a number, the range. */
	BUST_SETTING_ROW_DIFFICULTY,
	BUST_SETTING_ROW_PROMPTS,
	BUST_SETTING_ROW_INTRO_POSES,
	BUST_SETTING_ROW_PRESS_EARLY,
	BUST_SETTING_ROW_DANCER_ROAM,
	BUST_SETTING_ROW_FEVER_SKIP,
	BUST_SETTING_ROW_LOSS_COUNTDOWN,
	BUST_SETTING_ROW_ENTERED_STEPS,
	BUST_SETTING_ROW_ATTACK_BUTTON,
	BUST_SETTING_ROW_MUSIC_VOLUME,
	BUST_SETTING_ROW_SFX_VOLUME,
	BUST_SETTING_ROW_BT_DELAY,
	BUST_SETTING_ROW_MONO,
	BUST_SETTING_ROW_ALT_SONG,
	BUST_SETTING_ROW_DEBUG_TOOLS,
	BUST_SETTING_ROW_ERROR_LINE,
	BUST_SETTING_ROW_DEBUG_TOUCH,
	BUST_SETTING_ROW_VERSUS_UNLOCK,
	BUST_SETTING_ROW_COUNT
} bust_setting_row;

/* What a row reads and changes: `s` the store edited (the staged copy on a page that stages), `live` the settings in force,
 * `opened` the ones a GRAPHICS TYPE starts from (NULL: `s` as it is), the slot's face buttons. */
typedef struct {
	bust_settings *s;
	bust_settings const *live, *opened;
	bust_rebind *rebind;
	bust_input_map *keys;   /* the key rows' map (a page's staged copy); NULL: the live one (app/page_values.h) */
} bust_option_ctx;

/* Its name on the pages, in the console and in text.bdat (after `settings.`), NULL for a row without one; -1 for a name that
 * is no row's. */
char const *bust_option_name(int row);
int bust_option_find(char const *name);
char const *bust_option_label(int row);
/* Whether the row waits for APPLY (the picture's, the output's and the language's: a change there rebuilds something, and one
 * applied at once could be too slow or not seen on a weak device); any other is in force as it changes. */
bool bust_option_stages(int row);
/* A plain number (a volume, a delay): the page's row has its range, bust_option_get and _set take the number itself. */
bool bust_option_is_number(int row);
/* The keyboard's action a key row binds, -1 for another row. */
int bust_option_action(int row);

/* How many values the row has now; the one in force (-1: none of them); whether it may take `v`. */
int bust_option_count(bust_option_ctx const *c, int row);
int bust_option_get(bust_option_ctx const *c, int row);
bool bust_option_allows(bust_option_ctx const *c, int row, int v);
void bust_option_set(bust_option_ctx const *c, int row, int v);
/* The next value in direction `dir`, round the ends; true when the row shows another value after it. */
bool bust_option_step(bust_option_ctx const *c, int row, int dir);

/* Value `v`'s text, or the row's current one (v < 0). A button's icon may come first (frontend_draw.h BUST_FE_VALUE_ICON);
 * bust_option_plain makes it the button's short name. */
void bust_option_text(bust_option_ctx const *c, int row, int v, char *out, size_t n);
void bust_option_plain(char *v, size_t n);

/* Whether a row is one a graphics type sets: changing it makes the type CUSTOM (settings.c leave_preset). GRAPHICS TYPE offers
 * CUSTOM and PS1 (CUSTOM) only while one such row is listed. */
bool bust_option_in_preset(bust_settings const *s, int row);
/* Whether the row is left out on this device and output. */
bool bust_option_hidden(bust_settings const *s, int row);
/* Why the row is shown but cannot change now, as a key of help.bdat's `lock` texts; NULL when it can. */
char const *bust_option_lock(bust_option_ctx const *c, int row);
/* The help box's key for a row that offers fewer values on this device, whose text says why, in place of the row's own; NULL
 * for a row that offers them all. */
char const *bust_option_limit(bust_option_ctx const *c, int row);

#endif
