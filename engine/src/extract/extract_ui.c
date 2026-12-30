/* extract_ui.c — the frontend's content.
 *
 * The fonts: the EXE's glyph tables (0x80054558 + 0x1e4 * font: 'SF', the cell height, then {u, v, w} from 0x20) and the
 * faces the boot function 0x8001e860 sets at 0x80068438 (u base, v base, tpage, clut per font; the palette row base is
 * (clut >> 6) - 240). That function is run with its helpers stubbed (v0 = 1, which ends its file-load retry loop) except
 * the face setter 0x8001efb0 and GetTPage / GetClut, which run natively.
 * The credits' font: ENDING.DBI 0x8009e59c, {u, v, w, h} per character from 0x20.
 * The Dance View: VIEW.DBI's move table (names 0x8009fdec, ids 0x8009fe00, beats 0x8009fe44, presets 0x8009fe88) and
 * positions, and the EXE's language-indexed label tables (language 0).
 * The option screen: ADVER.DBI's mode-20 update 0x800a3570 runs once (it clears the text rows and calls the page's
 * handler from the table 0x800aec94, selecting font 2 in the call's delay slot), then for every discrete state the page
 * handler runs on a fresh image (the state words, the material descriptors 0x800ae7fc with sentinels clut = 0x100 + k,
 * tpage = k) and its packets and its calls to the EXE's text printer 0x8001ea68 are collected. The BIN1 overlays load at
 * 0x8009cca8 past their 12-byte header. */
#include "extract_ui.h"

#include <stdio.h>
#include <string.h>

#include "../emu/overlay.h"
#include "../format/lang.h"
#include "../game/exe.h"
#include "../game/region.h"

/* The addresses are PAL's (game/region.h): E() is the EXE's equivalent in this edition, A() / V() / N() ADVER's, VIEW's
 * and ENDING's (the mode overlays install at MENU_BASE, 0x8009cca8 on PAL, 0x8009cc50 on NTSC-U). */
#define E(a) bust_ra(a)
#define A(a) bust_ra_ovl(BUST_OVL_ADVER, (a))
#define V(a) bust_ra_ovl(BUST_OVL_VIEW, (a))
#define N(a) bust_ra_ovl(BUST_OVL_ENDING, (a))

#define MENU_BASE    bust_region_mode_overlay_base()
#define FONT_GLYPHS  E(0x80054558u)
#define FONT_FACES   E(0x80068438u)
#define FONT_SEL     E(0x80068458u)   /* u16: the current font */
#define FONT_PAL     E(0x8006845au)   /* u16: the current palette */
#define TEXT_ROWS    E(0x80067528u)   /* 0x80 bytes per row: +4 x, +6 y */
#define TEXT_PRINT   E(0x8001ea68u)   /* (?, row, string) */
#define SET_DRAW_MODE E(0x8004fd40u)  /* SetDrawMode(p, dfe, dtd, tpage, tw): the DR_MODE before each sprite */
#define BOOT_FONTS   E(0x8001e860u)
#define PACKET_PTR   E(0x80056d9cu)
#define LANGUAGE     E(0x80061498u)

#define OPT_UPDATE   A(0x800a3570u)   /* mode 20 */
#define OPT_PAGE     A(0x801a4508u)
#define OPT_MATS     A(0x800ae7fcu)
#define OPT_TEST     A(0x801a454eu)
#define OPT_TEST_XA  A(0x800aec64u)   /* adver_test_music_xa: the test tracks' XA channels, 12 words */
#define OPT_ALT      A(0x801a4548u)
#define OPT_MONO     A(0x801a454au)
#define OPT_DIFF     A(0x801a4538u)
#define OPT_PROMPTS  A(0x801a453au)
#define OPT_SFX      A(0x801a4552u)   /* adver_test_sfx: the SE TEST value, 0..0x24 */
#define OPT_SFX_NAMES A(0x800aed10u)  /* char *[0x25] per language: the SE TEST's names, printed in font 3 */
#define OPT_STATE_LO A(0x801a4500u)   /* the option screen's state words, cleared before each run */
#define OPT_STATE_HI (OPT_STATE_LO + 0x100u)   /* past the BSS end (0x801a45a9 on PAL), so not mapped itself */

static u32 const OPT_ENTRY[3] = { 0x800a3898u, 0x800a5618u, 0x800a877cu };
static u32 const OPT_CURSOR[3] = { 0x801a4528u, 0x801a452au, 0x801a452cu };

