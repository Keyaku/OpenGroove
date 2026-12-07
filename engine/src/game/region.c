/* region.c — the disc's edition and the PAL -> other-edition address translation (region.h). */
#include "region.h"

#include <stdlib.h>
#include <string.h>

#include "../format/assets.h"
#include "../format/lang.h"

static bust_region g_region = BUST_REGION_PAL;
static bool g_detected;

bust_region bust_region_get(void) { return g_region; }

void bust_region_set(bust_region r)
{
	g_region = (r >= 0 && r < BUST_REGION_COUNT) ? r : BUST_REGION_PAL;
	bust_lang_set_unlocalised(bust_edition_get()->path_alias, bust_edition_get()->path_alias_count);
}

/* The Japanese disc's names for the English files (.claude/docs/decomp/japan.md "The disc"): one language, no locale letter. */
static bust_path_alias const JA_PATHS[] = {
	{ "PLAYER1E/", "PLAYER1/" }, { "PLAYER3E/", "PLAYER3/" }, { "STAGEE/", "STAGE/" },
	{ "DFS1/G_COMM_E.DFS", "DFS1/G_COMMON.DFS" }, { "DFS1/JOCYUS_E.DFS", "DFS1/JOCYUSEP.DFS" },
	{ "DFS1/PRACTI_E.DFS", "DFS1/PRACTICE.DFS" }, { "DFS1/SELECT_E.BPE", "DFS1/SELECT.BPE" },
};

static bust_edition const EDITION[BUST_REGION_COUNT] = {
	[BUST_REGION_PAL] = { .art = BUST_ART_INTL, .lang_tables = true, .logos = 5, .menu_song = 0x1e, .select_song = 0x1f,
		.late_move_armed = true, .credits_tick_div = 1, .option_page0_rows = 4, .xa_songs = 40 },
	[BUST_REGION_NTSC_U] = { .art = BUST_ART_INTL, .lang_tables = true, .logos = 5, .menu_song = 0x1e, .select_song = 0x1f,
		.late_move_armed = true, .credits_tick_div = 1, .option_page0_rows = 4, .xa_songs = 40 },
	/* SLPS_012.32: the songs from ADVER 0x80098e14, SELECT 0x80098a1c, SELECT2P 0x800989bc; the credits' 0xf0 - counter / 2
	 * (ENDING 0x80099a48); score_move_result 0x8001fd44 / 0x8001ff18 sets the rejected flag alone (.claude/docs/decomp/japan.md) */
	[BUST_REGION_JA] = { .art = BUST_ART_JA, .lang_tables = false, .miss_x = 108, .logos = 4, .menu_song = 0x1c,
		.select_song = 0x1d, .confirm_circle = true, .late_move_armed = false, .credits_tick_div = 2, .option_page0_rows = 3,
		.xa_songs = 32, .path_alias = JA_PATHS, .path_alias_count = (u8)(sizeof JA_PATHS / sizeof JA_PATHS[0]) },
};

bust_edition const *bust_edition_get(void) { return &EDITION[g_region]; }

bool bust_region_is_ntsc(void) { return g_region != BUST_REGION_PAL; }

static char const *const NAME[BUST_REGION_COUNT] = { "PAL", "NTSC-U", "JA" };
static char const *const EXE[BUST_REGION_COUNT] = { "SCES_013.13", "SCUS_942.63", "SLPS_012.32" };

char const *bust_region_name(bust_region r) { return NAME[(r >= 0 && r < BUST_REGION_COUNT) ? r : 0]; }
char const *bust_region_exe_name(bust_region r) { return EXE[(r >= 0 && r < BUST_REGION_COUNT) ? r : 0]; }

bust_region bust_region_from_system_cnf(char const *const cnf, size_t const n)
{
	if (!cnf) {
		return BUST_REGION_COUNT;
	}
	size_t i = 0;
	while (i < n) {
		size_t e = i;
		while (e < n && cnf[e] != '\n' && cnf[e] != '\r') {
			e++;
		}
		/* KEY = VALUE, blanks around the '=' */
		size_t k = i;
		while (k < e && (cnf[k] == ' ' || cnf[k] == '\t')) {
			k++;
		}
		if (e - k >= 4 && !memcmp(cnf + k, "BOOT", 4)) {
			size_t v = k + 4;
			while (v < e && (cnf[v] == ' ' || cnf[v] == '\t')) {
				v++;
			}
			if (v < e && cnf[v] == '=') {
				v++;
				while (v < e && (cnf[v] == ' ' || cnf[v] == '\t')) {
					v++;
				}
				size_t end = e;
				while (end > v && (cnf[end - 1] == ' ' || cnf[end - 1] == '\t')) {
					end--;
				}
				if (end - v > 6 && !memcmp(cnf + v, "cdrom:", 6)) {
					v += 6;
					v += v < end && cnf[v] == '\\';
					for (int r = 0; r < BUST_REGION_COUNT; r++) {
						size_t const l = strlen(EXE[r]);
						if (end - v == l + 2 && !memcmp(cnf + v, EXE[r], l) && !memcmp(cnf + v + l, ";1", 2)) {
							return (bust_region)r;
						}
					}
				}
				return BUST_REGION_COUNT;   /* the BOOT line names no edition */
			}
		}
		i = e + 1;
	}
	return BUST_REGION_COUNT;
}

