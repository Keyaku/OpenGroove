/* pad_icons.c — the controller icons: the manifest, the pad rules, the pictures, the set in force. */
#include "pad_icons.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "../game/matcher.h"
#include "../gfx/gfx.h"
#include "../pack/png.h"
#include "../script/bdat.h"
#include "../script/menu.h"
#include "../script/mod_files.h"

enum { BRANDS_MAX = 16, LAYOUTS_MAX = 48, PICS_MAX = 160, LEVELS = 3 };

static char const *const btn_key[BUST_BTN_COUNT] = {
	"bottom", "right", "left", "top", "start", "select", "l1", "r1", "l2", "r2", "up", "down", "dleft", "dright",
};

typedef struct { char key[BUST_ICON_WORD], name[32]; } brand_t;
typedef struct {
	char key[BUST_ICON_WORD], name[32];
	int brand;
	s16 pic[BUST_BTN_COUNT], sym[4];   /* picture indices, -1 none */
	char text[BUST_BTN_COUNT][24], shorttext[BUST_BTN_COUNT][12];
} layout_t;

/* A picture: its file, the decoded levels (full, half, quarter; alpha 0 or 255), and their textures on `owner`. */
typedef struct {
	char file[96];
	bool tried, ok;
	int w[LEVELS], h[LEVELS];
	u8 *rgba[LEVELS];
	u32 tex[LEVELS];
} pic_t;

static struct {
	bool loaded;
	brand_t brand[BRANDS_MAX];
	layout_t layout[LAYOUTS_MAX];
	pic_t pic[PICS_MAX];
	int brands, layouts, pics;
	int fallback;          /* pads.bdat [default] */
	bust_renderer *owner;  /* the renderer the textures are on */
} g;

static bust_icons_scheme g_scheme = { BUST_ICONS_ORIGINAL, -1, false, false };

static int pic_index(char const *const file)
{
	if (!file[0]) {
		return -1;
	}
	for (int i = 0; i < g.pics; i++) {
		if (!strcmp(g.pic[i].file, file)) {
			return i;
		}
	}
	if (g.pics >= PICS_MAX) {
		return -1;
	}
	pic_t *const p = &g.pic[g.pics];
	memset(p, 0, sizeof *p);
	snprintf(p->file, sizeof p->file, "%s", file);
	return g.pics++;
}

static void load(void)
{
	if (g.loaded) {
		return;
	}
	g.loaded = true;
	g.fallback = -1;
	bdat const *f = bust_asset_file("icons/icons");
	if (!f) {
		bust_warnf("pad icons: no assets/icons/icons.bdat\n"); return;
	}
	for (int sec = bdat_section(f, "brand"); sec >= 0 && g.brands < BRANDS_MAX; sec = bdat_section_next(f, sec, "brand")) {
		brand_t *b = &g.brand[g.brands];
		if (!bdat_text(f, sec, "key", b->key, sizeof b->key)) {
			continue;
		}
		if (!bdat_text(f, sec, "name", b->name, sizeof b->name)) {
			memcpy(b->name, b->key, sizeof b->key);
		}
		g.brands++;
	}
	for (int sec = bdat_section(f, "layout"); sec >= 0 && g.layouts < LAYOUTS_MAX; sec = bdat_section_next(f, sec, "layout")) {
		layout_t *l = &g.layout[g.layouts];
		memset(l, 0, sizeof *l);
		char brand[BUST_ICON_WORD] = "";
		if (!bdat_text(f, sec, "key", l->key, sizeof l->key) || !bdat_text(f, sec, "brand", brand, sizeof brand)) {
			continue;
		}
		l->brand = bust_padicons_brand_find(brand);
		if (l->brand < 0) {
			bust_warnf("pad icons: layout %s: no brand %s\n", l->key, brand); continue;
		}
		if (!bdat_text(f, sec, "name", l->name, sizeof l->name)) {
			memcpy(l->name, l->key, sizeof l->key);
		}
		for (int b = 0; b < BUST_BTN_COUNT; b++) {
			char file[96] = "", sym[16];
			bdat_text_at(f, sec, btn_key[b], 0, file, sizeof file);
			if (!bdat_text_at(f, sec, btn_key[b], 1, l->text[b], sizeof l->text[b])) {
				snprintf(l->text[b], sizeof l->text[b], "%s", btn_key[b]);
			}
			if (!bdat_text_at(f, sec, btn_key[b], 2, l->shorttext[b], sizeof l->shorttext[b])) {
				snprintf(l->shorttext[b], sizeof l->shorttext[b], "%s", l->text[b]);
			}
			l->pic[b] = (s16)pic_index(file);
			if (b < 4) {
				snprintf(sym, sizeof sym, "sym_%s", btn_key[b]);
				file[0] = 0;
				bdat_text(f, sec, sym, file, sizeof file);
				l->sym[b] = (s16)pic_index(file);
			}
		}
		g.layouts++;
	}
	bdat const *r = bust_asset_file("icons/pads");
	char def[BUST_ICON_WORD] = "";
	int ds = r ? bdat_section(r, "default") : -1;
	if (ds >= 0 && bdat_text(r, ds, "layout", def, sizeof def)) {
		g.fallback = bust_padicons_layout_find(def);
	}
	if (g.fallback < 0 && g.layouts > 0) {
		g.fallback = 0;
	}
}

