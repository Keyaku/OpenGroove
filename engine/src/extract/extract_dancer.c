/* extract_dancer.c — what a dancer's overlay computes, by running its code.
 *
 * Hand swaps:
 * A clip's action events call char_event_a (0x800391dc), which runs the dancer overlay's hook (EXE table 0x8005940c by
 * dancer id, player 1's). For the hand commands the hook rewrites a body node's first-child link (WorkCel node + 0xe8) to
 * one of the second root's nodes. Each command 1 .. 0x6a and 0x700 .. 0x71f is run against a blank dancer struct, and the
 * 32-bit stores that write such a link are the swap.
 *
 * Node map (.claude/docs/formats/Animations.md): the loader 0xff-fills the 30-byte map at CharStruct + 0x36b4 and calls the overlay's init
 * function (EXE table 0x80057f1c), which writes the clip node group of each WorkCel node.
 *
 * Shadow list (.claude/docs/Rendering.md "shadow_draw"): the same init writes the body node of each shadow piece at
 * CharStruct + 0x36d2 and the post-build hook (EXE table 0x80057f8c) may rewrite entries (SYOW's calls its char_event_a
 * hook with 0x10000); the hook's hand commands rewrite some entries (byte stores) along with the link. Both are found by
 * filling the list with 0xff before the run and reading back the bytes written. */
#include "extract_dancer.h"

#include <string.h>

#include "../emu/mips.h"
#include "../format/formats.h"
#include "../game/region.h"

#define LOAD 0x801da7e4u          /* the dancer overlay: the whole DBI_ entry, its header included (PAL: offsets into it are
                                   * the same in every edition; LOAD_AT is where this edition loads it, game/region.h) */
#define LOAD_AT bust_ra(LOAD)
#define HOOK_A 0x8005940cu        /* u32[14]: player 1's char_event_a hooks */
#define INIT_FN 0x80057f1cu       /* u32[14]: player 1's overlay init functions (the loader calls init(CharStruct)) */
#define POST_FN 0x80057f8cu       /* u32[14]: player 1's post-build hooks (called after the init) */
#define NODE_MAP 0x36b4u          /* CharStruct + 0x36b4: the 30-byte node map, 0xff-filled before the init */
#define SHADOWS 0x36d2u           /* CharStruct + 0x36d2: the shadow pieces' body nodes */
#define CS 0x80100000u            /* a blank dancer struct (CharStruct; WorkCel = CS + 0x14) */
#define WC (CS + 0x14)
enum { STEPS = 20000 };
#define STACK_TOP 0x801ffc00u
#define RETURN_SENTINEL 0xdeadbeecu

typedef struct {
	bust_hand_def *out;
	int max, count;
	u16 cmd;
} log_ctx;

static void on_store(void *const user, u32 const a, u32 const v)
{
	log_ctx *l = (log_ctx *)user;
	u32 const off = a - WC, to = v - WC;
	if (a < WC || off >= 0x100 * 64 || off % 0x100 != 0xe8 || v < WC || to >= 0x100 * 64 || to % 0x100 != 0) {
		return;
	}
	if (l->count < l->max) {
		l->out[l->count].cmd = l->cmd;
		l->out[l->count].parent = (u8)(off / 0x100);
		l->out[l->count].child = (u8)(to / 0x100);
	}
	l->count++;
}

static u8 const *dbi_entry(u8 const *dfs, size_t const size, u32 *n)
{
	dfs_archive ar;
	if (!dfs_open(&ar, dfs, size)) {
		return NULL;
	}
	u8 const *found = NULL;   /* in the caller's bytes: it outlives the archive's own table */
	for (u32 i = 0; i < ar.count; i++) {
		u32 sz = 0;
		u8 const *e = dfs_entry_data(&ar, i, &sz);
		if (e && sz >= 4 && !memcmp(e, "DBI_", 4)) {
			*n = sz; found = e;
			break;
		}
	}
	dfs_close(&ar);
	return found;
}

/* The overlay function table[id]'s entry from the EXE image, or 0 when it is not in the overlay. */
static u32 overlay_fn(u8 const *exe, size_t exe_size, u32 const table, int const id, u32 ovl_size)
{
	u32 const ea = bust_ra(table) + 4u * (u32)id - 0x80010000u + 0x800u;
	if (ea + 4 > exe_size) {
		return 0;
	}
	u32 const entry = (u32)exe[ea] | (u32)exe[ea + 1] << 8 | (u32)exe[ea + 2] << 16 | (u32)exe[ea + 3] << 24;
	return entry >= LOAD_AT && entry < LOAD_AT + ovl_size ? entry : 0;
}

/* A fresh machine with the EXE and the overlay loaded, about to call `entry` with a0 = the blank CharStruct. */
static bool machine(bust_mips *m, u8 const *exe, size_t exe_size, u8 const *ovl, u32 ovl_size, u32 const entry)
{
	if (!bust_mips_init(m, BUST_GTE_TAG)) {
		return false;
	}
	bust_mips_load(m, 0x80010000u, exe + 0x800, exe_size - 0x800);
	bust_mips_load(m, LOAD_AT, ovl, ovl_size);
	m->pc = entry;
	m->r[4] = CS;
	m->r[29] = STACK_TOP;
	m->r[31] = RETURN_SENTINEL;
	return true;
}