static bool has_file(struct bust_assets *a, char const *name)
{
	char semi[32];
	size_t n = 0;
	snprintf(semi, sizeof semi, "%s;1", name);
	return bust_assets_file(a, name, &n) || bust_assets_file(a, semi, &n);
}

bust_region bust_region_detect(struct bust_assets *const a)
{
	bust_region r = BUST_REGION_PAL;
	g_detected = a && has_file(a, EXE[BUST_REGION_PAL]);
	if (a && !g_detected) {
		if (has_file(a, EXE[BUST_REGION_NTSC_U])) {
			r = BUST_REGION_NTSC_U; g_detected = true;
		} else if (has_file(a, EXE[BUST_REGION_JA])) {
			r = BUST_REGION_JA; g_detected = true;
		}
	}
	bust_region_set(r);
	return r;
}

bool bust_region_detected(void) { return g_detected; }

bust_region bust_region_by_name(char const *const name)
{
	for (int r = 0; name && r < BUST_REGION_COUNT; r++) {
		if (!strcmp(name, NAME[r]) || !strcmp(name, EXE[r])) {
			return (bust_region)r;
		}
	}
	return BUST_REGION_COUNT;
}

bool bust_region_has_lang(int const lang)
{
	if (lang < 0 || lang > 4) {
		return false;
	}
	return g_region != BUST_REGION_JA || lang == 0;
}

int bust_region_hz(void) { return g_region == BUST_REGION_PAL ? 50 : 60; }

/* The video timing of each edition's console: GPU clock, cycles a line, lines a frame (region.h). */
static struct { f64 gpu_hz; int cycles, lines; } const VIDEO[BUST_REGION_COUNT] = {
	[BUST_REGION_PAL] = { 53203425.0, 3406, 314 },
	[BUST_REGION_NTSC_U] = { 53693175.0, 3413, 263 },
	[BUST_REGION_JA] = { 53693175.0, 3413, 263 },
};

f64 bust_region_vblank_hz(void) { return bust_region_vblank_hz_of(g_region); }

f64 bust_region_vblank_hz_of(bust_region r)
{
	if (r < 0 || r >= BUST_REGION_COUNT) {
		r = BUST_REGION_PAL;
	}
	return VIDEO[r].gpu_hz / ((f64)VIDEO[r].cycles * (f64)VIDEO[r].lines);
}

static bool lookup(bust_region_range const *const t, int const n, u32 const a, u32 *const out)
{
	int lo = 0, hi = n - 1;
	while (lo <= hi) {
		int const mid = (lo + hi) / 2;
		if (a < t[mid].pal_lo) {
			hi = mid - 1;
		} else if (a >= t[mid].pal_hi) {
			lo = mid + 1;
		} else {
			*out = t[mid].lo + (a - t[mid].pal_lo); return true;
		}
	}
	return false;
}

/* The slot overlays (PAL 0x801da7e4 / 0x801da7f0) and the stage overlay (PAL 0x801e1828). NTSC-U loads both 0x78 lower:
 * every in-overlay jal of the twelve stages and the dancers agrees (.claude/docs/decomp/ntsc.md). The Japanese EXE installs them
 * from a pointer table at 0x80010d24 (.claude/docs/decomp/japan.md "Overlays"): the first slot at 0x801d5888, the stage at
 * 0x801dcdf8. Its overlays' code differs from PAL's, so these deltas only place the overlay; an address inside one is
 * the same function only where the overlay's map says so. */
#define SLOT_LO 0x801da000u
#define PAL_SLOT 0x801da7f0u
/* player 2's copy of the slot overlay: the same file moved up by the slot's spacing (PAL 0x801de00c; the Japanese EXE's table
 * puts it at 0x801d9340, 0x3ab8 above its first; NTSC-U moves both by 0x78) */
#define PAL_SLOT2 0x801de00cu
#define STAGE_LO 0x801e1828u
#define OVL_HI 0x80200000u