/* The option screen's program as one edition has it. PAL's and NTSC-U's are the same code (their addresses translate);
 * the Japanese edition's is other code (.claude/docs/decomp/japan.md "The option screen"), its addresses its own: the overlay at
 * 0x80098758, its state in the BSS at 0x800a73c4.., the EXE's text printer 0x8001c334 (font 0x80075d78, palette 0x80075f10,
 * rows 0x8006d2a0), the packet pointer 0x80052a74. */
typedef struct {
	u32 update;             /* the mode-20 update, run once first (0: none) */
	u32 entry[3], cursor[3];
	u32 page, next_page;    /* next_page: set to the page (0: none), else the handler opens the page */
	u32 mats; int nmats;    /* the material descriptors: clut at +0x14, tpage at +0x16 */
	u32 state_lo, state_hi;
	u32 text_print, font_sel, font_pal, text_rows, packet_ptr, language;
	u32 alt, mono, diff, prompts, test, sfx, test_xa, sfx_names;
	int rows[3];            /* the cursor's rows per page */
	s16 test_y; u16 test_clut;   /* the test-music label sprite (drawn by the screen from the track) */
	bool lang_names;        /* the SE names' table per language (0x25 a language) */
} opt_edition;

static opt_edition g_ed;

static void opt_edition_init(void)
{
	if (bust_art_ja()) {
		g_ed = (opt_edition){ .update = 0, .entry = { 0x8009cb44u, 0x8009dd4cu, 0x800a0834u },
			.cursor = { 0x800a745cu, 0x800a745eu, 0x800a7460u }, .page = 0x800a7428u, .next_page = 0x800a742cu,
			.mats = 0x800a6018u, .nmats = 5, .state_lo = 0x800a73c4u, .state_hi = 0x800a7500u,
			.text_print = 0x8001c334u, .font_sel = 0x80075d78u, .font_pal = 0x80075f10u, .text_rows = 0x8006d2a0u,
			.packet_ptr = 0x80052a74u, .language = 0,
			.alt = 0x800a746cu, .mono = 0x800a746eu, .diff = 0x800a7464u, .prompts = 0x800a7466u, .test = 0x800a7472u,
			.sfx = 0x800a7476u, .test_xa = 0x800a613cu, .sfx_names = 0x800a61f8u,
			.rows = { 3, 8, 3 }, .test_y = 103, .test_clut = 0x101 + (4 << 6), .lang_names = false };
		return;
	}
	g_ed = (opt_edition){ .update = OPT_UPDATE, .page = OPT_PAGE, .next_page = 0, .mats = OPT_MATS, .nmats = 13,
		.state_lo = OPT_STATE_LO, .state_hi = OPT_STATE_HI, .text_print = TEXT_PRINT, .font_sel = FONT_SEL,
		.font_pal = FONT_PAL, .text_rows = TEXT_ROWS, .packet_ptr = PACKET_PTR, .language = LANGUAGE,
		.alt = OPT_ALT, .mono = OPT_MONO, .diff = OPT_DIFF, .prompts = OPT_PROMPTS, .test = OPT_TEST, .sfx = OPT_SFX,
		.test_xa = OPT_TEST_XA, .sfx_names = OPT_SFX_NAMES, .rows = { 4, 8, 3 }, .test_y = 116, .test_clut = 520,
		.lang_names = true };
	for (int k = 0; k < 3; k++) {
		g_ed.entry[k] = A(OPT_ENTRY[k]); g_ed.cursor[k] = A(OPT_CURSOR[k]);
	}
}

/* libgte's math, run natively during the page handlers */
static u32 const MATH[5][2] = {
	{ 0x8001dfacu, 0x8001e0c0u }, { 0x8004a700u, 0x8004a900u }, { 0x8004b140u, 0x8004b800u },
	{ 0x8004bbb0u, 0x8004bd00u }, { 0x8004c5b0u, 0x8004c740u },
};
static u32 const FACE_NATIVE[3][2] = { { 0x8001efb0u, 0x8001f084u }, { 0x8004fac0u, 0x8004fafcu }, { 0x8004fb00u, 0x8004fb18u } };

/* The ranges above as this edition's (each end the start of the next function, so it maps as an address). */
static void edition_ranges(u32 const (*pal)[2], int const n, u32 (*out)[2])
{
	for (int i = 0; i < n; i++) {
		out[i][0] = E(pal[i][0]); out[i][1] = E(pal[i][1]);
		/* an end the map lacks comes back as itself: a range that does not span its own size would run the edition's
		 * other code natively (the Japanese libgpu setters fell inside one, so no packet was seen); it is dropped */
		u32 const len = pal[i][1] - pal[i][0];
		if (out[i][1] <= out[i][0] || out[i][1] - out[i][0] > len + 0x100u || out[i][1] - out[i][0] + 0x100u < len) {
			out[i][0] = out[i][1] = 0;
		}
	}
}

