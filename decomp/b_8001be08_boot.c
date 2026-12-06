/*
 * b_8001be08_boot.c - boot, main loop, display setup and the mode 7 (demonstration) handlers.
 *
 * Range 0x8001be08-0x80022204, slice "boot".  Addresses are EXE vaddrs; every
 * function carries its address so it can be diffed against the binary.
 * See .claude/docs/decomp/b_8001be08.md for the evidence and confidence of each name.
 */
#include "types.h"

#define MEMS8(a) (*(volatile s8 *)(uintptr_t)(a))

/* ---- globals (role names; confidence in .claude/docs/decomp/b_8001be08.md) ----- */
#define mode_index        MEMS32(0x800674ec)  /* index into mode_table (0x80051c48); handler is called once per frame */
#define mode_substate      MEMS32(0x800674f0)  /* 0 open music, 1 wait start tick, 2 play, 3/4 dancers, 100 special */
#define mode_stage        MEMS32(0x800674f4)  /* 0 setup, 1 run, 2 teardown */
#define mode_step         MEMS32(0x800674f8)  /* load-step counter / timer inside a stage */
#define vsync_mode        MEMS32(0x80067400)  /* argument of the per-frame VSync (0 boot, 2 in battle modes) */
#define frame_counter     MEMS32(0x800673f8)  /* frames drawn */
#define frame_tick_prev   MEMS32(0x800673fc)  /* tick counter snapshot at the previous frame */
#define tick_counter      MEMS32(0x800674e8)  /* bumped by tick_callback every vblank */
#define music_clock       MEMS32(0x80097ac0)  /* bumped by tick_callback every vblank */
#define frame_pace       MEMS32(0x800615d0)  /* ticks the last frame took */
#define frame_start_time  MEMS32(0x800615ac)  /* timer sample at the start of the frame body */
#define update_start_time MEMS32(0x800615b0)  /* timer sample before the mode handler */
#define update_cost       MEMS32(0x800615c4)  /* timer delta of the mode handler */
#define frame_cost        MEMS32(0x800615bc)  /* timer delta of the whole frame body */
#define last_tick_sample  MEMS32(0x800615c0)  /* copy of timer_sample (0x80067504) */
#define timer_sample      MEMS32(0x80067504)  /* written by timer_callback (0x8001ddf4) */
#define skip_present      MEMS32(0x800615b4)  /* nonzero: main loop runs only pad poll + mode handler, no draw env / text pass */
#define buf_index         MEMS32(0x80067500)  /* double-buffer index 0/1, toggles every frame */
#define pending_ot(i)     MEMS32(0x80067508 + 4u * (u32)(i)) /* OT of buffer i not yet drawn (0 = none) */
#define clear_bg          MEMS32(0x800615c8)  /* DRAWENV.isbg for both buffers */
#define cur_isbg_ptr      MEM32(0x800615a8)   /* address of this frame's DRAWENV.isbg */
#define ot_head            MEM32(0x8007753c)   /* current ordering table */
#define language        MEM8(0x80061498)    /* language byte (E = 0): index into text tables */
#define demo_title_text   ((u8 **)(uintptr_t)0x800555c0u) /* per-language string pointer table, entry "DEMONSTRATION" */
#define alt_song_flag     MEM8(0x800615d4)    /* "alternate song" flag (Timing.md) */
#define scene_kind      MEM16(0x800615b8)   /* cleared by mode7_init and boot (role unknown) */
#define mono_mode      MEM32(0x800615cc)
#define hud_prompts_on      MEM8(0x80068768)
#define difficulty   MEM8(0x80068762)    /* 0/1/2: seeds branch_byte (0 -> 0x00, 1 -> 0x14, 2 -> 0x32 in mode13_init) */
#define branch_byte       MEM8(0x80068751)    /* attack-cadence / branch counter (AI.md); mode 7 seeds 0x32 */
#define round_counter     MEM16(0x800684a0)   /* mode 7: 0..3, +1 per entry */
#define chart_row         MEM8(0x80068750)
#define chart_cursor      MEM8(0x80068763)
#define active_player     MEMS8(0x80068782)
#define stage_id          MEMS16(0x80068752)
#define moveset_index(p)  MEMS32(0x80068770 + 4u * (u32)(p))
#define moveset_p1_u8     MEM8(0x80068774)    /* byte 0 of moveset_index[1] */
#define score_word(p)     MEMS32(0x80068798 + 4u * (u32)(p))
#define score_tier        MEM8(0x8006876c)    /* 0/1/2 as the leading score crosses 15000 / 45000 */
#define tempo_byte_saved  MEM8(0x8006876e)    /* copy of cd_volume made at mode init */
#define cd_volume        MEM8(0x80097a9a)    /* per-stage pitch byte (Timing.md) */
#define music_mode        MEMS32(0x8006849c)  /* argument of the per-frame music service */
#define music_clock_snap  MEMS32(0x8006878c)  /* music_clock copy taken at the top of each mode update */
#define chart_rows        ((volatile s8 *)(uintptr_t)0x80054ce8u) /* chart table, 12 bytes per row */
#define text_font         MEM16(0x80068458)
#define text_palette          MEM16(0x8006845a)
#define pad_edge(p)       MEM16(0x800687ea + 8u * (u32)(p)) /* pad array 0x800687e8, stride 8: halfword +2 */
#define scene_arg_a       MEMS32(0x800693c8)
#define scene_arg_b       MEMS32(0x800693cc)
#define dancer_slots(i)  MEM32(0x800693e8 + 4u * (u32)(i))
#define MODE_TABLE        ((void (**)(void))(uintptr_t)0x80051c48u)