void bust_padicons_reset(void)
{
	for (int i = 0; i < g.pics; i++) {
		for (int k = 0; k < LEVELS; k++) {
			bust_free(g.pic[i].rgba[k]);
		}
	}
	memset(&g, 0, sizeof g);
}

int bust_padicons_brands(void) { load(); return g.brands; }
char const *bust_padicons_brand_key(int const b) { load(); return b >= 0 && b < g.brands ? g.brand[b].key : ""; }
char const *bust_padicons_brand_name(int const b) { load(); return b >= 0 && b < g.brands ? g.brand[b].name : ""; }

int bust_padicons_brand_find(char const *const key)
{
	load();
	for (int i = 0; key && i < g.brands; i++) {
		if (!strcmp(g.brand[i].key, key)) {
			return i;
		}
	}
	return -1;
}

int bust_padicons_layouts(int const brand)
{
	load();
	int n = 0;
	for (int i = 0; i < g.layouts; i++) {
		n += g.layout[i].brand == brand;
	}
	return n;
}

int bust_padicons_layout_at(int brand, int k)
{
	load();
	for (int i = 0; i < g.layouts; i++) {
		if (g.layout[i].brand == brand) {
			if (k == 0) {
				return i;
			}
			k--;
		}
	}
	return -1;
}

int bust_padicons_layout_find(char const *const key)
{
	load();
	for (int i = 0; key && i < g.layouts; i++) {
		if (!strcmp(g.layout[i].key, key)) {
			return i;
		}
	}
	return -1;
}

int bust_padicons_layout_brand(int const l) { load(); return l >= 0 && l < g.layouts ? g.layout[l].brand : -1; }
char const *bust_padicons_layout_key(int const l) { load(); return l >= 0 && l < g.layouts ? g.layout[l].key : ""; }
char const *bust_padicons_layout_name(int const l) { load(); return l >= 0 && l < g.layouts ? g.layout[l].name : ""; }

char const *bust_padicons_text(int const l, int const b)
{
	load();
	return l >= 0 && l < g.layouts && b >= 0 && b < BUST_BTN_COUNT ? g.layout[l].text[b] : "";
}

char const *bust_padicons_short(int l, int const b)
{
	load();
	return l >= 0 && l < g.layouts && b >= 0 && b < BUST_BTN_COUNT ? g.layout[l].shorttext[b] : "";
}

/* ── The pad rules (pads.bdat) ── */

static bool contains_nocase(char const *hay, char const *const needle)
{
	size_t n = strlen(needle);
	if (!n) {
		return false;
	}
	for (; *hay; hay++) {
		size_t k = 0;
		while (k < n && hay[k] && tolower((unsigned char)hay[k]) == tolower((unsigned char)needle[k])) {
			k++;
		}
		if (k == n) {
			return true;
		}
	}
	return false;
}

/* True when every field of rule `sec` matches the pad. */
static bool rule_matches(bdat const *const f, int sec, bust_pad const *const pad)
{
	s64 v[16];
	char w[96];
	if (bdat_has(f, sec, "vendor") && bdat_int(f, sec, "vendor", -1) != (s64)pad->vendor) {
		return false;
	}
	int n = bdat_ints(f, sec, "product", v, 16);
	if (n > 0) {
		bool any = false;
		for (int i = 0; i < n; i++) {
			any |= v[i] == (s64)pad->product;
		}
		if (!any) {
			return false;
		}
	}
	n = bdat_ints(f, sec, "not_product", v, 16);
	for (int i = 0; i < n; i++) {
		if (v[i] == (s64)pad->product) {
			return false;
		}
	}
	n = bdat_count(f, sec, "type");
	if (n > 0) {
		bool any = false;
		for (int i = 0; i < n; i++) {
			any |= bdat_text_at(f, sec, "type", i, w, sizeof w) && !strcmp(w, pad->type);
		}
		if (!any) {
			return false;
		}
	}
	n = bdat_count(f, sec, "name");
	if (n > 0) {
		bool any = false;
		for (int i = 0; i < n; i++) {
			any |= bdat_text_at(f, sec, "name", i, w, sizeof w) && contains_nocase(pad->name, w);
		}
		if (!any) {
			return false;
		}
	}
	if (bdat_text(f, sec, "south", w, sizeof w)) {
		int const want = !strcmp(w, "a") ? BUST_PAD_LABEL_A : !strcmp(w, "b") ? BUST_PAD_LABEL_B : !strcmp(w, "cross") ? BUST_PAD_LABEL_CROSS : -1;
		if (want != pad->south) {
			return false;
		}
	}
	return true;
}

