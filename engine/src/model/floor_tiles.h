/* floor_tiles.h — the stage floor's tiles, from the per-stage tables (floor_tables.h).
 *
 * The floor is not a generic square grid of 64x64 windows under a neutral colour. The real packets (HIRO frame 963, the
 * FRIE battle RAM) show per-tile UV windows of any size and orientation (HIRO's every tile (192, 126)..(255, 189); 32x32
 * windows on HAM, KERY, GAS, KAPO; flipped and turned windows on PINK and ROBO), non-square grids (STRI 12 x 20, KITY
 * 18 x 16 with skipped corners), and a colour (HIRO 0xc0c0c0, FRIE the NCDS of the stage light). The tables are the
 * overlay's own setup, read back by the emulator. */
#ifndef BUST_MODEL_FLOOR_TILES_H
#define BUST_MODEL_FLOOR_TILES_H

#include <stdbool.h>

#include "floor_tables.h"
#include "light.h"

/* The floor table for a stage code, or NULL when the stage has none. */
bust_floor_table const *bust_floor_tiles_for(char const *code);

/* One tile as the overlay's POLY_FT4: the world corners (y = 0) and their (u, v) in the packet's order xy0..xy3, and
 * the CLUT row. */
typedef struct {
	s32 x[4], z[4];
	u8 u[4], v[4];
	int clut_row;
	int bin;   /* the tile's word: OT bin 4095 - bin */
} bust_floor_quad;

/* Tile `k` (row * cols + col). `rows` (a per-tile CLUT row map, row-major as the table, or NULL) replaces the table's
 * rows (HIRO's disco floor, scripts/stages/pattern_floor.lua); otherwise `row_offset` is added to them (PINK's every-64-frames
 * ten-row swap). False for a tile the overlay does not draw. */
bool bust_floor_quad_at(bust_floor_table const *t, int k, u8 const *rows, int row_offset, bust_floor_quad *q);

/* The tiles' colour: the constant, or NCDS of the normal and base colour under light `l` (its `dir` as the light
 * matrix, `lcm`, `bk`; no depth cue, as the real frames show). With `l` NULL an NCDS stage takes its base colour. */
void bust_floor_colour(bust_floor_table const *t, bust_light const *l, u8 rgb[3]);

#endif