/* Text slots, array at 0x80067528, stride 0x80 (30 slots). */
typedef struct TextSlot {
	u32 flags;   /* +0x00 bit 0: slot in use */
	u16 x;       /* +0x04 */
	s16 y;       /* +0x06 */
} TextSlot;
#define TEXT_SLOT(i) ((volatile TextSlot *)(uintptr_t)(0x80067528u + 0x80u * (u32)(i)))

/* libgpu structures (PsyQ layout; sizes 0x14 / 0x5c). */
typedef struct DispEnv {
	s16 disp[4];    /* +0x00 x, y, w, h */
	s16 screen[4];  /* +0x08 */
	u8  isinter;    /* +0x10 */
	u8  isrgb24;    /* +0x11 */
	u8  pad0;       /* +0x12 */
	u8  pad1;       /* +0x13 */
} DispEnv;
typedef struct DrawEnv {
	s16 clip[4];    /* +0x00 */
	s16 ofs[2];     /* +0x08 */
	s16 tw[4];      /* +0x0c */
	u16 tpage;      /* +0x14 */
	u8  dtd;        /* +0x16 */
	u8  dfe;        /* +0x17 */
	u8  isbg;       /* +0x18 */
	u8  rest[0x43]; /* +0x19 r0,g0,b0 and the embedded DR_ENV */
} DrawEnv;
#define DISPENV(i) ((volatile DispEnv *)(uintptr_t)(0x800674c0u + 0x14u * (u32)(i)))
#define DRAWENV(i) ((volatile DrawEnv *)(uintptr_t)(0x80067408u + 0x5cu * (u32)(i)))