/* NTSC-U lays its screens out on 240 lines, PAL on 256, the same screen 8 lines higher (.claude/docs/decomp/ntsc.md "Display"):
 * the y positions read from an NTSC-U run are moved down by 8 so the engine's 256-line frame holds them where PAL's are. */
#define Y240 (bust_region_is_ntsc() ? 8 : 0)
/* The option screen's y: the Japanese pages are a layout of their own, drawn as its other screens are, 8 up (their band where
 * PAL's is; checked against the real pages' packets: the band moves up 8 and the rest down 8); NTSC-U's are PAL's 8 higher, moved down to PAL's */
#define OPT_DY (bust_art_ja() ? -8 : Y240)

static u32 stub_one(void *const user, u32 const pc) { (void)user; (void)pc; return 1; }

static bool load_menu(bust_mips *const m, u8 const *const exe, size_t const exe_size, u8 const *const dbi, size_t const dbi_size)
{
	if (!exe || exe_size < 0x800 || !dbi || dbi_size < 12 || memcmp(dbi, "DBI_", 4) != 0) {
		return false;
	}
	if (!bust_mips_init(m, BUST_GTE_REAL)) {
		return false;
	}
	bust_mips_load(m, BUST_OVL_EXE_BASE, exe + 0x800, exe_size - 0x800);
	bust_mips_load(m, MENU_BASE, dbi + 12, dbi_size - 12);
	return true;
}

static void read_cstr(bust_mips const *const m, u32 a, char *const out, size_t n)
{
	size_t i = 0;
	for (; i + 1 < n; i++) {
		u8 c = bust_mips_rb(m, a + (u32)i);
		if (!c) {
			break;
		}
		out[i] = (char)c;
	}
	out[i] = 0;
}

static bool extract_fonts(u8 const *const exe, size_t const exe_size, bust_ui_def *const out)
{
	bust_mips m;
	if (!bust_mips_init(&m, BUST_GTE_TAG)) {
		return false;
	}
	bust_mips_load(&m, BUST_OVL_EXE_BASE, exe + 0x800, exe_size - 0x800);
	u32 const text_end = BUST_OVL_EXE_BASE + rd32(exe + 0x1c);
	u32 face_native[3][2];
	edition_ranges(FACE_NATIVE, 3, face_native);
	bust_ovl_run const run = { .code_lo = BOOT_FONTS, .code_hi = E(0x8001e9dcu), .max_instructions = 100000u,
		.native = (u32 const (*)[2])face_native, .native_count = 3, .stub_value = stub_one, .stub_hi = text_end };
	char const *fault = bust_ovl_call(&m, &run, BOOT_FONTS, 0);
	if (fault) {
		bust_errorf("content: the font faces: %s\n", fault);
	}
	for (u32 f = 0; f < 4 && !fault; f++) {
		u32 const g = FONT_GLYPHS + 0x1e4u * f;
		out->font_cell[f] = bust_mips_rb(&m, g + 2);
		for (u32 c = 0; c < BUST_FONT_GLYPHS; c++) {
			for (u32 k = 0; k < 3; k++) {
				out->font_glyph[f][c][k] = bust_mips_rb(&m, g + 4 + 3 * c + k);
			}
		}
		out->font_face[f][0] = (s16)bust_mips_r(&m, FONT_FACES + 8 * f, 2);
		out->font_face[f][1] = (s16)bust_mips_r(&m, FONT_FACES + 8 * f + 2, 2);
		out->font_face[f][2] = (s16)((bust_mips_r(&m, FONT_FACES + 8 * f + 6, 2) >> 6) - 240);
	}
	bust_mips_free(&m);
	return !fault;
}

