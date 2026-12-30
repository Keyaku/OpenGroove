/* test_floor.c — the stage floor (model/floor_tables.h) against the real game's floor packets.
 *
 * Two real frames: HIRO (a HEAT vs HIRO battle on the HIRO stage, the RAM dump named by BUST_FLOOR_RAM_HIRO, the neutral
 * camera) and FRIE (the frozen battle RAM, BUST_BATTLE_RAM or the repo's proprietary/re). Each frame's floor packets are
 * the POLY_FT4s on the floor TIM's texture page in the far end of an ordering table (0x8006b528 / 0x80071528, 4096
 * entries, ClearOTagR, walked from its head; tools/stage/floor_packets.py prints the same). Every packet must be one of the engine's floor tiles,
 * built by the floor path (bust_floor_quad_at, bust_floor_colour) and projected by the scene's projection with the RAM's
 * view matrix (0x80061410): the same screen corners, (u, v) at each, CLUT row and colour. HIRO's rows are its disco map
 * at 0x801e4740 (index z + x * 12, scripts/stages/pattern_floor.lua); FRIE's colour is NCDS under the stage context's light read from
 * the RAM (LCM = stage + 0x40, BK = stage + 0x60 with stage = *0x80097a2c, the light matrix *0x800693c0).
 * A third frame (BUST_FLOOR_RAM_UNDER, default proprietary/re/floor/FRIE_under.bin: FRIE's stage, player 1's score held at
 * 20000 from battle frame 400 and 50000 from 1200, the RAM at frame 2470, inside a turn cut whose eye is at y -383) has no
 * floor packet in either OT: the overlay skips its floor while the eye is below it, which the floor's extracted eye_above
 * says (app/scene.c).
 * ROBO (BUST_FLOOR_RAM_ROBO, default proprietary/re/floor/ROBO_900.bin: a battle on ROBO's stage, the RAM at a vsync with
 * a still camera): its tiles are turned and mirrored windows, so every tile of the table is held against the overlay's
 * own packet, drawn or not (check_grid: the setup's run of POLY_FT4s, the tiles once for each draw buffer), then the
 * frame's drawn tiles as the others'. Skips when a dump is absent. */
#include "../src/app/projection.h"
#include "../src/format/assets.h"
#include "../src/model/floor_tiles.h"
#include "../src/model/stage.h"
#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

/* The two draw buffers' OTs. The dump holds the frame being built (its packets from the view matrix in the RAM) and the
 * one on display (built with the previous frame's camera): the test takes the OT whose packets the RAM's camera
 * reproduces, which with a still camera (HIRO frames 663 / 963, FRIE) is both. */
static u32 const OT_BASES[2] = { 0x8006b528u, 0x80071528u };
#define OT_COUNT 4096u
#define VIEW_MTX 0x80061410u
enum { MAX_PKT = 1024 };

typedef struct {
	s16 x[4], y[4];
	u8 u[4], v[4];
	u16 clut, tpage;
	u32 rgb;
	u32 bin;   /* the OT entry it is linked from */
} packet;

static u32 R32(blob const *const b, u32 a) { a &= 0x1fffff; return a + 4 <= b->size ? rd32(b->data + a) : 0; }

/* The FT4 packets on texture page `tpage` (low 5 bits: x page and y page) in the OT's farthest FAR_BINS entries (the
 * floor's: HIRO puts it all in the head, FRIE in 4090..4095; HIRO's other prims on the page sit at 2304..2665),
 * walking the OT from its head. */
#define FAR_BINS 8u
static int floor_packets(blob const *const b, u32 const ot, u16 tpage, packet *const out, int const max)
{
	int n = 0;
	u32 const lo = ot & 0x1fffff, hi = lo + OT_COUNT * 4;
	if (R32(b, ot + 4) != (ot & 0xffffff)) {
		return -1;   /* not a cleared OT */
	}
	u32 a = hi - 4, idx = OT_COUNT - 1;
	for (int guard = 0; guard < 200000; guard++) {
		if (a >= lo && a < hi) {
			idx = (a - lo) / 4;
			if (idx < OT_COUNT - FAR_BINS) {
				break;
			}
		} else {
			u32 const tag = R32(b, a), w1 = R32(b, a + 4);
			if (tag >> 24 == 9 && ((w1 >> 24) & 0xfc) == 0x2c && n < max) {
				packet *const p = &out[n];
				for (int k = 0; k < 4; k++) {
					u32 const xy = R32(b, a + 8 + 8 * k), uv = R32(b, a + 12 + 8 * k);
					p->x[k] = (s16)(xy & 0xffff);
					p->y[k] = (s16)(xy >> 16);
					p->u[k] = (u8)(uv & 0xff);
					p->v[k] = (u8)((uv >> 8) & 0xff);
				}
				p->clut = (u16)(R32(b, a + 12) >> 16);
				p->tpage = (u16)(R32(b, a + 20) >> 16);
				p->rgb = w1 & 0xffffff;
				p->bin = idx;
				if ((p->tpage & 0x1f) == (tpage & 0x1f)) {
					n++;
				}
			}
		}
		u32 const nxt = R32(b, a) & 0xffffff;
		if (nxt == 0xffffff || nxt >= b->size) {
			break;
		}
		a = nxt;
	}
	return n;
}