/* Runs to the return (EXE calls stubbed, v0 = 0), at most STEPS iterations. */
static void run(bust_mips *m)
{
	for (int k = 0; k < STEPS && m->pc != RETURN_SENTINEL; k++) {
		if (m->pc >= 0x80010000u && m->pc < LOAD_AT) {
			m->r[2] = 0; m->pc = m->r[31]; continue;
		}
		if (!bust_mips_step(m)) {
			break;
		}
	}
}

/* the companions' inits the EXE calls directly (dancer_companion_build 0x8003927c: dancer 12 as a companion, player 1) */
static struct { int id; u32 fn; } const COMPANION_INITS[] = { { 5, 0x801daa68u } };

/* Runs a set's init on a machine made for it, the node map cleared to 0xff first, and reads the map it fills; frees the machine. */
static bool run_node_map(bust_mips *const m, s8 out[30])
{
	for (u32 k = 0; k < 30; k++) {
		bust_mips_wb(m, CS + NODE_MAP + k, 0xff);
	}
	run(m);
	for (u32 k = 0; k < 30; k++) {
		out[k] = (s8)bust_mips_rb(m, CS + NODE_MAP + k);
	}
	bool const ok = m->pc == RETURN_SENTINEL;
	bust_mips_free(m);
	return ok;
}

bool bust_extract_companion_node_map(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, s8 out[30])
{
	u32 fn = 0;
	for (size_t i = 0; i < sizeof COMPANION_INITS / sizeof COMPANION_INITS[0]; i++) {
		if (COMPANION_INITS[i].id == id) {
			fn = COMPANION_INITS[i].fn;
		}
	}
	u32 ovl_size = 0;
	u8 const *ovl = fn && dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	bust_mips m;
	if (!ovl || fn < LOAD || fn >= LOAD + ovl_size || !machine(&m, exe, exe_size, ovl, ovl_size, bust_ra(fn))) {
		return false;
	}
	return run_node_map(&m, out);
}

bool bust_extract_node_map(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, s8 out[30])
{
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	u32 const entry = ovl ? overlay_fn(exe, exe_size, INIT_FN, id, ovl_size) : 0;
	bust_mips m;
	if (!entry || !machine(&m, exe, exe_size, ovl, ovl_size, entry)) {
		return false;
	}
	return run_node_map(&m, out);
}

int bust_extract_hands(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, bust_hand_def *const out, int const max)
{
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	if (!ovl) {
		return -1;
	}
	u32 const entry = overlay_fn(exe, exe_size, HOOK_A, id, ovl_size);
	if (!entry) {
		return -1;
	}
	log_ctx l = { out, max, 0, 0 };
	u32 cmd = 1;
	while (cmd < 0x720) {
		if (cmd == 0x6b) {
			cmd = 0x700;
		}
		bust_mips m;
		if (!machine(&m, exe, exe_size, ovl, ovl_size, entry)) {
			return -1;
		}
		m.r[5] = cmd;
		l.cmd = (u16)cmd;
		m.on_store32 = on_store;
		m.store_user = &l;
		run(&m);
		bust_mips_free(&m);
		cmd++;
	}
	return l.count < max ? l.count : max;
}

int bust_extract_shadow_writes(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, bust_shadow_write *const out,
	int const max)
{
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	if (!ovl) {
		return -1;
	}
	u32 const entry = overlay_fn(exe, exe_size, HOOK_A, id, ovl_size);
	if (!entry) {
		return -1;
	}
	int n = 0;
	/* the clips' hand commands, then the rig command of a carried companion's release (SYOW's 0x801dae50: her body chain's
	 * nodes back under the two pieces the carry chain held) */
	u32 cmd = 1;
	while (cmd <= 0x10001) {
		if (cmd == 0x6b) {
			cmd = 0x700;
		}
		if (cmd == 0x720) {
			cmd = 0x10001;
		}
		bust_mips m;
		if (!machine(&m, exe, exe_size, ovl, ovl_size, entry)) {
			return -1;
		}
		m.r[5] = cmd;
		for (u32 k = 0; k < BUST_SHADOW_PIECES; k++) {
			bust_mips_wb(&m, CS + SHADOWS + k, 0xff);
		}
		run(&m);
		for (u32 k = 0; k < BUST_SHADOW_PIECES; k++) {
			u8 const v = bust_mips_rb(&m, CS + SHADOWS + k);
			if (v == 0xff) {
				continue;
			}
			if (n < max) {
				out[n].cmd = cmd; out[n].piece = (u8)k; out[n].node = v;
			}
			n++;
		}
		bust_mips_free(&m);
		cmd++;
	}
	return n < max ? n : max;
}

