/* rules.h — the rule tables as content (.claude/docs/engine/RULES.md): written from the EXE's tables (game/tables.h, game/camdir.h)
 * by the extraction, read back into the registry the battle copies from. The engine's rules never read the EXE at run time.
 *
 *   rules.bdat             the shared tables: the gauge thresholds, the matcher's slot masks, the plain moves' records, the
 *                          ladder's rows (by dancer code), the combo reactions, the signature rows, ratan2's table and the
 *                          camera director's tables
 *   dancers/<code>.bdat    [rules] (the miss clips, the attack clip and effect, the win reaction, the HUD's name), [moveset],
 *                          [free_lists], [turn_lists]
 */
#ifndef BUST_SCRIPT_RULES_H
#define BUST_SCRIPT_RULES_H

#include <stdio.h>

#include "../game/camdir.h"
#include "../game/tables.h"
#include "bdat.h"

/* Extraction: rules.bdat under dir from the EXE's tables (`codes`: the dancers' codes by EXE id); a dancer's sections
 * appended to its open file. */
bool bust_rules_extract(bust_exe const *exe, bust_data const *d, char const *dir, char const (*codes)[8], int ncodes);
void bust_rules_extract_dancer(FILE *f, bust_data const *d, int id);

/* Loading, staged: begin, each dancer's sections (id: its roster id), the shared file (after the dancers: the ladder's
 * codes become ids through `code_id`), then commit; a failed load leaves the registry as it was. A missing rules.bdat or
 * a dancer without its sections is not an error: the registry then says so (bust_rules_present, bust_rules_dancer). */
void bust_rules_begin(void);
bool bust_rules_load_dancer(bdat const *f, int id, char *err, size_t es);
bool bust_rules_load_shared(char const *dir, int (*code_id)(char const *code, void *user), void *user, char *err, size_t es);
/* Dancer `id` takes dancer `from`'s rule rows (a dancer sharing another's moves). */
void bust_rules_share(int id, int from);
/* Dancer `id`'s HUD name plate (its [rules] hud_name, the EXE's) becomes `name`: the content's own name for it (a custom
 * dancer's, data/names.bdat's). Nothing for an empty name or a dancer without rows. */
void bust_rules_set_name(int id, char const *name);
void bust_rules_commit(void);

/* The engine's default rule set (engine/scripts/data/rules_default.bdat, .claude/docs/engine/RULES.md "The engine's default
 * rules"), between load_shared and commit: whether dancer `id` has rows yet; its rows from the defaults file when it has
 * none; one ladder row of the given dancers when no file gave a row. */
bool bust_rules_staged_dancer(int id);
void bust_rules_default_dancer(int id);
void bust_rules_default_ladder(int const *ids, int n);
/* The matcher lists a move list implies: the free sections' (the plain moves 1 .. 35, the attack 110 on triangle, the steal
 * 170 on square) and dancer `id`'s turns' (its [moveset], codes 50 + 10 tier + k). Each record in the slot of its last face
 * button behind a decoy (that button pressed three times, the triangle four; code -1), the longer first. */
void bust_rules_derive_free(bust_data const *d, bust_match_set *out);
void bust_rules_derive_turn(bust_data const *d, int id, bust_match_set *out);

/* Whether the shared tables are loaded (and whether they are the engine's defaults); whether dancer `id` has its rows. */
bool bust_rules_defaults(void);
bool bust_rules_present(void);
bool bust_rules_dancer(int id);
/* The tables for a battle (free with bust_data_free): a copy, but the matcher lists, which it reads from the committed
 * rules (bust_data_share_lists); false without rules. */
bool bust_rules_data(bust_data *out);
/* The camera director's tables into c (as bust_camdir_load: the state reset): the rules' ones, or without them the shipped
 * neutral pose and `tl_from_beats` (the setup times the finale's timeline on the round's beats). False without rules. */
bool bust_rules_camdir(bust_camdir *c);

#endif
