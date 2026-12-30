/* extract.c — see extract.h. */
#include "extract.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../app/art_font.h"
#include "../app/paths.h"
#include "../emu/overlay.h"
#include "../format/formats.h"
#include "../format/lang.h"
#include "../format/xa.h"
#include "../game/exe.h"
#include "../game/region.h"
#include "../game/roster.h"
#include "../model/model.h"
#include "../script/bdat.h"
#include "../script/content.h"
#include "../script/rules.h"
#include "extract_dancer.h"
#include "extract_floor.h"
#include "extract_lights.h"
#include "extract_tables.h"
#include "extract_ui.h"

/* The EXE's tables the content is read from (PAL addresses; bust_exe translates them for the other editions). */
#define ADDR_CHART_TABLE  0x80051530u   /* u32[24]: the chart streams */
#define ADDR_STAGE_FILES  0x80059a50u   /* u32[12 x languages]: the stage file names, English first */
#define ADDR_CHAR_SCALE   0x80055950u   /* u8[14]: the model scale by dancer id */
#define ADDR_ANNOUNCE     0x80059bd0u   /* u16[14][2]: the announcer's name cues by dancer id */
#define ADDR_CLIP_CMD     0x80055884u   /* u8[36]: command move -> clip */
#define ADDR_XA_SECONDS   0x80059c40u   /* u32[edition xa_songs]: each song's length in seconds (.claude/docs/formats/Audio.md) */
#define ADDR_CLIP_ALT     0x800558a8u   /* u8[15][4] */
#define ADDR_CLIP_SOLO    0x800558e4u   /* u8[9] */
#define ADDR_CLIP_STATE   0x800558f0u   /* u8[80] */
#define ADDR_CLIP_PAIR_A  0x80055940u   /* u8[8] */
#define ADDR_CLIP_PAIR_B  0x80055948u   /* u8[8] */
/* u32[14] file-name tables by [costume][side] (English) */
static u32 const ADDR_CHAR_TEXTURE[2][2] = { { 0x80059510u, 0x80059548u }, { 0x80059580u, 0x800595b8u } };
static u32 const ADDR_CHAR_MESH[2][2] = { { 0x80059970u, 0x800599a8u }, { 0x800599e0u, 0x80059a18u } };

static void read_chart(bust_exe const *const e, int i, bust_chart_def *c)
{
	memset(c, 0, sizeof *c);
	u32 const p = bust_exe_ptr(e, ADDR_CHART_TABLE + 4u * (u32)i);
	if (!bust_exe_has(e, p, 8)) {
		return;
	}
	c->start_tick = bust_exe_s16(e, p);
	c->total_ticks = bust_exe_s16(e, p + 2);
	c->beats = bust_exe_s16(e, p + 4);
	c->packed = bust_exe_s16(e, p + 6);
	for (u32 a = p + 8; c->code_count < BUST_CONTENT_CHART_CODES && bust_exe_has(e, a, 2); a += 2) {
		u16 const code = bust_exe_u16(e, a);
		if (code == 0xffff) {
			break;
		}
		c->codes[c->code_count++] = code;
	}
}

static void lower(char const *const in, char *const out, size_t const n)
{
	size_t i = 0;
	for (; in[i] && i + 1 < n; i++) {
		out[i] = (char)(in[i] >= 'A' && in[i] <= 'Z' ? in[i] - 'A' + 'a' : in[i]);
	}
	out[i] = 0;
}

/* "PLAYER1E\\P_HAM_A1.DFS" -> "PLAYER1E/P_HAM_A1.DFS" and the code "HAM" */
static bool char_file(bust_exe const *const e, u32 const table, int id, char *const file, size_t const n, char *const code)
{
	bust_exe_string(e, bust_exe_ptr(e, table + 4u * (u32)id), file, n);
	for (char *q = file; *q; q++) {
		if (*q == '\\') {
			*q = '/';
		}
	}
	char const *const p = strstr(file, "P_");
	if (!p || strlen(p) < 8) {
		return false;
	}
	if (code) {
		int k = 0;
		for (; k < 4 && p[2 + k] != '_' && p[2 + k]; k++) {
			code[k] = p[2 + k];
		}
		code[k] = 0;   /* four letters, or three and the pad: P_HEATA1, P_HAM_A1 */
	}
	return true;
}

/* An extraction step that cannot go on: where, for the log (the steps above it fail quietly otherwise). */
static bool extract_stop(int const line)
{
	bust_warnf("content: the extraction stopped at extract.c:%d\n", line);
	return false;
}

