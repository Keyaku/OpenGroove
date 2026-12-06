/* exe.h — the original's executable image, as the data tables' source.
 *
 * The disc's SCES_013.13 is a PS-X EXE: a 0x800-byte header, then the image
 * loaded at 0x80010000. The tables the rules need (the opponent ladder, the
 * move sets, the matcher lists, the move records) live in its data segment,
 * so the engine reads them at run time rather than carrying copies.
 *
 * Every read goes through rd16/rd32; an address outside the image reads 0.
 *
 * The addresses are PAL's (SCES_013.13). On another edition (game/region.h) every read is translated with bust_ra, so
 * the same address reads the same table; a pointer stored in the image is the edition's own address, so one that is
 * followed must be read with bust_exe_ptr, which turns it back into PAL's.
 */
#ifndef BUST_GAME_EXE_H
#define BUST_GAME_EXE_H

#include "../format/assets.h"
#include "../util/bust_a_groove.h"

#define BUST_EXE_LOAD_ADDR 0x80010000u
#define BUST_EXE_HEADER    0x800u

typedef struct {
	u8 const *data;   /* the whole file, header included */
	size_t size;
} bust_exe;

/* Takes the EXE from the disc tree: the current region's boot file (SCES_013.13 / SCUS_942.63, or the ISO's ";1"
 * names). The bytes stay owned by the assets cache. */
bool bust_exe_open(bust_exe *e, bust_assets *assets);

/* Wraps bytes already in memory. Returns false unless they look like a
 * PS-X EXE. */
bool bust_exe_from_bytes(bust_exe *e, u8 const *data, size_t size);

/* The region's boot file's bytes (owned by the assets cache), or NULL. */
u8 const *bust_exe_file(bust_assets *assets, size_t *size);

/* True when [vaddr, vaddr + len) lies inside the image. */
bool bust_exe_has(bust_exe const *e, u32 vaddr, u32 len);

/* The `len` bytes of a table at PAL address `vaddr`, translated once at its start (an edition's table may be longer than
 * PAL's, past the address map's range); NULL when the image lacks them. */
u8 const *bust_exe_bytes(bust_exe const *e, u32 vaddr, u32 len);
u8  bust_exe_u8(bust_exe const *e, u32 vaddr);
s8  bust_exe_s8(bust_exe const *e, u32 vaddr);
u16 bust_exe_u16(bust_exe const *e, u32 vaddr);
s16 bust_exe_s16(bust_exe const *e, u32 vaddr);
u32 bust_exe_u32(bust_exe const *e, u32 vaddr);
/* A pointer stored at `vaddr`, as a PAL address (bust_ra_pal of the word): one to read through again. */
u32 bust_exe_ptr(bust_exe const *e, u32 vaddr);
/* The NUL-terminated string at `vaddr` into out[n], cut at the image's end. */
void bust_exe_string(bust_exe const *e, u32 vaddr, char *out, size_t n);

#endif
