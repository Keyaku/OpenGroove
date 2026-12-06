/* overlay.h — running a stage or dancer overlay's function in the interpreter (port of tools/stage/emu_floor.py `_run`,
 * `run_setup`, `run_frame`, `read_prims`).
 *
 * The EXE is loaded at 0x80010000 and the overlay's code (the DBI_ entry past its 16-byte header) at its load address.
 * While the function runs, a call into the EXE is stubbed: the libgpu SetPoly / SetSprt / SetTile helpers write the
 * packet's length and code bytes, every other helper returns 0. The run ends when the function returns to the sentinel
 * return address; leaving the overlay's code, an unknown instruction or the instruction budget is a fault. */
#ifndef BUST_EMU_OVERLAY_H
#define BUST_EMU_OVERLAY_H

#include "../game/region.h"
#include "mips.h"

#define BUST_OVL_EXE_BASE    0x80010000u
/* The addresses are PAL's (game/region.h): an offset into an overlay (addr - BUST_OVL_STAGE_BASE) is the same in every
 * edition, as the stage and slot overlays keep their layout; where an address reaches the emulated machine (a load base,
 * a table read, an entry, a hook compared with the pc) it goes through bust_ra, as BUST_OVL_STAGE_LOAD does. */
#define BUST_OVL_STAGE_BASE  0x801e182cu   /* a stage overlay's code */
#define BUST_OVL_STAGE_LOAD  bust_ra(BUST_OVL_STAGE_BASE)   /* where this edition loads it */
#define BUST_OVL_SETUP_TBL   0x8005901cu   /* u32[12]: each stage's setup function */
#define BUST_OVL_FRAME_TBL   0x80056dd0u   /* u32[12]: each stage's per-frame function */
#define BUST_OVL_DESC_TBL    0x80058fecu   /* u32[12]: each stage's TIM descriptor array (0x30 bytes per TIM) */
#define BUST_OVL_BUF         0x800c0000u   /* the packet buffer handed to a setup function as a0 */
#define BUST_OVL_STAGE_PTR   0x80097a2cu   /* the stage struct pointer (a0 of a frame function) */

typedef struct {
	u32 code_lo, code_hi;      /* the overlay's code range */
	u32 max_instructions;
	/* called on each SetPoly-family stub with the packet address and its code */
	void (*on_setpoly)(void *user, u32 addr, u8 code);
	/* called on every call into the EXE, before it is stubbed (m->pc is the callee, a0..a3 its arguments) */
	void (*on_exe_call)(void *user, bust_mips *m);
	void *user;
	/* EXE ranges [lo, hi) run natively instead of being stubbed (pure helpers: libgte math, GetClut, GetTPage) */
	u32 const (*native)[2];
	int native_count;
	/* the v0 a stubbed EXE call returns (NULL: 0) */
	u32 (*stub_value)(void *user, u32 pc);
	/* the end of the stubbed EXE range (0: code_lo, an overlay above the EXE); for code in the EXE itself, the EXE's end */
	u32 stub_hi;
} bust_ovl_run;

/* Loads the EXE image (the PS-X EXE file) and the overlay (a DFS's DBI_ entry) into `m`; false if either is malformed. */
bool bust_ovl_load(bust_mips *m, u8 const *exe, size_t exe_size, u8 const *dbi, size_t dbi_size, u32 load_base,
	u32 *code_size);

/* Calls `entry` with a0 = `a0`; NULL on success, else the fault. */
char const *bust_ovl_call(bust_mips *m, bust_ovl_run const *run, u32 entry, u32 a0);

/* A GPU packet in a run of consecutive packets (the SetPoly stubs' length and code bytes). */
typedef struct {
	u32 addr;
	u8 code;
	u8 size;
} bust_ovl_prim;

/* Walks the consecutive packets from `base` (up to `max`); returns their count. */
int bust_ovl_prims(bust_mips const *m, u32 base, bust_ovl_prim *out, int max);

#endif
