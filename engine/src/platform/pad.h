/* pad.h — the controllers.
 *
 * The game's face buttons are **logical**: `BUST_PAD_SQUARE`,
 * `BUST_PAD_CIRCLE` and `BUST_PAD_TRIANGLE` - three of them, named for the
 * PlayStation shapes. The original never asks for the PlayStation cross, so
 * it has no bit of its own.
 *
 * The platform's own face buttons are **positional** - A is the bottom one,
 * B the right, X the left, Y the top - and it translates a PlayStation pad
 * into them, so the *positions* are the same on every family:
 *
 *   the left button  (X) -> the game's square
 *   the right button (B) -> the game's circle
 *   the top button   (Y) -> the game's triangle
 *
 * Only the *icon* differs between the models (app/pad_icons.h draws the
 * button at a position as the pad in hand labels it). The port reports the
 * positions and lets the rebind decide, so the rules never learn which
 * pad the player is holding.
 */
#ifndef BUST_PLATFORM_PAD_H
#define BUST_PLATFORM_PAD_H

#include "../game/matcher.h"
#include "../game/rebind.h"
#include "../util/bust_a_groove.h"

/* The face label a pad reports for its bottom button (SDL_GetGamepadButtonLabel): a rule's `south`. */
enum { BUST_PAD_LABEL_NONE = 0, BUST_PAD_LABEL_A, BUST_PAD_LABEL_B, BUST_PAD_LABEL_CROSS };

/* The word for a pad's SDL type ("ps4", "xboxone", "switch_pro" ...: .claude/docs/engine/CONTROLLERS.md "The pad rules"); which
 * layout a pad is, is data (scripts/assets/icons/pads.bdat), matched on these facts by app/pad_icons.c. */
char const *bust_pad_type_word(int sdl_type);

/* The other physical buttons a pad reports (the rebind never takes them): Select (the DualShock's Share / the DualSense's
 * Create / Back), the shoulders and the triggers (past half travel). Outside the logical bits and the face positions. */
#define BUST_PHYS_SELECT BUST_PAD_SELECT
#define BUST_PHYS_L1     BUST_PAD_L1
#define BUST_PHYS_R1     BUST_PAD_R1
#define BUST_PHYS_L2     BUST_PAD_L2
enum { BUST_PHYS_R2 = 0x80000 };
#define BUST_PHYS_EXTRA_MASK (BUST_PHYS_SELECT | BUST_PHYS_L1 | BUST_PHYS_R1 | BUST_PHYS_L2 | BUST_PHYS_R2)
/* The right stick out of its dead zone: no button of the game's (map_ctrl drops it), only a sign the pad is in hand (AUTO's
 * icons follow it). */
enum { BUST_PHYS_RSTICK = 0x100000 };

/* One controller. */
typedef struct {
	void *handle;        /* the platform's controller */
	int index;           /* its place in the list when it was opened */
	s32 instance;        /* the joystick instance id: what the removed / remapped events carry */
	/* what the platform says the pad is: the rules' facts (under Steam Input SDL reports the real pad behind Steam's
	 * virtual one) */
	char type[16];       /* bust_pad_type_word */
	u16 vendor, product; /* USB ids, 0 when unknown */
	int south;           /* BUST_PAD_LABEL_* */
	char name[96];
	char key[96];        /* who the pad is across a reconnect: its serial, else its device path, else ids and name */
	/* The last state of each logical button, so the port can see the
	 * edges. */
	u32 buttons;
} bust_pad;

/* The pads. */
typedef struct {
	bust_pad pads[4];
	int count;
	int last;                /* the pad pressed last (-1: none yet); follows the list when a pad before it leaves */
	bool any;                /* a pad is connected */
	/* The players' pads, by joystick instance (0: none now). A pad is a player's from its connection (P1 first) or its
	 * first press, and stays so: another pad turned on later never takes it over. `owner_key` is kept when the pad
	 * leaves, so the same pad back (a reconnect, Steam re-listing its virtual pads) is that player's again. */
	s32 owner[2];
	char owner_key[2][96];
} bust_pads;

/* Opens the controllers that are already connected. Returns how many. The
 * call is cheap: it walks the device list once and opens what it finds. */
int bust_pad_open(bust_pads *p);

/* Handles a platform event: a controller was added, removed or remapped.
 * Returns true when the list changed. */
bool bust_pad_event(bust_pads *p, int type, int which);

/* The logical buttons pressed on any pad, as a mask of the BUST_PAD_* bits. */
u32 bust_pad_buttons(bust_pads const *p);

/* Closes the controllers. */
/* The buttons of controller `index` alone (0 when it is not there). */
u32 bust_pad_buttons_of(bust_pads const *p, int index);
/* The slot of the controller with joystick instance `instance` (a button event's `which`), or -1. */
int bust_pad_slot_of(bust_pads const *p, s32 instance);
/* The logical / physical bit of a platform controller button, 0 for one the port does not read. */
u32 bust_pad_button_bit(int button);

void bust_pad_close(bust_pads *p);

/* The pad the icons follow: player 1's, else the one pressed last, else the first; NULL without a pad. */
bust_pad const *bust_pad_active(bust_pads const *p);
/* Notes that pad `index` was pressed (the platform calls it on a press): it becomes the last used, and a pad no player
 * has takes the first free player (P1, then P2). */
void bust_pad_used(bust_pads *p, int index);
/* The slot of player `player`'s pad (0 / 1), or -1 when that player has none connected. */
int bust_pad_player(bust_pads const *p, int player);

#endif