static bool extract_characters(bust_assets *assets, bust_exe const *e, char const *dir)
{
	size_t exe_size = 0;
	u8 const *exe_raw = bust_exe_file(assets, &exe_size);
	char path[1024];
	snprintf(path, sizeof path, "%s/dancers", dir);
	if (!bust_make_dirs(path)) {
		return extract_stop(__LINE__);
	}
	char codes[BUST_EXE_DANCERS][8];
	bust_data rules;
	bool const have_rules = bust_data_load(&rules, e);
	if (!have_rules) {
		bust_errorf("content: the EXE's rule tables cannot be read (the content has no rules)\n");
	}
	for (int id = 0; id < BUST_EXE_DANCERS; id++) {
		bust_region_set_slot(id);
		char tex[2][2][32], mesh[2][2][32];
		for (int c = 0; c < 2; c++) {
			for (int sd = 0; sd < 2; sd++) {
				if (!char_file(e, ADDR_CHAR_TEXTURE[c][sd], id, tex[c][sd], sizeof tex[c][sd], c == 0 && sd == 0 ? codes[id] : NULL)) {
					return extract_stop(__LINE__);
				}
				if (!char_file(e, ADDR_CHAR_MESH[c][sd], id, mesh[c][sd], sizeof mesh[c][sd], NULL)) {
					return extract_stop(__LINE__);
				}
			}
		}
		char low[8];
		lower(codes[id], low, sizeof low);
		snprintf(path, sizeof path, "%s/dancers/%s.bdat", dir, low);
		FILE *const f = fopen(path, "w");
		if (!f) {
			return extract_stop(__LINE__);
		}
		fprintf(f, "# Generated from the disc's EXE by bust_content_extract: game data, never commit.\n\n[dancer]\n");
		fprintf(f, "id = %d\ncode = %s\nscale = %d\n", id, codes[id], bust_exe_u8(e, ADDR_CHAR_SCALE + (u32)id));
		if (have_rules && rules.name[id][0] && !strchr(rules.name[id], '"')) {
			fprintf(f, "name = \"%s\"   # the EXE's name table (0x80054d98)\n", rules.name[id]);
		}
		fprintf(f, "announce = 0x%x 0x%x   # the loading page's name cues (as player 1, as player 2)\n",
			bust_exe_u16(e, ADDR_ANNOUNCE + 4u * (u32)id), bust_exe_u16(e, ADDR_ANNOUNCE + 4u * (u32)id + 2));
		/* the hand swaps, by running the overlay's char_event_a hook (in player 1's texture file) */
		bust_hand_def hands[BUST_CONTENT_HAND_SWAPS];
		size_t dfs_size = 0;
		u8 const *dfs = bust_assets_file(assets, tex[0][0], &dfs_size);
		int const nh = exe_raw && dfs ? bust_extract_hands(exe_raw, exe_size, dfs, dfs_size, id, hands, BUST_CONTENT_HAND_SWAPS) : -1;
		{
			/* the voice banks: the texture file's SEDT entries, in file order (the same in all four of a dancer's files) */
			bust_archive const *ar = bust_assets_archive(assets, tex[0][0]);
			fprintf(f, "voices =");
			int nv = 0;
			u32 const nk = ar ? bust_archive_count(ar) : 0;
			for (u32 k = 0; k < nk; k++) {
				if (nv >= 4) {
					break;
				}
				if (bust_archive_kind(ar, k) == BUST_ENTRY_SOUNDS) {
					fprintf(f, " %u", k); nv++;
				}
			}
			fprintf(f, "   # the voice banks (SEDT entries of the texture file)\n");
		}
		s8 map[30];
		if (exe_raw && dfs && bust_extract_node_map(exe_raw, exe_size, dfs, dfs_size, id, map)) {
			fprintf(f, "node_map =");   /* WorkCel node -> clip node group, -1 = not clip-driven */
			for (int k = 0; k < 30; k++) {
				fprintf(f, " %d", map[k]);
			}
			fprintf(f, "   # WorkCel node -> clip node group, -1 not clip-driven\n");
		}
		if (exe_raw && dfs && bust_extract_companion_node_map(exe_raw, exe_size, dfs, dfs_size, id, map)) {
			fprintf(f, "companion_node_map =");
			for (int k = 0; k < 30; k++) {
				fprintf(f, " %d", map[k]);
			}
			fprintf(f, "   # the companion's, by its own init\n");
		}
		u8 shadow[BUST_SHADOW_PIECES];
		int nshadow = 0;
		u8 head[2] = { 0, 0 };
		if (exe_raw && dfs && bust_extract_shadow_nodes(exe_raw, exe_size, dfs, dfs_size, id, shadow, &nshadow, head)) {
			fprintf(f, "head_nodes = %d %d   # CharStruct + 0x36f2 / 0x36f3 after the init\n", head[0], head[1]);
			fprintf(f, "shadow_nodes =");   /* the body node of each shadow piece, after the init and the post-build hook */
			for (int k = 0; k < nshadow; k++) {
				fprintf(f, " %d", shadow[k]);
			}
			fprintf(f, "   # each shadow piece's body node\n");
		}
		bust_blink_copy bl[BUST_CONTENT_BLINKS], blb[BUST_CONTENT_BLINKS];
		int const nb = exe_raw && dfs ? bust_extract_blinks(exe_raw, exe_size, dfs, dfs_size, id, 0, bl, BUST_CONTENT_BLINKS) : -1;
		int const nbb = nb > 0 ? bust_extract_blinks(exe_raw, exe_size, dfs, dfs_size, id, 1, blb, BUST_CONTENT_BLINKS) : 0;
		if (nb > 0) {
			fprintf(f, "blink_b = %d   # the blink runs in costume B too (CharStruct + 4)\n", nbb > 0);
		}
		static char const *const cname[2] = { "A", "B" };
		fprintf(f, "\n[costumes: costume player texture mesh]\n");
		for (int c = 0; c < 2; c++) {
			for (int sd = 0; sd < 2; sd++) {
				fprintf(f, "%s %d \"%s\" \"%s\"\n", cname[c], sd + 1, tex[c][sd], mesh[c][sd]);
			}
		}
		/* anim_tick's per-dancer tests on the clip sound events (0x80031cf0): dancer 3's 0x1302 plays when rand() & 3 is 0 */
		if (id == 3) {
			fprintf(f, "\n[cue_chance: cue one_in]   # clip sound cues played one time in n\n0x1302 4\n");
		}
		if (nh > 0) {
			fprintf(f, "\n[hand_swaps: command body_node replacement]   # the node that replaces the body node's first child\n");
			for (int k = 0; k < nh; k++) {
				fprintf(f, "0x%x %d %d\n", hands[k].cmd, hands[k].parent, hands[k].child);
			}
		}
		{
			/* the rig: the hand commands the clips issue, the clip start's 1 and 4, the release of a carried companion */
			bust_archive *mar = bust_assets_archive(assets, mesh[0][0]);
			size_t dsz = 0, asz = 0;
			u8 const *clip_dir = mar ? bust_archive_raw(mar, 0, &dsz) : NULL, *adata = mar ? bust_archive_raw(mar, 1, &asz) : NULL;
			static u32 cmds[256];
			int nc = 0;
			u32 const fixed[] = { 1, 4, 0x10001 };
			for (int k = 0; k < 3; k++) {
				cmds[nc++] = fixed[k];
			}
			bust_anim an;
			memset(&an, 0, sizeof an);
			if (adata && bust_anim_load(&an, adata, asz)) {
				for (int ci = 0; ci < an.clip_count; ci++) {
					for (int ev = 0; ev < an.clips[ci].nevents; ev++) {
						if (an.clips[ci].events[ev].type != 1) {
							continue;
						}
						u32 const v = an.clips[ci].events[ev].arg;
						bool seen = false;
						for (int k = 0; k < nc; k++) {
							seen = seen || cmds[k] == v;
						}
						if (!seen && nc < 256) {
							cmds[nc++] = v;
						}
					}
				}
				bust_anim_free(&an);
			}
			static bust_rig_node rig[BUST_RIG_NODES];
			static bust_rig_write rw[BUST_RIG_WRITES];
			int nw = 0;
			int nn = exe_raw && dfs && clip_dir ? bust_extract_rig(exe_raw, exe_size, dfs, dfs_size, id, clip_dir, dsz, cmds, nc, rig, rw, BUST_RIG_WRITES, &nw) : 0;
			if (nn > 0) {
				fprintf(f, "\n[rig: node first_child next_sibling matrix_from rest_from]   # after the loader and the post-build\n");
				for (int k = 0; k < nn; k++) {
					fprintf(f, "%d %d %d %d %d\n", k, rig[k].child, rig[k].sibling, rig[k].mat, rig[k].rest);
				}
				fprintf(f, "\n[rig_writes: command node field value]   # field 0 child, 1 sibling, 2 matrix, 3 rest; value a node or -1\n");
				for (int k = 0; k < nw; k++) {
					fprintf(f, "0x%x %d %d %d\n", rw[k].cmd, rw[k].node, rw[k].field, rw[k].value);
				}
			}
		}
		{
			int te = -1;
			u8 auv[14][2], aor[2], arows[4];
			s16 avec[2][3], atab[14], acells[16][4], apoints[4][3];
			if (exe_raw && dfs && bust_extract_attack(exe_raw, exe_size, dfs, dfs_size, id, &te, auv, aor, avec, arows, atab, acells, apoints)) {
				fprintf(f, "\n[attack]   # the attack effect's art\ntexture = %d   # its texture entry, -1 the shared effects sheet\nframes =", te);
				for (int k = 0; k < 14; k++) {
					fprintf(f, " %d %d", auv[k][0], auv[k][1]);
				}
				fprintf(f, "   # 14 frames' u v\norigin = %d %d   # the page origin\n", aor[0], aor[1]);
				fprintf(f, "vectors = %d %d %d %d %d %d   # two node offsets x y z\n", avec[0][0], avec[0][1], avec[0][2], avec[1][0], avec[1][1], avec[1][2]);
				fprintf(f, "rows = %d %d %d %d\ntable =", arows[0], arows[1], arows[2], arows[3]);
				for (int k = 0; k < 14; k++) {
					fprintf(f, " %d", atab[k]);
				}
				fprintf(f, "\ncells =");
				for (int k = 0; k < 64; k++) {
					fprintf(f, " %d", acells[k / 4][k % 4]);
				}
				fprintf(f, "   # 16 cells' u v w h\npoints =");
				for (int k = 0; k < 12; k++) {
					fprintf(f, " %d", apoints[k / 3][k % 3]);
				}
				fprintf(f, "   # 4 offsets x y z\n");
			}
		}
		{
			u8 pc[4][3];
			int const np = exe_raw && dfs ? bust_extract_palette_copies(exe_raw, exe_size, dfs, dfs_size, id, pc, 4) : 0;
			if (np > 0) {
				fprintf(f, "\n[palette_copies: own_tim source_row target_row]   # at the round's start\n");
				for (int k = 0; k < np; k++) {
					fprintf(f, "%d %d %d\n", pc[k][0], pc[k][1], pc[k][2]);
				}
			}
			if (nb > 0) {
				fprintf(f, "\n[blinks: command source_tim x y w h target_tim tx ty]   # texels of the own TIMs\n");
				for (int k = 0; k < nb; k++) {
					fprintf(f, "0x%x %d %d %d %d %d %d %d %d\n", bl[k].cmd, bl[k].src_tim, bl[k].sx, bl[k].sy, bl[k].w, bl[k].h,
						bl[k].dst_tim, bl[k].dx, bl[k].dy);
				}
			}
		}
		bust_shadow_write sw[BUST_CONTENT_HAND_SWAPS];
		int const nsw = exe_raw && dfs ? bust_extract_shadow_writes(exe_raw, exe_size, dfs, dfs_size, id, sw, BUST_CONTENT_HAND_SWAPS) : -1;
		if (nsw > 0) {
			fprintf(f, "\n[shadow_writes: command piece node]   # a shadow piece's new body node\n");
			for (int k = 0; k < nsw; k++) {
				fprintf(f, "0x%x %d %d\n", sw[k].cmd, sw[k].piece, sw[k].node);
			}
		}
		if (have_rules) {
			bust_rules_extract_dancer(f, &rules, id);
		}
		if (fclose(f) != 0) {
			return extract_stop(__LINE__);
		}
	}
	if (have_rules && !bust_rules_extract(e, &rules, dir, (char const (*)[8])codes, BUST_EXE_DANCERS)) {
		return extract_stop(__LINE__);
	}
	bust_data_free(&rules);
	snprintf(path, sizeof path, "%s/dancers/dancers.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		return extract_stop(__LINE__);
	}
	fprintf(f, "# Generated by bust_content_extract: the dancers in id order (each is dancers/<code>.bdat).\n\n[dancers: id code]\n");
	for (int id = 0; id < BUST_EXE_DANCERS; id++) {
		fprintf(f, "%d %s\n", id, codes[id]);
	}
	return fclose(f) == 0;
}