/* The TIM's texture page (x / 64 | (y / 256) << 4) and its CLUT's VRAM y. */
static bool tim_place(bust_stage const *st, int tim, u16 *tpage, int *clut_y)
{
	size_t sz = 0;
	u8 const *d = bust_archive_raw(st->archive, st->tims[tim].res_index, &sz);
	if (!d || sz < 8 || rd32(d) != 0x10) {
		return false;
	}
	u32 flags = rd32(d + 4), o = 8;
	*clut_y = -1;
	if (flags & 8) {
		*clut_y = rd16(d + o + 6);
		o += rd32(d + o);
	}
	*tpage = (u16)((rd16(d + o + 4) / 64) | ((rd16(d + o + 6) / 256) << 4));
	return *clut_y >= 0;
}

static mat4 ram_view(blob const *const b)
{
	mat4 m = mat_identity();
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) {
			u32 const w = R32(b, (VIEW_MTX + (u32)(i * 3 + j) * 2) & ~3u);
			s16 const h = (s16)(((i * 3 + j) & 1) ? w >> 16 : w & 0xffff);
			m.m[i][j] = (f32)h / 4096.0f;
		}
		m.m[i][3] = (f32)(s32)R32(b, VIEW_MTX + 0x14 + 4 * (u32)i);
	}
	return m;
}

/* Every packet against the engine's tiles. Returns the matched count. */
static int check_stage(char const *code, bust_stage const *st, blob const *const b, u8 const *const rows, bust_light const *const light)
{
	bust_floor_table const *ft = bust_floor_tiles_for(code);
	CHECK(ft != NULL, "%s has a floor table", code);
	if (!ft) {
		return 0;
	}
	u16 tpage = 0;
	int clut_y = 0;
	CHECK(tim_place(st, ft->tim, &tpage, &clut_y), "%s TIM %d placement", code, ft->tim);
	u8 rgb[3];
	bust_floor_colour(ft, light, rgb);
	u32 const want_rgb = (u32)rgb[0] | (u32)rgb[1] << 8 | (u32)rgb[2] << 16;
	bust_projection const proj = bust_projection_original();
	mat4 const view = ram_view(b);
	static packet pk[MAX_PKT];
	int best = -1, best_n = 0, matched = 0, bad_uv = 0, bad_row = 0, bad_rgb = 0, bad_bin = 0;
	for (int o = 0; o < 2; o++) {
		int const n = floor_packets(b, OT_BASES[o], tpage, pk, MAX_PKT);
		if (n <= 0) {
			continue;
		}
		int m = 0, buv = 0, brow = 0, brgb = 0, bbin = 0;
		for (int i = 0; i < n; i++) {
			packet const *const p = &pk[i];
			bool found = false;
			for (int k = 0; k < ft->cols * ft->rows && !found; k++) {
				bust_floor_quad q;
				if (!bust_floor_quad_at(ft, k, rows, 0, &q)) {
					continue;
				}
				bool same = true;
				for (int c = 0; c < 4; c++) {
					if (!same) {
						break;
					}
					bust_projected pr;
					proj.project(&proj, &view, v3((f32)q.x[c], 0.0f, (f32)q.z[c]), &pr, proj.user);
					same = (s32)pr.x == p->x[c] && (s32)pr.y == p->y[c];
				}
				if (!same) {
					continue;
				}
				found = true;
				m++;
				for (int c = 0; c < 4; c++) {
					if (q.u[c] != p->u[c] || q.v[c] != p->v[c]) {
						buv++; break;
					}
				}
				if ((p->clut >> 6) - clut_y != q.clut_row) {
					brow++;
				}
				if (p->rgb != want_rgb) {
					brgb++;
				}
				if (p->bin != 4095u - (u32)q.bin) {
					bbin++;   /* linked at 4095 - the tile's word (FRIE 0x801e1be8) */
				}
			}
		}
		printf("%s: OT %#x: %d packets, %d matched by screen corners; uv mismatches %d, CLUT row %d, colour %d (rgb %06x vs %06x), bin %d\n",
			code, OT_BASES[o], n, m, buv, brow, brgb, pk[0].rgb, want_rgb, bbin);
		if (best < 0 || m > matched) {
			best = o; best_n = n; matched = m; bad_uv = buv; bad_row = brow; bad_rgb = brgb; bad_bin = bbin;
		}
	}
	CHECK(best >= 0, "%s: floor packets in an OT", code);
	CHECK(best >= 0 && matched == best_n, "%s: every packet is an engine tile (%d of %d)", code, matched, best_n);
	CHECK(bad_uv == 0 && bad_row == 0 && bad_rgb == 0, "%s: uv / CLUT row / colour", code);
	CHECK(bad_bin == 0, "%s: every tile in the OT bin 4095 - its word (%d not)", code, bad_bin);
	return matched;
}