int bust_padicons_layout_for_pad(bust_pad const *const pad)
{
	load();
	if (!pad) {
		return -1;
	}
	/* the last answer, for the same facts (asked every frame) */
	static bust_pad last;
	static int last_layout = -2;
	if (last_layout != -2 && last.vendor == pad->vendor && last.product == pad->product && last.south == pad->south
		&& !strcmp(last.type, pad->type) && !strcmp(last.name, pad->name)) {
		return last_layout;
	}
	int found = -1;
	bdat const *f = bust_asset_file("icons/pads");
	for (int sec = f ? bdat_section(f, "pad") : -1; sec >= 0; sec = bdat_section_next(f, sec, "pad")) {
		if (found >= 0) {
			break;
		}
		if (!rule_matches(f, sec, pad)) {
			continue;
		}
		char key[BUST_ICON_WORD];
		if (bdat_text(f, sec, "layout", key, sizeof key)) {
			found = bust_padicons_layout_find(key);
		}
	}
	if (found < 0) {
		found = g.fallback;
	}
	last = *pad;
	last_layout = found;
	return found;
}

/* ── The set in force ── */

bust_icons_scheme bust_padicons_resolve(bust_settings const *const s, bool const keyboard_last, bust_pad const *const pad)
{
	load();
	bust_icons_scheme sc = { BUST_ICONS_PAD, -1, bust_settings_icon_text(s), false };
	char const *const brand = bust_settings_icon_brand(s);
	int const in_hand = pad ? bust_padicons_layout_for_pad(pad) : -1;
	if (!strcmp(brand, BUST_ICON_BRAND_ORIGINAL)) {
		sc.kind = BUST_ICONS_ORIGINAL;
		sc.layout = in_hand;
		return sc;
	}
	int const b = bust_padicons_brand_find(brand);
	if (b < 0 || bust_padicons_layouts(b) == 0) {   /* AUTO, or a brand the manifest does not have */
		sc.layout = in_hand >= 0 ? in_hand : g.fallback;
		if (keyboard_last || !pad) {
			sc.kind = BUST_ICONS_KEYBOARD;
		}
		return sc;
	}
	int l = bust_padicons_layout_find(bust_settings_icon_layout(s, brand));
	if (l < 0 || g.layout[l].brand != b) {
		l = in_hand >= 0 && g.layout[in_hand].brand == b ? in_hand : bust_padicons_layout_at(b, 0);
	}
	sc.layout = l;
	return sc;
}

static struct { bool keyboard, has_pad, touch; bust_pad pad; } g_hand = { true, false, false, { 0 } };

void bust_padicons_set_hand(bool const keyboard_last, bust_pad const *const pad, bool touch)
{
	g_hand.keyboard = keyboard_last;
	g_hand.has_pad = pad != NULL;
	g_hand.touch = touch;
	if (pad) {
		g_hand.pad = *pad;
	}
}

bool bust_padicons_keyboard_only(void)
{
	return !g_hand.has_pad && !g_hand.touch;
}

bust_icons_scheme bust_padicons_resolve_now(bust_settings const *const s)
{
	if (g_hand.touch) {
		bust_icons_scheme sc = bust_padicons_resolve(s, false, NULL);
		if (sc.kind == BUST_ICONS_KEYBOARD) {
			sc.kind = BUST_ICONS_ORIGINAL; sc.layout = -1;
		}   /* AUTO: no keys on a touch screen */
		sc.touch = true;
		return sc;
	}
	return bust_padicons_resolve(s, g_hand.keyboard, g_hand.has_pad ? &g_hand.pad : NULL);
}