static void write_bytes_key(FILE *const f, char const *const name, bust_exe const *const e, u32 const addr, int const n, char const *const note)
{
	fprintf(f, "%s =", name);
	for (int i = 0; i < n; i++) {
		fprintf(f, " %d", bust_exe_u8(e, addr + (u32)i));
	}
	fprintf(f, "%s%s\n", note[0] ? "   # " : "", note);
}

static bool extract_moves(bust_exe const *const e, char const *const dir)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/moves.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		return extract_stop(__LINE__);
	}
	fprintf(f, "# Generated from the disc's EXE by bust_content_extract: game data, never commit.\n");
	fprintf(f, "# The move id -> clip tables (dancer_cmd 0x80030160), the same for every dancer.\n\n[moves]\n");
	write_bytes_key(f, "commands", e, ADDR_CLIP_CMD, 36, "");
	write_bytes_key(f, "solos", e, ADDR_CLIP_SOLO, 9, "");
	write_bytes_key(f, "states", e, ADDR_CLIP_STATE, 80, "");
	write_bytes_key(f, "pairs_first", e, ADDR_CLIP_PAIR_A, 8, "");
	write_bytes_key(f, "pairs_second", e, ADDR_CLIP_PAIR_B, 8, "");
	fprintf(f, "\n[alternates: base alt cond0 cond1]   # alt plays when the current clip is cond0 or cond1\n");
	for (u32 r = 0; r < 15; r++) {
		fprintf(f, "%d %d %d %d\n", bust_exe_u8(e, ADDR_CLIP_ALT + 4 * r), bust_exe_u8(e, ADDR_CLIP_ALT + 4 * r + 1),
			bust_exe_u8(e, ADDR_CLIP_ALT + 4 * r + 2), bust_exe_u8(e, ADDR_CLIP_ALT + 4 * r + 3));
	}
	return fclose(f) == 0;
}


/* A .bdat string. The grammar has no escapes: a text with a quote or a control character cannot be written, and the
 * caller gives the extraction up. */