typedef struct {
	bust_region_range const *exe;
	int const *exe_n;
	u32 slot_delta, stage_delta, mode_base;
	u32 slot_spacing;   /* the second slot's base above the first's */
	bust_region_range const *mode[BUST_OVL_MODE_COUNT];
	int const *mode_n[BUST_OVL_MODE_COUNT];
} edition_map;

static edition_map const MAPS[BUST_REGION_COUNT] = {
	[BUST_REGION_NTSC_U] = {
		bust_region_ntsc_exe, &bust_region_ntsc_exe_count, 0x78u, 0x78u, 0x8009cc50u, PAL_SLOT2 - PAL_SLOT,
		{ bust_region_ntsc_adver, bust_region_ntsc_ending, bust_region_ntsc_select, bust_region_ntsc_select2p,
			bust_region_ntsc_view },
		{ &bust_region_ntsc_adver_count, &bust_region_ntsc_ending_count, &bust_region_ntsc_select_count,
			&bust_region_ntsc_select2p_count, &bust_region_ntsc_view_count },
	},
	[BUST_REGION_JA] = {
		bust_region_ja_exe, &bust_region_ja_exe_count, PAL_SLOT - 0x801d5888u, STAGE_LO - 0x801dcdf8u, 0x80098758u, 0x801d9340u - 0x801d5888u,
		{ bust_region_ja_adver, bust_region_ja_ending, bust_region_ja_select, bust_region_ja_select2p, bust_region_ja_view },
		{ &bust_region_ja_adver_count, &bust_region_ja_ending_count, &bust_region_ja_select_count,
			&bust_region_ja_select2p_count, &bust_region_ja_view_count },
	},
};

static edition_map const *map(void) { return g_region == BUST_REGION_PAL ? NULL : &MAPS[g_region]; }

/* a thread's own: the extractors run the overlays on several threads at once */
static _Thread_local int g_stage = -1, g_slot = -1;
void bust_region_set_stage(int const id) { g_stage = id; }
int bust_region_stage(void) { return g_stage; }
void bust_region_set_slot(int const id) { g_slot = id; }

/* The current overlay's own map, for an address in the stage (stage) or slot area; NULL when the edition keeps PAL's
 * layout or no overlay is named. */
static bust_region_ovl_map const *ovl_map(bool const stage)
{
	if (g_region != BUST_REGION_JA) {
		return NULL;
	}
	if (stage) {
		return g_stage >= 0 && g_stage < 12 ? &bust_region_ja_stage[g_stage] : NULL;
	}
	return g_slot >= 0 && g_slot < 14 ? &bust_region_ja_slot[g_slot] : NULL;
}

/* An edition's own pointer the inverse map lacks (the Japanese EXE's strings, mostly) comes back from bust_ra_pal in the
 * KSEG1 mirror (0xa0000000 | its offset), the same memory on the console but never a PAL KSEG0 address, so bust_ra
 * recognises it and folds it back instead of translating it as PAL's. */
#define KSEG1 0xa0000000u
#define KSEG_MASK 0xe0000000u

static void unmapped(u32 const a)
{
	static _Thread_local u32 seen[32];
	static _Thread_local int n;
	for (int i = 0; i < n; i++) {
		if (seen[i] == a) {
			return;
		}
	}
	if (n < BUST_ARRAY_LEN(seen)) {
		seen[n++] = a;
	}
	bust_log("region: the PAL address 0x%08x has no %s equivalent in the map; used as is\n", a,
		bust_region_name(g_region));
}

u32 bust_ra(u32 const a)
{
	edition_map const *const m = map();
	if ((a & KSEG_MASK) == KSEG1) {
		return (a & ~KSEG_MASK) | 0x80000000u;
	}
	if (!m || a < 0x80010000u || a >= OVL_HI) {
		return a;
	}
	u32 out;
	/* player 2's slot: the address in the first slot's copy, moved by the edition's spacing */
	if (a >= PAL_SLOT2 - 0xcu && a < STAGE_LO) {
		return bust_ra(a - (PAL_SLOT2 - PAL_SLOT)) + m->slot_spacing;
	}
	if (a >= SLOT_LO) {
		/* the load points themselves: the payload's start, the code after its tag word, a whole DBI_ entry's start */
		if (a == STAGE_LO || a == STAGE_LO + 4u) {
			return a - m->stage_delta;
		}
		if (a == PAL_SLOT || a == PAL_SLOT - 0xcu) {
			return a - m->slot_delta;
		}
		bust_region_ovl_map const *const om = ovl_map(a >= STAGE_LO);
		if (om) {
			if (lookup(om->r, om->n, a, &out)) {
				return out;
			}
			unmapped(a);
		}
		return a - (a >= STAGE_LO ? m->stage_delta : m->slot_delta);
	}
	if (lookup(m->exe, *m->exe_n, a, &out)) {
		return out;
	}
	unmapped(a);
	return a;
}

