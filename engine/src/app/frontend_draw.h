/* frontend_draw.h — draws the front end's screens (game/frontend.h) with the
 * disc's own art: the title picture (DFS1/TITLE.DFS) and the menu's panel
 * tile (DFS1/MODESEL.DFS entry 1) and the main menu's label sheet (entry 4,
 * rectangles from the overlay: .claude/docs/mechanics/FrontEnd.md). The other screens'
 * labels use the built-in font. */
#ifndef BUST_APP_FRONTEND_DRAW_H
#define BUST_APP_FRONTEND_DRAW_H

#include "../format/assets.h"
#include "../game/frontend.h"
#include "../gfx/gfx.h"
#include "../script/content.h"
#include "../script/layout.h"
#include "art_font.h"
#include "ascifont.h"
#include "look.h"

typedef struct {
	u32 title[2];     /* the title's two 256x256 halves */
	int title_h;   /* the halves' height: 256 on PAL, 240 on NTSC-U (drawn filling the frame) */
	u32 title_legal;  /* TITLE.DFS entry 2: the copyright strip */
	bust_ascifont font;   /* the EXE's text fonts (PUSH START BUTTON) */
	char push_text[40], demo_text[40];   /* PUSH START (0x80055810) and DEMONSTRATION (0x800555c0) in the disc's language */
	bust_art_font art_font;   /* the menus' lettering (art_font.h, MENU): titles and menu rows */
	bool custom_lettering;    /* the main menu's rows and the titles in art_font instead of the label sheets (MENU LETTERING) */
	u32 panel;        /* the menu's 128x82 background tile */
	u32 sheet;        /* MODESEL.DFS entry 4: the English label sheet (11 palette rows), 0 when absent */
	u32 opt_sheet;    /* OPTION.DFS entry 4: the option pages' English label sheet (their header words) */
	u32 opt_plate;    /* OPTION.DFS entry 9's texels with entry 10's palette: the GAME page's section plates (v 240, 240 x 16) */
	u32 opt_pair[5][5];   /* [texels][palette] of option_page's copies: the pairs the looks draw from (art option_pairs), 0 the rest */
	u32 sel_sheet;    /* SELECT_E.BPE entry 4: the dancer select's label sheet (6 palette rows), 0 when absent */
	int sel_font_row;  /* font 2's palette with the sheet's dim name colours (load_screens), 1 when not set */
	u32 sel_portrait[14]; /* SELECT_E.BPE entries 7..20: the dancers' portraits in slot order (HEAT, FRIE, STRI, ...) */
	int sel_portrait_w[14], sel_portrait_h[14];
	u32 sel_titlebar;     /* SELECT_E.BPE entry 1: the header band */
	u32 icons;            /* the HUD's stock icons (hud_art.h bust_hud_art_icon_page): the 1P select's mode icon */
	u32 icons_fx;         /* the same page in the effects' palette (bust_hud_art_fx_page): the Tutorial's mode icon */
	u32 sel_noise;        /* entry 3's texels (VRAM (512, 0), what the 128 x 128 texture window samples) with two palette rows: entry 2's (noise0), entry 3's (noise1) */
	u32 sel_right;        /* entry 6: the right column's picture (the second player's side) */
	u32 sel_curtain;      /* entry 5: the curtain that closes over the portrait on a confirm */
	u32 sel_emblem[14];   /* entries 21..34: the emblem riding the curtain, per slot (entry 21 + slot: inferred, only slot 0's was seen) */
	/* The versus select (ST_SEL.BPE): entry 15 the panel, 16 the label sheet, 1..14 the 52 x 32 cell portraits, 23..33 the stage previews. */
	u32 vs_panel, vs_sheet, vs_cell[14], vs_stage[11];
	u32 vs_noise;     /* ST_SEL.BPE entries 21 / 22: the versus select's noise (as sel_noise) */
	u32 menu_noise;   /* MODESEL.DFS entries 2 / 3: the main menu's noise */
	u32 logo[10];         /* the logos' halves (M_LOGO.BPE), two each: PAL its publisher's card, then four company logos;
	                       * NTSC-U the same four first, then a panel of its own (8 bpp) */
	int logo_h[10];   /* each half's height: 256 on PAL, 240 on NTSC-U */
	u32 credit_font;      /* the credits' glyph sheet (ENDING.BPE entry 3) */
	u32 credit_pic[12];   /* the credits' twelve dancer portraits (ENDING.BPE), 0 when absent */
	u32 credit_emblem[5]; /* the credits' extra codes 0xb1..0xb5 (ENDING.BPE entries 4..8: small logo pictures) */
	int credit_emblem_w[5], credit_emblem_h[5];
	bool screens;         /* the screens' art (title, logos, selects, versus, credits) is loaded */
	bool portraits;       /* only the select's portraits are (bust_fe_art_ensure_portraits: the manual over a round) */
	bust_assets *assets;  /* where bust_fe_art_ensure_screens loads it from */
} bust_fe_art;