bool bust_extract_shadow_nodes(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id,
	u8 out[BUST_SHADOW_PIECES], int *const count, u8 head[2])
{
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	u32 const entry = ovl ? overlay_fn(exe, exe_size, INIT_FN, id, ovl_size) : 0;
	bust_mips m;
	if (!entry || !machine(&m, exe, exe_size, ovl, ovl_size, entry)) {
		return false;
	}
	for (u32 k = 0; k < 30; k++) {
		bust_mips_wb(&m, CS + NODE_MAP + k, 0xff);
	}
	for (u32 k = 0; k < BUST_SHADOW_PIECES; k++) {
		bust_mips_wb(&m, CS + SHADOWS + k, 0xff);
	}
	run(&m);
	bool ok = m.pc == RETURN_SENTINEL;
	u32 const post = overlay_fn(exe, exe_size, POST_FN, id, ovl_size);
	if (ok && post) {
		m.pc = post;
		m.r[4] = CS;
		m.r[29] = STACK_TOP;
		m.r[31] = RETURN_SENTINEL;
		run(&m);
		ok = m.pc == RETURN_SENTINEL;
	}
	int n = 0;
	while (n < BUST_SHADOW_PIECES && bust_mips_rb(&m, CS + SHADOWS + (u32)n) != 0xff) {
		out[n] = bust_mips_rb(&m, CS + SHADOWS + (u32)n); n++;
	}
	*count = n;
	head[0] = bust_mips_rb(&m, CS + 0x36f2);
	head[1] = bust_mips_rb(&m, CS + 0x36f3);
	ok = ok && n > 0;
	bust_mips_free(&m);
	return ok;
}

#define PLAYER_TABLE 0x800591fcu   /* the texture file's leading TIMs (0x30 bytes each, a name pointer first; "" ends it) */
#define TIM_POSITIONS 0x8005937cu  /* {clut x, clut y, image x, image y} for the k-th TIM of a dancer's own table */

static u32 exe_word(u8 const *exe, size_t const size, u32 const a)
{
	u32 const o = a - 0x80010000u + 0x800u;   /* `a` is this edition's: callers pass bust_ra of a PAL address, or a pointer read here */
	return o + 4 <= size ? (u32)exe[o] | (u32)exe[o + 1] << 8 | (u32)exe[o + 2] << 16 | (u32)exe[o + 3] << 24 : 0;
}

#define TRACKS 0x2f14u            /* CharStruct + 0x2f14: the track matrices (0x20 each) */
#define RIG_MARK 0x52490000u       /* written at each node's +0 so a copy of its first 0x28 bytes shows its source */

