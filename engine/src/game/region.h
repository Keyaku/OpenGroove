/* region.h — which edition of the game the disc is, and the PAL -> other-edition address translation.
 *
 * The engine is built against the PAL disc (SCES_013.13): every EXE / overlay address in it is PAL's. The NTSC-U disc
 * (SCUS_942.63) is the same code with the 50 Hz and 256-line adaptations undone (.claude/docs/decomp/ntsc.md): its functions and
 * data sit at other addresses, its clock runs at 60 ticks a second, and some constants differ. bust_ra() turns a PAL
 * address into the current edition's, through the ranges tools/editions/gen_region_map.py generates (region_map.c); the
 * EXE reader (game/exe.h) applies it to every read, the extractors to the addresses they hand the overlay emulator.
 *
 * The Japanese disc (SLPS_012.32) is the game's first release, a separate, earlier build (.claude/docs/decomp/japan.md): its data is
 * mostly NTSC-U's and its timing and display values are NTSC-U's, but most of its code moved or changed, so its map
 * (region_map_ja.c) is much sparser and an address it lacks is logged, not guessed.
 *
 * The region is process-wide: set once, when the disc is opened (bust_region_detect). */
#ifndef BUST_GAME_REGION_H
#define BUST_GAME_REGION_H

#include "../format/lang.h"
#include "../util/bust_a_groove.h"

struct bust_assets;

typedef enum {
	BUST_REGION_PAL = 0,     /* SCES_013.13, Europe: 50 Hz, 256 lines, five languages */
	BUST_REGION_NTSC_U = 1,  /* SCUS_942.63, North America: 60 Hz, 240 lines, the five languages (its menu: E, S) */
	BUST_REGION_JA = 2,      /* SLPS_012.32, Japan, the first edition: 60 Hz, 240 lines, one unlocalised language */
	BUST_REGION_COUNT
} bust_region;

/* A mode overlay (BIN1\<name>.DBI): its own addresses, valid while it is the one installed. */
typedef enum {
	BUST_OVL_ADVER, BUST_OVL_ENDING, BUST_OVL_SELECT, BUST_OVL_SELECT2P, BUST_OVL_VIEW, BUST_OVL_MODE_COUNT
} bust_mode_overlay;

typedef struct { u32 pal_lo, pal_hi, lo; } bust_region_range;
typedef struct { bust_region_range const *r; int n; } bust_region_ovl_map;

bust_region bust_region_get(void);
void bust_region_set(bust_region r);
/* Looks at the disc's boot file (SCUS_942.63, SLPS_012.32 or SCES_013.13), sets the region and returns it (PAL when neither is
 * there: a pack built from a PAL disc carries the EXE under its PAL name). */
bust_region bust_region_detect(struct bust_assets *a);
/* Whether the last bust_region_detect found a boot file (false: the region is the PAL default, or the content root's
 * recorded edition once the content is ensured: script/content.c edition.bdat). */
bool bust_region_detected(void);
/* The region named "PAL" / "NTSC-U" / "JA" or by its boot file; BUST_REGION_COUNT when unknown. */
bust_region bust_region_by_name(char const *name);
/* A 60 Hz, 240-line edition (NTSC-U or the Japanese one): the timing constants are NTSC-U's on both. */
bool bust_region_is_ntsc(void);
char const *bust_region_name(bust_region r);          /* "PAL", "NTSC-U", "JA" */
char const *bust_region_exe_name(bust_region r);      /* the boot file: "SCES_013.13", "SCUS_942.63", "SLPS_012.32" */
/* The edition a disc's SYSTEM.CNF boots (`n` bytes of it): its BOOT line naming one edition's boot file exactly,
 * `cdrom:\NAME;1` or `cdrom:NAME;1` (the serial's case and digits as they are); BUST_REGION_COUNT for any other. */
bust_region bust_region_from_system_cnf(char const *cnf, size_t n);

/* Whether the edition carries language `lang` (format/lang.h: 0 E .. 4 S): all five on PAL and NTSC-U (NTSC-U's language
 * menu, mode 30, offers ENGLISH and ESPAN{OL only, but its disc and EXE carry all five: .claude/docs/decomp/ntsc.md "Spanish and the
 * other languages"); the Japanese edition's one language reads as 0. */
bool bust_region_has_lang(int lang);

/* The edition's nominal display rate, 50 or 60: labels and the render-rate settings only, never the clock. */
int bust_region_hz(void);
/* The game's clock: the console's vblank, the GPU clock over the cycles of a frame (PAL 53.203425 MHz / (3406 x 314) =
 * 49.7468 Hz, NTSC 53.693175 MHz / (3413 x 263) = 59.8173 Hz). The original counts one tick a vblank and its charts are
 * authored against the XA music at these rates: fitted over the twelve songs, the PAL charts lock to 49.749 +- 0.004 Hz and
 * the NTSC ones to 59.825 +- 0.005 Hz, while a flat 50 Hz smears the beat grid by more than a beat over a song
 * (.claude/docs/mechanics/Timing.md "The tick rate"). Every edition's tick counts and charts are in these ticks. */
f64 bust_region_vblank_hz(void);
f64 bust_region_vblank_hz_of(bust_region r);   /* either edition's */

/* A PAL EXE address (code, data or statics, or a slot / stage overlay address) as the current edition's. Under PAL,
 * the address itself. An address the map does not cover comes back unchanged (and is logged once). */
