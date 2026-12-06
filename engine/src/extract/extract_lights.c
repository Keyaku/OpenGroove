/* extract_lights.c — a stage's initial lights (see tools/stage/stage_params.py).
 *
 * The stage overlay's setup calls scene_lights_set (0x8002ad70) with three arrays: a0 the back colours (u32 x 3, bytes
 * r g b), a1 the colour matrices (0x20 bytes each: 9 s16), a2 the direction eulers (0x18 bytes each: three SVECTORs; the
 * first and the third are the light's two euler triples). Index 0 is light 0 (the stage context's), 1 and 2 the
 * dancers'. The setup runs as for the floor (EXE helpers stubbed); the arguments are taken at the call and the arrays
 * read once the setup has returned.
 *
 * A setup that does not call it (HIRO's) leaves the EXE's defaults in place and copies whole matrices over them itself:
 * the defaults are put where the EXE puts them, the setup and one pass of the frame function run, and their word stores
 * into the light blocks are applied. A halfword store is a column the stage changes as it plays (HIRO's floor colour): a
 * stage script's work, not the initial set. */
#include "extract_lights.h"

#include <string.h>

#include "../emu/overlay.h"
#include "../util/bust_a_groove.h"

#define SCENE_LIGHTS_SET 0x8002ad70u

typedef struct { bool hit; u32 a0, a1, a2; } capture;

static void on_call(void *user, bust_mips *m)
{
	capture *c = (capture *)user;
	if (m->pc == bust_ra(SCENE_LIGHTS_SET) && !c->hit) {
		c->hit = true; c->a0 = m->r[4]; c->a1 = m->r[5]; c->a2 = m->r[6];
	}
}

/* The EXE's defaults: stage_load (0x8003a674) writes the stage context's light matrix (0x800593ec) at +0x20, its colour
 * matrix (0x800593cc) at +0x40 and its back colour (the immediate of 0x8003a7dc) at +0x60; the dancer finishers
 * (0x8003a9cc, 0x8003abc4) a dancer block's light matrix at +0x4400, colour matrix (0x800593ac) at +0x4420 and back colour
 * (the immediate of 0x8003aa38) at +0x4440. */
#define LIGHT_MATRIX 0x800593ecu
#define STAGE_COLOURS 0x800593ccu
#define DANCER_COLOURS 0x800593acu
#define STAGE_BK_IMM 0x8003a7dcu
#define DANCER_BK_IMM 0x8003aa38u
#define STAGE_CTX_PTR 0x80097a2cu
#define DANCER_PTRS 0x800693e8u   /* player 1, its partner, player 2, its partner */
#define DANCER_BLOCK 0x4400u
#define SCRATCH_CTX 0x80180000u   /* free memory of the harness for the stage context and the two dancers' blocks */
#define SCRATCH_BLOCK(k) (0x80188000u + 0x8000u * (u32)(k))

/* the light blocks as the word stores leave them: [0] the stage's (+0x20..+0x60), [1] and [2] the dancers' (+0x4400..) */
typedef struct { u32 base[3]; u8 block[3][0x40]; } word_stores;

static void on_word(void *user, u32 const addr, u32 const value)
{
	word_stores *w = (word_stores *)user;
	for (int k = 0; k < 3; k++) {
		if (addr >= w->base[k] && addr + 4 <= w->base[k] + 0x40) {
			wr32(w->block[k] + (addr - w->base[k]), value);
		}
	}
}

/* the 8-bit immediate of an `addiu rt, zero, imm` at a PAL EXE address */
static bool bk_imm(bust_mips const *m, u32 const at, u8 *const out)
{
	u32 const w = bust_mips_r(m, bust_ra(at), 4);
	if ((w >> 26) != 0x09 || ((w >> 21) & 31) != 0 || (w & 0xffff) > 0xff) {
		return false;
	}
	*out = (u8)(w & 0xff);
	return true;
}

