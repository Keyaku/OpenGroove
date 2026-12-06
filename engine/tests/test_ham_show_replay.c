/* test_ham_show_replay.c — HAM's figure and counter digits (scripts/stages/figure.lua and counter_digits.lua with HAM's
 * parameters) against a per-frame capture of the real game.
 *
 * tools/trace/battle_dump.lua on stage 3, player 1's score at tier 1 from battle frame 600 and tier 2 from 1200, with
 * BD_REGIONS="0x801e41c4:0x4,0x801e46dc:0x10,0x801e3fa0:0x4,0x80077534:0x4" writes per battle frame the figure's clock
 * (u16 0x801e41c4) and clip (u8 0x801e41c6), the digits wanted (0x801e46dc, two rows of four bytes) and shown (0x801e46e4),
 * the fixed-pattern flag (0x801e3fa0) and the frame counter (0x80077534). In a loaded HAM round, for every changed frame the
 * test sets the scripts' state from the frame, steps them one game frame (the next frame's tier and dt; the digits at the
 * frame counter of either frame, after up to 64 rand draws) and compares.
 *
 * Capture: proprietary/re/ham/show.bin (or BUST_HAM_SHOW_CAPTURE); game data, skipped without it.
 */
#include "../src/app/battle_setup.h"
#include "../src/app/stage_behaviours.h"
#include "../src/script/content.h"
#include "../src/script/stage_script.h"
#include "testutil.h"

enum { BLK = 16 + 4 + 0x10 + 4 + 4 };
#define FIG(m) ((m) + 16)
#define WANT(m) ((m) + 20)
#define SHOWN(m) ((m) + 28)
#define FLAG(m) ((m) + 36)
#define TICK(m) ((m) + 40)

static int index_of(char const *const name)
{
	bust_stage_def const *const sd = bust_content_stage(3);
	for (int k = 0; sd && k < sd->script_count; k++) {
		if (!strcmp(sd->scripts[k], name)) {
			return k;
		}
	}
	return -1;
}

static int rows(char *const o, char const *const name, u8 const *const p)
{
	return sprintf(o, "%s = { { %d, %d, %d, %d }, { %d, %d, %d, %d } }", name, p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	char root[1024], p[1200];
	char const *const env = getenv("BUST_HAM_SHOW_CAPTURE");
	if (env && *env) {
		snprintf(p, sizeof p, "%s", env);
	} else if (bust_test_repo_root(".", root, sizeof root)) {
		snprintf(p, sizeof p, "%s/proprietary/re/ham/show.bin", root);
	} else {
		printf("no capture; skipped\nOK\n"); return 0;
	}
	blob d;
	if (!blob_read_file(&d, p)) {
		printf("no capture %s; skipped\nOK\n", p); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as || !bust_content_ensure_default(as)) {
		printf("no content; skipped\nOK\n"); return 0;
	}
	bust_renderer *const r = bust_gfx_create(512, 256);
	static bust_scene sc;
	bust_scene_init(&sc);
	static bust_battle_state b;
	bust_battle_start(&b, as, 7, 0, 1, 3);
	static bust_battle_setup st;
	bust_setup_init(&st, as, r, &sc);
	if (!bust_setup_load_round(&st, &b)) {
		printf("FAIL: the HAM round\n"); return 1;
	}
	int const fi = index_of("stages.figure"), di = index_of("stages.counter_digits");
	if (fi < 0 || di < 0 || !bust_stage_script_eval(fi, "self.on", 0)) {
		printf("FAIL: the scripts\n"); return 1;
	}
	int frames = (int)(d.size / BLK), fig_steps = 0, fig_ok = 0, dig_steps = 0, dig_ok = 0, searched = 0, switches = 0;
	char e[1600], w0[80], s0[80], w1[80], s1[80];
	for (int i = 0; i + 1 < frames; i++) {
		u8 const *const m0 = d.data + (size_t)i * BLK, *const m1 = m0 + BLK;
		if (rd32(m1) != rd32(m0) + 1) {
			continue;
		}
		int const tier = (int)rd32(m1 + 8), dt = (int)(s32)rd32(m1 + 12);
		if (memcmp(FIG(m0), FIG(m1), 3)) {
			fig_steps++;
			if (FIG(m0)[2] != FIG(m1)[2]) {
				switches++;
			}
			snprintf(e, sizeof e, "(function() self.t, self.clip = %u, %u require('stages.figure').advance(self, %d, %d) return self.t == %u and "
				"self.clip == %u end)()", rd16(FIG(m0)), FIG(m0)[2], tier, dt, rd16(FIG(m1)), FIG(m1)[2]);
			if (bust_stage_script_eval(fi, e, 0) == 1) {
				fig_ok++;
			} else if (fig_steps - fig_ok <= 6) {
				printf("  figure: frame %u clock %u clip %u -> %u %u\n", rd32(m0), rd16(FIG(m0)), FIG(m0)[2], rd16(FIG(m1)), FIG(m1)[2]);
			}
		}
		if (memcmp(WANT(m0), WANT(m1), 20) || *FLAG(m0) != *FLAG(m1)) {
			dig_steps++;
			rows(w0, "self.want", WANT(m0)); rows(s0, "self.shown", SHOWN(m0));
			rows(w1, "w", WANT(m1)); rows(s1, "s", SHOWN(m1));
			bool done = false;
			for (int n = 0; n <= 64; n++) {
				if (done) {
					break;
				}
				for (int which = 0; which < 2; which++) {
					if (done) {
						break;
					}
					snprintf(e, sizeof e, "(function() %s %s self.fixed_done = %s self.rng = bust.math.rng(0) self.rng:set(%u) for _ = 1, %d do self.rng:next() end "
						"require('stages.counter_digits').frame(self, { tick = %u }, %d) local %s local %s "
						"for r = 1, 2 do for c = 1, 4 do if self.want[r][c] ~= w[r][c] or self.shown[r][c] ~= s[r][c] then return false end end end "
						"return self.fixed_done == %s end)()", w0, s0, *FLAG(m0) ? "true" : "false", rd32(m0 + 4), n, rd32(which ? TICK(m0) : TICK(m1)), dt,
						w1, s1, *FLAG(m1) ? "true" : "false");
					if (bust_stage_script_eval(di, e, 0) == 1) {
						done = true;
						if (n) {
							searched++;
						}
					}
				}
			}
			if (done) {
				dig_ok++;
			} else if (dig_steps - dig_ok <= 6) {
				printf("  digits: frame %u differs\n", rd32(m0));
			}
		}
	}
	printf("figure: %d of %d changed frames step (%d clip switches); digits: %d of %d (%d with rand draws first)\n", fig_ok, fig_steps,
		switches, dig_ok, dig_steps, searched);
	bust_setup_free(&st);
	bust_gfx_destroy(r);
	blob_free(&d);
	if (fig_ok != fig_steps || dig_ok != dig_steps || !fig_steps || !dig_steps) {
		printf("FAIL\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