/* Loads the art through the assets (the disc or the pack) into the renderer; `screens` false leaves the screens' art below
 * to the first screen that asks for it (bust_fe_art_ensure_screens): a start straight into a round, a reload under one. */
void bust_fe_art_load(bust_fe_art *art, bust_assets *assets, bust_renderer *r, bool screens);
/* The art of the screens a battle never shows (the title, the logos, the selects, the versus select, the credits): freed while a
 * round runs and loaded again before one of those screens draws (.claude/docs/engine/RESOURCES.md). The fonts, the lists' and the bar's
 * pieces stay (the in-battle menus use them). */
void bust_fe_art_release_screens(bust_fe_art *art, bust_renderer *r);
void bust_fe_art_ensure_screens(bust_fe_art *art, bust_renderer *r);
/* The manual over a round (Practice's MANUAL): its dancer cards need the select's portraits, which the round's release
 * took. Loaded alone while it is up, freed when it closes; a no-op while the screens' art is loaded. */
void bust_fe_art_ensure_portraits(bust_fe_art *art, bust_renderer *r);
void bust_fe_art_release_portraits(bust_fe_art *art, bust_renderer *r);
/* The credits' picture for the tick `ticks` of the scroll (mode 26): page = ticks / 0x226, a 152 x 240 sprite at
 * (0, 8) in the console frame, brightness 128 * t / 50 for the first 50 ticks of a page and 128 * (0x226 - t) / 50
 * after t >= 500 (NTSC-U: 0x294-tick pages, 60-tick fades from 600). Call between bust_gfx_begin and bust_gfx_end. */
void bust_fe_draw_credit_picture(bust_fe_art const *art, bust_renderer *r, u32 ticks);
/* Logo `index` (0..4): the two 256 x 256 halves at x 0 and 0x100 in the console's 256 lines, at colour 128, under a
 * 512 x 256 subtractive tile of grey `fade` (bust_logos_fade; 0 none, 255 black). Between bust_gfx_begin and bust_gfx_end. */
void bust_fe_draw_logo(bust_fe_art const *art, bust_renderer *r, int index, int fade);
/* The brightness (0..128) the credits give a picture at `ticks`. */
int bust_fe_credit_shade(u32 ticks);

/* A credit line in the overlay's font (0x8009da24): 10 px cells, 11 for M and W, the glyphs 10 x 10 from the sheet; inside the frame. */
void bust_fe_draw_credit_text(bust_fe_art const *art, bust_renderer *r, int x, f32 y, char const *text);   /* y fractional between ticks */

void bust_fe_art_free(bust_fe_art *art, bust_renderer *r);

/* The pictures: between bust_gfx_begin and bust_gfx_end. */
void bust_fe_draw(bust_frontend const *f, bust_fe_art const *art, bust_renderer *r);

/* The main menu's own art (ADVER.DBI `0x8009efcc`, positions read by running the overlay's draw function, .claude/docs/mechanics/FrontEnd.md): the header band and labels and the five item rows of the English sheet. 0 when the sheet is not there. */
bool bust_fe_menu_art(bust_fe_art const *art);
/* OPTION.DFS entry 4 (the option labels) with a palette row added, *swapped_row: row 1 with the OPTIONS label's (u 0, v 184,
 * 137 x 17) fill and stroke swapped back to the other labels' colours. */
u32 bust_fe_load_option_labels(bust_assets *assets, bust_renderer *r, int *swapped_row);

/* True when the screen `f` is on has its own art loaded, which `bust_fe_draw_text` is then told about (menu: MODESEL, select: SELECT_E.BPE). */
bool bust_fe_screen_art(bust_frontend const *f, bust_fe_art const *art);

/* The text, over the finished frame (the built-in font paints the framebuffer). */
void bust_fe_draw_text(bust_frontend const *f, bust_renderer *r, bool art_sheet_on);

#include "../game/pause.h"
#include "ascifont.h"

/* The pause menu over a battle frame (text pass: after bust_gfx_end): the
 * window, the blue highlight bar and the two lines, as pause_menu lays them
 * out in the console's 512x240 space. */
