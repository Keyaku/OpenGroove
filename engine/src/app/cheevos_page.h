/* cheevos_page.h — EXTRA's RETROACHIEVEMENTS page: where the login stands, the disc's set with what is earned, LOG OUT.
 *
 * A settings page built by the engine (option_page.h bust_option_page_rows), as SHADERS is. Logged in: headings for the
 * login and the count, a row for each achievement (marked when earned, dimmed when the engine cannot judge it; the row's
 * help is its description, a press shows it as a notice), and LOG OUT behind a question. Without a login: USER and
 * PASSWORD, each a boxed field (the name as typed, the password as stars) typed with the system's keyboard once its
 * row is confirmed, or both in the system's own dialog where it has one that password managers fill, and LOG IN. .claude/docs/engine/RETROACHIEVEMENTS.md "The page".
 */
#ifndef BUST_APP_CHEEVOS_PAGE_H
#define BUST_APP_CHEEVOS_PAGE_H

#include "../script/page.h"
#include "cheevos_app.h"

#define BUST_CHEEVOS_PAGE "retroachievements"

/* The running game's client, the page's source; NULL (the start) when RetroAchievements is off. */
void bust_cheevos_page_bind(bust_cheevos_app *c);

/* A client alone as the source, where `state` says it stands (a test's; NULL goes back to the bound game's). */
void bust_cheevos_page_bind_client(bust_cheevos *ra, bust_cheevos_app_state state);

/* What stands in the way of a fair run now ("A MOD IS INSTALLED"), shown under the count; NULL nothing. The text is kept
 * by the caller. */
void bust_cheevos_page_note(char const *why);

/* The page's rows, counted. */
int bust_cheevos_page_rows(bust_page_row *rows, int max, char *title, int title_size);
/* The same from a client and a state (the page's own test). */
int bust_cheevos_page_rows_of(bust_cheevos *ra, bust_cheevos_app_state state, bust_page_row *rows, int max, char *title, int title_size);

/* A row's action (`ra_logout`, `ra_<id>`); false when it is not the page's. */
bool bust_cheevos_page_run(char const *action);

/* The field being typed into: 0 none, 1 the user's name, 2 the password. While one is, the keyboard is the field's. */
int bust_cheevos_page_typing(void);
/* What was typed since the last call (the system's text), and the editing keys: Enter goes from the name to the password
 * and ends the password's, Escape ends either. True when anything changed. */
bool bust_cheevos_page_type(char const *text, bool backspace, bool enter, bool escape);
/* The login's fields are typed in a dialog of the system's (Android: its autofill services, the password managers,
 * fill them), not in the page: a field's row confirmed asks for it. */
void bust_cheevos_page_set_system_dialog(bool on);
/* A field's row asked for the system's dialog, once: the name typed so far, to start it with. */
bool bust_cheevos_page_take_dialog(char user[64]);
/* The dialog's answer: the fields take it and the login starts when both are filled. */
void bust_cheevos_page_set_login(char const *user, char const *password);
/* The typing ended and the password forgotten (the page closed). */
void bust_cheevos_page_leave(void);
/* LOG IN was confirmed: the name and the password, once (the page's copy of the password is wiped). */
bool bust_cheevos_page_take_login(char user[64], char password[128]);

/* The help of the row with this key (`ra_<id>`): the description and the points. False when the key is not an
 * achievement's. */
bool bust_cheevos_page_help(char const *key, char *text, int size);

/* What the rows are read from, folded into `h`: the page is read again when it changes. */
u32 bust_cheevos_page_fold(u32 h);

#endif
