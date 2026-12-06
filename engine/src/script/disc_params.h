/* disc_params.h — parameters read from the disc (.claude/docs/engine/CONTENT.md "Disc descriptors").
 *
 * A data/stages parameter may name where the original stage overlay holds its value instead of the value itself: written
 * `@kind(...)` in the .bdat (script/bdat_lua.h), it reaches here as the table
 *
 *   { disc = "u8" | "s8" | "u16" | "s16" | "u32" | "s32", at = addr, n = count, stride = bytes, group = k }
 *       data at `addr` (a RAM address in the overlay): one value, or n of them `stride` apart (the element size by
 *       default), nested in lists of k when `group` is given (keeping the first `keep` of each)
 *   { disc = "imm", at = addr, shr = s, wide = true }
 *       the immediate of the instruction at `addr`: sign-extended for addi / addiu / slti / sltiu and a load's or store's
 *       offset, zero-extended for andi /
 *       ori / xori, `lui`'s shifted by 16 (with the next instruction's addiu / ori immediate added when `wide`: an unsigned word), then
 *       shifted right by `s` (a node's offset 0x100 n + field gives n with shr 8); `neg = true` negates it first
 *   { disc = "shamt", at = addr }   the shift amount of the shift instruction at `addr`
 *   { disc = "seq", first = v, step = v, n = v | to = v }
 *       the list first, first + step, ...: n values, or those before `to` (each v a number or a descriptor: a loop's
 *       bounds read from its instructions)
 *
 * The addresses are the EU edition's (SCES_013.13); another edition will bring its own. A descriptor that cannot be read
 * resolves to nil and is reported.
 */
#ifndef BUST_SCRIPT_DISC_PARAMS_H
#define BUST_SCRIPT_DISC_PARAMS_H

#include <stdbool.h>

#include "../format/assets.h"
#include "content.h"

struct lua_State;

/* Pushes a copy of the value at `idx` with every descriptor inside it replaced by the values read from the overlay of stage
 * `code` (ST_<code>.DFS entry 0): from `disc`, the bytes the extractor kept for it (NULL: none), and from the overlay only
 * for a read they do not hold. */
void bust_disc_params_push(struct lua_State *L, int idx, bust_assets *assets, char const *code, int stage_id, bust_disc_bytes const *disc);

/* Between hold(true) and hold(false) the pushes do not release the stage archive they opened: a caller that pushes
 * several values of one stage holds it over them and releases it itself (bust_assets_mark / bust_assets_release_since),
 * where each push read the whole file again. */
void bust_disc_params_hold(bool on);

/* How many times a push has had to open a stage's overlay (a read the content's bytes did not hold). */
int bust_disc_params_overlay_opens(void);

/* The overlay of stage `code` as loaded at its base (bytes for addresses BUST_OVL_STAGE_BASE.. ), or NULL. */
u8 const *bust_disc_stage_overlay(bust_assets *assets, char const *code, size_t *size);

#endif