/* Inside the frame (gfx begin / end): the window, the bar and the text. */
void bust_pause_draw(bust_pause const *p, bust_renderer *r, bust_ascifont const *font);
/* The port's wait screen (a language change loading): the menus' noise over the whole frame and one line of text in the
 * pause's box (its subtracted grey tile, font 2, centred). Inside the frame. */
void bust_fe_draw_wait(bust_fe_art const *art, bust_renderer *r, bust_ascifont const *font, u32 ticks, char const *text);

/* A full-screen picture of `tw` x `th` texels (a movie frame): 512 wide, its own height, centred in the 256 lines.
 * Between bust_gfx_begin and end. */
void bust_fe_draw_picture(bust_renderer *r, u32 tex, int tw, int th);

/* The menu list's layout: the row pitch, and the first and the number of rows shown (a long list scrolls). */
int bust_fe_menu_layout(bust_frontend const *f, int *first, int *shown);
/* The main menu's first row's y as laid out (64, less where the help box takes the room above the rows; with the bar, the
 * rows' block centred between the band and the bar). */
int bust_fe_menu_row0(bust_frontend const *f);
/* Where the main menu's last shown row ends as laid out: its cursor frame's foot, or a text row's letters'. */
int bust_fe_menu_bottom(bust_frontend const *f);

/* The list screens in the menus' look (the PC settings, the saves): the noise, the header band with the title in font 2, the
 * labels in font 2 (palette 0 on the cursor, 1 otherwise, 4 when not available; no frame: the brighter palette is the cursor), a
 * value right-aligned in its row in font 1 (or under its label when the columns do not fit), a label without a value centred. The rows
 * follow the main menu's spacing (36 apart from y 64, closing up past five, scrolling past nine) and keep inside any w x h.
 * Drawn in the frame's polygon pass (before bust_gfx_end) at the front; false (nothing drawn) without the font. */
/* heading: a section's title, not selectable, drawn centred on the GAME page's section plate */
/* marked: a small gold mark left of the label (the save in use), the label kept in line with the others */
/* What a row holds besides its label and value (bust_fe_list_row.widget). The plain list draws a slider as a track left of its
 * value and every other widget by the value's text alone; a look with plates (app/look.h) draws each in its own way. */
/* LINE: a line of a question, centred, in the list's own colour, not selectable. ANSWER: one answer of a question; the
 * consecutive ANSWER rows share one line, a button each side by side, the cursor's lit, each its own row's target. */
/* KEYS: a binding's places (choices, choice_count), a separator line between them, `choice` the one in focus (-1 none); each
 * place a target (BUST_HIT_OPTION, row | (place + 1) << 8). */
/* FIELD: a text the player types (a login's name): the row's value as typed, any case and any character, in an opaque
 * box BUST_FE_FIELD_W wide in the fallback font that has them (font_text.h DotGothic16; the menus' face, capitals only,
 * without its file), its end shown when it is longer; `choice` 1 while it is typed into (a caret after it). */
typedef enum { BUST_FE_WIDGET_TEXT, BUST_FE_WIDGET_SLIDER, BUST_FE_WIDGET_CHOICES, BUST_FE_WIDGET_PICK, BUST_FE_WIDGET_LEGEND, BUST_FE_WIDGET_LINE,
	BUST_FE_WIDGET_ANSWER, BUST_FE_WIDGET_KEYS, BUST_FE_WIDGET_FIELD } bust_fe_widget_kind;
enum { BUST_FE_FIELD_W = 132 };
typedef struct {
	bust_fe_widget_kind kind;
	int gap;                        /* lines left above the row (none above the first in view) */
	char const *badge, *text;       /* on plates: the label's two parts (NULL or empty: no badge, the label) */
	s16 const *badge_art;           /* the badge's picture, u v w h (NULL or w 0: its text) */
	int permille;                   /* SLIDER: the value's place on the track */
	u32 colour;                     /* SLIDER: the line up to it, 0xRRGGBB */
	char const (*choices)[16];      /* CHOICES: a plate each while they are few (the look's plate_gap) */
	int choice_count, choice;       /* how many, the one in force */
	bust_opt_prim const *art;       /* PICK: the value as the disc draws it (0 sprites: the row's value text) */
	int art_count;
	char const *play, *stop;        /* LEGEND: shown while the cursor is on a PICK */
	bool playing;                   /* LEGEND: PLAY is the one lit, else STOP */
} bust_fe_widget;
/* needed: a shader in force needs the row's value (app/shaders.h bust_shaders_needing), drawn with a star after its label */
typedef struct { char const *label, *value; bool enabled; bool heading; bool marked; bust_fe_widget const *widget; bool needed; } bust_fe_list_row;
/* The place (0..1000) the drawing space's x has on row `row`'s slider as last drawn; -1 when the row had none. */
/* The list's sliders as last drawn: each one's row, track x, y, width and height; their count. */
int bust_fe_list_sliders(int (*out)[5], int max);
int bust_fe_list_slider_at(int row, int x);
typedef struct { int first, shown, pitch, top, x0, x1; bool stacked; } bust_fe_list_layout_t;
void bust_fe_list_layout(int w, int h, int n, int cursor, bool stacked, bust_fe_list_layout_t *l);
bool bust_fe_draw_list(bust_fe_art const *art, bust_renderer *r, u32 ticks, char const *title, bust_fe_list_row const *rows, int n,
	int cursor);