static bool extract_view(u8 const *const exe, size_t const exe_size, u8 const *view, size_t view_size, u8 const *ending,
	size_t ending_size, bust_ui_def *const out)
{
	bust_mips m;
	if (!load_menu(&m, exe, exe_size, view, view_size)) {
		return false;
	}
	u32 const names = bust_mips_r(&m, V(0x8009fdecu), 4);
	for (u32 i = 0; i < BUST_VIEW_MOVES; i++) {
		read_cstr(&m, bust_mips_r(&m, names + 4 * i, 4), out->view_move_name[i], BUST_UI_STR);
		out->view_move_id[i] = bust_mips_rb(&m, V(0x8009fe00u) + i);
		out->view_move_beats[i] = bust_mips_rb(&m, V(0x8009fe44u) + i);
	}
	for (u32 i = 0; i < 8; i++) {
		out->view_preset_base[i] = bust_mips_rb(&m, V(0x8009fe88u) + i);
	}
	/* the label tables, by bust_view_label */
	static u32 const LABELS[BUST_VIEW_LABELS] = { 0x800554bcu, 0x80055838u, 0x800554d0u, 0x800554e4u, 0x8005550cu,
		0x800554f8u, 0x80055520u, 0x80055534u, 0x80055548u, 0x8005555cu, 0x80055570u, 0x80055584u };
	if (bust_art_ja()) {
		/* The Japanese Dance View is other code (.claude/docs/decomp/japan.md "The Dance View"): PAL's positions, as every edition's
		 * 2D layout is PAL's (scripts/data/layout, .claude/docs/engine/LAYOUT.md). */
		/* its own strings in VIEW.DBI (by bust_view_label: ROUTE, NO:%2d, SPEED, CAMERA, RANDOM, CAMERA, MOVE, DISPLAY, OK,
		 * ZOOM OUT, ZOOM IN, BACK) */
		static u32 const JA_LABELS[BUST_VIEW_LABELS] = { 0x80098924u, 0x8009892cu, 0x80098934u, 0x80098940u, 0x80098950u,
			0x80098940u, 0x80098958u, 0x80098968u, 0x80098970u, 0x80098974u, 0x80098980u, 0x80098988u };
		static s16 const CAM[10] = { 16, 212, 144, 212, 340, 212, 144, 212, 340, 212 };
		for (int i = 0; i < BUST_VIEW_LABELS; i++) {
			read_cstr(&m, JA_LABELS[i], out->view_label[i], BUST_UI_STR);
		}
		out->view_x_label = 364;
		out->view_x_display = 76;
		out->view_x_cross = 344;
		out->view_x_onoff = 232;
		out->view_x_onoff_free = 232;
		for (u32 i = 0; i < 10; i++) {
			out->view_cam_pos[i] = CAM[i];
		}
	} else {
		for (int i = 0; i < BUST_VIEW_LABELS; i++) {
			read_cstr(&m, bust_mips_r(&m, E(LABELS[i]), 4), out->view_label[i], BUST_UI_STR);
		}
		out->view_x_label = (s16)bust_mips_r(&m, V(0x8009fe90u), 2);
		out->view_x_display = (s16)bust_mips_r(&m, V(0x8009fe9cu), 2);
		out->view_x_cross = (s16)bust_mips_r(&m, V(0x8009fea8u), 2);
		out->view_x_onoff = (s16)bust_mips_r(&m, V(0x8009feb4u), 2);
		out->view_x_onoff_free = (s16)bust_mips_r(&m, V(0x8009ff24u), 2);
		for (u32 i = 0; i < 10; i++) {
			out->view_cam_pos[i] = (s16)((s16)bust_mips_r(&m, V(0x8009fec0u) + 2 * i, 2) + (i & 1 ? Y240 : 0));   /* (x, y) pairs */
		}
	}
	bust_mips_free(&m);
	if (!load_menu(&m, exe, exe_size, ending, ending_size)) {
		return false;
	}
	for (u32 c = 0; c < 96; c++) {
		for (u32 k = 0; k < 4; k++) {
			out->credit_glyph[c][k] = bust_mips_rb(&m, N(0x8009e59cu) + 4 * c + k);
		}
	}
	for (u32 c = 0; c < 45 && !bust_art_ja(); c++) {   /* ending_text_draw: an extra code's {dx, dy} (NTSC-U moves 989st 16 down, PAL 10); none read from the Japanese ENDING (other code) */
		for (u32 k = 0; k < 2; k++) {
			out->credit_emblem_off[c][k] = (s8)bust_mips_rb(&m, N(0x8009ef14u) + 2 * c + k);
		}
	}
	bust_mips_free(&m);
	return true;
}

/* ---- the option screen ------------------------------------------------------------------------------------------- */

enum {
	MAX_RUN_PRIMS = 1024,
	MAX_RUN_TEXTS = 64,
};

typedef struct {
	bust_ovl_prim prim[MAX_RUN_PRIMS];
	int prim_count;
	struct { u32 row; char s[BUST_UI_STR]; u8 font, pal; } text[MAX_RUN_TEXTS];
	int text_count;
	struct { u32 addr; u16 tpage; } mode[MAX_RUN_PRIMS];   /* SetDrawMode(p, 1, 1, tpage) calls: a sprite's texture page */
	int mode_count;
	bust_mips *m;
} opt_log;