static bool copies_over_defaults(u8 const *exe, size_t exe_size, u8 const *dbi, size_t dbi_size, int const stage_id, bust_lights_def *const out)
{
	bust_mips m;
	if (!bust_mips_init(&m, BUST_GTE_TAG)) {
		return false;
	}
	u32 code_size = 0;
	bool ok = false;
	u8 bk_stage, bk_dancer;
	if (bust_ovl_load(&m, exe, exe_size, dbi, dbi_size, BUST_OVL_STAGE_LOAD, &code_size) && bk_imm(&m, STAGE_BK_IMM, &bk_stage)
		&& bk_imm(&m, DANCER_BK_IMM, &bk_dancer)) {
		word_stores w = { { SCRATCH_CTX + 0x20, SCRATCH_BLOCK(0) + DANCER_BLOCK, SCRATCH_BLOCK(1) + DANCER_BLOCK }, { { 0 } } };
		for (int k = 0; k < 3; k++) {
			for (u32 j = 0; j < 0x20; j++) {
				w.block[k][j] = bust_mips_rb(&m, bust_ra(LIGHT_MATRIX) + j);
				w.block[k][0x20 + j] = bust_mips_rb(&m, bust_ra(k ? DANCER_COLOURS : STAGE_COLOURS) + j);
			}
			for (u32 j = 0; j < 0x40; j++) {
				bust_mips_wb(&m, w.base[k] + j, w.block[k][j]);
			}
		}
		bust_mips_w(&m, bust_ra(STAGE_CTX_PTR), SCRATCH_CTX, 4);
		bust_mips_w(&m, bust_ra(DANCER_PTRS), SCRATCH_BLOCK(0), 4);
		bust_mips_w(&m, bust_ra(DANCER_PTRS) + 8, SCRATCH_BLOCK(1), 4);
		u32 const desc = bust_mips_r(&m, bust_ra(BUST_OVL_DESC_TBL + 4u * (u32)stage_id), 4);
		for (u32 k = 0; k < 16; k++) {
			bust_mips_w(&m, desc + 0x30 * k + 0x14, 0x100 + k, 2);
			bust_mips_w(&m, desc + 0x30 * k + 0x16, k, 2);
		}
		m.on_store32 = on_word;
		m.store_user = &w;
		bust_ovl_run run = { .code_lo = BUST_OVL_STAGE_LOAD, .code_hi = BUST_OVL_STAGE_LOAD + code_size, .max_instructions = 20000000u };
		(void)bust_ovl_call(&m, &run, bust_mips_r(&m, bust_ra(BUST_OVL_SETUP_TBL + 4u * (u32)stage_id), 4), BUST_OVL_BUF);
		(void)bust_ovl_call(&m, &run, bust_mips_r(&m, bust_ra(BUST_OVL_FRAME_TBL + 4u * (u32)stage_id), 4), SCRATCH_CTX);
		/* the engine's order: lights 1 and 2 (the dancers'), then light 0 (the stage's) */
		static int const order[3] = { 1, 2, 0 };
		for (int i = 0; i < 3; i++) {
			u8 const *const b = w.block[order[i]];
			bust_light_def *const l = &out->light[i];
			for (int j = 0; j < 9; j++) {
				l->dir[j] = (s16)rd16(b + 2 * j); l->lcm[j] = (s16)rd16(b + 0x20 + 2 * j);
			}
			l->has_dir = 1;
			l->bk[0] = l->bk[1] = l->bk[2] = order[i] ? bk_dancer : bk_stage;
		}
		out->present = true;
		ok = true;
	}
	bust_mips_free(&m);
	return ok;
}

/* The setup's lights, with dancer slot 0's object (*0x800693e8) carrying the CPU flag (CharStruct + 5) when `cpu0`: ROBO's
 * setup (0x801e58e8..0x801e5980) takes a second set then (the harness's scene kind 0x800615b8 is 0, so the flag is what
 * it tests). */