/* The name entry's place being written: lit (1) or dark (0) as the menu song's beat says this frame; -1: its own rate. */
void bust_fe_set_name_blink(int lit);
/* The system's on-screen keyboard is up: the name entry draws the name alone, no grid or buttons (nor their targets). */
void bust_fe_set_name_grid_off(bool off);

/* The SAVES screen's RENAME (app/slot_screen.h): the list's frame and title, then the name's `places` letter places (each
 * underlined, `place` blinking), the character grid and the three buttons, the cursor (gx, gy; gy == grid_rows the buttons)
 * boxed; the mouse's hits: BUST_HIT_LIST with index row * grid_cols + col, then grid_rows * grid_cols + button.
 * scripts/data/layout [name_entry]. */
bool bust_fe_draw_name_entry(bust_fe_art const *art, bust_renderer *r, u32 ticks, char const *title, char const *name, int places,
	int place, char const *const *grid, int grid_rows, int grid_cols, char const *const buttons[3], int gx, int gy);
/* The same with flags: BUST_FE_LIST_APPLY draws the APPLY button (Start) on the title band's right end, BUST_FE_LIST_BENCHMARK
 * the BENCHMARK button there (the SHADERS page), off with BUST_FE_LIST_BAND_OFF; BUST_FE_LIST_NO_BAR leaves the bar out.
 * Every row is in the list's font: the main menu's lettering is the main menu's alone. */
#define BUST_FE_LIST_APPLY 2u
#define BUST_FE_LIST_NO_BAR 4u
#define BUST_FE_LIST_BENCHMARK 8u
#define BUST_FE_LIST_BAND_OFF 16u

/* The bottom bar: BUST_FE_BAR_H lines at the visible bottom, the buttons on
 * the drawing space's edges: CONFIRM on the left (the menus' Cross), or its label `left` (a sound test's PLAY), BACK on
 * the right (or `right`; with BUST_FE_ICON_STOP it is Triangle); the middle holds the help: its HELP button (SELECT) while it is off, its text while on
 * (bust_fe_draw_help_box). One bar a frame: a second call draws nothing. bust_fe_bar_drawn tells whether this frame drew it;
 * bust_fe_frame_end (the frame's end, before bust_gfx_end) draws the band's help button where no bar was drawn and starts
 * the next frame's count. */
#define BUST_FE_BAR_H bust_lay_i("bar.h", 0)   /* scripts/data/layout [bar] */
void bust_fe_draw_bar(bust_fe_art const *art, bust_renderer *r, char const *left);
/* The bar's CONFIRM drawn off (dark, grey words) and taking no press, HELP left out, BACK alone live: while a key's capture waits. */
void bust_fe_set_bar_busy(bool busy);
/* Where y lies against the plain list's rows' band as last drawn: -1 above it (the tabs, the title), 0 in it (or no list
 * drawn), 1 below it (the bar). */
int bust_fe_list_area_side(int y);
/* The larger band the last list drawn (bust_fe_draw_list) leaves in its area: above its first row or under its last (above
 * the bar); false when there is none. */
bool bust_fe_list_room(int *y0, int *y1);
/* The same with the right button's label and icon (the versus select's EXIT); NULL `right` leaves it out. */
void bust_fe_draw_bar_ex(bust_fe_art const *art, bust_renderer *r, char const *left, char const *right, int right_icon);
/* What the next bar's CONFIRM presses (pad bits; 0 Cross): a sound test's steps its track. Good for one bar. */
void bust_fe_set_bar_confirm(u32 bits);
/* The screen's unsafe margins at the drawing space's left and right (a display cutout, rounded corners), in drawing units:
 * the bar's buttons keep half their margin past them. */