static void opt_setpoly(void *const user, u32 const addr, u8 const code)
{
	opt_log *const l = (opt_log *)user;
	if (l->prim_count < MAX_RUN_PRIMS) {
		l->prim[l->prim_count].addr = addr; l->prim[l->prim_count].code = code; l->prim_count++;
	}
}

static void opt_call(void *const user, bust_mips *const m)
{
	opt_log *const l = (opt_log *)user;
	if (m->pc == SET_DRAW_MODE && l->mode_count < MAX_RUN_PRIMS) {
		l->mode[l->mode_count].addr = m->r[4];
		l->mode[l->mode_count].tpage = (u16)m->r[7];
		l->mode_count++;
		return;
	}
	if (m->pc != g_ed.text_print || l->text_count >= MAX_RUN_TEXTS) {
		return;
	}
	l->text[l->text_count].row = m->r[5];
	read_cstr(m, m->r[6], l->text[l->text_count].s, BUST_UI_STR);
	l->text[l->text_count].font = (u8)bust_mips_r(m, g_ed.font_sel, 2);
	l->text[l->text_count].pal = (u8)bust_mips_r(m, g_ed.font_pal, 2);
	l->text_count++;
}

typedef struct { u32 addr, value; } word;

/* One page handler run in state `w` (u16 writes); the log holds its packets and texts. */
static bool opt_run(u8 const *const exe, size_t const exe_size, u8 const *const dbi, size_t const dbi_size, int const page, int const cursor, word const *const w,
	int const nw, bust_mips *const m, opt_log *const l)
{
	if (!load_menu(m, exe, exe_size, dbi, dbi_size)) {
		return false;
	}
	u32 const code_hi = MENU_BASE + (u32)(dbi_size - 12);
	char const *fault = NULL;
	if (g_ed.update) {
		bust_ovl_run const update = { .code_lo = MENU_BASE, .code_hi = code_hi, .max_instructions = 3000000u };
		fault = bust_ovl_call(m, &update, g_ed.update, 0);
		if (fault) {
			bust_errorf("content: the option update: %s\n", fault); return false;
		}
	} else {
		bust_mips_w(m, g_ed.font_sel, 2, 2);   /* the Japanese update 0x8009c7e0 selects font 2 before the page's handler */
	}
	/* the update's font and palette stay; the state it leaves is replaced by the one under test */
	for (u32 a = g_ed.state_lo; a < g_ed.state_hi; a++) {
		bust_mips_wb(m, a, 0);
	}
	for (u32 a = g_ed.text_rows; a < g_ed.text_rows + 30 * 0x80; a++) {
		bust_mips_wb(m, a, 0);
	}
	if (g_ed.language) {
		bust_mips_wb(m, g_ed.language, (u8)bust_lang());
	}
	bust_mips_w(m, g_ed.page, (u32)page, 2);
	if (g_ed.next_page) {
		bust_mips_w(m, g_ed.next_page, (u32)page, 2);
	}
	bust_mips_w(m, g_ed.cursor[page], (u32)cursor, 2);
	for (u32 k = 0; k < (u32)g_ed.nmats; k++) {
		bust_mips_w(m, g_ed.mats + 0x30 * k + 0x14, 0x100 + k, 2);
		bust_mips_w(m, g_ed.mats + 0x30 * k + 0x16, k, 2);
	}
	for (int i = 0; i < nw; i++) {
		bust_mips_w(m, w[i].addr, w[i].value, 2);
	}
	bust_mips_w(m, g_ed.packet_ptr, BUST_OVL_BUF, 4);
	memset(l, 0, sizeof *l);
	l->m = m;
	static u32 math[5][2];
	edition_ranges(MATH, 5, math);
	bust_ovl_run const run = { .code_lo = MENU_BASE, .code_hi = code_hi, .max_instructions = 3000000u, .on_setpoly = opt_setpoly,
		.on_exe_call = opt_call, .user = l, .native = (u32 const (*)[2])math, .native_count = 5 };
	fault = bust_ovl_call(m, &run, g_ed.entry[page], 0);
	if (fault) {
		bust_errorf("content: option page %d: %s\n", page, fault); return false;
	}
	return true;
}

static s16 r16(bust_mips const *const m, u32 const a) { return (s16)bust_mips_r(m, a, 2); }

static void set_mat(bust_opt_prim *const p, int const clut)
{
	p->mat = (u8)((clut - 0x100) & 0x3f);
	p->row = (u8)((clut - 0x100) >> 6);
}