static bool bd_str(FILE *const f, char const *const v)
{
	for (unsigned char const *q = (unsigned char const *)v; *q; q++) {
		if (*q == '"' || *q < 0x20) {
			return false;
		}
	}
	fprintf(f, "\"%s\"", v);
	return true;
}

static void bd_row(FILE *const f, int const *const v, int const n)
{
	for (int i = 0; i < n; i++) {
		fprintf(f, "%s%d", i ? " " : "", v[i]);
	}
	fprintf(f, "\n");
}

static void bd_key(FILE *const f, char const *const key, int const *const v, int const n)
{
	fprintf(f, "%s = ", key);
	bd_row(f, v, n);
}

static void bd_opt_prim(FILE *const f, bust_opt_prim const *const p)
{
	int const v[11] = { p->x, p->y, p->w, p->h, p->u0, p->v0, p->u1, p->v1, p->mat, p->row, p->tmat };
	bd_row(f, v, 11);
}

static void bd_opt_states(FILE *const f, char const *const name, bust_opt_state const *const st, int const n)
{
	fprintf(f, "\n[%s: first_prim prims first_text texts]   # by state\n", name);
	for (int i = 0; i < n; i++) {
		int const v[4] = { st[i].pfirst, st[i].pn, st[i].tfirst, st[i].tn };
		bd_row(f, v, 4);
	}
}

static bool bd_opt_texts(FILE *const f, char const *const name, bust_opt_text const *t, int n)
{
	bool ok = true;
	fprintf(f, "\n[%s: x y text font palette]\n", name);
	for (int i = 0; i < n; i++) {
		fprintf(f, "%d %d ", t[i].x, t[i].y);
		ok = bd_str(f, t[i].s) && ok;
		fprintf(f, " %d %d\n", t[i].font, t[i].pal);
	}
	return ok;
}

/* The extracted UI definition `u` written as dir/frontend.bdat. */
static bool write_ui(bust_ui_def const *const u, char const *const dir)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/frontend.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		return false;
	}
	bool ok = true;
	fprintf(f, "# Generated from the disc's EXE and BIN1 overlays by bust_content_extract: game data, never commit.\n");
	fprintf(f, "\n[fonts: cell face_u face_v face_row]   # the four UI fonts\n");
	for (int k = 0; k < 4; k++) {
		fprintf(f, "%d %d %d %d\n", u->font_cell[k], u->font_face[k][0], u->font_face[k][1], u->font_face[k][2]);
	}
	fprintf(f, "\n[font_glyphs: font u v w]   # each font's glyphs from 0x20\n");
	for (int k = 0; k < 4; k++) {
		for (int c = 0; c < BUST_FONT_GLYPHS; c++) {
			fprintf(f, "%d %d %d %d\n", k, u->font_glyph[k][c][0], u->font_glyph[k][c][1], u->font_glyph[k][c][2]);
		}
	}
	fprintf(f, "\n[credit_glyphs: u v w h]   # from 0x20\n");
	for (int c = 0; c < 96; c++) {
		fprintf(f, "%d %d %d %d\n", u->credit_glyph[c][0], u->credit_glyph[c][1], u->credit_glyph[c][2], u->credit_glyph[c][3]);
	}
	fprintf(f, "\n[credit_emblem_offsets: dx dy]   # of the extra codes 0xb1..0xdd\n");
	for (int c = 0; c < 45; c++) {
		fprintf(f, "%d %d\n", u->credit_emblem_off[c][0], u->credit_emblem_off[c][1]);
	}
	fprintf(f, "\n[view]\n");
	{
		int pre[8], cam[10];
		for (int i = 0; i < 8; i++) {
			pre[i] = u->view_preset_base[i];
		}
		for (int i = 0; i < 10; i++) {
			cam[i] = u->view_cam_pos[i];
		}
		bd_key(f, "presets", pre, 8);
		bd_key(f, "camera", cam, 10);
		fprintf(f, "x_label = %d\nx_display = %d\nx_cross = %d\nx_onoff = %d\nx_onoff_free = %d\n", u->view_x_label, u->view_x_display, u->view_x_cross,
			u->view_x_onoff, u->view_x_onoff_free);
	}
	fprintf(f, "\n[view_labels]\n");
	for (int i = 0; i < BUST_VIEW_LABELS; i++) {
		fprintf(f, "%s = ", bust_view_label_key(i));
		ok = bd_str(f, u->view_label[i]) && ok;
		fprintf(f, "\n");
	}
	fprintf(f, "\n[view_moves: name move beats]   # beats 0: natural speed\n");
	for (int i = 0; i < BUST_VIEW_MOVES; i++) {
		ok = bd_str(f, u->view_move_name[i]) && ok;
		fprintf(f, " %d %d\n", u->view_move_id[i], u->view_move_beats[i]);
	}
	if (u->opt_available) {
		int xa[12];
		for (int t = 0; t < 12; t++) {
			xa[t] = u->opt_test_xa[t];
		}
		fprintf(f, "\n[options]\n");
		bd_key(f, "test_xa", xa, 12);   /* the test track's XA channel by label */
		fprintf(f, "\n[option_prims: x y w h u0 v0 u1 v1 material row text_material]   # u1 v1 exclusive\n");
		for (int i = 0; i < u->opt_prim_count; i++) {
			bd_opt_prim(f, &u->opt_prims[i]);
		}
		ok = bd_opt_texts(f, "option_texts", u->opt_texts, u->opt_text_count) && ok;
		bd_opt_states(f, "option_page0", u->opt_page0, 4);
		bd_opt_states(f, "option_page1", u->opt_page1, 32);
		bd_opt_states(f, "option_page2", u->opt_page2, 18);
		fprintf(f, "\n[option_tests: track x y w h u0 v0 u1 v1 material row text_material]   # the test-music label's sprites\n");
		for (int t = 0; t < 12; t++) {
			for (int k = 0; k < u->opt_test_count[t]; k++) {
				fprintf(f, "%d ", t); bd_opt_prim(f, &u->opt_tests[t][k]);
			}
		}
		ok = bd_opt_texts(f, "option_sfx", u->opt_sfx, BUST_OPT_SFX) && ok;   /* the SE TEST's name by value */
	}
	if (fclose(f) != 0) {
		return false;
	}
	if (!ok) {
		bust_errorf("content: a frontend text holds a quote or a control character and cannot be written\n");
	}
	return ok;
}