static bool setup_lights(u8 const *exe, size_t exe_size, u8 const *dbi, size_t dbi_size, int const stage_id, bool const cpu0,
	bust_lights_def *const out)
{
	memset(out, 0, sizeof *out);
	bust_mips m;
	if (!bust_mips_init(&m, BUST_GTE_TAG)) {
		return false;
	}
	u32 code_size = 0;
	capture c = { false, 0, 0, 0 };
	bool ok = false;
	if (bust_ovl_load(&m, exe, exe_size, dbi, dbi_size, BUST_OVL_STAGE_LOAD, &code_size)) {
		u32 const desc = bust_mips_r(&m, bust_ra(BUST_OVL_DESC_TBL + 4u * (u32)stage_id), 4);
		for (u32 k = 0; k < 16; k++) {
			bust_mips_w(&m, desc + 0x30 * k + 0x14, 0x100 + k, 2);
			bust_mips_w(&m, desc + 0x30 * k + 0x16, k, 2);
		}
		if (cpu0) {
			bust_mips_w(&m, bust_ra(DANCER_PTRS), SCRATCH_BLOCK(0), 4);
			bust_mips_wb(&m, SCRATCH_BLOCK(0) + 5, 1);
		}
		bust_ovl_run run = { .code_lo = BUST_OVL_STAGE_LOAD, .code_hi = BUST_OVL_STAGE_LOAD + code_size, .max_instructions = 20000000u, .on_exe_call = on_call, .user = &c };
		(void)bust_ovl_call(&m, &run, bust_mips_r(&m, bust_ra(BUST_OVL_SETUP_TBL + 4u * (u32)stage_id), 4), BUST_OVL_BUF);
		if (c.hit) {
			/* the engine's order: lights 1 and 2 (the dancers'), then light 0 (the stage's) */
			static int const order[3] = { 1, 2, 0 };
			for (int i = 0; i < 3; i++) {
				int const src = order[i];
				bust_light_def *const l = &out->light[i];
				u32 const col = bust_mips_r(&m, c.a0 + 4u * (u32)src, 4);
				l->bk[0] = (u8)col; l->bk[1] = (u8)(col >> 8); l->bk[2] = (u8)(col >> 16);
				for (int j = 0; j < 9; j++) {
					l->lcm[j] = (s16)bust_mips_r(&m, c.a1 + 0x20u * (u32)src + 2u * (u32)j, 2);
				}
				for (int j = 0; j < 3; j++) {
					l->e0[j] = (s16)bust_mips_r(&m, c.a2 + 0x18u * (u32)src + 2u * (u32)j, 2);
					l->e2[j] = (s16)bust_mips_r(&m, c.a2 + 0x18u * (u32)src + 16u + 2u * (u32)j, 2);
				}
			}
			out->present = true;
			ok = true;
		}
	}
	bust_mips_free(&m);
	if (!ok && !c.hit && code_size) {
		return copies_over_defaults(exe, exe_size, dbi, dbi_size, stage_id, out);
	}
	return ok;
}

bool bust_extract_stage_lights(u8 const *const exe, size_t const exe_size, u8 const *const dbi, size_t const dbi_size, int const stage_id,
	bust_lights_def *const out, bust_lights_def *const alt)
{
	if (!setup_lights(exe, exe_size, dbi, dbi_size, stage_id, false, out)) {
		return false;
	}
	if (alt) {
		static bust_lights_def other;
		if (!setup_lights(exe, exe_size, dbi, dbi_size, stage_id, true, &other) || !memcmp(&other, out, sizeof other)) {
			memset(alt, 0, sizeof *alt);
		} else {
			*alt = other;
		}
	}
	return true;
}

/* The retarget sites (the address of each site's code in the comment): the trigger, the overlay addresses of the colour
 * words (stride 4), the colour matrices (stride 0x20) and the direction eulers (three SVECTOR, stride 0x18), 0 when the
 * site does not set them, the blends' interval, and for the tier-2 pair the slti that compares the beat count (the frame function 0x801e2f34:
 * slti v0, v0, 0xa1). */