/* The inverse tables: each forward table's ranges sorted by their edition address. */
typedef struct { u32 lo, hi, pal_lo; } inv_range;

static int cmp_inv(void const *const a, void const *const b)
{
	u32 const x = ((inv_range const *)a)->lo, y = ((inv_range const *)b)->lo;
	return x < y ? -1 : x > y;
}

static inv_range *inverse_of(bust_region_range const *const t, int const n)
{
	inv_range *const v = bust_calloc((size_t)(n ? n : 1), sizeof *v);
	if (!v) {
		return NULL;
	}
	for (int i = 0; i < n; i++) {
		v[i] = (inv_range){ t[i].lo, t[i].lo + (t[i].pal_hi - t[i].pal_lo), t[i].pal_lo };
	}
	qsort(v, (size_t)n, sizeof *v, cmp_inv);
	return v;
}

static bool lookup_inv(inv_range const *const t, int const n, u32 const a, u32 *const out)
{
	int lo = 0, hi = n - 1;
	while (lo <= hi) {
		int const mid = (lo + hi) / 2;
		if (a < t[mid].lo) {
			hi = mid - 1;
		} else if (a >= t[mid].hi) {
			lo = mid + 1;
		} else {
			*out = t[mid].pal_lo + (a - t[mid].lo); return true;
		}
	}
	return false;
}

u32 bust_ra_pal(u32 const a)
{
	edition_map const *const m = map();
	if (!m || a < 0x80010000u || a >= OVL_HI) {
		return a;
	}
	u32 const slot2 = PAL_SLOT - m->slot_delta + m->slot_spacing;
	if (a >= slot2 - 0xcu && a < STAGE_LO - m->stage_delta) {
		return bust_ra_pal(a - m->slot_spacing) + (PAL_SLOT2 - PAL_SLOT);
	}
	if (a >= SLOT_LO - m->slot_delta) {
		bool const stage = a >= STAGE_LO - m->stage_delta;
		bust_region_ovl_map const *const om = ovl_map(stage);
		if (om) {
			static inv_range *oinv[2][14];
			int const id = stage ? g_stage : g_slot;
			if (!oinv[stage][id]) {
				oinv[stage][id] = inverse_of(om->r, om->n);
			}
			u32 out;
			if (oinv[stage][id] && lookup_inv(oinv[stage][id], om->n, a, &out)) {
				return out;
			}
			return (a & ~KSEG_MASK) | KSEG1;
		}
		return a + (stage ? m->stage_delta : m->slot_delta);
	}
	static inv_range *inv[BUST_REGION_COUNT];
	if (!inv[g_region]) {
		inv[g_region] = inverse_of(m->exe, *m->exe_n);
	}
	u32 out;
	/* only an inverse that maps forward to the same address: the sparse maps' ranges can overlap on the edition's side */
	u32 back;
	if (inv[g_region] && lookup_inv(inv[g_region], *m->exe_n, a, &out) && lookup(m->exe, *m->exe_n, out, &back) && back == a) {
		return out;
	}
	return (a & ~KSEG_MASK) | KSEG1;
}

u32 bust_region_mode_overlay_base(void)
{
	edition_map const *const m = map();
	return m ? m->mode_base : 0x8009cca8u;
}

u32 bust_ra_ovl_pal(bust_mode_overlay const ovl, u32 const a)
{
	edition_map const *const m = map();
	if (!m) {
		return a;
	}
	static inv_range *inv[BUST_REGION_COUNT][BUST_OVL_MODE_COUNT];
	u32 out;
	if (ovl >= 0 && ovl < BUST_OVL_MODE_COUNT) {
		if (!inv[g_region][ovl]) {
			inv[g_region][ovl] = inverse_of(m->mode[ovl], *m->mode_n[ovl]);
		}
		if (inv[g_region][ovl] && lookup_inv(inv[g_region][ovl], *m->mode_n[ovl], a, &out)) {
			return out;
		}
	}
	return bust_ra_pal(a);
}

u32 bust_ra_ovl(bust_mode_overlay const ovl, u32 const a)
{
	edition_map const *const m = map();
	if (!m) {
		return a;
	}
	u32 out;
	if (ovl >= 0 && ovl < BUST_OVL_MODE_COUNT && lookup(m->mode[ovl], *m->mode_n[ovl], a, &out)) {
		return out;
	}
	if (a >= 0x8009cca8u && a < SLOT_LO) {   /* inside the mode overlays' area but not mapped */
		unmapped(a);
		return a;
	}
	return bust_ra(a);
}