/* A packet as a rectangle; false for the lines and other packets. */
static bool opt_rect(bust_mips const *const m, bust_ovl_prim const *const pr, bust_opt_prim *const p)
{
	u32 const a = pr->addr;
	if (pr->code == 0x64) {
		p->x = r16(m, a + 8); p->y = r16(m, a + 10);
		p->w = r16(m, a + 16); p->h = r16(m, a + 18);
		p->u0 = bust_mips_rb(m, a + 12); p->v0 = bust_mips_rb(m, a + 13);
		p->u1 = (u16)(p->u0 + p->w); p->v1 = (u16)(p->v0 + p->h);
		set_mat(p, (int)bust_mips_r(m, a + 14, 2));
		return true;
	}
	if (pr->code == 0x28) {   /* a flat quad (the Japanese pages' panels): mat 0xff, its colour in u0 / v0 / u1 */
		s16 x0 = r16(m, a + 8), y0 = r16(m, a + 10), x1 = x0, y1 = y0;
		for (u32 i = 1; i < 4; i++) {
			s16 const x = r16(m, a + 8 + 4 * i), y = r16(m, a + 10 + 4 * i);
			if (x < x0) {
				x0 = x;
			}
			if (x > x1) {
				x1 = x;
			}
			if (y < y0) {
				y0 = y;
			}
			if (y > y1) {
				y1 = y;
			}
		}
		p->x = x0; p->y = y0; p->w = (s16)(x1 - x0); p->h = (s16)(y1 - y0);
		p->u0 = bust_mips_rb(m, a + 4); p->v0 = bust_mips_rb(m, a + 5); p->u1 = bust_mips_rb(m, a + 6); p->v1 = 0;
		p->mat = 0xff; p->row = 0;
		return true;
	}
	if (pr->code == 0x2c) {
		s16 xs[4], ys[4];
		int us[4], vs[4];
		for (u32 i = 0; i < 4; i++) {
			xs[i] = r16(m, a + 8 + 8 * i); ys[i] = r16(m, a + 10 + 8 * i);
			us[i] = bust_mips_rb(m, a + 12 + 8 * i); vs[i] = bust_mips_rb(m, a + 13 + 8 * i);
		}
		s16 x0 = xs[0], x1 = xs[0], y0 = ys[0], y1 = ys[0];
		for (int i = 1; i < 4; i++) {
			if (xs[i] < x0) {
				x0 = xs[i];
			}
			if (xs[i] > x1) {
				x1 = xs[i];
			}
			if (ys[i] < y0) {
				y0 = ys[i];
			}
			if (ys[i] > y1) {
				y1 = ys[i];
			}
		}
		p->x = x0; p->y = y0; p->w = (s16)(x1 - x0); p->h = (s16)(y1 - y0);
		/* the packet's corners 0 1 / 2 3: u runs corner 0 -> 1, v runs corner 0 -> 2. The GPU samples a pixel's texel at its
		 * left / top edge and never reaches the far corner's, so the far corner is already the window's exclusive end; a
		 * mirrored run (u1 < u0) starts at u0 itself, which the window's half-open sampling reaches from u0 + 1 */
		int u0 = us[0], u1 = us[1], v0 = vs[0], v1 = vs[2];
		if (u1 < u0) {
			u0++; u1++;
		}
		if (v1 < v0) {
			v0++; v1++;
		}
		p->u0 = (u16)u0; p->u1 = (u16)u1; p->v0 = (u16)v0; p->v1 = (u16)v1;
		set_mat(p, (int)bust_mips_r(m, a + 14, 2));
		return true;
	}
	return false;
}

/* The packets the screen draws from the values instead: the slider thumbs and the test-music label. */
static bool opt_keep(bust_mips const *const m, bust_ovl_prim const *const pr)
{
	if (pr->code == 0x40) {
		return false;
	}
	if (pr->code == 0x64) {
		u32 const a = pr->addr;
		if (bust_mips_rb(m, a + 12) == 44 && bust_mips_rb(m, a + 13) == 217 && r16(m, a + 16) == 4 && r16(m, a + 18) == 8) {
			return false;
		}
		if (r16(m, a + 10) == g_ed.test_y && bust_mips_r(m, a + 14, 2) == g_ed.test_clut) {
			return false;
		}
	}
	return true;
}