void bust_fe_set_safe_x(int left, int right);

/* The actions' icons on the bar and the help button, BUST_FE_ICON_H high, in the icon set in force (app/pad_icons.h
 * bust_padicons_scheme): the pad button at position `btn` (BUST_BTN_*), or the key's cap under the keyboard. */
enum { BUST_FE_TABS_MAX = 8 };
enum { BUST_FE_ICON_BACK, BUST_FE_ICON_APPLY, BUST_FE_ICON_HELP, BUST_FE_ICON_CONFIRM, BUST_FE_ICON_STOP, BUST_FE_ICON_L1, BUST_FE_ICON_R1, BUST_FE_ICON_COUNT };
#define BUST_FE_ICON_H bust_lay_i("bar.icon_h", 0)
void bust_fe_set_icon(int icon, char const *key_name, int btn);
/* Whether the menus' pad icons are the buttons' whole pictures: set by the app when an icon's 11 lines are at least
 * BUST_FE_ICON_PICTURE_PX pixels where the menus are drawn (the flat layer on a large output); else a face button is its
 * bare symbol and any other its name on a cap, which is what reads at the base resolution. */
enum { BUST_FE_ICON_PICTURE_PX = 24 };
void bust_fe_set_icon_pictures(bool on);

/* The pad button at position `btn` in the set in force (the keyboard's set draws the pad's too: a key is not a button), at
 * (x, y); returns its width (0 none); `draw` false measures. */
int bust_fe_button_icon(bust_renderer *r, int x, int y, int btn, bool draw);
/* A keycap with `text` at (x, y) at sort depth `depth` (0 over a battle); its width. */
int bust_fe_keycap_width(char const *text);
int bust_fe_keycap_at(bust_renderer *r, int x, int y, char const *text, u16 depth);
/* A list row's value may start with a button icon: BUST_FE_VALUE_ICON then 'A' + the position (BUST_BTN_*). */
#define BUST_FE_VALUE_ICON '\x01'

/* A button for a text that names it (the manual, the Tutorial's press line), over a battle or a sheet (the 2D layer) and
 * never nothing: the pad button at position `btn` as bust_fe_button_icon draws it, else its short name on a cap; an
 * action's icon (BUST_FE_ICON_*) as the bar draws it, the touch screen included (the action's pad button), else its
 * button's name on a cap. Each returns its width; `draw` false measures. A button that came out as its name's cap because
 * the icon set has no picture for it is logged once (an info line). */
int bust_fe_named_button(bust_renderer *r, int x, int y, int btn, bool draw);
/* The same, the disc's picture at `shade` (0x80 full; the other looks as they are). */
int bust_fe_named_button_shaded(bust_renderer *r, int x, int y, int btn, int shade, bool draw);
/* The disc's own button pictures (the Dance View's sheet, DAN_VIEW.DFS entry 1: the d-pad, the four faces, R1, R2; 0 none):
 * under the console's icon set bust_fe_named_button draws a button from it where it has one. The texture is the caller's. */
void bust_fe_set_button_sheet(u32 tex);
int bust_fe_named_action(bust_renderer *r, int x, int y, int icon, bool draw);

int bust_fe_icon_width(int icon);
int bust_fe_draw_icon(bust_renderer *r, int x, int y, int icon);

/* The help's button on the title band (a "?" on a dark disc and the key that toggles the box): `state` -1 none on this
 * screen, 0 the box off, 1 on; the screens with a band draw it on the band (bust_fe_draw_list, the menu), moving with it. */
void bust_fe_set_help_button(int state);
/* (x, y): the band's corner; the button's offset is the layout's help.button. */
void bust_fe_draw_help_button(bust_fe_art const *art, bust_renderer const *r, int x, int y);
/* The help box: BUST_FE_HELP_LINES lines (a fixed height: the lists do not move under it), the text in
 * the port's small font (ui_font.h), above the bar when `bar`; true when the text did not fit (cut with "..."). */
