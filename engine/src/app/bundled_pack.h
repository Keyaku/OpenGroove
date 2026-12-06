/* bundled_pack.h — a pack shipped inside a prepared package (`bustpack bundle`, .claude/docs/engine/DISTRIBUTION.md
 * "Prepared packages"), installed once into the place the plain build reads its game data from, so the release's own
 * updates keep it.
 *
 * Where the bundle holds it: `game.bustpak` in SDL's base path (a macOS app's Contents/Resources, the iOS app's bundle,
 * beside a desktop program) or among an Android APK's assets. Where it goes: the packs directory under the edition's name
 * (desktop), the OBB the import writes (Android, app/game_import.h), Documents/game.pack (iOS).
 */
#ifndef BUST_APP_BUNDLED_PACK_H
#define BUST_APP_BUNDLED_PACK_H

#include "../util/bust_a_groove.h"

#define BUST_BUNDLED_PACK_NAME "game.bustpak"

/* The bundled pack's source for bust_bundled_pack_copy (a path, or the asset's name on Android) and its size; false when
 * the package holds none. */
bool bust_bundled_pack_find(char *src, size_t n, u64 *size);

/* `src` copied to `dest` through `dest`.part, renamed when whole; `progress` (may be NULL) gets the MB copied and the
 * total. Nothing is done when `dest` already has the source's size. False on a failed read or write (nothing replaced). */
bool bust_bundled_pack_copy(char const *src, char const *dest, void (*progress)(void *user, int done_mb, int total_mb), void *user);

/* The desktop's step at the start: a bundled pack installed into the packs directory under its edition's name and, when
 * it was installed now, made the remembered disc (<data dir>/last_disc). True when it installed one. */
bool bust_bundled_pack_install_desktop(void);

#endif