/* Whether a POLY_FT4 on texture page `tpage` lies at `a`: 9 words, the code 0x2c..0x2f. */
static bool grid_packet(blob const *const b, u32 const a, u16 const tpage)
{
	return R32(b, a) >> 24 == 9 && (R32(b, a + 4) >> 24 & 0xfc) == 0x2c && (R32(b, a + 0x14) >> 16 & 0x1f) == (u32)(tpage & 0x1f);
}

/* The overlay's own tiles. Its setup writes every tile's packet, drawn in a frame or not, into one run of POLY_FT4s
 * 0x28 bytes apart, the tiles once for each draw buffer. Every tile of the table against its packet in both halves of
 * the run: the (u, v) at each corner and the CLUT row. The run holds the tiles row by row or column by column; the
 * order that agrees is taken. Returns the tiles that agree, of both halves. */
static int check_grid(char const *code, bust_stage const *st, blob const *const b)
{
	bust_floor_table const *ft = bust_floor_tiles_for(code);
	CHECK(ft != NULL, "%s has a floor table", code);
	if (!ft) {
		return 0;
	}
	u16 tpage = 0;
	int clut_y = 0;
	CHECK(tim_place(st, ft->tim, &tpage, &clut_y), "%s TIM %d placement", code, ft->tim);
	int tiles = 0;
	for (int k = 0; k < ft->cols * ft->rows; k++) {
		tiles += ft->clut_rows[k] != BUST_FLOOR_SKIP;
	}
	u32 run = 0, count = 0;
	for (u32 a = 0x80010000u; a + 0x28 <= 0x80200000u; a += 4) {
		if (!grid_packet(b, a, tpage) || grid_packet(b, a - 0x28, tpage)) {
			continue;
		}
		u32 n = 1;
		while (grid_packet(b, a + n * 0x28, tpage)) {
			n++;
		}
		if (n > count) {
			run = a;
			count = n;
		}
	}
	printf("  %s: %d x %d, %d tiles drawn; the packets' run at 0x%08x, %u packets\n", code, ft->cols, ft->rows, tiles, run, count);
	CHECK(count == 2 * (u32)tiles, "%s: the run holds the tiles twice (%u packets, %d tiles)", code, count, tiles);
	if (count != 2 * (u32)tiles) {
		return 0;
	}
	int best = -1, best_order = 0, best_rows = 0;
	for (int order = 0; order < 2; order++) {
		int same = 0, rows = 0;
		for (int half = 0; half < 2; half++) {
			int i = 0;
			for (int n = 0; n < ft->cols * ft->rows; n++) {
				int const k = order ? (n % ft->rows) * ft->cols + n / ft->rows : n;
				bust_floor_quad q;
				if (!bust_floor_quad_at(ft, k, NULL, 0, &q)) {
					continue;
				}
				u32 const a = run + (u32)(half * tiles + i++) * 0x28;
				bool uv = true;
				for (int c = 0; c < 4; c++) {
					u32 const w = R32(b, a + 0xc + 8 * (u32)c);
					uv = uv && (w & 0xff) == q.u[c] && (w >> 8 & 0xff) == q.v[c];
				}
				same += uv;
				rows += (int)(R32(b, a + 0xc) >> 22) - clut_y == q.clut_row;
			}
		}
		if (same > best) {
			best = same;
			best_order = order;
			best_rows = rows;
		}
	}
	printf("  %s: %d of %d packets hold the table's (u, v) at every corner (%s), %d its CLUT row\n", code, best, 2 * tiles, best_order ? "column by column" : "row by row", best_rows);
	CHECK(best == 2 * tiles, "%s: %d of %d packets' (u, v) = the table's", code, best, 2 * tiles);
	CHECK(best_rows == 2 * tiles, "%s: %d of %d packets' CLUT row = the table's", code, best_rows, 2 * tiles);
	return best;
}