/* frontend.bdat: the frontend's fonts, the Dance View's tables and the option screen's pages (extract_ui.c). */
static bool extract_ui(bust_assets *assets, char const *const dir)
{
	/* the option pages' tables at their limits (0.7 MB): the extraction's alone */
	bust_ui_def *const u = bust_calloc(1, sizeof *u);
	if (u) {
		u->opt_prims = bust_calloc(BUST_OPT_PRIMS, sizeof *u->opt_prims);
		u->opt_texts = bust_calloc(BUST_OPT_TEXTS, sizeof *u->opt_texts);
	}
	bool const ok = u && u->opt_prims && u->opt_texts && bust_extract_ui(assets, u) && write_ui(u, dir);
	if (u) {
		bust_free(u->opt_prims); bust_free(u->opt_texts);
	}
	bust_free(u);
	return ok;
}

int bust_content_read_songs(bust_exe const *const e, bust_xa_song *const out, int const max)
{
	int n = bust_edition_get()->xa_songs;
	if (n > max) {
		n = max;
	}
	u8 const *t = bust_exe_bytes(e, ADDR_XA_SECONDS, 4u * (u32)n);   /* one block: JA's 32 words outrun PAL's 40's map */
	if (!t) {
		return -1;
	}
	for (int i = 0; i < n; i++) {
		u32 sec = rd32(t + 4 * i);
		out[i] = (bust_xa_song){ (u8)(i / 8), (u8)(i % 8), (u16)(sec > 0xffff ? 0xffff : sec) };
	}
	return n;
}

/* music.bdat: the XA song table (song i: file i / 8, channel i % 8, seconds), from the edition's EXE. */
static bool extract_music(bust_exe const *e, char const *const dir)
{
	bust_xa_song songs[BUST_XA_SONGS];
	int const n = bust_content_read_songs(e, songs, BUST_XA_SONGS);
	if (n < 0) {
		return extract_stop(__LINE__);
	}
	char path[1024];
	snprintf(path, sizeof path, "%s/music.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		return extract_stop(__LINE__);
	}
	fprintf(f, "# Generated from the disc's EXE by bust_content_extract: game data, never commit.\n");
	fprintf(f, "# The XA song table (0x80059c40): the DANCEXA file, its interleave channel and the song's length in seconds.\n\n");
	fprintf(f, "[songs: song file channel seconds]\n");
	for (int i = 0; i < n; i++) {
		fprintf(f, "%d %d %d %d\n", i, songs[i].file, songs[i].channel, songs[i].duration);
	}
	return fclose(f) == 0;
}

/* ---- the disc descriptors' bytes ------------------------------------------------------------------------------- */

/* The overlay bytes a stage's disc descriptors read (CONTENT.md "Disc descriptors"): marked here as disc_params.c reads
 * them (each address through bust_ra into this edition's overlay), written as [disc_bytes] so that a round resolves them
 * without opening the overlay. */
typedef struct {
	u8 const *ovl;
	size_t size;
	u8 *mark;   /* a byte a byte of the overlay */
} disc_marks;

static void mark_at(disc_marks *m, u32 const addr, u32 const bytes)
{
	if (addr < BUST_OVL_STAGE_BASE) {
		return;
	}
	u32 const off = bust_ra(addr) - BUST_OVL_STAGE_LOAD;
	if ((size_t)off + bytes > m->size) {
		return;   /* out of the overlay: the round reports it */
	}
	memset(m->mark + off, 1, bytes);
}

static void mark_descriptor(disc_marks *m, char const *s, size_t n);

/* One positional argument: a number into *v, or a nested descriptor marked. */
static bool desc_arg(disc_marks *m, char const *a, size_t const n, s64 *const v)
{
	if (n && a[0] == '@') {
		mark_descriptor(m, a, n); return false;
	}
	char t[32];
	if (!n || n >= sizeof t) {
		return false;
	}
	memcpy(t, a, n);
	t[n] = 0;
	char *end;
	*v = strtoll(t, &end, 0);
	return *end == 0;
}

static void mark_descriptor(disc_marks *m, char const *const s, size_t const n)
{
	size_t open = 1;
	while (open < n && s[open] != '(') {
		open++;
	}
	if (open >= n || s[n - 1] != ')' || open - 1 >= 8) {
		return;
	}
	char kind[8] = "";
	memcpy(kind, s + 1, open - 1);
	kind[open - 1] = 0;
	s64 pos[4] = { 0, 0, 0, 0 }, stride = 0;
	bool have[4] = { false, false, false, false }, wide = false;
	int argi = 0;
	for (size_t a = open + 1; a < n - 1;) {
		size_t b = a;
		int depth = 0;
		while (b < n - 1 && (depth || s[b] != ',')) {
			depth += s[b] == '(' ? 1 : s[b] == ')' ? -1 : 0; b++;
		}
		char const *arg = s + a;
		size_t const an = b - a;
		char const *const eq = memchr(arg, '=', an);
		if (eq && arg[0] != '@') {
			s64 v;
			if ((size_t)(eq - arg) == 6 && !memcmp(arg, "stride", 6) && desc_arg(m, eq + 1, an - 7, &v)) {
				stride = v;
			}
		} else if (an == 4 && !memcmp(arg, "wide", 4)) {
			wide = true;
		} else if (an && !((arg[0] >= 'a' && arg[0] <= 'z') || (arg[0] >= 'A' && arg[0] <= 'Z')) && argi < 4) {
			have[argi] = desc_arg(m, arg, an, &pos[argi]);
			argi++;
		}
		a = b + 1;
	}
	if (!strcmp(kind, "seq") || !have[0]) {
		return;   /* a sequence reads only through its nested descriptors */
	}
	u32 const at = (u32)pos[0];
	if (!strcmp(kind, "imm") || !strcmp(kind, "node")) {
		mark_at(m, at, 4);
		if (wide) {
			mark_at(m, at + 4, 4);
		}
		return;
	}
	if (!strcmp(kind, "shamt")) {
		mark_at(m, at, 4); return;
	}
	u32 const size = kind[1] == '8' ? 1 : kind[1] == '1' ? 2 : 4;
	s64 const count = have[1] && pos[1] > 0 ? pos[1] : 1;
	if (!stride) {
		stride = size;
	}
	for (s64 i = 0; i < count && i < 0x10000; i++) {
		mark_at(m, at + (u32)(i * stride), size);
	}
}