static bool opt_state(u8 const *const exe, size_t exe_size, u8 const *const dbi, size_t const dbi_size, int const page, int const cursor, word const *const w,
	int const nw, bust_ui_def *const out, bust_opt_state *const st)
{
	static opt_log l;
	bust_mips m;
	bool ok = opt_run(exe, exe_size, dbi, dbi_size, page, cursor, w, nw, &m, &l);
	st->pfirst = (u16)out->opt_prim_count;
	st->tfirst = (u16)out->opt_text_count;
	for (int i = 0; ok && i < l.prim_count; i++) {
		bust_opt_prim p;
		if (!opt_keep(&m, &l.prim[i]) || !opt_rect(&m, &l.prim[i], &p)) {
			continue;
		}
		/* the texels: a sprite's page is its DR_MODE's (the packet 8 bytes before it), a polygon's its own tpage word */
		p.tmat = p.mat == 0xff ? 0 : p.mat;
		if (l.prim[i].code == 0x2c) {
			p.tmat = (u8)(bust_mips_r(&m, l.prim[i].addr + 22, 2) & 0x1f);
		}
		for (int k = 0; k < l.mode_count && p.mat != 0xff; k++) {
			if (l.mode[k].addr + 8 == l.prim[i].addr) {
				p.tmat = (u8)(l.mode[k].tpage & 0x1f); break;
			}
		}
		if (bust_mips_rb(&m, l.prim[i].addr + 7) & 2) {
			p.tmat |= BUST_OPT_SEMI;   /* SetSemiTrans after the setter */
		}
		if (out->opt_prim_count >= BUST_OPT_PRIMS) {
			ok = false; break;
		}
		p.y = (s16)(p.y + OPT_DY);
		out->opt_prims[out->opt_prim_count++] = p;
	}
	for (int i = 0; ok && i < l.text_count; i++) {
		if (l.text[i].font == 3) {
			continue;
		}
		if (out->opt_text_count >= BUST_OPT_TEXTS) {
			ok = false; break;
		}
		bust_opt_text *t = &out->opt_texts[out->opt_text_count++];
		t->x = r16(&m, g_ed.text_rows + l.text[i].row * 0x80 + 4);
		t->y = (s16)(r16(&m, g_ed.text_rows + l.text[i].row * 0x80 + 6) + OPT_DY);
		memcpy(t->s, l.text[i].s, sizeof t->s);
		t->font = l.text[i].font;
		t->pal = l.text[i].pal;
	}
	st->pn = (u16)(out->opt_prim_count - st->pfirst);
	st->tn = (u16)(out->opt_text_count - st->tfirst);
	bust_mips_free(&m);
	return ok;
}