/* ---- callees in other ranges / slices ---------------------------------- */
extern int  rand_(void);                                  /* 0x80050250 */
extern u32  archive_subentry(s32 base, s32 idx, s32 *out); /* 0x8001e83c */
extern void dancer_state_machine(s32 p);                  /* 0x8001fb10 */
extern void chart_move_build(void);                       /* 0x8001f5b4 */
extern u32  fn_8003a244(s32 src, void *dst_ctx, u32 arg);  /* decompress; returns length */
extern void fn_8003cc30(s32 mode);
extern void fn_80034fc8(void);
extern void set_geom_screen_rt(void);                      /* 0x800348a8 */
extern void fn_80021954(void);
extern void fn_800219f0(void);
extern void fn_80021a28(void);
extern void fn_80021d04(void);
extern void fn_80018634(void);
extern void fn_80037af8(void);
extern void fn_80024530(s32 p);
extern void fn_800230e0(void);
extern void fn_8002171c(void);
extern void fn_80020890(s32 p);
extern void fn_80021858(void);
extern void fn_8001ea14(s32 slot);                          /* clear text slot */
extern void fn_8001ea68(s32 x, s32 y, const u8 *str);       /* put string into slot y */
extern s32  fn_8001f084(const u8 *str);                    /* string width in pixels */
extern void fn_8001e9dc(void);                              /* clear all 30 text slots */
extern void fn_8001ebe4(void);                              /* text render pass */
extern void fn_8001e5f0(const char *path, s32 dst);         /* read a file from the CD */
extern s32  fn_8001e7f4(s32 *buf);                          /* buffer holds a DFS_ archive */
extern void fn_80034e08(s32 a, s32 b);
extern void fn_80034e9c(s32 a);
extern void fn_80034f84(void);
extern void fn_80035488(s32 a, s32 b, s32 c);
extern void fn_8003557c(s32 a, s32 b);
extern void fn_80025394(void);
extern s32  fn_8003af7c(s32 a);
extern void fn_80034a18(void);
extern void fn_8001980c(void);
extern void fn_800308a4(s32 dancer, u32 handle);
extern void fn_800253d0(void);                              /* chart/beat-table builder */
extern void fn_8003cb14(s32 a);
extern void fn_8003ca3c(void);
extern void fn_8004cd94(s32 a);                              /* libgpu SetDispMask */
extern void fn_8003cd5c(void);
extern void fn_800459f0(s32 a);
extern void fn_8004cab0(s32 a);
extern void fn_8004cc24(s32 a);
extern void fn_8004a558(void);
extern void fn_80044f70(void);
extern void fn_80045000(void (*cb)(void));
extern void fn_8004cd34(void (*cb)(void));
extern void fn_80029dd4(void);
extern void fn_80029eb4(void);
extern void fn_80034a84(void);
extern void fn_8003c7bc(void);
extern void fn_80034ab4(void);
extern void fn_8002b8c0(void);
extern void fn_8001e860(s32 buf, u32 size);                 /* text system init */
extern void fn_80044d60(s32 mode);                          /* libetc VSync(mode) */
extern void fn_80029e40(void);
extern u32  fn_80029e68(void);                              /* timer sample */
extern void fn_80029fb0(void *pad_state);                   /* pad poll */
extern void fn_8002a060(void);
extern void fn_8004d65c(volatile DispEnv *e);               /* libgpu PutDispEnv */
extern void fn_8004d490(volatile DrawEnv *e);               /* libgpu PutDrawEnv */
extern void fn_8004d550(u32 ot, volatile DrawEnv *e);       /* libgpu DrawOTagEnv */
extern void fn_8004ce2c(s32 mode);                          /* libgpu DrawSync */
extern void fn_8004ca74(volatile DispEnv *e, s32 x, s32 y, s32 w, s32 h); /* SetDefDispEnv */
extern void fn_8004c9c0(volatile DrawEnv *e, s32 x, s32 y, s32 w, s32 h);  /* SetDefDrawEnv */
extern void fn_8004cfb0(const s16 *rect, s32 r, s32 g, s32 b); /* ClearImage */

/* forward declarations of this file's functions */
void mode7_setup(void);
void mode7_run(void);
void mode7_teardown(void);
void tick_callback(void);
void timer_callback(void);
void display_init(void);
void gpu_clear_vram(void);