static struct { char const *code; bust_light_trigger trigger; u32 col, mat, eul; s32 interval; u32 beat_slti; } const SITES[] = {
	{ "STRI", BUST_LR_TIER1, 0, 0x801e2998u, 0x801e29f8u, 60, 0 },              /* 0x801e26c0 */
	{ "STRI", BUST_LR_TIER_NOT1, 0, 0x801e2a40u, 0, 60, 0 },                    /* 0x801e27e8 */
	{ "FRIE", BUST_LR_TIER1, 0x801e47c0u, 0x801e47ccu, 0x801e482cu, 60, 0 },    /* 0x801e4144 */
	{ "FRIE", BUST_LR_TIER_NOT1, 0x801e4874u, 0x801e4880u, 0x801e48e0u, 60, 0 },/* 0x801e42c4 */
	{ "FRIE", BUST_LR_PROP, 0x801e4928u, 0x801e4934u, 0, 60, 0 },               /* 0x801e4464: the prop-driven word 0x801e5cf0; no eulers */
	{ "KERY", BUST_LR_TIER1, 0x801e392cu, 0x801e3938u, 0, 60, 0 },              /* 0x801e2538: no eulers (KERY spins them) */
	{ "KERY", BUST_LR_TIER_NOT1, 0x801e3998u, 0x801e39a4u, 0x801e3a04u, 60, 0 },/* 0x801e2614 */
	{ "SYOW", BUST_LR_TIER_NOT1, 0x801e4dbcu, 0x801e4dc8u, 0x801e4e28u, 60, 0 },/* 0x801e4ac8 */
	{ "PINK", BUST_LR_TIER_NOT1, 0, 0x801e356cu, 0, 60, 0 },                    /* 0x801e3270 */
	{ "KITY", BUST_LR_TIER1, 0x801e4984u, 0x801e4990u, 0x801e49f0u, 60, 0 },    /* 0x801e4544 */
	{ "KITY", BUST_LR_TIER_NOT1, 0x801e4a38u, 0x801e4a44u, 0x801e4aa4u, 60, 0 },/* 0x801e46c4 */
	{ "KAPO", BUST_LR_TIER2_LATE, 0x801e4518u, 0x801e4524u, 0x801e4584u, 60, 0x801e2f88u },/* 0x801e2fb4 */
	{ "KAPO", BUST_LR_TIER2_EARLY, 0x801e45ccu, 0x801e45d8u, 0x801e4638u, 60, 0x801e2f88u },/* 0x801e3134 */
	{ "HEAT", BUST_LR_FLICKER_A, 0, 0x801e4974u, 0, 4, 0 },                     /* 0x801e43b8, even count */
	{ "HEAT", BUST_LR_FLICKER_B, 0, 0x801e4a1cu, 0, 4, 0 },                     /* 0x801e43b8, odd count */
};

static u32 ovl_u(u8 const *const ovl, size_t const n, u32 const addr, int const bytes)
{
	u32 off = bust_ra(addr) - BUST_OVL_STAGE_LOAD, v = 0;
	for (int i = 0; i < bytes; i++) {
		v |= (off + (u32)i < n ? (u32)ovl[off + (u32)i] : 0u) << (8 * i);
	}
	return v;
}

int bust_extract_light_retargets(u8 const *dbi, size_t dbi_size, char const *code, bust_light_retarget *out, int max)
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
		if (strcmp(SITES[i].code, code) != 0) {
			continue;
		}
		bust_light_retarget *const r = &out[count++];
		memset(r, 0, sizeof *r);
		r->trigger = SITES[i].trigger;
		r->interval = SITES[i].interval;
		r->blends = (SITES[i].col ? BUST_LR_COLOUR : 0) | (SITES[i].mat ? BUST_LR_MATRIX : 0) | (SITES[i].eul ? BUST_LR_EULER : 0);
		r->nkeys = 3;
		if (SITES[i].beat_slti) {
			r->beat = (s16)ovl_u(ovl, n, SITES[i].beat_slti, 2);
		}
		for (int side = 0; side < 3; side++) {
			u32 const light = side < 2 ? (u32)side + 1 : 0;   /* the engine's order: lights 1, 2, then light 0 */
			bust_light_key *const k = &r->key[side];
			if (SITES[i].col) {
				u32 const w = ovl_u(ovl, n, SITES[i].col + 4 * light, 4);
				k->bk[0] = (u8)w; k->bk[1] = (u8)(w >> 8); k->bk[2] = (u8)(w >> 16);
			}
			if (SITES[i].mat) {
				for (u32 j = 0; j < 9; j++) {
					k->lcm[j] = (s16)ovl_u(ovl, n, SITES[i].mat + 0x20 * light + 2 * j, 2);
				}
			}
			if (SITES[i].eul) {
				for (u32 j = 0; j < 3; j++) {
					k->e0[j] = (s16)ovl_u(ovl, n, SITES[i].eul + 0x18 * light + 2 * j, 2);
					k->e2[j] = (s16)ovl_u(ovl, n, SITES[i].eul + 0x18 * light + 0x10 + 2 * j, 2);
				}
			}
		}
	}
	return count;
}