static u32 rd_le32(u8 const *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static int rig_index(u32 const v, int const count)
{
	if (!v) {
		return -1;
	}
	if (v < WC || (v - WC) % 0x100 || (v - WC) / 0x100 >= (u32)count) {
		return -2;
	}
	return (int)((v - WC) / 0x100);
}

static void run_steps(bust_mips *const m)
{
	for (int k = 0; k < STEPS && m->pc != RETURN_SENTINEL; k++) {
		if (m->pc >= 0x80010000u && m->pc < LOAD_AT) {
			m->r[2] = 0; m->pc = m->r[31]; continue;
		}
		if (!bust_mips_step(m)) {
			break;
		}
	}
}

/* A machine with the dancer built as the loader builds it, after its post-build. */
static bool rig_machine(bust_mips *const m, u8 const *exe, size_t exe_size, u8 const *ovl, u32 ovl_size, int const id, u8 const *const dir, int const count)
{
	u32 const init = overlay_fn(exe, exe_size, INIT_FN, id, ovl_size), post = overlay_fn(exe, exe_size, POST_FN, id, ovl_size);
	if (!init || !machine(m, exe, exe_size, ovl, ovl_size, init)) {
		return false;
	}
	bust_mips_wb(m, CS + 2, (u8)id);
	bust_mips_wb(m, CS + 3, 0);
	for (int n = 0; n < count; n++) {
		u8 const *const r = dir + 4 + 16 * n;
		s32 const sib = (s32)rd_le32(r + 4), child = (s32)rd_le32(r + 8), root = (s32)rd_le32(r + 12);
		u32 const a = WC + 0x100u * (u32)n;
		bust_mips_w(m, a, RIG_MARK | (u32)n, 4);
		bust_mips_w(m, a + 0x28, CS + TRACKS + 0x20u * (u32)n, 4);
		bust_mips_w(m, a + 0xe4, sib >= 0 && sib < count ? WC + 0x100u * (u32)sib : 0, 4);
		bust_mips_w(m, a + 0xe8, child >= 0 && child < count ? WC + 0x100u * (u32)child : 0, 4);
		bust_mips_w(m, a + 0xec, root >= 0 && root < count ? WC + 0x100u * (u32)root : 0, 4);
	}
	for (u32 k = 0; k < 30; k++) {
		bust_mips_wb(m, CS + NODE_MAP + k, 0xff);
	}
	run_steps(m);
	if (m->pc != RETURN_SENTINEL) {
		return false;
	}
	/* dancer_build: the second root's first-child chain loses its child links */
	u32 node = bust_mips_r(m, WC + 0xec, 4);
	for (int guard = 0; guard < count; guard++) {
		if (!node) {
			break;
		}
		u32 const next = bust_mips_r(m, node + 0xe8, 4);
		bust_mips_w(m, node + 0xe8, 0, 4);
		node = next;
	}
	if (post) {
		m->pc = post; m->r[4] = CS; m->r[29] = STACK_TOP; m->r[31] = RETURN_SENTINEL;
		run_steps(m);
	}
	return true;
}

static void rig_read(bust_mips const *const m, int count, bust_rig_node *const out)
{
	for (int n = 0; n < count; n++) {
		u32 const a = WC + 0x100u * (u32)n;
		out[n].child = (s8)rig_index(bust_mips_r(m, a + 0xe8, 4), count);
		out[n].sibling = (s8)rig_index(bust_mips_r(m, a + 0xe4, 4), count);
		u32 const mt = bust_mips_r(m, a + 0x28, 4), base = CS + TRACKS;
		out[n].mat = (s8)(mt >= base && (mt - base) % 0x20 == 0 && (mt - base) / 0x20 < (u32)count ? (int)((mt - base) / 0x20) : -2);
		u32 const mk = bust_mips_r(m, a, 4);
		out[n].rest = (s8)((mk & 0xffff0000u) == RIG_MARK && (int)(mk & 0xffff) < count ? (int)(mk & 0xffff) : -2);
	}
}

/* The hook's stores into the node fields the rig holds: +0xe8 child, +0xe4 sibling, +0x28 matrix, +0 the rest marker. */
typedef struct { int count, n; struct { u8 node, field; s8 value; } e[256]; } rig_log;

static void rig_store(void *const user, u32 const a, u32 const v)
{
	rig_log *const l = (rig_log *)user;
	if (a < WC || a >= WC + 0x100u * (u32)l->count || l->n >= 256) {
		return;
	}
	u32 node = (a - WC) / 0x100, off = (a - WC) % 0x100;
	int const field = off == 0xe8 ? BUST_RIG_CHILD : off == 0xe4 ? BUST_RIG_SIBLING : off == 0x28 ? BUST_RIG_MAT : off == 0 ? BUST_RIG_REST : -1;
	if (field < 0) {
		return;
	}
	int value;
	if (field == BUST_RIG_MAT) {
		u32 const base = CS + TRACKS;
		value = v >= base && (v - base) % 0x20 == 0 && (v - base) / 0x20 < (u32)l->count ? (int)((v - base) / 0x20) : -2;
	} else if (field == BUST_RIG_REST) {
		value = (v & 0xffff0000u) == RIG_MARK && (int)(v & 0xffff) < l->count ? (int)(v & 0xffff) : -2;
	} else {
		value = rig_index(v, l->count);
	}
	if (value == -2) {
		return;
	}
	l->e[l->n].node = (u8)node; l->e[l->n].field = (u8)field; l->e[l->n].value = (s8)value;
	l->n++;
}

int bust_extract_rig(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, u8 const *const dir, size_t const dir_size,
	u32 const *const cmds, int const ncmd, bust_rig_node *const base, bust_rig_write *const writes, int const max_writes, int *const nwrites)
{
	*nwrites = 0;
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	if (!ovl || !dir || dir_size < 4) {
		return 0;
	}
	int count = (int)rd_le32(dir);
	if (count <= 0 || count > BUST_RIG_NODES || (size_t)4 + 16u * (size_t)count > dir_size) {
		return 0;
	}
	bust_mips m;
	if (!rig_machine(&m, exe, exe_size, ovl, ovl_size, id, dir, count)) {
		return 0;
	}
	rig_read(&m, count, base);
	bust_mips_free(&m);
	u32 const hook = overlay_fn(exe, exe_size, HOOK_A, id, ovl_size);
	for (int c = 0; c < ncmd && hook; c++) {
		if (!rig_machine(&m, exe, exe_size, ovl, ovl_size, id, dir, count)) {
			return 0;
		}
		m.pc = hook; m.r[4] = CS; m.r[5] = cmds[c]; m.r[29] = STACK_TOP; m.r[31] = RETURN_SENTINEL;
		static rig_log lg;
		memset(&lg, 0, sizeof lg);
		lg.count = count;
		m.on_store32 = rig_store;
		m.store_user = &lg;
		run_steps(&m);
		bust_mips_free(&m);
		/* the last store to each node field wins */
		for (int i = 0; i < lg.n; i++) {
			bool later = false;
			for (int j = i + 1; j < lg.n; j++) {
				later = later || (lg.e[j].node == lg.e[i].node && lg.e[j].field == lg.e[i].field);
			}
			if (later || *nwrites >= max_writes) {
				continue;
			}
			writes[*nwrites].cmd = cmds[c]; writes[*nwrites].node = lg.e[i].node; writes[*nwrites].field = lg.e[i].field;
			writes[*nwrites].value = lg.e[i].value;
			(*nwrites)++;
		}
	}
	return count;
}

#define MOVE_IMAGE 0x8004d198u     /* MoveImage(RECT *, x, y) */
#define OWN_TABLE 0x80057eacu      /* u32[2][14]: each dancer's own picture table (records of 0x30) */

typedef struct { s16 x, y, w, h, cx, cy, crows; bool ok; } own_tim;

/* The dancer's own TIMs in the texture file (after the player table and the overlay) at player 1's VRAM positions. */
static int own_tims(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, own_tim t[3])
{
	int n = 0;
	for (u32 p = PLAYER_TABLE; n < 16; p += 0x30, n++) {
		u32 const name = exe_word(exe, exe_size, bust_ra(p)), o = name - 0x80010000u + 0x800u;
		if (!name || o >= exe_size || !exe[o]) {
			break;
		}
	}
	dfs_archive ar;
	if (!dfs_open(&ar, dfs, dfs_size)) {
		return -1;
	}
	for (int k = 0; k < 3; k++) {
		u32 sz = 0;
		u8 const *e = (u32)(n + 1 + k) < ar.count ? dfs_entry_data(&ar, (u32)(n + 1 + k), &sz) : NULL;
		memset(&t[k], 0, sizeof t[k]);
		if (!e || sz < 0x14 || e[0] != 0x10) {
			continue;
		}
		u32 flags = (u32)e[4] | (u32)e[5] << 8, off = 8;
		if (flags & 8) {
			t[k].crows = (s16)(e[18] | e[19] << 8);
			off += (u32)e[8] | (u32)e[9] << 8 | (u32)e[10] << 16 | (u32)e[11] << 24;
		}
		u32 const cpos = exe_word(exe, exe_size, bust_ra(TIM_POSITIONS) + 8u * (u32)k);
		t[k].cx = (s16)(cpos & 0xffff);
		t[k].cy = (s16)(cpos >> 16);
		if (off + 12 > sz) {
			continue;
		}
		u32 const pos = exe_word(exe, exe_size, bust_ra(TIM_POSITIONS) + 8u * (u32)k + 4);
		t[k].x = (s16)(pos & 0xffff);
		t[k].y = (s16)(pos >> 16);
		t[k].w = (s16)(e[off + 8] | e[off + 9] << 8);   /* halfwords */
		t[k].h = (s16)(e[off + 10] | e[off + 11] << 8);
		t[k].ok = true;
	}
	dfs_close(&ar);
	return n;
}

/* The own table's records as the loader leaves them for player 1. */
static void fill_records(bust_mips *const m, u32 const table, own_tim const t[3])
{
	for (int k = 0; k < 3 && table; k++) {
		u32 const r = table + 0x30u * (u32)k, cx = (u16)t[k].cx, cy = (u16)t[k].cy;
		bust_mips_w(m, r + 6, cx, 2); bust_mips_w(m, r + 8, cy, 2);
		bust_mips_w(m, r + 0xa, (u16)t[k].x, 2); bust_mips_w(m, r + 0xc, (u16)t[k].y, 2);
		bust_mips_wb(m, r + 0xe, (u8)((t[k].x % 64) * 4)); bust_mips_wb(m, r + 0xf, (u8)(t[k].y % 256));
		bust_mips_w(m, r + 0x14, (u16)((cy << 6) | (cx >> 4)), 2);
		bust_mips_w(m, r + 0x16, (u16)(((t[k].y & 0x100) >> 4) | ((t[k].x & 0x3ff) >> 6)), 2);
		bust_mips_w(m, r + 0x20, cx, 2); bust_mips_w(m, r + 0x22, cy, 2);
		bust_mips_w(m, r + 0x24, 0x10, 2); bust_mips_w(m, r + 0x26, (u16)t[k].crows, 2);
		bust_mips_w(m, r + 0x28, (u16)t[k].x, 2); bust_mips_w(m, r + 0x2a, (u16)t[k].y, 2);
		bust_mips_w(m, r + 0x2c, (u16)t[k].w, 2); bust_mips_w(m, r + 0x2e, (u16)t[k].h, 2);
	}
}

/* HIRO's per-frame palette switch 0x801dbb14(cs, 0) (the round-start sparkle's flag, never set: row 0x801dc534[0]) */
static struct { int id; u32 fn; } const PALETTE_FNS[] = { { 8, 0x801dbb14u } };

int bust_extract_palette_copies(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, u8 out[][3], int const max)
{
	u32 fn = 0;
	for (size_t i = 0; i < sizeof PALETTE_FNS / sizeof PALETTE_FNS[0]; i++) {
		if (PALETTE_FNS[i].id == id) {
			fn = PALETTE_FNS[i].fn;
		}
	}
	if (!fn) {
		return 0;
	}
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	own_tim t[3];
	if (!ovl || fn < LOAD || fn >= LOAD + ovl_size || own_tims(exe, exe_size, dfs, dfs_size, t) < 0) {
		return -1;
	}
	bust_mips m;
	u32 const post = overlay_fn(exe, exe_size, POST_FN, id, ovl_size);
	if (!machine(&m, exe, exe_size, ovl, ovl_size, post ? post : bust_ra(fn))) {
		return -1;
	}
	fill_records(&m, exe_word(exe, exe_size, bust_ra(OWN_TABLE) + 4u * (u32)id), t);
	if (post) {   /* the post-build first: it arms the switch (HIRO: 0x801dc545 = 0xff) */
		for (int s = 0; s < STEPS && m.pc != RETURN_SENTINEL; s++) {
			if (m.pc >= 0x80010000u && m.pc < LOAD_AT) {
				m.r[2] = 0; m.pc = m.r[31]; continue;
			}
			if (!bust_mips_step(&m)) {
				break;
			}
		}
		m.pc = bust_ra(fn); m.r[4] = CS; m.r[29] = STACK_TOP; m.r[31] = RETURN_SENTINEL;
	}
	m.r[5] = 0;
	int n = 0;
	for (int s = 0; s < STEPS && m.pc != RETURN_SENTINEL; s++) {
		if (m.pc == bust_ra(MOVE_IMAGE)) {
			u32 const rp = m.r[4];
			s16 const rx = (s16)bust_mips_r(&m, rp, 2), ry = (s16)bust_mips_r(&m, rp + 2, 2), rh = (s16)bust_mips_r(&m, rp + 6, 2);
			s16 const dx = (s16)m.r[5], dy = (s16)m.r[6];
			for (int k = 0; k < 3; k++) {
				if (t[k].ok && rx == t[k].cx && dx == t[k].cx && rh == 1 && ry >= t[k].cy && ry < t[k].cy + t[k].crows
					&& dy >= t[k].cy && dy < t[k].cy + t[k].crows && n < max) {
					out[n][0] = (u8)k; out[n][1] = (u8)(ry - t[k].cy); out[n][2] = (u8)(dy - t[k].cy);
					n++;
				}
			}
			m.r[2] = 0; m.pc = m.r[31];
			continue;
		}
		if (m.pc >= 0x80010000u && m.pc < LOAD_AT) {
			m.r[2] = 0; m.pc = m.r[31]; continue;
		}
		if (!bust_mips_step(&m)) {
			break;
		}
	}
	bust_mips_free(&m);
	return n;
}

int bust_extract_blinks(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int id, int variant, bust_blink_copy *out,
	int const max)
{
	u32 ovl_size = 0;
	u8 const *ovl = dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	if (!ovl) {
		return -1;
	}
	u32 const entry = overlay_fn(exe, exe_size, HOOK_A, id, ovl_size);
	own_tim t[3];
	if (!entry || own_tims(exe, exe_size, dfs, dfs_size, t) < 0) {
		return -1;
	}
	u32 const table = exe_word(exe, exe_size, bust_ra(OWN_TABLE) + 4u * (u32)id);
	int n = 0;
	for (u32 cmd = 0x65; cmd <= 0x6d; cmd++) {   /* 0x6b..0x6d: SYOW's second blinker (her pet's face) */
		bust_mips m;
		if (!machine(&m, exe, exe_size, ovl, ovl_size, entry)) {
			return -1;
		}
		m.r[5] = cmd;
		bust_mips_wb(&m, CS + 3, 0);
		bust_mips_wb(&m, CS + 4, (u8)variant);
		fill_records(&m, table, t);
		/* the open states (0x65, 0x68) copy only over a shut eye: the half-shut command runs first, uncaptured */
		bool capture = !(cmd == 0x65 || cmd == 0x68 || cmd == 0x6b);
		if (!capture) {
			m.r[5] = cmd + 1;
		}
		for (int pass = 0; pass < 2; pass++) {
		if (pass == 1) {
			if (capture) {
				break;
			}
			capture = true;
			m.pc = entry; m.r[4] = CS; m.r[5] = cmd; m.r[29] = STACK_TOP; m.r[31] = RETURN_SENTINEL;
		}
		for (int s = 0; s < STEPS && m.pc != RETURN_SENTINEL; s++) {
			if (m.pc == bust_ra(MOVE_IMAGE) && !capture) {
				m.r[2] = 0; m.pc = m.r[31]; continue;
			}
			if (m.pc == bust_ra(MOVE_IMAGE)) {
				u32 const rp = m.r[4];
				s16 const rx = (s16)bust_mips_r(&m, rp, 2), ry = (s16)bust_mips_r(&m, rp + 2, 2), rw = (s16)bust_mips_r(&m, rp + 4, 2), rh = (s16)bust_mips_r(&m, rp + 6, 2);
				s16 const dx = (s16)m.r[5], dy = (s16)m.r[6];
				int sk = -1, dk = -1;
				for (int k = 0; k < 3; k++) {
					if (!t[k].ok) {
						continue;
					}
					if (rx >= t[k].x && rx + rw <= t[k].x + t[k].w && ry >= t[k].y && ry + rh <= t[k].y + t[k].h) {
						sk = k;
					}
					if (dx >= t[k].x && dx + rw <= t[k].x + t[k].w && dy >= t[k].y && dy + rh <= t[k].y + t[k].h) {
						dk = k;
					}
				}
				if (sk >= 0 && dk >= 0 && n < max) {
					bust_blink_copy *const b = &out[n++];
					b->cmd = (u16)cmd;
					b->src_tim = (u8)sk; b->dst_tim = (u8)dk;
					b->sx = (s16)((rx - t[sk].x) * 4); b->sy = (s16)(ry - t[sk].y);
					b->w = (s16)(rw * 4); b->h = rh;
					b->dx = (s16)((dx - t[dk].x) * 4); b->dy = (s16)(dy - t[dk].y);
				}
				m.r[2] = 0; m.pc = m.r[31];
				continue;
			}
			if (m.pc >= 0x80010000u && m.pc < LOAD_AT) {
				m.r[2] = 0; m.pc = m.r[31]; continue;
			}
			if (!bust_mips_step(&m)) {
				break;
			}
		}
		}
		bust_mips_free(&m);
	}
	return n;
}

bool bust_extract_attack(u8 const *exe, size_t exe_size, u8 const *dfs, size_t dfs_size, int const id, int *const tex_entry,
	u8 uv[14][2], u8 origin[2], s16 vec[2][3], u8 rows[4], s16 tab[14], s16 cells[16][4], s16 points[4][3])
{
	/* per port: the descriptor of the dancer's own table the effects use, and the overlay addresses of the frame table,
	 * the two node offsets (SVECTOR, or VECTOR where `lv`) and the palette rows (0 when the effect has none). HEAT: descriptor 1, frames
	 * 0x801dca90; STRI: descriptor 1, the beam's ends 0x801dbcfc / 0x801dbd04, the sparks' rows 0x801dbcf8; FRIE: descriptor 1. */
	static struct { int id; int tim; u32 uv, vec0, vec1, rows, tab, cells, points; int lv; } const PORTS[] = {
		{ 0, 1, 0x801dca90u, 0, 0, 0, 0, 0, 0, 0 },
		{ 1, 1, 0, 0x801dbcfcu, 0x801dbd04u, 0x801dbcf8u, 0, 0, 0, 0 },
		{ 2, 1, 0, 0, 0, 0, 0, 0, 0, 0 },
		{ 3, 1, 0, 0x801dbf20u, 0x801dbf28u, 0, 0, 0, 0, 0 },   /* HAM: the held prop's offset 0x801dbf20, the hand billboards' 0x801dbf28 */
		{ 4, -1, 0, 0, 0, 0, 0, 0, 0, 0 },   /* KERY: the shared effects sheet */
		{ 5, 1, 0, 0, 0, 0, 0, 0, 0, 0 },    /* SYOW: descriptor 1 (0x80057ec0[side]) */
		{ 6, 1, 0, 0, 0, 0, 0, 0, 0, 0 },    /* PINK: descriptor 1 (0x80057ec4[side]) */
		{ 7, 1, 0, 0x801dc7bcu, 0x801dc7bcu, 0, 0, 0, 0, 0 },   /* KITY: the glow's offset 0x801dc7bc (the effect draws no texture) */
		{ 8, 1, 0, 0, 0, 0, 0, 0, 0, 0 },    /* HIRO: descriptor 1 (0x80057ecc[side]) */
		{ 9, 0, 0, 0, 0, 0, 0x801dcf44u, 0x801dcec4u, 0x801dcf7cu, 0 },   /* GAS: descriptor 0 (0x80057ed0[side] + 0xe..), the prop heights 0x801dcf44 (s32), the smoke's cells 0x801dcec4 and offsets 0x801dcf7c (VECTOR) */
		{ 10, 1, 0, 0, 0, 0, 0, 0, 0, 0 },   /* KAPO: the effect draws no texture */
		{ 11, 1, 0, 0x801dc9acu, 0x801dc9acu, 0, 0, 0, 0, 1 },   /* ROBO: descriptor 1 (0x80057ed8[side]), the shots' start 0x801dc9ac (a VECTOR: ApplyMatrixLV) */
		{ 12, 1, 0, 0, 0, 0, 0, 0, 0, 0 },   /* PET: descriptor 1 (0x80057edc[side]) */
		{ 13, 1, 0, 0x801dbd4cu, 0x801dbd54u, 0, 0, 0, 0, 0 },   /* SHOP: the held prop's offset 0x801dbd4c, the hand billboards' 0x801dbd54 */
	};
	int k = -1;
	for (size_t i = 0; i < sizeof PORTS / sizeof PORTS[0]; i++) {
		if (PORTS[i].id == id) {
			k = (int)i;
		}
	}
	u32 ovl_size = 0;
	u8 const *ovl = k >= 0 && dfs && exe && exe_size > 0x800 ? dbi_entry(dfs, dfs_size, &ovl_size) : NULL;
	if (!ovl) {
		return false;
	}
	memset(uv, 0, 28); memset(vec, 0, 2 * 3 * sizeof(s16)); memset(rows, 0, 4); memset(tab, 0, 14 * sizeof(s16));
	memset(cells, 0, 16 * 4 * sizeof(s16)); memset(points, 0, 4 * 3 * sizeof(s16));
	#define OFF(a) (bust_ra(a) - bust_ra(LOAD))   /* a PAL overlay address as an offset into this edition's overlay */
	#define IN(a, n) (OFF(a) < ovl_size && OFF(a) + (n) <= ovl_size)
	if (PORTS[k].uv && !IN(PORTS[k].uv, 28)) {
		return false;
	}
	if (PORTS[k].vec0 && (!IN(PORTS[k].vec0, 6) || !IN(PORTS[k].vec1, 6))) {
		return false;
	}
	if (PORTS[k].rows && !IN(PORTS[k].rows, 4)) {
		return false;
	}
	if (PORTS[k].tab && !IN(PORTS[k].tab, 56)) {
		return false;
	}
	if (PORTS[k].cells && !IN(PORTS[k].cells, 128)) {
		return false;
	}
	if (PORTS[k].points && !IN(PORTS[k].points, 60)) {
		return false;
	}
	int n = 0;
	for (u32 p = PLAYER_TABLE; n < 16; p += 0x30, n++) {
		u32 const name = exe_word(exe, exe_size, bust_ra(p)), o = name - 0x80010000u + 0x800u;
		if (!name || o >= exe_size || !exe[o]) {
			break;
		}
	}
	*tex_entry = PORTS[k].tim < 0 ? -1 : n + 1 + PORTS[k].tim;   /* the player table, the overlay, then the dancer's own TIMs */
	if (PORTS[k].uv) {
		for (int f = 0; f < 14; f++) {
			uv[f][0] = ovl[OFF(PORTS[k].uv + 2 * f)]; uv[f][1] = ovl[OFF(PORTS[k].uv + 2 * f + 1)];
		}
	}
	if (PORTS[k].vec0) {
		u32 const va[2] = { PORTS[k].vec0, PORTS[k].vec1 };
		for (int e = 0; e < 2; e++) {
			for (int c = 0; c < 3; c++) {   /* an SVECTOR, or a VECTOR (s32) for the ports passing it to ApplyMatrixLV */
				if (!PORTS[k].lv) {
					vec[e][c] = (s16)(ovl[OFF(va[e] + 2 * c)] | ovl[OFF(va[e] + 2 * c + 1)] << 8);
				} else {   /* the low half; ROBO's z ends the file (0x801dc9b6), its high half the zeroed memory past it */
					u32 const o = OFF(va[e] + 4 * c);
					vec[e][c] = (s16)(o + 1 < ovl_size ? (ovl[o] | ovl[o + 1] << 8) : 0);
				}
			}
		}
	}
	if (PORTS[k].rows) {
		for (int f = 0; f < 4; f++) {
			rows[f] = ovl[OFF(PORTS[k].rows + f)];
		}
	}
	if (PORTS[k].tab) {
		for (int f = 0; f < 14; f++) {
			tab[f] = (s16)(ovl[OFF(PORTS[k].tab + 4 * f)] | ovl[OFF(PORTS[k].tab + 4 * f + 1)] << 8);
		}
	}
	#define OB(a) ((u32)ovl[OFF(a)])
	if (PORTS[k].cells) {   /* {u8 u, -, u8 v, -, s16 w, s16 h} */
		for (int f = 0; f < 16; f++) {
			u32 const a = PORTS[k].cells + 8u * (u32)f;
			cells[f][0] = (s16)OB(a); cells[f][1] = (s16)OB(a + 2);
			cells[f][2] = (s16)(OB(a + 4) | OB(a + 5) << 8); cells[f][3] = (s16)(OB(a + 6) | OB(a + 7) << 8);
		}
	}
	if (PORTS[k].points) {   /* VECTORs (s32 x, y, z, pad), read as s16 */
		for (int f = 0; f < 4; f++) {
			for (int c = 0; c < 3; c++) {
				u32 const a = PORTS[k].points + 16u * (u32)f + 4u * (u32)c; points[f][c] = (s16)(OB(a) | OB(a + 1) << 8);
			}
		}
	}
	#undef OB
	#undef IN
	#undef OFF
	u32 const pos = PORTS[k].tim < 0 ? 0 : exe_word(exe, exe_size, bust_ra(TIM_POSITIONS) + 8u * (u32)PORTS[k].tim + 4);
	u32 const ix = pos & 0xffff, iy = pos >> 16;
	origin[0] = (u8)((ix % 64) * 4);   /* a 4bpp image: four texels a halfword */
	origin[1] = (u8)(iy % 256);
	return true;
}