void bust_padicons_set_scheme(bust_icons_scheme const *const sc)
{
	if (sc) {
		g_scheme = *sc;
	}
}
bust_icons_scheme const *bust_padicons_scheme(void) { return &g_scheme; }

static int phys_btn(int const phys)
{
	switch (phys) {
	case BUST_PHYS_FACE_BOTTOM: return BUST_BTN_BOTTOM;
	case BUST_PHYS_FACE_RIGHT: return BUST_BTN_RIGHT;
	case BUST_PHYS_FACE_LEFT: return BUST_BTN_LEFT;
	case BUST_PHYS_FACE_TOP: return BUST_BTN_TOP;
	default: return -1;
	}
}

int bust_padicons_button_of(u32 const bit, bust_rebind const *rb)
{
	bust_rebind def;
	if (!rb) {
		bust_rebind_default(&def); rb = &def;
	}
	switch (bit) {
	case BUST_PAD_SQUARE: return phys_btn(rb->pad[BUST_FACE_SQUARE]);
	case BUST_PAD_CIRCLE: return phys_btn(rb->pad[BUST_FACE_CIRCLE]);
	case BUST_PAD_TRIANGLE: return phys_btn(rb->pad[BUST_FACE_TRIANGLE]);
	case BUST_PAD_CROSS: {   /* the position the rebind leaves free, the bottom by default */
		static int const pos[4] = { BUST_PHYS_FACE_BOTTOM, BUST_PHYS_FACE_RIGHT, BUST_PHYS_FACE_LEFT, BUST_PHYS_FACE_TOP };
		for (int k = 0; k < 4; k++) {
			bool used = false;
			for (int f = 0; f < BUST_FACE_COUNT; f++) {
				used |= rb->pad[f] == pos[k];
			}
			if (!used) {
				return phys_btn(pos[k]);
			}
		}
		return -1;
	}
	case BUST_PAD_START: return BUST_BTN_START;
	case BUST_PAD_SELECT: return BUST_BTN_SELECT;
	case BUST_PAD_L1: return BUST_BTN_L1;
	case BUST_PAD_R1: return BUST_BTN_R1;
	case BUST_PAD_L2: return BUST_BTN_L2;
	case BUST_PAD_UP: return BUST_BTN_UP;
	case BUST_PAD_DOWN: return BUST_BTN_DOWN;
	case BUST_PAD_LEFT: return BUST_BTN_DLEFT;
	case BUST_PAD_RIGHT: return BUST_BTN_DRIGHT;
	default: return -1;
	}
}

/* ── The pictures ── */

/* Half the size, the colour weighted by coverage (premultiplied), so an edge does not darken or bleed the clear colour. */
static u8 *halve(u8 const *const src, int w, int const h, int *const ow, int *const oh)
{
	int const nw = w / 2 > 0 ? w / 2 : 1, nh = h / 2 > 0 ? h / 2 : 1;
	u8 *const out = bust_calloc((size_t)nw * nh, 4);
	if (!out) {
		return NULL;
	}
	for (int y = 0; y < nh; y++) {
		for (int x = 0; x < nw; x++) {
			u32 a = 0, c[3] = { 0, 0, 0 };
			for (int dy = 0; dy < 2; dy++) {
				for (int dx = 0; dx < 2; dx++) {
					int const sx = x * 2 + dx < w ? x * 2 + dx : w - 1, sy = y * 2 + dy < h ? y * 2 + dy : h - 1;
					u8 const *const p = src + 4 * ((size_t)sy * w + sx);
					a += p[3];
					for (int k = 0; k < 3; k++) {
						c[k] += (u32)p[k] * p[3];
					}
				}
			}
			u8 *const d = out + 4 * ((size_t)y * nw + x);
			for (int k = 0; k < 3; k++) {
				d[k] = (u8)(a ? c[k] / a : 0);
			}
			d[3] = (u8)(a / 4);
		}
	}
	*ow = nw;
	*oh = nh;
	return out;
}

/* The engine draws a texel or not: alpha 0 or 255 (254 would be the STP bit). */
static void cut_alpha(u8 *const rgba, int const n)
{
	for (int i = 0; i < n; i++) {
		rgba[4 * i + 3] = rgba[4 * i + 3] >= 128 ? 255 : 0;
	}
}

