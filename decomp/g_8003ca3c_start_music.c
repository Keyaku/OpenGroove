/*
 * g_8003ca3c_start_music.c - XA music driver (game code) and crt0.
 * Range 0x8003ca3c-0x8003cd5c (music), 0x8003cd64 (entry).
 *
 * The music driver is game code layered on libcd: it plays one of the XA
 * files by seeking to a CdlLOC and letting the CD controller stream the
 * ADPCM into the SPU.  The CD commands go through the libcd entry points
 * fn_80045d4c / fn_80045fbc (CdControl family, see the notes in docs).
 */
#include "g_8003ca3c_snd.h"

#define CdlGetlocL  0x10
#define CdlSeekL    0x15
#define CdlPause    0x09
#define CdlMute     0x0b

#define XA_FLAG_STOP_AT_END 0x0001 /* song end stops instead of looping */
#define XA_FLAG_FADING      0x0002
#define XA_NONE             (-1)

/* CdlATV: CD-to-SPU mixer (libcd CdMix argument). */
typedef struct CdlATV {
	u8 val0; /* CD L -> SPU L */
	u8 val1; /* CD L -> SPU R */
	u8 val2; /* CD R -> SPU R */
	u8 val3; /* CD R -> SPU L */
} CdlATV;

/* 0x8003ca3c xa_music_halt - mute and pause the drive, forget the channel,
 * restart the music clock and restore the base volume.  Used at song end
 * when looping, and after a fade-out has run to zero. */
void xa_music_halt(void)
{
	fn_80045d4c(CdlMute, 0, 0);
	while (!fn_80045fbc(CdlPause, 0, 0)) {
		/* retry until the controller accepts the command */
	}
	xa_channel = XA_NONE;
	music_clock = 0;
	xa_flags = 0;
	xa_music_set_volume(xa_music_volume);
}

/* 0x8003caa4 xa_music_seek - while no channel is open, seek to the CdlLOC of
 * XA file (file_x8 / 8); channel >> 3 is the file index (see docs). */
void xa_music_seek(s32 file_x8)
{
	if (xa_channel == XA_NONE) {
		s32 file = file_x8 / 8; /* signed div, rounds toward zero */
		while (!fn_80045fbc(CdlSeekL, (void *)(uintptr_t)(XA_LOC_TBL + file * 4), 0)) {
		}
	}
}

/* 0x8003cb14 xa_music_set_volume - CdMix.  Stereo mode routes L->L and R->R
 * at full level; the mono flag (0x800615cc != 0) halves the level and sends
 * both channels to both outputs. */
void xa_music_set_volume(u8 vol)
{
	CdlATV atv;

	if (xa_mono == 0) {
		atv.val0 = vol;
		atv.val1 = 0;
		atv.val2 = vol;
		atv.val3 = 0;
	} else {
		u8 half = vol >> 1;
		atv.val0 = half;
		atv.val1 = half;
		atv.val2 = half;
		atv.val3 = half;
	}
	fn_80046108(&atv);
	xa_cur_volume = vol;
}

/* 0x8003cb7c xa_music_poll_position - CdlGetlocL into the 8-byte result
 * buffer; the packed position is minute<<16 | second<<8 | frame (raw BCD
 * bytes).  The result is only taken when result[1] is non-negative (s8). */
void xa_music_poll_position(void)
{
	if (xa_channel == XA_NONE) {
		xa_position = -1;
	} else {
		fn_80045fbc(CdlGetlocL, 0, (void *)(uintptr_t)0x80097a90);
		if ((s8)xa_getloc_result(1) >= 0) {
			xa_position = xa_getloc_result(2) + xa_getloc_result(1) * 0x100
				    + xa_getloc_result(0) * 0x10000;
		}
	}
}

/* 0x8003cc0c xa_music_fade_start - fade the base volume to zero in frames
 * ticks; xa_music_tick runs the ramp. */
void xa_music_fade_start(u8 frames)
{
	xa_fade_total = frames;
	xa_fade_left = frames;
	xa_flags |= XA_FLAG_FADING;
}

#ifndef BUST_NTSC_U
/* 0x8003cc30 xa_music_tick - per-frame driver.  poll==1 refreshes the CD
 * position.  When the song length (seconds, 50 ticks per second) is reached
 * the song either restarts (loop) or the channel is released and the opener
 * is told to stop it.  While fading the volume follows
 * left/total * base_volume. */
#else
/* 0x8003cc30 xa_music_tick - per-frame driver.  poll==1 refreshes the CD
 * position.  When the song length (seconds, 60 ticks per second; NTSC, PAL 50) is reached
 * the song either restarts (loop) or the channel is released and the opener
 * is told to stop it.  While fading the volume follows
 * left/total * base_volume. */
#endif
void xa_music_tick(s32 poll)
{
	s32 channel;

	if (poll == 1) {
		xa_music_poll_position();
	}
	channel = xa_channel;
	if (channel == XA_NONE) {
		return;
	}
#ifndef BUST_NTSC_U
	if (XA_SONG_LEN(channel) <= music_clock / 50) {
#else
	if (XA_SONG_LEN(channel) <= music_clock / 60) {	/* NTSC: PAL / 50 */
#endif
		if ((xa_flags & XA_FLAG_STOP_AT_END) == 0) {
			xa_music_halt();
		} else {
			xa_channel = XA_NONE;
			fn_8003c8d4(channel, 1);
		}
	}
	if (xa_flags & XA_FLAG_FADING) {
		u8 left = xa_fade_left;

		xa_fade_left = left - 1;
		if (left == 0) {
			xa_fade_total = 0;
			xa_fade_left = 0;
			xa_music_halt();
		} else {
			/* (left' * 0x1000 * base) / total, then >> 12, 8 bits */
			u32 scaled = ((u32)xa_fade_left * 0x1000 * xa_music_volume) / xa_fade_total;
			xa_music_set_volume((u8)(((s32)scaled >> 12) & 0xff));
		}
	}
}

/* 0x8003cd5c - empty function (a bare return). */
void nop_stub_8003cd5c(void)
{
}

/*
 * 0x8003cd64 entry - PS-X EXE entry (SDK crt0): zero BSS from gp
 * (0x800612f8) up to 0x8009cca8, load sp from the word at 0x8003ce14
 * (0x00200000 | KSEG0 = 0x80200000), InitHeap just above BSS with the rest
 * of RAM minus a 0x8000-byte stack reserve, then run the game main.
 * ra is parked in the first BSS word and reloaded; main never returns
 * (break 1 follows).
 */
#define BSS_START   0x800612f8u
#define BSS_END     0x8009cca8u
#define STACK_TOP   0x80200000u
#define STACK_RESERVE 0x8000u

void entry(void)
{
	u32 *p;
	u32 heap_base = BSS_END + 4;                   /* 0x8009ccac */
	u32 heap_size = (STACK_TOP & 0x1fffffff) - STACK_RESERVE - (BSS_END & 0x1fffffff);

	for (p = (u32 *)(uintptr_t)BSS_START; p < (u32 *)(uintptr_t)BSS_END; p++) {
		*p = 0;
	}
	/* sp = STACK_TOP, gp = BSS_START, fp = sp */
	fn_80050b80(heap_base, heap_size);             /* InitHeap(0x8009ccac, 0x15b358) */
	fn_8001d964();                                 /* main */
	/* break 1 */
}