static bool load_stage(bust_assets *const a, char const *const code, bust_stage *const st)
{
	bust_archive *const ar = bust_assets_archive(a, bust_assets_stage_path(a, code));
	return ar && bust_stage_load(st, ar);
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("no disc tree; skipped\nOK\n"); return 0;
	}
	bust_assets *const a = bust_assets_open(argv[1]);
	if (!a) {
		printf("no assets; skipped\nOK\n"); return 0;
	}
	if (!bust_content_ensure_default(a)) {
		printf("FAIL: the content scripts\n"); return 1;
	}

	printf("test: the tables\n");
	for (int i = 0; i < BUST_FLOOR_TABLES; i++) {
		bust_floor_table const *const t = bust_floor_tiles_for(bust_content_stage_def(bust_content_get(), i)->code);
		CHECK(t != NULL, "stage %d has a floor", i);
		if (!t) {
			continue;
		}
		int step, extent, tim, row;
		CHECK(bust_stage_floor_params(t->code, &step, &extent, &tim, &row), "%s params", t->code);
		CHECK(step == t->step && tim == t->tim && row == 0, "%s params agree", t->code);
		int drawn = 0;
		for (int k = 0; k < t->cols * t->rows; k++) {
			drawn += t->clut_rows[k] != BUST_FLOOR_SKIP;
		}
		CHECK(drawn > 0, "%s draws tiles", t->code);
	}
	int step, extent;
	bust_stage_floor_params("HIRO", &step, &extent, NULL, NULL);
	CHECK(2 * extent / step == 12, "HIRO's grid is 12 (the disco floor's map)");

	char const *const hiro_path = getenv("BUST_FLOOR_RAM_HIRO");
	blob hb;
	if (hiro_path && *hiro_path && blob_read_file(&hb, hiro_path)) {
		printf("test: HIRO frame %u\n", R32(&hb, 0x80077534));
		static bust_stage st;
		CHECK(load_stage(a, "HIRO", &st), "HIRO loads");
		u8 rows[144];
		for (int r = 0; r < 12; r++) {
			for (int c = 0; c < 12; c++) {
				rows[r * 12 + c] = hb.data[(0x801e4740 & 0x1fffff) + (u32)(r + c * 12)];
			}
		}
		check_stage("HIRO", &st, &hb, rows, NULL);
		bust_stage_free(&st);
	} else {
		printf("no BUST_FLOOR_RAM_HIRO; HIRO skipped\n");
	}

	{
		char const *const up = getenv("BUST_FLOOR_RAM_UNDER");
		blob ub;
		if (blob_read_file(&ub, up && *up ? up : "../proprietary/re/floor/FRIE_under.bin")) {
			static bust_stage st;
			static packet pk[MAX_PKT];
			u16 tp = 0;
			int cy = 0;
			s32 const eye_y = (s32)R32(&ub, 0x80061474u);
			printf("test: FRIE with the eye under the floor (y %d)\n", eye_y);
			CHECK(load_stage(a, "FRIE", &st) && tim_place(&st, bust_floor_tiles_for("FRIE")->tim, &tp, &cy), "FRIE loads");
			int const n0 = floor_packets(&ub, OT_BASES[0], tp, pk, MAX_PKT), n1 = floor_packets(&ub, OT_BASES[1], tp, pk, MAX_PKT);
			CHECK(eye_y < 0 && n0 == 0 && n1 == 0, "no floor packet in the real frame (%d, %d)", n0, n1);
			CHECK(bust_floor_tiles_for("FRIE")->eye_above, "and FRIE's floor says it is drawn only from above");
			bust_stage_free(&st);
		} else {
			printf("no under-floor dump; skipped\n");
		}
	}

	bust_test_ram fr;
	if (bust_test_ram_load(&fr)) {
		printf("test: FRIE (battle RAM, frame %u)\n", R32(&fr.b, 0x80077534));
		static bust_stage st;
		CHECK(load_stage(a, "FRIE", &st), "FRIE loads");
		/* The stage context's light, as the EXE (0x80037af8) and the overlay's frame fn load it. */
		u32 const stage = R32(&fr.b, 0x80097a2c), llm = R32(&fr.b, 0x800693c0);
		bust_light l;
		for (int i = 0; i < 9; i++) {
			u32 const w = R32(&fr.b, (llm + (u32)i * 2) & ~3u), c = R32(&fr.b, (stage + 0x40 + (u32)i * 2) & ~3u);
			l.dir[i / 3][i % 3] = (s16)((i & 1) ? w >> 16 : w & 0xffff);
			l.lcm[i / 3][i % 3] = (s16)((i & 1) ? c >> 16 : c & 0xffff);
		}
		for (int k = 0; k < 3; k++) {
			l.bk[k] = bust_test_ram_u8(&fr, stage + 0x60 + (u32)k);
		}
		check_stage("FRIE", &st, &fr.b, NULL, &l);
		/* Light 0 as the engine models it (table + light animation) is the RAM's, and colours the floor 0x86857b. */
		bust_light g;
		CHECK(bust_stage_light0("FRIE", &g), "FRIE has a light 0 in the table");
		CHECK(!memcmp(g.lcm, l.lcm, sizeof g.lcm) && !memcmp(g.bk, l.bk, 3), "generated light 0 colours = the RAM's");
		int dmax = 0;
		for (int i = 0; i < 9; i++) {
			int d = g.dir[i / 3][i % 3] - l.dir[i / 3][i % 3];
			if (d < 0) {
				d = -d;
			}
			if (d > dmax) {
				dmax = d;
			}
		}
		printf("  generated light 0 direction vs RAM: max diff %d\n", dmax);
		CHECK(dmax <= 1, "generated light 0 direction = the RAM's (rounding)");
		bust_light_anim an;
		bust_light dancers[2];
		bust_light_anim_init(&an, "FRIE");
		CHECK(an.has_l0, "FRIE's animation keeps light 0");
		for (int f = 0; f < 4; f++) {
			bust_light_anim_frame(&an, 0, 0, 2, dancers);
		}
		u8 rgb[3];
		bust_floor_colour(bust_floor_tiles_for("FRIE"), &an.l0, rgb);
		printf("  floor from the animated light 0: %02x%02x%02x\n", rgb[2], rgb[1], rgb[0]);
		CHECK(rgb[0] == 0x7b && rgb[1] == 0x85 && rgb[2] == 0x86, "FRIE's floor from light 0 is 0x86857b");
		CHECK(bust_stage_light0("HIRO", &g) && g.lcm[0][1] == 3856 && g.bk[0] == 128, "HIRO's light 0 (the dump's stage ctx + 0x40 / + 0x60)");
		bust_stage_free(&st);
	} else {
		printf("no battle RAM; FRIE skipped\n");
	}

	{
		/* ROBO's tiles are turned and mirrored windows: every one of them against the overlay's packets */
		char const *const rp = getenv("BUST_FLOOR_RAM_ROBO");
		blob rb;
		if (blob_read_file(&rb, rp && *rp ? rp : "../proprietary/re/floor/ROBO_900.bin")) {
			printf("test: ROBO's tiles (frame %u)\n", R32(&rb, 0x80077534));
			static bust_stage st;
			CHECK(load_stage(a, "ROBO", &st), "ROBO loads");
			check_grid("ROBO", &st, &rb);
			/* the frame's drawn tiles under the stage context's light, read as FRIE's below */
			u32 const stage = R32(&rb, 0x80097a2c), llm = R32(&rb, 0x800693c0);
			bust_light l;
			memset(&l, 0, sizeof l);
			for (int i = 0; i < 9; i++) {
				u32 const w = R32(&rb, (llm + (u32)i * 2) & ~3u), c = R32(&rb, (stage + 0x40 + (u32)i * 2) & ~3u);
				l.dir[i / 3][i % 3] = (s16)((i & 1) ? w >> 16 : w & 0xffff);
				l.lcm[i / 3][i % 3] = (s16)((i & 1) ? c >> 16 : c & 0xffff);
			}
			for (int k = 0; k < 3; k++) {
				l.bk[k] = rb.data[((stage + 0x60) & 0x1fffff) + (u32)k];
			}
			check_stage("ROBO", &st, &rb, NULL, &l);
			bust_stage_free(&st);
		} else {
			printf("no ROBO dump; its tiles skipped\n");
		}
	}

	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