/* 0x8001d110 - decompress the blob at src into dst and remember its end in 0x800615a4 */
void decompress_to(s32 src, u32 dst)
{
	s32 len = (s32)fn_8003a244(src, (void *)(uintptr_t)0x800615a0u, dst);
	MEMS32(0x800615a4) = src + len;
}

/* 0x8001d14c - mode 7 init (the "DEMONSTRATION" attract battle). */
void mode7_init(void)
{
	s8 first_move;

	scene_kind = 0;
	vsync_mode = 2;
	active_player = 0;
	round_counter = round_counter + 1;       /* wraps 0..3: one chart row per entry */
	tempo_byte_saved = cd_volume;           /* stored in the bne delay slot */
	if ((s16)round_counter >= 4)
		round_counter = 0;
	chart_cursor = 0;
	chart_row = (u8)round_counter;           /* row = round counter (not rand) */
	first_move = chart_rows[(s8)chart_row * 12];
	do {                                      /* pick 0..9, must differ from row's first move byte */
		moveset_index(0) = rand_() % 10;
	} while (moveset_index(0) == first_move);
	branch_byte = 0x32;                      /* delay slot of the next call */
	fn_80035488(3, 0x20, 0x20);
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	mode_index = 8;                           /* next: mode7_update */
}

/* 0x8001d280 - mode 7 update, per frame. */
void mode7_update(void)
{
	fn_8003cc30(music_mode);
	fn_80034fc8();
	set_geom_screen_rt();
	music_clock_snap = music_clock;
	if (mode_stage == 1)
		mode7_run();
	else if (mode_stage == 0)
		mode7_setup();
	else if (mode_stage == 2)
		mode7_teardown();
}

/* 0x8001d330 - mode 7 stage 0: title text, then load/step sequence (steps 0..3). */
void mode7_setup(void)
{
	const u8 *title;
	s32 width;

	text_font = 2;
	text_palette = 0;
	stage_id = (s8)chart_rows[(s8)chart_row * 12];
	moveset_index((active_player + 1) % 2) = stage_id;   /* the stage's id doubles as the opponent's move-set */
	title = demo_title_text[language];
	width = fn_8001f084(title);
	TEXT_SLOT(0)->x = (u16)(0x100 - (width >> 1));       /* centred in 512 px */
#ifndef BUST_NTSC_U
	TEXT_SLOT(0)->y = 0x80;
#else
	TEXT_SLOT(0)->y = 0x78;	/* NTSC: PAL 0x80 (240 lines) */
#endif
	fn_8001ea68(0, 0, title);

	if (mode_step == 0) {
		fn_80025394();
	} else if (mode_step == 1) {
		fn_80034a18();
		decompress_to(0x800d7f90, 0x800e2f90);
		MEM32(0x80097a7c) = 0x800e2f90;
		MEM32(0x80097a80) = 0x8015d0c0;           /* entry0 frame table */
		MEM32(0x80097a74) = 0x8009ccb0;           /* geometry base */
		MEM8(0x80097a84) = (u8)moveset_index(0);
		MEM8(0x80097a85) = moveset_p1_u8;
		MEM8(0x80097a78) = (u8)stage_id;
		fn_8003af7c(0);
	} else if (mode_step == 2) {
		if (fn_8003af7c(1) != 0)
			return;                               /* loader still busy */
	} else if (mode_step == 3) {
		fn_8001980c();
		fn_800308a4(0x80069400, dancer_slots(0));
		fn_800308a4(0x80069488, dancer_slots(2));
		fn_800308a4(0x80069444, dancer_slots(1));
		fn_800308a4(0x800694cc, dancer_slots(3));
		fn_800253d0();                            /* builds the beat table for stage_id */
		fn_8003557c(0x40, 0x40);
		mode_stage = 1;
		mode_step = 0;
		return;
	} else {
		return;
	}
	mode_step = mode_step + 1;
}