u32 bust_ra(u32 pal);
/* The inverse: an address of the current edition (a pointer read from its EXE, or a slot / stage overlay address) as
 * PAL's. Unmapped: unchanged. */
u32 bust_ra_pal(u32 addr);
/* bust_ra for an address inside a mode overlay's image or BSS (`ovl`); anything outside it as bust_ra. */
u32 bust_ra_ovl(bust_mode_overlay ovl, u32 pal);
/* The inverse of bust_ra_ovl. */
u32 bust_ra_ovl_pal(bust_mode_overlay ovl, u32 addr);
/* The stage and slot (dancer) overlay whose addresses bust_ra translates (-1: none). NTSC-U keeps PAL's overlay layout
 * at a fixed shift and ignores these; the Japanese overlays are other code, so an address inside one goes through that
 * overlay's own map (region_ovl_ja.c, tools/editions/gen_ovl_map.py). The extractors name the overlay they run; the
 * choice is the calling thread's own, as they run several overlays at once. */
void bust_region_set_stage(int stage_id);
int bust_region_stage(void);
void bust_region_set_slot(int dancer_id);

/* Where the mode overlays install: 0x8009cca8 PAL, 0x8009cc50 NTSC-U, 0x80098758 JA. */
u32 bust_region_mode_overlay_base(void);

/* The front end's and the HUD's art set: the pictures on the disc and the code that lays them out (ADVER, OPTION, VIEW,
 * ENDING, the selects, the loaders). PAL and NTSC-U share one (NTSC-U's own coordinates are kept as comments in scripts/data/layout);
 * the Japanese edition's sheets hold other words at other places (.claude/docs/decomp/japan.md). */
typedef enum { BUST_ART_INTL = 0, BUST_ART_JA = 1 } bust_art_set;

/* What an edition does differently beside its addresses, clock and display lines (.claude/docs/decomp/ntsc.md, japan.md): one
 * record an edition (region.c), read where the difference is drawn or played, so no caller tests the region itself. */
typedef struct {
	bust_art_set art;
	bool lang_tables;          /* the EXE's per-language tables: the pause and MISS text positions, the title's PUSH START /
	                            * DEMONSTRATION strings (false: one unlocalised language, the values below and in the art) */
	s16 miss_x;                /* the MISS text's x without lang_tables (the Japanese immediate 108) */
	u8 logos;                  /* the boot logos before the title (game/logos.c) */
	u8 menu_song, select_song; /* the XA channels of the main menu and of the selects / the ladder's select (game/frontend.c) */
	bool confirm_circle;       /* the menus confirm on Circle, Cross backs out (the MENU CONFIRM setting's default) */
	bool late_move_armed;      /* a move rejected late in the beat arms its miss: clip 0x7c and a fifth of the gauge (scoring.c) */
	u8 credits_tick_div;       /* the credits scroll a line every N ticks (game/credits.c) */
	u8 option_page0_rows;      /* the option screen's first page: SOUND / GAME / SAVES / EXIT, or SOUND / GAME / EXIT */
	u8 xa_songs;               /* the song table's length at 0x80059c40: five XA files of eight channels, or four */
	bust_path_alias const *path_alias;   /* an unlocalised edition's file names for the English ones (format/lang.h), else NULL */
	u8 path_alias_count;
} bust_edition;

/* The current edition's record (PAL's before a disc is opened). */
bust_edition const *bust_edition_get(void);
/* The front end draws the Japanese art set. */
static inline bool bust_art_ja(void) { return bust_edition_get()->art == BUST_ART_JA; }

/* Picks the current edition's value of a constant that differs between them (.claude/docs/decomp/ntsc.md). */
#define BUST_BY_REGION(pal, ntsc) (bust_region_is_ntsc() ? (ntsc) : (pal))

/* The 2D positions are data (scripts/data/layout, .claude/docs/engine/LAYOUT.md): PAL's 256-line layout on both editions,
 * NTSC-U's own values as its comments; the Japanese art set's in layout/ja.bdat. Timing stays the
 * edition's (BUST_BY_REGION). */

/* region_map.c and region_map_ja.c (generated) */
extern bust_region_range const bust_region_ntsc_exe[];
extern int const bust_region_ntsc_exe_count;
extern bust_region_range const bust_region_ntsc_adver[], bust_region_ntsc_ending[], bust_region_ntsc_select[],
	bust_region_ntsc_select2p[], bust_region_ntsc_view[];
extern int const bust_region_ntsc_adver_count, bust_region_ntsc_ending_count, bust_region_ntsc_select_count,
	bust_region_ntsc_select2p_count, bust_region_ntsc_view_count;

extern bust_region_range const bust_region_ja_exe[];
extern int const bust_region_ja_exe_count;
extern bust_region_range const bust_region_ja_adver[], bust_region_ja_ending[], bust_region_ja_select[],
	bust_region_ja_select2p[], bust_region_ja_view[];
extern int const bust_region_ja_adver_count, bust_region_ja_ending_count, bust_region_ja_select_count,
	bust_region_ja_select2p_count, bust_region_ja_view_count;

/* region_ovl_ja.c (generated): by stage id, by dancer id */
extern bust_region_ovl_map const bust_region_ja_stage[12], bust_region_ja_slot[14];

#endif
