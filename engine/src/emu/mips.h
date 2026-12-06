/* mips.h — a MIPS I (R3000A) interpreter for running the game's overlay code at extraction time (CONTENT.md): the
 * stage and dancer overlays build their tables in code (the floor grid, the hand swaps, the node maps), so the content
 * extractor runs that code on the disc's EXE and overlays and reads the results back.
 *
 * Port of tools/stage/emu_floor.py (`Cpu`, `RealCpu`): the integer instruction set with the branch delay slot, lwl/lwr/
 * swl/swr, and a coprocessor 2 in one of two models:
 *   - BUST_GTE_TAG: no geometry; each RTPS/RTPT snapshots the source vertices and a later read of SXY0..2 returns a tag
 *     word (both halves in 0x40..0xbf) naming the vertex, so the packets the code builds carry recoverable world
 *     coordinates; SZ reads 0x800, IR0 0x80, MAC0 1;
 *   - BUST_GTE_REAL: the geometry core (RTPS, RTPT, MVMVA, NCLIP, AVSZ3/4, SQR, GPF/GPL, OP) with the battle's screen
 *     constants; the lighting operations do nothing.
 * Memory is sparse over the full 32-bit space, every address distinct (no KSEG mirroring), unwritten bytes reading 0, as
 * the Python tool's; there are no exceptions, no cop0, no I/O. */
#ifndef BUST_EMU_MIPS_H
#define BUST_EMU_MIPS_H

#include "../util/bust_a_groove.h"

enum {
	BUST_MIPS_PAGE_BITS = 12,
	BUST_MIPS_DIR_BITS = 10,
};

typedef enum { BUST_GTE_TAG, BUST_GTE_REAL } bust_gte_model;

typedef struct bust_mips bust_mips;
/* Called for each GTE command before the model runs it; return true to skip the model. */
typedef bool (*bust_gte_hook)(bust_mips *m, u32 op, void *user);

struct bust_mips {
	u8 **dir[1u << BUST_MIPS_DIR_BITS];   /* two-level page table: dir[a >> 22][(a >> 12) & 0x3ff] -> 4 KB page */
	u32 r[32], hi, lo, pc;
	u32 c2[32], cc[32];       /* GTE data and control registers */
	bust_gte_model gte;
	bust_gte_hook hook;
	void *hook_user;
	/* called for every 32-bit store an instruction makes (sw, swl, swr, swc2): the address of the word and its value */
	void (*on_store32)(void *user, u32 addr, u32 value);
	void *store_user;
	/* BUST_GTE_TAG: the vertices of the last RTPS/RTPT, and the tagged vertices handed out */
	s16 pending[3][3];
	bool pending_set[3];
	s16 (*tags)[3];
	int tag_count, tag_cap;
	char fault[96];           /* set when an instruction cannot be run */
	u32 fetch_tag;            /* the instruction fetch's cached page (address >> 12, +1 so 0 means none) */
	u8 const *fetch_page;
};

bool bust_mips_init(bust_mips *m, bust_gte_model gte);
void bust_mips_free(bust_mips *m);

u8  bust_mips_rb(bust_mips const *m, u32 a);
u32 bust_mips_r(bust_mips const *m, u32 a, int n);     /* little-endian, n = 1, 2 or 4 */
void bust_mips_wb(bust_mips *m, u32 a, u8 v);
void bust_mips_w(bust_mips *m, u32 a, u32 v, int n);
void bust_mips_load(bust_mips *m, u32 base, u8 const *data, size_t size);

/* One instruction at pc (and its delay slot when it branches); false with `fault` set if it cannot be run. */
bool bust_mips_step(bust_mips *m);

/* Steps while pc is in [lo, hi) and fewer than `max` steps are made; returns how many. *ok is false with `fault` set when
 * an instruction cannot be run (pc stays at it). */
u32 bust_mips_run(bust_mips *m, u32 lo, u32 hi, u32 max, bool *ok);

/* The world vertex behind a tagged SXY word (BUST_GTE_TAG), or false. */
bool bust_mips_detag(bust_mips const *m, u32 word, s16 out[3]);

/* A GTE data register's vertex (V0 = 0, V1 = 2, V2 = 4). */
void bust_mips_vertex(bust_mips const *m, int base_reg, s16 out[3]);

#endif
