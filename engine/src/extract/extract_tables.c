/* extract_tables.c — the named arrays of overlay data a stage's own code reads, at the addresses its disassembly uses
 * (.claude/docs/decomp/overlay_stages.md "The horizon panorama").
 *
 * Each site is the stage, the table's name, its address in the overlay, its count, its element size (1 or 2 bytes)
 * and the stride between elements (a record table taking the low bytes of halfwords has element 1, stride 2). The names
 * are the behaviours' (pano_* the panorama's, walker_* the walkers'): a behaviour reads them from the stage that runs it. */
#include "extract_tables.h"

#include <stdio.h>
#include <string.h>

#include "../emu/overlay.h"

static struct { char const *code, *name; u32 addr; int count, elem, stride; } const SITES[] = {
	/* SYOW (per-frame 0x801e3ad0): the two panorama layers */
	{ "SYOW", "pano_a_sprite_pos", 0x801e4ef4u, 4, 2, 2 },    /* 2 x (x, y) */
	{ "SYOW", "pano_a_sprite_uv", 0x801e4efcu, 8, 2, 2 },     /* 2 x (u, v, w, h) */
	{ "SYOW", "pano_a_points", 0x801e4f0cu, 36, 2, 2 },       /* 18 x (x, y) */
	{ "SYOW", "pano_a_quad_idx", 0x801e4f54u, 20, 1, 1 },     /* 5 x 4 */
	{ "SYOW", "pano_a_quad_row", 0x801e4f68u, 5, 1, 1 },
	{ "SYOW", "pano_a_quad_uv", 0x801e4f70u, 20, 1, 2 },      /* 5 x (u, v, w, h), the low bytes of halfwords */
	{ "SYOW", "pano_b_tile_pos", 0x801e4f98u, 8, 2, 2 },      /* 4 x (x, y) */
	{ "SYOW", "pano_b_sprite_pos", 0x801e4fa8u, 4, 2, 2 },
	{ "SYOW", "pano_b_sprite_uv", 0x801e4fb0u, 8, 2, 2 },
	{ "SYOW", "pano_b_points", 0x801e4fc0u, 24, 2, 2 },       /* 12 x (x, y) */
	{ "SYOW", "pano_b_quad_idx", 0x801e4ff0u, 16, 1, 1 },     /* 4 x 4 */
	{ "SYOW", "pano_b_quad_row", 0x801e5000u, 4, 1, 1 },
	{ "SYOW", "pano_b_quad_uv", 0x801e5004u, 16, 1, 2 },
	/* HAM (per-frame 0x801e21dc): the two sky bands' points, quad indices, (TIM - 7, CLUT row) bytes, {tex - 7, u, v, w, h} */
	{ "HAM", "pano_a_points", 0x801e3fa4u, 54, 2, 2 },
	{ "HAM", "pano_a_quad_idx", 0x801e4010u, 40, 1, 1 },
	{ "HAM", "pano_a_quad_row", 0x801e4038u, 20, 1, 1 },
	{ "HAM", "pano_a_quad_rec", 0x801e404cu, 50, 2, 2 },
	{ "HAM", "pano_b_points", 0x801e40b0u, 48, 2, 2 },
	{ "HAM", "pano_b_quad_idx", 0x801e4110u, 36, 1, 1 },
	{ "HAM", "pano_b_quad_row", 0x801e4134u, 18, 1, 1 },
	{ "HAM", "pano_b_quad_rec", 0x801e4148u, 45, 2, 2 },
	/* FRIE (per-frame 0x801e3584): the band's points, quads, CLUT rows and texture records (TIM, u, v, w, h), A then B */
	{ "FRIE", "pano_a_points", 0x801e4a44u, 28, 2, 2 },
	{ "FRIE", "pano_a_quad_idx", 0x801e4a7cu, 24, 1, 1 },
	{ "FRIE", "pano_a_quad_row", 0x801e4a95u, 6, 1, 2 },      /* the second byte of each pair */
	{ "FRIE", "pano_a_quad_rec", 0x801e4aa0u, 30, 2, 2 },
	{ "FRIE", "pano_b_points", 0x801e4adcu, 28, 2, 2 },
	{ "FRIE", "pano_b_quad_idx", 0x801e4b14u, 24, 1, 1 },
	{ "FRIE", "pano_b_quad_row", 0x801e4b2du, 6, 1, 2 },
	{ "FRIE", "pano_b_quad_rec", 0x801e4b38u, 30, 2, 2 },
	/* FRIE's clear colours as its setup writes them (0x801e4b74 / 78 / 7c, libgpu order: the low and high halfwords) */
	{ "FRIE", "clear_colours", 0x801e4b74u, 6, 2, 2 },
	/* KITY (per-frame 0x801e303c): the near band's points (also their texels), quads and CLUT rows, A then B */
	{ "KITY", "pano_na_points", 0x801e4bd4u, 12, 2, 2 },
	{ "KITY", "pano_na_quad_idx", 0x801e4becu, 8, 1, 1 },
	{ "KITY", "pano_na_quad_row", 0x801e4bf4u, 2, 1, 1 },
	{ "KITY", "pano_nb_points", 0x801e4bf8u, 20, 2, 2 },
	{ "KITY", "pano_nb_quad_idx", 0x801e4c20u, 16, 1, 1 },
	{ "KITY", "pano_nb_quad_row", 0x801e4c30u, 4, 1, 1 },
	/* ROBO (per-frame 0x801e4cfc): the tall band's points, quads and CLUT rows, A then B */
	{ "ROBO", "pano_a_points", 0x801e5d94u, 52, 2, 2 },
	{ "ROBO", "pano_a_quad_idx", 0x801e5dfcu, 40, 1, 1 },
	{ "ROBO", "pano_a_quad_row", 0x801e5e24u, 10, 1, 1 },
	{ "ROBO", "pano_b_points", 0x801e5e30u, 54, 2, 2 },
	{ "ROBO", "pano_b_quad_idx", 0x801e5e9cu, 40, 1, 1 },
	{ "ROBO", "pano_b_quad_row", 0x801e5ec4u, 10, 1, 1 },
	/* ROBO (the robots, 0x801e1e4c / f_801e3078 / f_801e4554, and the flash of 0x801e4cfc) */
	{ "ROBO", "walker_node", 0x801e5b6cu, 12, 1, 4 },        /* the stage node of robot k */
	{ "ROBO", "walker_row", 0x801e5b6eu, 12, 1, 4 },         /* its palette row */
	{ "ROBO", "walker_smoke_cell", 0x801e5b9cu, 64, 2, 2 },      /* 16 frames x (u, v, w, h) */
	{ "ROBO", "walker_cue", 0x801e5c1cu, 5, 2, 2 },              /* 0, 1 the bursts, 2..4 the steps */
	{ "ROBO", "walker_flash_bk", 0x801e5ed0u, 3, 1, 1 },         /* the special dancer's back colour target */
	{ "ROBO", "walker_flash_col", 0x801e5ed4u, 16, 2, 2 },       /* 4 x (r, g, b, pad): the other's column 2, the special's 0..2 */
};

