/* extract_dancer.h — what a dancer's overlay computes: its hand swaps, its node map and its shadow list (extract_dancer.c). */
#ifndef BUST_SCRIPT_EXTRACT_DANCER_H
#define BUST_SCRIPT_EXTRACT_DANCER_H

#include "../script/content.h"

/* `exe` the PS-X EXE file, `dfs` the dancer's P_<code>A1.DFS (its DBI_ entry is the overlay), `id` the dancer id; fills
 * out[] (up to `max`) and returns the count, or -1 when the overlay or its hook is missing. */
int bust_extract_hands(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, bust_hand_def *out, int max);

/* The shadow-list writes the same hook makes (each command run over a 0xff-filled list); returns the count or -1. */
int bust_extract_shadow_writes(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, bust_shadow_write *out,
	int max);

/* The 30-byte node map (WorkCel node -> clip node group, -1 = not clip-driven) the overlay's init function writes;
 * false when the overlay or its function is missing. */
bool bust_extract_node_map(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, s8 out[30]);

/* The attack effect's art (game/attack.c), for the dancers with a port: the texture file's entry of the effect texture
 * (after the player table 0x800591fc and the overlay, the dancer's own table 0x80057eac[id] at the positions 0x8005937c),
 * the overlay's frame table and the texture's page origin; false for the others. */
bool bust_extract_attack(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, int *tex_entry,
	u8 uv[14][2], u8 origin[2], s16 vec[2][3], u8 rows[4], s16 tab[14], s16 cells[16][4], s16 points[4][3]);

/* The eye blink's VRAM copies: the overlay's char_event_a for commands 0x65..0x6a, run with the own table's descriptor
 * records filled as the loader fills them for player 1 (the positions 0x8005937c), its MoveImage calls mapped back to
 * the own TIMs. Returns the count (0 without a blink), -1 when it cannot run. */
/* The node map an overlay function other than the dancer's init leaves (the companion inits); false when the dancer has none. */
bool bust_extract_companion_node_map(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, s8 out[30]);

/* The rig (content.h bust_rig_node): the node directory `dir` (the model file's entry 0) linked into a blank CharStruct as
 * dancer_nodes does, the overlay's init, the loader's cut of the second root's first-child chain (dancer_build 0x80039524),
 * the post-build; then each of the `ncmd` hand commands from that state, their changes as writes. Returns the node count
 * (0 when it cannot run). */
int bust_extract_rig(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, u8 const *dir, size_t dir_size,
	u32 const *cmds, int ncmd, bust_rig_node *base, bust_rig_write *writes, int max_writes, int *nwrites);

int bust_extract_blinks(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, int variant, bust_blink_copy *out,
	int max);
/* The palette rows a dancer's per-frame copies over others at the round's start ({own TIM, source row, target row}). */
int bust_extract_palette_copies(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, u8 out[][3], int max);

/* The shadow pieces' body nodes the same init and then the post-build hook (0x80057f8c) leave at CharStruct + 0x36d2
 * (`*count` entries, over a 0xff fill), and the head node ids they leave at +0x36f2 / +0x36f3. */
bool bust_extract_shadow_nodes(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id,
	u8 out[BUST_SHADOW_PIECES], int *count, u8 head[2]);

#endif
