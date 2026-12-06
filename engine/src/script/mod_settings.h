/* mod_settings.h — the settings a mod declares for itself (data/settings.bdat in the mod), kept by the engine in
 * <config>/mod_settings.txt, shown by the mod's rows on a page (data/menus/extend/<page>.bdat: `option = "<mod>.<name>"`) and
 * read by its Lua (bust.settings.get).
 *
 *   [setting]
 *   name = speed              # its full name is <the mod's name>.speed, the mod's in lower case and its spaces as _
 *   label = "BALL SPEED"
 *   choices = SLOW NORMAL FAST   # or range = LO HI STEP; a switch is choices = OFF ON
 *   default = 1               # the choice from 0, or the number
 *
 * The values of a mod that is off or gone stay in the file. */
#ifndef BUST_SCRIPT_MOD_SETTINGS_H
#define BUST_SCRIPT_MOD_SETTINGS_H

#include "page.h"

typedef struct {
	char name[64], label[BUST_PAGE_TEXT];
	char choices[BUST_PAGE_CHOICES][16];
	int choice_count;       /* 0: a number */
	int lo, hi, step;       /* (choices: 0, the last, 1) */
	int def, value;
} bust_mod_setting;

/* The setting of that full name, read from the mods and the file on first use; NULL when no enabled mod declares it. */
bust_mod_setting const *bust_modsetting(char const *name);
/* The value, kept within the declaration's; true when it changed. */
bool bust_modsetting_set(char const *name, int value);
/* Writes the file when a value changed since it was read or written. */
void bust_modsettings_save(void);
/* Forgets them all, and the row scripts that failed (tests; the mods changed): save first. */
void bust_modsettings_reset(void);
/* The declared settings and their values folded into `h` (bust_fnv): a settings page's change key. */
u32 bust_modsettings_fold(u32 h);

typedef struct lua_State lua_State;
void bust_settings_api_install(lua_State *L);

/* Asks row script `module` about a setting of value `v`: whether the row is listed, why it is locked (false: it is not), its
 * value's text (false: the engine's); and tells it of a change. Without the function, or after an error (reported once), the
 * answer is the engine's. */
bool bust_page_script_listed(char const *module, int v);
bool bust_page_script_locked(char const *module, int v, char *why, size_t size);
bool bust_page_script_text(char const *module, int v, char *out, size_t size);
void bust_page_script_changed(char const *module, int v);

#endif