int bust_extract_stage_tables(u8 const *dbi, size_t dbi_size, char const *code, bust_table_def *out, int max)
{
	if (!dbi || dbi_size < 0x10 || memcmp(dbi, "DBI_", 4) != 0) {
		return 0;
	}
	u8 const *const ovl = dbi + 0x10;
	size_t const n = dbi_size - 0x10;
	int count = 0;
	for (size_t i = 0; i < sizeof SITES / sizeof SITES[0]; i++) {
		if (count >= max) {
			break;
		}
		if (strcmp(SITES[i].code, code) != 0 || SITES[i].count > BUST_CONTENT_TABLE_MAX) {
			continue;
		}
		bust_table_def *const t = &out[count++];
		memset(t, 0, sizeof *t);
		snprintf(t->name, sizeof t->name, "%s", SITES[i].name);
		t->count = SITES[i].count;
		for (int k = 0; k < t->count; k++) {
			u32 const off = bust_ra(SITES[i].addr + (u32)(k * SITES[i].stride)) - BUST_OVL_STAGE_LOAD;
			u16 v = off < n ? ovl[off] : 0;
			if (SITES[i].elem == 2 && off + 1 < n) {
				v |= (u16)(ovl[off + 1] << 8);
			}
			t->v16[k] = v;
			t->v8[k] = (u8)v;
		}
	}
	return count;
}