/* Every descriptor of the engine's own file for stage `code` (data/stages/<code>.bdat) marked. */
static void mark_stage_descriptors(disc_marks *m, char const *code)
{
	char const *const eng = bust_content_engine_scripts();
	char low[8], path[1200], err[256], text[512];
	lower(code, low, sizeof low);
	snprintf(path, sizeof path, "%s/data/stages/%s.bdat", eng, low);
	bdat *const f = bdat_load(path, err, sizeof err);
	if (!f) {
		return;
	}
	for (int sec = 0; sec < bdat_sections(f); sec++) {
		for (int i = 0; i < bdat_keys(f, sec); i++) {
			for (int j = 0; j < bdat_key_count(f, sec, i); j++) {
				s64 num;
				if (bdat_key_value(f, sec, i, j, &num, text, sizeof text) == BDAT_WORD && text[0] == '@') {
					mark_descriptor(m, text, strlen(text));
				}
			}
		}
		for (int r = 0; r < bdat_rows(f, sec); r++) {
			for (int c = 0; c < bdat_columns(f, sec); c++) {
				s64 num;
				if (bdat_row_value(f, sec, r, c, &num, text, sizeof text) == BDAT_WORD && text[0] == '@') {
					mark_descriptor(m, text, strlen(text));
				}
			}
		}
	}
	bdat_free(f);
}

/* [disc_bytes: offset bytes]: the marked runs, at most 64 bytes a row, as their offset in the overlay and the bytes in hex. */
static void bd_disc_bytes(FILE *const f, u8 const *const ovl, size_t const size, char const *code)
{
	if (!ovl) {
		return;
	}
	u8 *const mark = calloc(size, 1);
	if (!mark) {
		return;
	}
	disc_marks m = { ovl, size, mark };
	mark_stage_descriptors(&m, code);
	bool head = false;
	for (size_t i = 0; i < size;) {
		if (!mark[i]) {
			i++; continue;
		}
		size_t e = i;
		while (e < size && mark[e] && e - i < 64) {
			e++;
		}
		if (!head) {
			fprintf(f, "\n[disc_bytes: offset bytes]   # the overlay bytes data/stages/%s's disc descriptors read\n", code);
			head = true;
		}
		fprintf(f, "0x%zx \"", i);
		for (size_t k = i; k < e; k++) {
			fprintf(f, "%02x", ovl[k]);
		}
		fprintf(f, "\"\n");
		i = e;
	}
	free(mark);
}

/* version.bdat: the version of a directory of content (the root, a language). */
static bool write_version(char const *const dir)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/version.bdat", dir);
	FILE *const vf = fopen(path, "w");
	if (!vf) {
		return false;
	}
	fprintf(vf, "# Generated by bust_content_extract.\n\n[content]\nversion = %d\n", BUST_CONTENT_VERSION);
	return fclose(vf) == 0;
}

/* The edition the content root was extracted from (edition.bdat beside version.bdat): a root read without the disc's boot
 * file (a pack, a root alone) keeps its edition, and a root never serves another edition's disc. */
static bool write_edition(char const *const dir)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/edition.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		return false;
	}
	bust_region const r = bust_region_get();
	fprintf(f, "# Generated by bust_content_extract: the edition this content was extracted from.\n\n[edition]\nregion = %s\nexe = %s\nhz = %d\ncontent_version = %d\n",
		bust_region_name(r), bust_region_exe_name(r), bust_region_hz(), BUST_CONTENT_VERSION);
	return fclose(f) == 0;
}

/* What differs by language: the frontend (its labels' windows of the language's sheets, the SE TEST names) and the menus'
 * fonts (cut from those sheets), in `dir`. */
bool bust_content_extract_language(bust_assets *assets, char const *const dir)
{
	/* no EXE, nothing to extract: checked before the directory is made, so that a path that is no disc gets no empty
	 * scripts/language-<letter> beside it */
	bust_exe exe;
	if (!bust_exe_open(&exe, assets) || !bust_make_dirs(dir)) {
		return extract_stop(__LINE__);
	}
	if (!extract_ui(assets, dir)) {
		bust_errorf("content: the frontend cannot be extracted\n"); return extract_stop(__LINE__);
	}
	/* the menus' lettering as fonts (app/art_font.h) */
	if (!bust_art_font_extract(assets, dir)) {
		bust_errorf("content: the fonts cannot be extracted (the menus fall back to cutting them)\n");
	}
	return write_version(dir);
}

bool bust_content_extract(bust_assets *assets, char const *const dir)
{
	char ld[1100];
	if (!dir) {
		return false;
	}
	bust_content_language_dir(dir, ld, sizeof ld);
	return bust_content_extract_shared(assets, dir) && bust_content_extract_language(assets, ld);
}

/* The same in every language: the stages, the characters, the moves and the tables, at the root. */
/* The stage writers (.bdat, .claude/docs/engine/CONTENT.md). */
static void bd_s16s(FILE *const f, char const *const key, s16 const *const v, int const n)
{
	fprintf(f, "%s =", key);
	for (int i = 0; i < n; i++) {
		fprintf(f, " %d", v[i]);
	}
	fprintf(f, "\n");
}

static void bd_u8s(FILE *const f, char const *const key, u8 const *const v, int const n)
{
	fprintf(f, "%s =", key);
	for (int i = 0; i < n; i++) {
		fprintf(f, " %d", v[i]);
	}
	fprintf(f, "\n");
}

static void bd_chart(FILE *const f, char const *const name, bust_chart_def const *const c)
{
	fprintf(f, "\n[%s]\nstart_tick = %d\ntotal_ticks = %d\nbeats = %d\npacked = %d\ncodes =", name, c->start_tick, c->total_ticks, c->beats, c->packed);
	for (int k = 0; k < c->code_count; k++) {
		fprintf(f, " 0x%04x", c->codes[k]);
	}
	fprintf(f, "\n");
}

static void bd_floor(FILE *const f, bust_floor_def const *const d)
{
	fprintf(f, "\n[floor]\nx0 = %d\nz0 = %d\nstep = %d\ncols = %d\nrows = %d\ntim = %d\ncolour = %s\n", d->x0, d->z0, d->step, d->cols, d->rows,
		d->tim, d->colour ? "ncds" : "rgb");
	bd_u8s(f, "rgb", d->rgb, 3);
	bd_s16s(f, "normal", d->normal, 3);
	if (d->eye_above) {
		fprintf(f, "eye_above = 1\n");
	}
	fprintf(f, "\n[floor_tiles: u0 v0 u1 v1 u2 v2 u3 v3 clut_row bin]   # row by row, cols a row; bin: the tile's word +0x1e (linked at 4095 - bin)\n");
	for (int t = 0; t < d->cols * d->rows; t++) {
		for (int k = 0; k < 8; k++) {
			fprintf(f, "%d ", d->uv[8 * t + k]);
		}
		fprintf(f, "%d %d\n", d->clut_rows[t], d->bins[t]);
	}
}