static bool pic_decode(pic_t *const p)
{
	if (p->tried) {
		return p->ok;
	}
	p->tried = true;
	char rel[128], path[1200];
	snprintf(rel, sizeof rel, "assets/icons/%s", p->file);
	bust_engine_file(rel, path, sizeof path);
	blob b;
	if (!blob_read_file(&b, path)) {
		bust_warnf("pad icons: %s: not read\n", rel); return false;
	}
	bust_image im;
	bool const ok = bust_png_decode(b.data, b.size, &im);
	blob_free(&b);
	if (!ok || im.channels != 4) {
		if (ok) {
			bust_free(im.pixels);
		}
		bust_warnf("pad icons: %s: not an 8-bit RGBA PNG\n", rel);
		return false;
	}
	p->rgba[0] = im.pixels;
	p->w[0] = (int)im.width;
	p->h[0] = (int)im.height;
	for (int k = 1; k < LEVELS; k++) {
		p->rgba[k] = halve(p->rgba[k - 1], p->w[k - 1], p->h[k - 1], &p->w[k], &p->h[k]);
	}
	for (int k = 0; k < LEVELS; k++) {
		if (p->rgba[k]) {
			cut_alpha(p->rgba[k], p->w[k] * p->h[k]);
		}
	}
	p->ok = true;
	return true;
}

static u32 pic_texture(bust_renderer *const r, pic_t *const p, int k)
{
	if (p->tex[k] || !p->rgba[k]) {
		return p->tex[k];
	}
	bust_texture t;
	memset(&t, 0, sizeof t);
	t.w = (u32)p->w[k];
	t.h = (u32)p->h[k];
	t.direct = true;
	size_t const n = (size_t)p->w[k] * p->h[k] * 4;
	t.rgba = bust_alloc(n);
	if (!t.rgba) {
		return 0;
	}
	memcpy(t.rgba, p->rgba[k], n);
	p->tex[k] = bust_gfx_upload_texture(r, &t);
	return p->tex[k];
}

/* A layout's picture of a button (`symbol`: its face symbol alone), read and decoded at its first asking; NULL without one. */
static pic_t *icon_pic(int const layout, int const btn, bool const symbol)
{
	load();
	if (layout < 0 || layout >= g.layouts || btn < 0 || btn >= BUST_BTN_COUNT || (symbol && btn >= 4)) {
		return NULL;
	}
	int const pi = symbol ? g.layout[layout].sym[btn] : g.layout[layout].pic[btn];
	if (pi < 0) {
		return NULL;
	}
	pic_t *const p = &g.pic[pi];
	return pic_decode(p) ? p : NULL;
}

/* The picture's texture for an icon h units tall as r draws it, and its level: the smallest level at least as tall as
 * the icon's pixels where it is drawn (the flat layer's at the output's resolution, gfx.h). */
static u32 icon_texture(bust_renderer *const r, pic_t *const p, int const h, int *const level)
{
	if (r != g.owner) {   /* another renderer: the textures were the old one's */
		for (int i = 0; i < g.pics; i++) {
			memset(g.pic[i].tex, 0, sizeof g.pic[i].tex);
		}
		g.owner = r;
	}
	f32 ux, uy;
	bust_gfx_unit_pixels(r, &ux, &uy);
	int const px = (int)((f32)h * uy);
	int k = 0;
	while (k + 1 < LEVELS && p->rgba[k + 1] && p->h[k + 1] >= px) {
		k++;
	}
	*level = k;
	return pic_texture(r, p, k);
}

int bust_padicons_draw(bust_renderer *const r, int const layout, int const btn, bool const symbol, int const x, int const y, int const h, u16 const depth, int const shade, bool const draw)
{
	pic_t *const p = h > 0 ? icon_pic(layout, btn, symbol) : NULL;
	if (!p) {
		return 0;
	}
	int w = h * p->w[0] * 3 / (2 * p->h[0]);   /* a console line is 1.5 units wide (a drawn disc is 16 x 11) */
	if (w < 1) {
		w = 1;
	}
	if (!draw || !r) {
		return w;
	}
	int k = 0;
	u32 const tex = icon_texture(r, p, h, &k);
	if (!tex) {
		return w;
	}
	bust_poly q;
	bust_poly_quad(&q, (f32)x, (f32)y, (f32)(x + w), (f32)(y + h));
	bust_poly_window(&q, tex, 0, 0, 0, (f32)p->w[k], (f32)p->h[k]);
	bust_poly_flat(&q, (u8)shade, (u8)shade, (u8)shade, depth);
	bust_gfx_submit(r, &q);
	return w;
}

void bust_padicons_warm(bust_renderer *const r, int const layout, int const btn, bool const symbol, int const h)
{
	pic_t *const p = r && h > 0 ? icon_pic(layout, btn, symbol) : NULL;
	if (p) {
		int k = 0;
		icon_texture(r, p, h, &k);
	}
}
