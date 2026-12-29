/* test_pad_icons.c — the controller icons (.claude/docs/engine/CONTROLLERS.md): the manifest's brands and layouts, the pad rules
 * on each controller's facts, the set the settings choose, the positions the rebind gives, every picture decodable. */
#include <stdio.h>
#include <string.h>

#include "../src/app/pad_icons.h"
#include "../src/app/settings.h"
#include "../src/game/matcher.h"
#include "../src/gfx/gfx.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bust_pad pad_of(char const *const type, int const vendor, int const product, char const *const name, int const south)
{
	bust_pad p;
	memset(&p, 0, sizeof p);
	snprintf(p.type, sizeof p.type, "%s", type);
	p.vendor = (u16)vendor;
	p.product = (u16)product;
	snprintf(p.name, sizeof p.name, "%s", name);
	p.south = south;
	return p;
}

static char const *layout_for(char const *const type, int const vendor, int const product, char const *const name, int const south)
{
	bust_pad const p = pad_of(type, vendor, product, name, south);
	return bust_padicons_layout_key(bust_padicons_layout_for_pad(&p));
}

int main(void)
{
	CHECK(bust_padicons_brands() == 4, "four brands (%d)", bust_padicons_brands());
	int const ps = bust_padicons_brand_find("playstation"), nin = bust_padicons_brand_find("nintendo");
	CHECK(ps >= 0 && bust_padicons_layouts(ps) == 3, "PlayStation: DualShock 3, 4, DualSense");
	CHECK(nin >= 0 && bust_padicons_layouts(nin) == 4, "Nintendo: Wii, Wii U, Switch, Switch 2");
	CHECK(bust_padicons_layouts(bust_padicons_brand_find("xbox")) == 2, "Xbox: 360, One / Series");
	CHECK(bust_padicons_layouts(bust_padicons_brand_find("steam")) == 2, "Steam: the two Steam Controllers");

	/* the rules (pads.bdat) */
	struct { char const *type; int v, p; char const *name; int south; char const *want; } cases[] = {
		{ "ps3", 0x054c, 0x0268, "PS3 Controller", BUST_PAD_LABEL_CROSS, "dualshock3" },
		{ "ps4", 0x054c, 0x09cc, "PS4 Controller", BUST_PAD_LABEL_CROSS, "dualshock4" },
		{ "ps5", 0x054c, 0x0ce6, "DualSense Wireless Controller", BUST_PAD_LABEL_CROSS, "dualsense" },
		{ "standard", 0, 0, "PSP builtin joypad", BUST_PAD_LABEL_A, "dualshock3" },
		{ "xbox360", 0x045e, 0x028e, "Xbox 360 Controller", BUST_PAD_LABEL_A, "xbox360" },
		{ "xboxone", 0x045e, 0x0b12, "Xbox Series X Controller", BUST_PAD_LABEL_A, "xboxone" },
		{ "switch_pro", 0x057e, 0x2009, "Nintendo Switch Pro Controller", BUST_PAD_LABEL_B, "switch" },
		{ "switch_pro", 0x057e, 0x2069, "Nintendo Switch 2 Pro Controller", BUST_PAD_LABEL_B, "switch2" },
		{ "joycon_pair", 0x057e, 0x2066, "Joy-Con 2", BUST_PAD_LABEL_B, "switch2" },
		{ "standard", 0x057e, 0x0330, "Nintendo Wii U Pro Controller", BUST_PAD_LABEL_B, "wiiu" },
		{ "standard", 0x057e, 0x0306, "Nintendo Wii Remote Classic Controller", BUST_PAD_LABEL_B, "wii" },
		{ "steam", 0x28de, 0x1142, "Steam Controller", BUST_PAD_LABEL_A, "steam" },
		{ "steam", 0x28de, 0x1302, "Steam Controller", BUST_PAD_LABEL_A, "steam2" },
		{ "xbox360", 0x28de, 0x1205, "Steam Deck", BUST_PAD_LABEL_A, "steam2" },
		{ "xbox360", 0x28de, 0x11ff, "Steam Virtual Gamepad", BUST_PAD_LABEL_A, "xbox360" },
		{ "standard", 0x1234, 0x5678, "8BitDo SN30 Pro", BUST_PAD_LABEL_B, "switch" },
		{ "standard", 0x1234, 0x5679, "Some PS pad", BUST_PAD_LABEL_CROSS, "dualshock4" },
		{ "unknown", 0, 0, "", BUST_PAD_LABEL_NONE, "xboxone" },
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		char const *const got = layout_for(cases[i].type, cases[i].v, cases[i].p, cases[i].name, cases[i].south);
		CHECK(!strcmp(got, cases[i].want), "%s %04x:%04x \"%s\" -> %s (got %s)", cases[i].type, cases[i].v, cases[i].p, cases[i].name,
			cases[i].want, got);
	}

	/* the set the settings choose */
	bust_settings *const s = bust_settings_create();
	bust_pad const ds5 = pad_of("ps5", 0x054c, 0x0ce6, "DualSense", BUST_PAD_LABEL_CROSS);
	CHECK(!strcmp(bust_settings_icon_brand(s), "auto"), "AUTO by default");
	bust_icons_scheme sc = bust_padicons_resolve(s, false, &ds5);
	CHECK(sc.kind == BUST_ICONS_PAD && !strcmp(bust_padicons_layout_key(sc.layout), "dualsense"), "AUTO with a DualSense in hand");
	sc = bust_padicons_resolve(s, true, &ds5);
	CHECK(sc.kind == BUST_ICONS_KEYBOARD, "AUTO with the keyboard used last: the keys");
	sc = bust_padicons_resolve(s, false, NULL);
	CHECK(sc.kind == BUST_ICONS_KEYBOARD, "AUTO without a pad: the keys");
	bust_settings_set_icon_brand(s, "xbox");
	sc = bust_padicons_resolve(s, true, &ds5);
	CHECK(sc.kind == BUST_ICONS_PAD && !strcmp(bust_padicons_layout_key(sc.layout), "xbox360"), "a brand stays whatever is in hand (its first layout)");
	bust_settings_set_icon_layout(s, "xbox", "xboxone");
	sc = bust_padicons_resolve(s, false, &ds5);
	CHECK(!strcmp(bust_padicons_layout_key(sc.layout), "xboxone"), "the brand's layout chosen");
	bust_settings_set_icon_brand(s, "playstation");
	sc = bust_padicons_resolve(s, false, &ds5);
	CHECK(!strcmp(bust_padicons_layout_key(sc.layout), "dualsense"), "a brand with no layout chosen: the pad in hand's, when it is the brand's");
	bust_settings_set_icon_brand(s, "original");
	CHECK(bust_padicons_resolve(s, false, &ds5).kind == BUST_ICONS_ORIGINAL, "ORIGINAL");
	/* the touch screen in hand: AUTO is the console's own symbols and no keys, a brand stays; the scheme says touch so the
	 * menus drop their button icons; a pad's use ends it */
	bust_settings_set_icon_brand(s, "auto");
	bust_padicons_set_hand(true, NULL, true);
	sc = bust_padicons_resolve_now(s);
	CHECK(sc.kind == BUST_ICONS_ORIGINAL && sc.touch, "AUTO on a touch screen: ORIGINAL, touch");
	bust_padicons_set_hand(true, &ds5, true);
	CHECK(bust_padicons_resolve_now(s).touch, "a pad plugged in but not used: still touch");
	bust_settings_set_icon_brand(s, "xbox");
	sc = bust_padicons_resolve_now(s);
	CHECK(sc.kind == BUST_ICONS_PAD && !strcmp(bust_padicons_layout_key(sc.layout), "xboxone") && sc.touch, "a brand on a touch screen: its layout, touch");
	bust_settings_set_icon_brand(s, "auto");
	bust_padicons_set_hand(false, &ds5, false);
	sc = bust_padicons_resolve_now(s);
	CHECK(sc.kind == BUST_ICONS_PAD && !sc.touch && !strcmp(bust_padicons_layout_key(sc.layout), "dualsense"), "the pad used: its icons");
	CHECK(!bust_padicons_keyboard_only(), "a pad connected: not the keyboard alone");
	bust_padicons_set_hand(true, NULL, false);
	CHECK(bust_padicons_keyboard_only(), "no pad, no touch: the keyboard alone (CONFIRM BUTTON locked under AUTO)");
	bust_settings_set_preset(s, BUST_PRESET_ENHANCED);
	bust_settings_set_icon_brand(s, "auto");
	bust_settings_set_preset(s, BUST_PRESET_ORIGINAL);
	CHECK(!strcmp(bust_settings_icon_brand(s), "original"), "the PS1 type brings ORIGINAL");
	bust_settings_destroy(s);

	/* the positions */
	CHECK(bust_padicons_button_of(BUST_PAD_CIRCLE, NULL) == BUST_BTN_RIGHT, "circle: the right face");
	CHECK(bust_padicons_button_of(BUST_PAD_CROSS, NULL) == BUST_BTN_BOTTOM, "cross: the bottom face");
	CHECK(bust_padicons_button_of(BUST_PAD_SQUARE, NULL) == BUST_BTN_LEFT, "square: the left face");
	bust_rebind rb;
	bust_rebind_default(&rb);
	rb.pad[BUST_FACE_SQUARE] = BUST_PHYS_FACE_BOTTOM;
	CHECK(bust_padicons_button_of(BUST_PAD_CROSS, &rb) == BUST_BTN_LEFT, "cross: the position the rebind leaves free");
	int const sw = bust_padicons_layout_find("switch");
	CHECK(!strcmp(bust_padicons_short(sw, BUST_BTN_BOTTOM), "B") && !strcmp(bust_padicons_short(sw, BUST_BTN_RIGHT), "A"),
		"Nintendo's bottom face is B, its right A");

	/* every picture and symbol decodes */
	int pics = 0;
	for (int l = 0; bust_padicons_layout_key(l)[0]; l++) {
		for (int b = 0; b < BUST_BTN_COUNT; b++) {
			int const w = bust_padicons_draw(NULL, l, b, false, 0, 0, 11, 0, 0x80, false);
			CHECK(w > 0, "%s %d: a picture (%d)", bust_padicons_layout_key(l), b, w);
			if (b < 4) {
				CHECK(bust_padicons_draw(NULL, l, b, true, 0, 0, 13, 0, 0x80, false) > 0, "%s %d: a symbol", bust_padicons_layout_key(l), b);
			}
			pics++;
		}
	}
	CHECK(pics == 11 * BUST_BTN_COUNT, "eleven layouts' buttons (%d)", pics);
	CHECK(bust_padicons_draw(NULL, sw, BUST_BTN_RIGHT, false, 0, 0, 11, 0, 0x80, false) == 16, "a round icon 11 lines high is 16 units wide");

	/* the level is chosen by the pixels of where the icon goes: the frame's 11 lines take the smallest, the flat layer's
	 * 44 (gfx.h, four pixels a unit) the full picture */
	{
		bust_renderer *const r = bust_gfx_create(512, 256);
		bust_gfx_set_flat_layer(r, 2048, 1024);
		u32 th[2] = { 0, 0 };
		for (int pass = 0; pass < 2; pass++) {
			bust_gfx_begin(r, 0);
			if (pass) {
				bust_gfx_flat_begin(r);
			}
			bust_padicons_draw(r, sw, BUST_BTN_RIGHT, false, 10, 10, 11, 0, 0x80, true);
			bust_gfx_end(r);
			for (u32 id = 1; id < 64; id++) {
				bust_texture const *const t = bust_gfx_texture(r, id);
				if (t && t->h > 0) {
					th[pass] = th[pass] > t->h && pass == 0 ? th[pass] : t->h > th[pass] ? t->h : th[pass];
				}
			}
		}
		CHECK(th[0] >= 11 && th[0] < 24, "in the frame the icon's smallest level (%u lines)", th[0]);
		CHECK(th[1] >= 44, "in the layer its full picture (%u lines)", th[1]);
		bust_gfx_destroy(r);
	}
	/* an icon made ready ahead: its texture is there before a draw, and the draw makes no other */
	{
		bust_renderer *const r = bust_gfx_create(512, 256);
		int made[3] = { 0, 0, 0 };
		for (int step = 0; step < 3; step++) {
			if (step == 1) {
				bust_padicons_warm(r, sw, BUST_BTN_BOTTOM, true, 13);
			} else if (step == 2) {
				bust_gfx_begin(r, 0);
				bust_padicons_draw(r, sw, BUST_BTN_BOTTOM, true, 10, 10, 13, 0, 0x80, true);
				bust_gfx_end(r);
			}
			for (u32 id = 1; id < 64; id++) {
				bust_texture const *const t = bust_gfx_texture(r, id);
				made[step] += t && t->h > 0;
			}
		}
		CHECK(made[0] == 0 && made[1] == 1 && made[2] == 1, "an icon asked for ahead has its texture before its draw (%d, %d, %d)", made[0], made[1], made[2]);
		bust_padicons_warm(r, sw, BUST_BTN_COUNT, true, 13);
		bust_padicons_warm(r, sw, BUST_BTN_BOTTOM, true, 0);
		bust_padicons_warm(NULL, sw, BUST_BTN_BOTTOM, true, 13);
		bust_gfx_destroy(r);
	}

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