static bool extract_options(u8 const *exe, size_t exe_size, u8 const *const dbi, size_t const dbi_size, bust_ui_def *const out)
{
	opt_edition_init();
	/* the SOUND page's volume copies at their defaults (0x7f, 0x1000): the Japanese page draws its bars' ends from them */
	bool const ja = bust_art_ja();
	for (int c = 0; c < g_ed.rows[0]; c++) {
		if (!opt_state(exe, exe_size, dbi, dbi_size, 0, c, NULL, 0, out, &out->opt_page0[c])) {
			bust_infof("content: option page 0 state %d (%d packets, %d texts)\n", c, out->opt_prim_count, out->opt_text_count); return false;
		}
	}
	for (int mono = 0; mono < 2; mono++) {
		for (int alt = 0; alt < 2; alt++) {
			for (int c = 0; c < 8; c++) {
				word const w[4] = { { g_ed.alt, (u32)alt }, { g_ed.mono, (u32)mono }, { 0x800a7470u, 0x7f }, { 0x800a7474u, 0x1000 } };
				if (!opt_state(exe, exe_size, dbi, dbi_size, 1, c, w, ja ? 4 : 2, out, &out->opt_page1[c + 8 * alt + 16 * mono])) {
					bust_infof("content: option page 1 state %d (%d packets, %d texts)\n", c, out->opt_prim_count, out->opt_text_count); return false;
				}
			}
		}
	}
	for (int pro = 0; pro < 2; pro++) {
		for (int d = 0; d < 3; d++) {
			for (int c = 0; c < g_ed.rows[2]; c++) {
				word const w[2] = { { g_ed.diff, (u32)d }, { g_ed.prompts, (u32)pro } };
				if (!opt_state(exe, exe_size, dbi, dbi_size, 2, c, w, 2, out, &out->opt_page2[c + 3 * d + 9 * pro])) {
					bust_infof("content: option page 2 state %d (%d packets, %d texts)\n", c, out->opt_prim_count, out->opt_text_count); return false;
				}
			}
		}
	}
	/* the test-music label by track: the sprites of material 520 */
	static opt_log l;
	for (int t = 0; t < 12; t++) {
		bust_mips m;
		word const w[1] = { { g_ed.test, (u32)t } };
		if (!opt_run(exe, exe_size, dbi, dbi_size, 1, 3, w, 1, &m, &l)) {
			return false;
		}
		int n = 0;
		for (int i = 0; i < l.prim_count; i++) {
			if (l.prim[i].code != 0x64 || bust_mips_r(&m, l.prim[i].addr + 14, 2) != g_ed.test_clut) {
				continue;
			}
			if (n < 2) {
				bust_opt_prim *const q = &out->opt_tests[t][n];
				opt_rect(&m, &l.prim[i], q);
				q->y = (s16)(q->y + OPT_DY);
				q->tmat = q->mat;
				for (int k = 0; k < l.mode_count; k++) {
					if (l.mode[k].addr + 8 == l.prim[i].addr) {
						q->tmat = (u8)(l.mode[k].tpage & 0x1f); break;
					}
				}
			}
			n++;
		}
		if (n < 1 || n > 2) {
			bust_infof("content: test track %d: %d label sprites\n", t, n); bust_mips_free(&m); return false;
		}
		out->opt_test_count[t] = (u8)n;
		/* the track's XA channel: mode 20's update plays adver_test_music_xa[0x801a4520] + (alt_song << 4) through
		 * 0x8003c8d4 (0x800a3640..0x800a3668); the table at 0x800aec64 is 12 words, { 0, 2, 1, 3, 4, 5, 8, 6, 9, 7, 10, 11 } */
		out->opt_test_xa[t] = (u8)bust_mips_r(&m, g_ed.test_xa + 4u * (u32)t, 4);
		bust_mips_free(&m);
	}
	/* the SE TEST's name: the page prints names[adver_test_sfx] in font 3 on every cursor row (0x800a5618; the static
	 * states leave font 3 out); the place, font and palette from one run, the strings from the handler's table */
	bust_mips m;
	word const w[1] = { { g_ed.sfx, 0 } };
	if (!opt_run(exe, exe_size, dbi, dbi_size, 1, 0, w, 1, &m, &l)) {
		return false;
	}
	int found = -1;
	for (int i = 0; i < l.text_count; i++) {
		if (l.text[i].font == 3) {
			found = i;
		}
	}
	if (found < 0) {
		bust_infof("content: the SE TEST name is not printed\n"); bust_mips_free(&m); return false;
	}
	for (int t = 0; t < BUST_OPT_SFX; t++) {
		bust_opt_text *const q = &out->opt_sfx[t];
		q->x = r16(&m, g_ed.text_rows + l.text[found].row * 0x80 + 4);
		q->y = (s16)(r16(&m, g_ed.text_rows + l.text[found].row * 0x80 + 6) + OPT_DY);
		q->font = l.text[found].font;
		q->pal = l.text[found].pal;
		read_cstr(&m, bust_mips_r(&m, g_ed.sfx_names + 4u * ((g_ed.lang_names ? 0x25u * (u32)bust_lang() : 0) + (u32)t), 4), q->s, BUST_UI_STR);
	}
	bool const same = strcmp(out->opt_sfx[0].s, l.text[found].s) == 0;
	bust_mips_free(&m);
	if (!same) {
		bust_errorf("content: the SE TEST names' table does not match the printed name\n");
	}
	return same;
}

bool bust_extract_ui(bust_assets *assets, bust_ui_def *const out)
{
	bust_opt_prim *const prims = out->opt_prims;
	bust_opt_text *const texts = out->opt_texts;
	memset(out, 0, sizeof *out);
	out->opt_prims = prims; out->opt_texts = texts;
	size_t exe_size = 0, adver_size = 0, view_size = 0, ending_size = 0;
	u8 const *exe = bust_exe_file(assets, &exe_size);
	u8 const *adver = bust_assets_file(assets, "BIN1/ADVER.DBI", &adver_size);
	u8 const *view = bust_assets_file(assets, "BIN1/VIEW.DBI", &view_size);
	u8 const *ending = bust_assets_file(assets, "BIN1/ENDING.DBI", &ending_size);
	if (!exe || exe_size < 0x800 || !adver || !view || !ending) {
		return false;
	}
	if (!extract_fonts(exe, exe_size, out) || !extract_view(exe, exe_size, view, view_size, ending, ending_size, out)) {
		return false;
	}
	/* the Japanese ADVER's option screen is other code (.claude/docs/decomp/japan.md "The option screen"): its own handlers */
	if (!extract_options(exe, exe_size, adver, adver_size, out)) {
		return false;
	}
	out->opt_available = true;
	out->present = true;
	return true;
}