enum { BUST_FE_HELP_LINES = 2 };
int bust_fe_help_box_height(void);
bool bust_fe_draw_help_box(bust_renderer *r, char const *text, bool bar);
/* The yellow outline round the bar's right button: how much of it is drawn, in thousandths (0 none), while it is held. */
void bust_fe_set_bar_hold(int permille);
bool bust_fe_bar_drawn(void);
void bust_fe_frame_end(bust_renderer *r);
/* A slot's dancers in this frame's bar middle (the SAVES screen; draw it after the bar, in
 * place of the help): the versus select's cell pictures, at one size for the roster (the largest that puts every dancer in
 * two lines, left-aligned), in the grid's order: a dancer cleared (its Dance View open) at full brightness, one that can be
 * picked but is not cleared at half, a locked one not shown. A dancer without a cell picture is a plate with its code.
 * Nothing without a bar this frame. */
void bust_fe_draw_dancer_icons(bust_fe_art const *art, bust_renderer *r, bust_records const *rec);
/* The manual's dancer card: the dancer at place `index` of the select's order in a w x h box at (x, y): its portrait
 * fitted above its name (the content's, read from the disc at run time), or a dark card and ????? while it is not open
 * in `f`'s record; nothing past the roster. */
void bust_fe_draw_dancer_card(bust_fe_art const *art, bust_renderer *r, bust_frontend const *f, int index, int x, int y, int w, int h);
/* Whether that card's dancer is open in `f`'s record (false past the roster). */
bool bust_fe_dancer_card_open(bust_frontend const *f, int index);
/* The bar's buttons as last drawn ("confirm", "back", "help", over the bar's height; "apply", the title band's button while a screen offers it): the automation's state().touch. Returns the count. */
typedef struct { char const *name; int x, y, w, h; } bust_fe_bar_button;
int bust_fe_bar_buttons(bust_fe_bar_button out[4]);
/* The frame lines the help box takes above the bar this frame (0 none): the lists end above it. */
void bust_fe_set_help_reserve(int px);
/* The touch screen's bar shows under a screen without one of its own: the top menu's rows close up above it, the 1P select's
 * list shows the rows that end above it (bust_fe_sel_rows_above_bar, for bust_fe_set_sel_shown; 0 without the bar) and its
 * portraits' frames move up. */
void bust_fe_set_bar_room(bool on);
int bust_fe_sel_rows_above_bar(bust_renderer *r);
/* The lines the list's end would stand above the bar with its last row the last one shown (bust_frontend.sel_end_gap); 0
 * without the bar, or when the end is under it. */
int bust_fe_sel_end_gap(bust_renderer *r);
/* The part of the 1P select at (x, y) of the drawing space: player 1's side, the name list, the second side; none on the
 * title band and on the touch screen's bar. A drag belongs to the one it started on. */
typedef enum { BUST_FE_ZONE_NONE, BUST_FE_ZONE_LEFT, BUST_FE_ZONE_LIST, BUST_FE_ZONE_RIGHT } bust_fe_sel_zone;
bust_fe_sel_zone bust_fe_sel_zone_at(bust_renderer *r, int x, int y);
/* A phone or tablet with a touch screen: the title says TOUCH SCREEN (data/text.bdat title.touch_screen) in place of the
 * disc's PUSH START BUTTON. */
/* The title's line on a touch screen: 0 PUSH START BUTTON, 1 TOUCH SCREEN, 2 TOUCH SCREEN OR PRESS START (the controller shown). */
void bust_fe_set_touch_title(int mode);
/* False while a prompt is up over the title: its PUSH START words are left out (they would sit in the prompt's window). */
void bust_fe_set_title_push(bool on);
/* The box drawn without a bar sits `px` lower (its slide in and out on a toggle; 0 at rest). */
void bust_fe_set_help_slide(int px);
int bust_fe_help_reserve(void);
bool bust_fe_draw_list_flags(bust_fe_art const *art, bust_renderer *r, u32 ticks, char const *title, bust_fe_list_row const *rows,
	int n, int cursor, unsigned flags);
/* The same in a look (app/look.h; NULL the plain list's). */
/* The tabs the next lists have under their title, `current` the open one (fewer than two: none): a name is BUST_HIT_TAB, the
 * L1 / R1 icons stand at the strip's ends. The names are kept by the caller until the list is drawn. */
void bust_fe_set_list_tabs(char const *const *names, int count, int current);
/* The widest label, choice and slider value of the whole page the next lists are a tab of, each in fonts 2 and 1, for its
 * style's columns and fonts (NULL: the list's own labels, no value widths). */
void bust_fe_set_list_widths(int const label_w[2], int const value_w[2], int const slide_w[2]);
bool bust_fe_draw_list_look(bust_fe_art const *art, bust_renderer *r, u32 ticks, char const *title, bust_look const *look,
	bust_fe_list_row const *rows, int n, int cursor, unsigned flags);

#endif