/* 0x8001d5b4 - mode 7 stage 1: run the battle, restart the demo on any button. */
void mode7_run(void)
{
	s32 lead_score = score_word(active_player);
	s32 width;

	if (lead_score >= 15000)
		score_tier = 1;
	if (lead_score > 44999)
		score_tier = 2;

	switch (mode_substate) {
	case 0: fn_80021954(); break;   /* open the stage music */
	case 1: fn_800219f0(); break;   /* wait for the chart's start tick */
	case 2: fn_80021a28(); break;   /* beat handler */
	case 3: fn_80021d04(); break;
	default: break;                 /* case 4: nothing */
	}
	fn_80018634();
	fn_80037af8();

	switch (mode_substate) {
	case 0:
	case 1:
		fn_80024530(0);
		fn_80024530(1);
		if (PLAYER_STATE(0)->countdown >= 2)
			fn_800230e0();
		break;
	case 2:
		fn_8002171c();
		fn_80020890(0);
		fn_80020890(1);
		fn_80021858();
		fn_800230e0();
#ifndef BUST_NTSC_U
		if (music_clock >= 0x5dc) {   /* 1500 ticks = 30 s: end the demo's battle */
#else
		if (music_clock >= 0x708) {   /* NTSC: 1800 ticks = 30 s at 60 Hz (PAL 0x5dc, 1500 at 50 Hz) */
#endif
			mode_stage = 2;
			mode_substate = 1;
		}
		break;
	case 3:
	case 4:
		dancer_state_machine(0);
		dancer_state_machine(1);
		break;
	default:
		break;
	}

	if (pad_edge(0) != 0 || pad_edge(1) != 0) {   /* any pad edge: leave via teardown */
		mode_stage = 2;
		mode_substate = 0;
	}

#ifndef BUST_NTSC_U
	if (music_clock % 50 < 25) {                  /* blink: text on for 25 of every 50 ticks */
#else
	if (music_clock % 60 < 30) {                  /* blink: NTSC 30 of every 60 ticks (PAL 25 of 50) */
#endif
		fn_8001ea14(0);
	} else {
		const u8 *title = demo_title_text[language];
		text_font = 2;
		text_palette = 0;
		width = fn_8001f084(title);
		TEXT_SLOT(0)->x = (u16)(0x100 - (width >> 1));
#ifndef BUST_NTSC_U
		TEXT_SLOT(0)->y = 0x80;
#else
		TEXT_SLOT(0)->y = 0x78;	/* NTSC: PAL 0x80 */
#endif
		fn_8001ea68(0, 0, title);
	}
}

#ifndef BUST_NTSC_U
/* 0x8001d870 - mode 7 stage 2: tear down and return to mode 0x1f. */
#else
/* 0x8001d870 - mode 7 stage 2: tear down and return to mode 0x1f.
 * NTSC: the demo's 30 s timeout (mode_substate 1) leads to mode 3, the opening movie;
 * PAL leads to mode 1, the logos.  A pad edge leads to mode 5 (the title) in both. */
#endif
void mode7_teardown(void)
{
	fn_8004cd94(0);
	fn_8003cb14(0);
	fn_8003ca3c();
	fn_80034f84();
	fn_8001e9dc();
	fn_8003557c(0, 0);
	fn_80034e9c(1);
	cd_volume = tempo_byte_saved;
	clear_bg = 1;
	fn_8003cb14(tempo_byte_saved);
#ifndef BUST_NTSC_U
	scene_arg_a = (mode_substate == 1) ? 1 : 5;   /* read before mode_substate is cleared below */
#else
	scene_arg_a = (mode_substate == 1) ? 3 : 5;   /* read before mode_substate is cleared below; PAL 1 : 5 */
#endif
	mode_substate = 0;
	mode_stage = 0;
	mode_step = 0;
	mode_index = 0x1f;
	scene_arg_b = 5;
}

/*
 * 0x8001d964 - the main loop (never returns).  One iteration per frame.
 * skip_present == 0: full frame; skip_present != 0: pad poll + mode handler
 * only (no PutDispEnv/DrawOTagEnv/text pass).
 */
void main_loop(void)
{
	u32 now;

	fn_8003cd5c();
#ifndef BUST_NTSC_U
	fn_800459f0(1);
#else
	/* NTSC: no SetVideoMode(MODE_PAL) here (PAL calls fn_800459f0(1)); the NTSC library's
	 * SetVideoMode (NTSC-U address 0x8004589c) is never called from the game. */
#endif
	fn_8004cab0(0);
	fn_8004cd94(0);
	fn_8004cc24(0);
	fn_8004a558();
	gpu_clear_vram();
	fn_80044f70();
	fn_80045000(tick_callback);          /* HAL channel 4, a vblank tick (Timing.md) */
	fn_8004cd34(timer_callback);
	fn_80029dd4();
	fn_80029eb4();
	fn_80034a84();
	fn_8003c7bc();
	fn_80034ab4();
	display_init();
	fn_8002b8c0();
	fn_8001e860(0x800615d8, 0x5e20);     /* text system, 0x5e20-byte primitive pool */
	mode_index = 0;
	mode_substate = 0;
	mode_stage = 0;
	buf_index = 0;
	mode_step = 0;
	for (;;) {
		buf_index = (buf_index + 1) % 2;
		if (skip_present != 0) {
			fn_80029fb0((void *)(uintptr_t)0x800687e8);
			update_start_time = (s32)fn_80029e68();
			MODE_TABLE[mode_index]();
			now = fn_80029e68();
			update_cost = (s32)now - update_start_time;
			pending_ot(buf_index) = 0;
			fn_80044d60(vsync_mode);
			continue;
		}
		fn_80044d60(vsync_mode);
		fn_80029e40();
		frame_pace = tick_counter - frame_tick_prev;
		frame_counter = frame_counter + 1;
		frame_tick_prev = tick_counter;
		frame_start_time = (s32)fn_80029e68();
		cur_isbg_ptr = (u32)(uintptr_t)&DRAWENV(buf_index)->isbg;
		*(volatile u32 *)(uintptr_t)cur_isbg_ptr = (u32)clear_bg;   /* sw: writes the whole word at DRAWENV.isbg */
		fn_8004d65c(DISPENV(buf_index));
		if (pending_ot((buf_index + 1) % 2) == 0)
			fn_8004d490(DRAWENV(buf_index));
		else
			fn_8004d550((u32)pending_ot((buf_index + 1) % 2), DRAWENV(buf_index));
		fn_8001ebe4();                       /* text/primitive pass, builds this frame's OT tail */
		pending_ot(buf_index) = 0;
		fn_80029fb0((void *)(uintptr_t)0x800687e8);
		update_start_time = (s32)fn_80029e68();
		MODE_TABLE[mode_index]();
		now = fn_80029e68();
		update_cost = (s32)now - update_start_time;
		frame_cost = (s32)fn_80029e68() - frame_start_time;
		fn_8004ce2c(0);
		last_tick_sample = timer_sample;
	}
}

/* 0x8001dcc0 - mode 0 (boot): reset counters, load JOCYUS_E.DFS, enter mode 0x1d. */
void mode0_boot(void)
{
	s32 sub[2];

	frame_counter = 0;
	tick_counter = 0;
	vsync_mode = 0;
	frame_tick_prev = 0;
	frame_pace = 0;
	clear_bg = 1;
	mono_mode = 0;
	alt_song_flag = 0;
	hud_prompts_on = 1;
	difficulty = 1;
	scene_kind = 0;
	pending_ot(0) = 0;
	pending_ot(1) = 0;
	fn_80034e9c(0);
	do {
		fn_8001e5f0("DFS1\\JOCYUS_E.DFS", 0x800b0288);
	} while (fn_8001e7f4((s32 *)(uintptr_t)0x800b0288) == 0);
	archive_subentry(0x800b0288, 0, sub);
	fn_80034e08(sub[0], 0);
	mode_index = 0x1d;
}

/* 0x8001dda8 - vblank tick callback (registered via fn_80045000, channel 4). */
void tick_callback(void)
{
	fn_80029fb0((void *)(uintptr_t)0x800691b0);
	fn_8002a060();
	tick_counter = tick_counter + 1;
	music_clock = music_clock + 1;
}

/* 0x8001ddf4 - callback registered through fn_8004cd34: samples the timer. */
void timer_callback(void)
{
	timer_sample = (s32)fn_80029e68();
}

/* 0x8001de18 - set the display/draw size (w,h) of both buffers. */
void display_set_size(u16 w, u16 h)
{
	DISPENV(0)->disp[2] = (s16)w;  DISPENV(0)->disp[3] = (s16)h;
	DISPENV(1)->disp[2] = (s16)w;  DISPENV(1)->disp[3] = (s16)h;
	DRAWENV(0)->clip[2] = (s16)w;  DRAWENV(0)->clip[3] = (s16)h;
	DRAWENV(1)->clip[2] = (s16)w;  DRAWENV(1)->clip[3] = (s16)h;
}

#ifndef BUST_NTSC_U
/* 0x8001de4c - double-buffer init: 512x256, display 0 shows y=0, draw 0 draws y=256. */
#else
/* 0x8001de4c - double-buffer init: 512x240, display 0 shows y=0, draw 0 draws y=256.
 * NTSC: 240 lines (PAL 256) and no screen-window set-up: PAL also sets pad0 = 1 and the
 * screen rectangles (0, 16, 0, 256) of both DISPENVs, NTSC leaves SetDefDispEnv's defaults. */
#endif
void display_init(void)
{
#ifndef BUST_NTSC_U
	fn_8004ca74(DISPENV(0), 0, 0, 0x200, 0x100);
#else
	fn_8004ca74(DISPENV(0), 0, 0, 0x200, 0xf0);
	fn_8004c9c0(DRAWENV(0), 0, 0x100, 0x200, 0xf0);
#endif
	DISPENV(0)->isrgb24 = 0;
	DISPENV(0)->isinter = 0;
#ifndef BUST_NTSC_U
	fn_8004c9c0(DRAWENV(0), 0, 0x100, 0x200, 0x100);
	fn_8004ca74(DISPENV(1), 0, 0x100, 0x200, 0x100);
#else
	fn_8004ca74(DISPENV(1), 0, 0x100, 0x200, 0xf0);
	fn_8004c9c0(DRAWENV(1), 0, 0, 0x200, 0xf0);
#endif
	DISPENV(1)->isrgb24 = 0;
	DISPENV(1)->isinter = 0;
#ifndef BUST_NTSC_U
	fn_8004c9c0(DRAWENV(1), 0, 0, 0x200, 0x100);
	DISPENV(0)->pad0 = 1;
	DISPENV(1)->pad0 = 1;
	DISPENV(0)->screen[0] = 0;  DISPENV(0)->screen[1] = 0x10;
	DISPENV(0)->screen[2] = 0;  DISPENV(0)->screen[3] = 0x100;
	DISPENV(1)->screen[0] = 0;  DISPENV(1)->screen[1] = 0x10;
	DISPENV(1)->screen[2] = 0;  DISPENV(1)->screen[3] = 0x100;
#else
#endif
	DRAWENV(0)->isbg = (u8)clear_bg;
	DRAWENV(1)->isbg = (u8)clear_bg;
	fn_8004d65c(DISPENV(0));
	fn_8004d490(DRAWENV(0));
	fn_8004cd94(0);
}

/* 0x8001df60 - clear the whole 1024x512 VRAM to black, then wait for the GPU. */
void gpu_clear_vram(void)
{
	s16 rect[4] = { 0, 0, 0x400, 0x200 };   /* x, y, w, h */

	fn_8004cfb0(rect, 0, 0, 0);
	fn_8004ce2c(0);
}
