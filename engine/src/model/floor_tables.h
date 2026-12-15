/* floor_tables.h — every stage's procedural floor, as its overlay builds it: content computed by the content extractor
 * from ST_<CODE>.DFS entry 0 through the overlay interpreter (extract/extract_floor.c; floor_tiles.h reads it).
 *
 * The overlay's setup fills a double-buffered grid of POLY_FT4 tiles on the plane y = 0; its frame pass projects the
 * corners (the view matrix 0x80061410, H 384), culls, and writes the colour. Per stage:
 *   - the grid: `cols` along x from `x0`, `rows` along z from `z0`, square tiles of `step` world units;
 *   - per tile (row-major, index row * cols + col): its four (u, v) on the TIM's page, at the corners
 *     (x0, z0) (x1, z0) (x0, z1) (x1, z1) — x0 / z0 the tile's smaller x / z — and its CLUT row in the TIM, or
 *     BUST_FLOOR_SKIP for a tile the frame pass never draws (KITY's cut corners);
 *   - one TIM (index in the stage's TIM list) for every tile;
 *   - the colour: BUST_FLOOR_RGB writes `rgb` once at setup (HIRO 0xc0c0c0, PINK 0x808080); BUST_FLOOR_NCDS writes
 *     the GTE's NCDS of `normal` and base colour `rgb` every frame, under the stage context's light (the EXE sets
 *     LCM = stage + 0x40 and BK = stage + 0x60 before the frame fn, which sets LLM = *0x800693c0). The packet is
 *     flat (FT4): one colour per tile.
 * The packets' corner order is xy0 = (x0, z1), xy1 = (x1, z1), xy2 = (x0, z0), xy3 = (x1, z0).
 *
 * Checked against real frames (tests/test_floor.c): HIRO (frame 963, 92 tiles drawn), FRIE (the battle RAM, 224 tiles)
 * and ROBO (139 tiles), every packet's UVs, CLUT row, colour and screen corners; and ROBO's whole table, its 361 tiles'
 * UVs and CLUT rows, against the setup's packets of both draw buffers. */
#ifndef BUST_MODEL_FLOOR_TABLES_H
#define BUST_MODEL_FLOOR_TABLES_H

#include "../util/bust_a_groove.h"

enum {
	BUST_FLOOR_TABLES = 12,
	BUST_FLOOR_SKIP = 0xff,
};

enum { BUST_FLOOR_RGB, BUST_FLOOR_NCDS };

typedef struct {
	char const *code;
	s16 x0, z0, step;
	u8 cols, rows;
	s8 tim;             /* the stage TIM; -1 - k a custom stage's image k */
	bool eye_above;     /* drawn only while the camera's eye is not below the floor (the overlay's gate) */
	u8 colour;          /* BUST_FLOOR_RGB / BUST_FLOOR_NCDS */
	u8 rgb[3];          /* the constant colour, or NCDS's base colour */
	s16 normal[3];      /* NCDS's normal (4096 = 1.0) */
	u8 const *uv;       /* cols * rows * 8: (u, v) at the four corners */
	u8 const *clut_rows;   /* cols * rows */
	u8 const *bins;        /* per tile, its word +0x1e: the overlay links it at OT bin 4095 - bin */
} bust_floor_table;


#endif