static void bd_lights(FILE *const f, char const *const section, char const *const note, bust_lights_def const *const d)
{
	fprintf(f, "\n[%s]   # %s\n", section, note);
	char k[32];
	for (int i = 0; i < 3; i++) {
		bust_light_def const *const l = &d->light[i];
		snprintf(k, sizeof k, "%s_lcm", bust_light_key_name(i)); bd_s16s(f, k, l->lcm, 9);
		snprintf(k, sizeof k, "%s_bk", bust_light_key_name(i)); bd_u8s(f, k, l->bk, 3);
		if (l->has_dir) {
			snprintf(k, sizeof k, "%s_dir", bust_light_key_name(i)); bd_s16s(f, k, l->dir, 9);
		} else {
			snprintf(k, sizeof k, "%s_e0", bust_light_key_name(i)); bd_s16s(f, k, l->e0, 3);
			snprintf(k, sizeof k, "%s_e2", bust_light_key_name(i)); bd_s16s(f, k, l->e2, 3);
		}
	}
}

static void bd_retargets(FILE *const f, bust_light_retarget const *const r, int const n)
{
	for (int i = 0; i < n; i++) {
		fprintf(f, "\n[retarget]   # the overlay's targets for lights 1, 2 and 0 on a trigger\ntrigger = %s\ninterval = %d\nblends =%s%s%s\n",
			bust_light_trigger_name(r[i].trigger), (int)r[i].interval, r[i].blends & BUST_LR_COLOUR ? " colour" : "", r[i].blends & BUST_LR_MATRIX ? " matrix" : "",
			r[i].blends & BUST_LR_EULER ? " euler" : "");
		if (r[i].trigger == BUST_LR_TIER2_EARLY || r[i].trigger == BUST_LR_TIER2_LATE) {
			fprintf(f, "beat = %d\n", (int)r[i].beat);
		}
		char k[32];
		for (int side = 0; side < r[i].nkeys; side++) {
			bust_light_key const *const x = &r[i].key[side];
			snprintf(k, sizeof k, "%s_bk", bust_light_key_name(side)); bd_u8s(f, k, x->bk, 3);
			snprintf(k, sizeof k, "%s_lcm", bust_light_key_name(side)); bd_s16s(f, k, x->lcm, 9);
			snprintf(k, sizeof k, "%s_e0", bust_light_key_name(side)); bd_s16s(f, k, x->e0, 3);
			snprintf(k, sizeof k, "%s_e2", bust_light_key_name(side)); bd_s16s(f, k, x->e2, 3);
		}
	}
}

bool bust_content_extract_shared(bust_assets *assets, char const *const dir)
{
	bust_exe exe;
	if (!assets || !dir || !bust_exe_open(&exe, assets)) {
		return extract_stop(__LINE__);
	}
	char path[1024];
	snprintf(path, sizeof path, "%s/stages", dir);
	if (!bust_make_dirs(path)) {
		return extract_stop(__LINE__);
	}
	char codes[BUST_CONTENT_STAGES][8];
	char files[BUST_CONTENT_STAGES][32];
	for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
		char *const file = files[id];
		bust_exe_string(&exe, bust_exe_ptr(&exe, ADDR_STAGE_FILES + 4u * (u32)id), file, sizeof files[id]);
		/* "STAGEE\ST_<code>.DFS" */
		char const *const st = strstr(file, "ST_");
		char const *const dot = st ? strchr(st, '.') : NULL;
		if (!st || !dot || dot - st - 3 <= 0 || dot - st - 3 >= 8) {
			return extract_stop(__LINE__);
		}
		memcpy(codes[id], st + 3, (size_t)(dot - st - 3));
		codes[id][dot - st - 3] = 0;
		for (char *q = file; *q; q++) {
			if (*q == '\\') {
				*q = '/';
			}
		}
	}
	for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
		bust_region_set_stage(id);   /* the overlay this stage's extractors run (game/region.h) */
		char const *const file = files[id];
		char low[8];
		lower(codes[id], low, sizeof low);
		snprintf(path, sizeof path, "%s/stages/%s.bdat", dir, low);
		FILE *const f = fopen(path, "w");
		if (!f) {
			return extract_stop(__LINE__);
		}
		bust_chart_def ch, alt;
		read_chart(&exe, id, &ch);
		read_chart(&exe, id + BUST_CONTENT_STAGES, &alt);
		/* the floor, by running the stage overlay's setup and frame functions */
		size_t dfs_size = 0;
		u8 const *dfs = NULL;
		static bust_floor_def fl;
		static bust_lights_def lights, lights_alt;
		static bust_light_retarget retargets[BUST_CONTENT_RETARGETS];
		int nret = 0, ntab = 0;
		static bust_table_def tables[BUST_CONTENT_TABLES];
		bust_free(fl.uv);
		memset(&fl, 0, sizeof fl);
		{
			char dfs_path[48], err[128] = "";
			snprintf(dfs_path, sizeof dfs_path, "%.*s", (int)sizeof dfs_path - 1, file);
			size_t exe_size = 0;
			u8 const *exe_raw = bust_exe_file(assets, &exe_size);
			dfs = bust_assets_file(assets, dfs_path, &dfs_size);
			dfs_archive ar = { 0 };
			u32 dbi_size = 0;
			u8 const *dbi = dfs && dfs_open(&ar, dfs, dfs_size) ? dfs_entry_data(&ar, 0, &dbi_size) : NULL;
			dfs_close(&ar);   /* dbi is in dfs */
			if (!exe_raw || !dbi || !bust_extract_floor(exe_raw, exe_size, dbi, dbi_size, id, &fl, err, sizeof err)) {
				bust_warnf("content: %s: no floor (%s)\n", codes[id], err[0] ? err : "the overlay is missing");
			}
			if (!exe_raw || !dbi || !bust_extract_stage_lights(exe_raw, exe_size, dbi, dbi_size, id, &lights, &lights_alt)) {
				memset(&lights, 0, sizeof lights);   /* the overlay is missing */
				memset(&lights_alt, 0, sizeof lights_alt);
			}
			nret = bust_extract_light_retargets(dbi, dbi_size, codes[id], retargets, BUST_CONTENT_RETARGETS);
			ntab = bust_extract_stage_tables(dbi, dbi_size, codes[id], tables, BUST_CONTENT_TABLES);
		}
		fprintf(f, "# Generated from the disc's EXE by bust_content_extract: game data, never commit.\n\n[stage]\n");
		fprintf(f, "id = %d\ncode = %s\nfile = \"%s\"\nmusic = %d %d   # the song's channel, the alternate's\n", id, codes[id], file, id, id + 0x10);
		/* render_driver's shadow test (0x80031570..0x800315ac): stage type 1 none; type 11 only an actor of kind 11 */
		fprintf(f, "master = 0x%x   # the stage's master volume (stage_volume_table 0x80054fc0)\n", bust_exe_u8(&exe, 0x80054fc0u + (u32)id));
		{
			/* beat_table_build 0x80025404..0x80025420: cd_volume = k * saved / 127 with the alternate song (else 225 * saved / 127):
			 * k = 0xe6, or the immediates of the two stage tests (addiu v0 / v1, zero, imm). Another edition's code differs: 0xe1. */
			int k = 0xe1;
			u32 const a = 0x80025404u;
			if (bust_exe_has(&exe, a, 0x20) && (bust_exe_u32(&exe, a) >> 16) == 0x2402 && (bust_exe_u32(&exe, a + 8) >> 16) == 0x2403
				&& (bust_exe_u32(&exe, a + 0x10) >> 16) == 0x2402 && (bust_exe_u32(&exe, a + 0x1c) >> 16) == 0x2403) {
				k = bust_exe_u16(&exe, a + 8);
				if (id == bust_exe_u16(&exe, a)) {
					k = bust_exe_u16(&exe, a + 0xc);
				}
				if (id == bust_exe_u16(&exe, a + 0x10)) {
					k = bust_exe_u16(&exe, a + 0x1c);
				}
			}
			fprintf(f, "alt_volume = 0x%x   # the alternate song's CD volume, against the song's 0xe1 (0x80025404)\n", k);
		}
		fprintf(f, "shadows = all   # who casts a planar shadow: all, none, special (data/stages sets the others)\n");
		{
			/* stage_load's banks: entry 1's SEDT; bank 0 always for the stages in the mask 0xc07, then one picked from the rest */
			bust_archive *const sar = bust_assets_archive(assets, file);
			static bust_sound_bank sb;
			memset(&sb, 0, sizeof sb);
			if (sar && bust_archive_sounds(sar, 1, &sb)) {
				int nbanks = 0;
				for (int k = 0; k < sb.cue_count; k++) {
					if (sb.cues[k].bank + 1 > nbanks) {
						nbanks = sb.cues[k].bank + 1;
					}
				}
				bool const has0 = ((1u << (unsigned)id) & 0xc07u) != 0;
				fprintf(f, "\n[sounds]   # stage_load's sound banks\nentry = 1\nalways =%s\npick =", has0 ? " 0" : "");
				for (int k = has0 ? 1 : 0; k < nbanks; k++) {
					fprintf(f, " %d", k);
				}
				fprintf(f, "\n");
				bust_sound_bank_free(&sb);
			}
		}
		bd_chart(f, "chart", &ch);
		bd_chart(f, "alt_chart", &alt);
		if (id == 1) {
			/* anim_tick's clip sound events on stage type 1 (0x80031b74): these cues play the stage's own */
			static u16 const REMAP[][2] = {
				{ 0x1105, 0x4100 }, { 0x120b, 0x4100 }, { 0x1404, 0x4100 }, { 0x1505, 0x4100 }, { 0x1809, 0x4100 },
				{ 0x1906, 0x4100 }, { 0x1a02, 0x4100 }, { 0x1c04, 0x4100 }, { 0x1d06, 0x4100 },
				{ 0x1006, 0x4101 }, { 0x1605, 0x4101 }, { 0x1706, 0x4101 }, { 0x120a, 0x4102 }, { 0x130b, 0x4102 },
			};
			fprintf(f, "\n[cue_remap: cue replacement]   # the dancers' clip sound cues played as the stage's own\n");
			for (size_t k = 0; k < sizeof REMAP / sizeof REMAP[0]; k++) {
				fprintf(f, "0x%x 0x%x\n", REMAP[k][0], REMAP[k][1]);
			}
		}
		if (fl.present) {
			bd_floor(f, &fl);
		}
		bust_free(fl.uv);
		fl.uv = NULL;
		if (lights.present) {
			bd_lights(f, "lights", "the dancers' lights 1 and 2, then light 0 (the stage's): colour matrix, back colour, direction or e0 / e2", &lights);
		}
		if (lights_alt.present) {
			bd_lights(f, "lights_alt", "the set the setup takes when dancer slot 0 is the CPU, or in practice and Dance View when the active player is port 1", &lights_alt);
		}
		if (nret > 0) {
			bd_retargets(f, retargets, nret);
		}
		{
			dfs_archive dar = { 0 };
			u32 dbi_n = 0;
			u8 const *dbi = dfs && dfs_open(&dar, dfs, dfs_size) ? dfs_entry_data(&dar, 0, &dbi_n) : NULL;
			dfs_close(&dar);
			if (dbi && dbi_n >= 0x10 && !memcmp(dbi, "DBI_", 4)) {
				bd_disc_bytes(f, dbi + 0x10, dbi_n - 0x10, codes[id]);
			}
		}
		if (ntab > 0) {
			fprintf(f, "\n[tables]   # overlay data the stage's code reads, by name\n");
			for (int k = 0; k < ntab; k++) {
				fprintf(f, "%s =", tables[k].name);
				for (int q = 0; q < tables[k].count; q++) {
					fprintf(f, " %d", tables[k].v16[q]);
				}
				fprintf(f, "\n");
			}
		}
		if (fclose(f) != 0) {
			return extract_stop(__LINE__);
		}
	}
	if (!extract_characters(assets, &exe, dir)) {
		return extract_stop(__LINE__);
	}
	if (!extract_moves(&exe, dir) || !extract_music(&exe, dir)) {
		return extract_stop(__LINE__);
	}
	if (!write_version(dir) || !write_edition(dir)) {
		return extract_stop(__LINE__);
	}
	snprintf(path, sizeof path, "%s/stages/stages.bdat", dir);
	FILE *const f = fopen(path, "w");
	if (!f) {
		return extract_stop(__LINE__);
	}
	fprintf(f, "# Generated by bust_content_extract: the stages in id order (each is stages/<code>.bdat).\n\n[stages: id code]\n");
	for (int id = 0; id < BUST_CONTENT_STAGES; id++) {
		fprintf(f, "%d %s\n", id, codes[id]);
	}
	return fclose(f) == 0;
}
