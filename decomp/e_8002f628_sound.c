/*
 * e_8002f628_sound.c - sound-effect bank / voice layer (0x80034a84-0x80035618).
 *
 * Range 0x8002f628-0x80035678, slice "sound".  A thin layer over the SPU/VAB library
 * (callees at 0x8003dfd0-0x80044c80, other range): banks of VAB sounds are loaded into a
 * 64 KiB staging area, each sound definition is registered in a table of up to 80 entries,
 * and cues are played on one of 24 voice slots.  Verified against the disassembly.
 *
 * Tables (EXE addresses):
 *	sfx entries   0x80087668, 80 x 12 bytes, SfxEntry; sfx_count at 0x80077548
 *	voices        0x80077598, 24 x 8 bytes, Voice;     slot status bytes at 0x80077578
 *	bank cursors  0x80077550, u32[8]: start of each loaded bank's header in the staging area
 *	staging       0x80077660.., limit 0x10000 bytes; write cursor at 0x80087660
 *	master volume scale 0x80077658 (0x1000 = 1.0); mono flag 0x800615cc
 * Cue ids are the 16-bit values used by the game code (for example 0x1f menu move, 0x24
 * confirm, 0x4c00-0x4c02 result jingles) and are looked up in the sfx entries.
 */
#include "types.h"

/* ---- globals ---------------------------------------------------------------- */
#define sfx_count         MEMS32(0x80077548)	/* number of valid sfx entries (< 0x50) */
#define bank_count        MEMS32(0x80077590)	/* number of loaded banks */
#define bank_start(i)     MEM32(0x80077550u + 4u * (u32)(i))
#define staging_cursor    MEM32(0x80087660)	/* write cursor in the staging area */
#define STAGING_BASE      0x80077660u
#define STAGING_SIZE      0x10000
#define master_scale      MEMS16(0x80077658)	/* 0x1000 = 1.0 */
#define mono_mode         MEM8(0x800615cc)	/* 1 = mono output: left/right are merged */
#define player_side_hint     MEM16(0x80087666)	/* side of the dancer who triggered the cue (0xffff/1), cleared when a cue starts */
#define NUM_SFX           0x50
#define NUM_VOICES        0x18
#define NUM_SLOTS_USED    0x14			/* sfx_play only hands out slots 0..19 */

typedef struct SfxEntry {	/* 12 bytes at 0x80087668 + 12 * i */
	s16 vab;		/* +0x00 VAB id the sound lives in */
	s16 prog;		/* +0x02 program/tone index inside the VAB */
	u16 cue;		/* +0x04 cue id (lookup key) */
	u16 params;		/* +0x06 bits 6-12: default volume; low bits from the definition table, bits 6.. replaced by a VAB attribute byte at load */
	u32 extra;		/* +0x08 low 14 bits: default pitch (tone * 128 + note) */
} SfxEntry;

typedef struct Voice {		/* 8 bytes at 0x80077598 + 8 * slot */
	u16 vab;		/* +0x00 0xffff = free; vab id | 0x8000 while it is started this frame */
	u16 prog;		/* +0x02 */
	u16 pitch;		/* +0x04 tone * 128 + note actually used */
	u16 cue;		/* +0x06 */
} Voice;

#define SFX(i)    ((volatile SfxEntry *)(uintptr_t)(0x80087668u + 12u * (u32)(i)))
#define VOICE(i)  ((volatile Voice *)(uintptr_t)(0x80077598u + 8u * (u32)(i)))
#define VOICE_STATE(i) MEM8(0x80077578u + (u32)(i))	/* status byte per slot, written by spu_update */

/* ---- callees in other ranges ------------------------------------------------- */
extern void  spu_lib_init_a(void);		/* 0x8003dfd0 */
extern void  spu_lib_init_b(s32 n);		/* 0x8003f870 */
extern void  spu_lib_init_c(void);		/* 0x8003e760 */
extern void  spu_stop_all(s32 mode);		/* 0x8003fbe0 */
extern void  spu_main_volume_init(s32 l, s32 r); /* 0x8003e3d0 */
extern void  spu_mono_on(void);			/* 0x80043ef0 */
extern void  spu_stereo_on(void);		/* 0x80043f00 */
extern void  spu_update(void *status_bytes);	/* 0x8003ddb4 */
extern s16   vab_open_head(void *head, s32 id);	/* 0x80044310 (returns vab id or < 0) */
extern s16   vab_trans_body(void *body, s32 id);/* 0x80044ad0 (returns id on success) */
extern s16   vab_trans_wait(s32 mode);		/* 0x80044c80 (returns -1 on failure) */
extern void  vab_close(s32 id);			/* 0x80043f10 */
extern void  vab_get_attr(s32 vab, s32 prog, s32 tone, u8 *attr); /* 0x80040660 */
extern void  fatal_error(u32 a, u32 b);		/* 0x80050bd0 */
extern s16   voice_start(s32 slot, s32 vab, s32 prog, s32 a, s32 tone, s32 note, s32 vol_l, s32 vol_r); /* 0x800408a0 */
extern s16   voice_key_off(s32 slot);		/* 0x80040be8, 0 = ok */
extern s16   voice_retune(s32 slot, s32 vab, s32 prog, s32 tone, s32 note, s32 new_tone, s32 new_note); /* 0x80040520 */
extern s16   voice_volume(s32 slot, s32 l, s32 r); /* 0x8004198c */
extern s16   seq_open(s32 id);			/* 0x800416a0 */
extern void  seq_play(void);			/* 0x80041820 */
extern void  seq_volume(s32 l, s32 r);		/* 0x80040c60 */
extern void  spu_main_volume(s32 l, s32 r);	/* 0x8003e420 */
extern void  reverb_set(void *params);		/* 0x8003ce20 */

#ifndef BUST_NTSC_U
/* 0x80034a84 sound_system_init - bring up the SPU library. */
#else
/* 0x80034a84 sound_system_init - bring up the SPU library.
 * spu_lib_init_b is libsnd SsSetTickMode (0x8003f870: 1 -> 60, 4 -> 50, 2 -> 240, 3 -> 120
 * ticks a second, from its switch): NTSC SS_TICK60, PAL SS_TICK50. */
#endif
void sound_system_init(void)
{
	spu_lib_init_a();
#ifndef BUST_NTSC_U
	spu_lib_init_b(4);
#else
	spu_lib_init_b(1);	/* NTSC: PAL 4 */
#endif
	spu_lib_init_c();
}

void reverb_set_enabled(s32 on);

/* 0x80034ab4 sound_state_reset - volumes to 0x7f/1.0, no banks, staging cursor at the start,
 * mono/stereo from the saved option, reverb off, every sfx entry/voice marked free.
 */
void sound_state_reset(void)
{
	spu_stop_all(0);
	MEM16(0x80087664) = 0x7f;
	MEM16(0x80077570) = 0x7f;
	master_scale = 0x1000;
	bank_count = 0;
	staging_cursor = STAGING_BASE;
	spu_main_volume_init(0x7f, 0x7f);
	if (mono_mode == 1)
		spu_mono_on();
	else
		spu_stereo_on();
	reverb_set_enabled(0);
	sfx_count = 0;
	for (s32 i = 0; i < NUM_SFX; i++)
		SFX(i)->vab = -1;
	for (s32 i = 0; i < NUM_VOICES; i++)
		VOICE(i)->vab = 0xffff;
	for (s32 i = 0; i < 8; i++)
		bank_start(i) = 0;
}

/* 0x80035618 reverb_set_enabled - build the reverb parameter block (mode word 0x100,
 * enable flag in word 4 = (param == 1)) and hand it to 0x8003ce20.  Probably
 * the SPU reverb on/off call. */
void reverb_set_enabled(s32 on)
{
	u32 block[8];		/* only words 0 and 5 are written; the rest is stale stack in the original */

	block[0] = 0x100;
	block[5] = (on == 1);
	reverb_set(block);
}

/* 0x80034bbc sfx_bank_load - register one VAB bank and its cue table.
 *	head, size  VAB header image (copied into the staging area)
 *	body        VAB body (sample data) uploaded to SPU RAM
 *	defs        cue table: u32 count, then count 8-byte records {u16 cue, u16 params, u32 extra}
 * Errors (fatal_error(0x56, code)): 0 staging full, 1 VabOpenHead failed, 2 body upload
 * mismatch, 3 too many entries, 4 transfer wait failed.  Returns the VAB id or -1.
 */
s32 sfx_bank_load(const u8 *head, s32 size, void *body, const u32 *defs)
{
	u32 code;
	s16 vab;
	u32 count;

	if ((s32)(staging_cursor - STAGING_BASE + size) > STAGING_SIZE) {
		code = 0;
	} else {
		u8 *dst = (u8 *)(uintptr_t)staging_cursor;

		bank_start(bank_count) = staging_cursor;
		for (s32 i = 0; i < size; i++)
			dst[i] = head[i];
		vab = vab_open_head(dst, -1);
		if (vab < 0) {
			code = 1;
		} else {
			staging_cursor += size;
			if (vab_trans_body(body, vab) != vab) {
				code = 2;
			} else {
				count = defs[0];
				if (count + (u32)sfx_count >= NUM_SFX) {
					code = 3;
				} else {
					const u16 *rec = (const u16 *)(defs + 1);

					for (u32 i = 0; i < count; i++, rec += 4) {
						u8 attr[8];
						volatile SfxEntry *e = SFX(i + (u32)sfx_count);

						vab_get_attr(vab, (s16)i, 0, attr);
						e->vab = vab;
						e->prog = (s16)i;
						e->cue = rec[0];
						e->params = (u16)((rec[1] & 0xc03f) | ((u16)attr[2] << 6));
						e->extra = *(const u32 *)(rec + 2);
					}
					sfx_count += (s32)count;
					if (vab_trans_wait(1) != -1) {
						bank_count++;
						return vab;
					}
					code = 4;
				}
			}
		}
	}
	fatal_error(0x56, code);
	return -1;
}

/* 0x80034e08 sfx_bank_load_index - bank 'index' of an archive: u32 header (+4 = 3n),
 * then three offset tables of n entries (VAB header, VAB body, cue table).  Header size is
 * the difference to the next header offset.  Returns the VAB id or -1. */
s32 sfx_bank_load_index(const u8 *archive, u32 index)
{
	u32 n = *(const u32 *)(archive + 4) / 3;
	const u32 *off = (const u32 *)(archive + 8);

	if (index >= n)
		return -1;
	return sfx_bank_load(archive + off[index], (s32)(off[index + 1] - off[index]),
	                     (void *)(archive + off[n + index]),
	                     (const u32 *)(archive + off[2 * n + index]));
}

/* 0x80034f84 sfx_clear_voices - stop everything and free all 24 voice slots. */
void sfx_clear_voices(void)
{
	spu_stop_all(0);
	for (s32 i = 0; i < NUM_VOICES; i++)
		VOICE(i)->vab = 0xffff;
}

/* 0x80034e9c sfx_banks_free_from - drop banks first..bank_count-1: voices cleared, staging
 * cursor rewound to the first dropped bank, each VAB closed, and sfx_count recomputed as the
 * index of the first entry whose VAB id is >= first (unchanged when none of the 80 entries
 * qualifies). */
void sfx_banks_free_from(s32 first)
{
	sfx_clear_voices();
	if (first < bank_count) {
		s32 i, idx;
		s32 new_count = 0;

		staging_cursor = bank_start(first);
		for (i = first; i < bank_count; i++)
			vab_close((s16)i);
		for (idx = 0; idx < NUM_SFX; idx++) {
			new_count = idx;
			if (first <= SFX(idx)->vab)
				break;
			new_count = sfx_count;
		}
		sfx_count = new_count;
		bank_count = first;
	}
}

/* 0x80034fc8 sfx_tick - per frame: let the SPU library refresh the 24 status bytes, then free
 * voices that finished (status 0 or 3) unless they were started this frame (bit 15), and clear
 * the "started" bit of the ones still sounding. */
void sfx_tick(void)
{
	spu_update((void *)(uintptr_t)0x80077578u);
	for (s32 i = 0; i < NUM_VOICES; i++) {
		u8 st = VOICE_STATE(i);

		if (st == 0 || st == 3) {
			if ((VOICE(i)->vab & 0x8000) == 0)
				VOICE(i)->vab = 0xffff;
		} else {
			VOICE(i)->vab &= 0x7fff;
		}
	}
}

/* 0x80035060 sfx_play_slot - start cue 'cue' on a given voice slot.  Volumes < 0 (as s16) take
 * the entry's default ((params >> 6) & 0x7f, applied to both channels); pitch < 0 takes the
 * entry default (extra & 0x3fff).  pitch = tone * 128 + note.  Volumes are scaled by
 * master_scale / 4096.  Returns the slot, or -1 when no entry has that cue.  Clears
 * player_side_hint either way. */
s32 sfx_play_slot(s16 slot, u16 cue, u16 vol_l, u16 vol_r, u16 pitch)
{
	for (s32 i = 0; i < sfx_count; i++) {
		volatile SfxEntry *e = SFX(i);
		s32 p, tone, note;

		if (e->cue != cue)
			continue;
		if ((s16)vol_r < 0 || (s16)vol_l < 0) {
			vol_l = (e->params >> 6) & 0x7f;
			vol_r = vol_l;
		}
		if ((s16)pitch < 0)
			pitch = (u16)(e->extra & 0x3fff);
		p = (s16)pitch;
		tone = (s8)(p / 128);
		note = (s8)(p - (p / 128) * 128);
		voice_start(slot, e->vab, e->prog, 0, tone, note,
		            (s16)(((s16)vol_l * master_scale) >> 12),
		            (s16)(((s16)vol_r * master_scale * 16) >> 16));
		VOICE(slot)->vab = (u16)e->vab | 0x8000;
		player_side_hint = 0;
		VOICE(slot)->pitch = pitch;
		VOICE(slot)->cue = cue;
		VOICE(slot)->prog = (u16)e->prog;
		return slot;
	}
	player_side_hint = 0;
	return -1;
}

/* 0x80035204 sfx_play - play a cue on the first free slot of 0..19.  Returns the slot or -1. */
s32 sfx_play(u32 cue, s32 vol_l, s32 vol_r, s32 pitch)
{
	for (s32 slot = 0; slot < NUM_SLOTS_USED; slot++)
		if (VOICE(slot)->vab == 0xffff)
			return (s16)sfx_play_slot((s16)slot, (u16)cue, (u16)vol_l, (u16)vol_r, (u16)pitch);
	return -1;
}

/* 0x800352b8 sfx_stop - key a voice off; frees the slot when the key-off succeeded.  Returns
 * the key-off result or -1 when the slot is free. */
s32 sfx_stop(s32 slot)
{
	s16 r;

	if (VOICE((s16)slot)->vab == 0xffff)
		return -1;
	r = voice_key_off((s16)slot);
	if (r == 0)
		VOICE((s16)slot)->vab = 0xffff;
	return r;
}

/* 0x80035320 sfx_bend - retune a playing voice to a new pitch (tone * 128 + note); negative
 * pitches are ignored. */
s32 sfx_bend(s32 slot, s16 pitch)
{
	volatile Voice *v = VOICE(slot);

	if (v->vab != 0xffff) {
		s32 new_tone = pitch >> 7;

		if (pitch >= 0)
			return voice_retune(slot, v->vab & 0x7fff, (s16)v->prog, v->pitch >> 7, v->pitch & 0x7f,
			                    new_tone, (s16)(pitch - new_tone * 128));
	}
	return -1;
}

/* Left/right volumes after the master scale; in mono both channels get the larger one. */
static void scaled_lr(s32 l, s32 r, s16 *out_l, s16 *out_r)
{
	s16 sl = (s16)((l * master_scale) >> 12);
	s16 sr = (s16)((r * master_scale) >> 12);
	s16 first = sl;

	if (mono_mode == 1) {
		first = sr;
		if (sr < sl) {
			sr = sl;
			first = sl;
		}
	}
	*out_l = first;
	*out_r = sr;
}

/* 0x800353b0 sfx_set_volume - set a playing voice's volume.  Returns -1 for a free slot. */
s32 sfx_set_volume(s16 slot, s16 vol_l, s16 vol_r)
{
	s16 l, r;

	if (VOICE(slot)->vab == 0xffff)
		return -1;
	scaled_lr(vol_l, vol_r, &l, &r);
	return voice_volume(slot, l, r);
}

/* 0x80035510 seq_set_volume - sequence (music) volume; mono merges channels as above. */
void seq_set_volume(s16 l, s16 r)
{
	s16 first = l;

	if (mono_mode == 1) {
		first = r;
		if (r < l) {
			first = l;
			r = l;
		}
	}
	seq_volume(first, r);
}

void master_volume(s16 l, s16 r);

/* 0x80035488 seq_start - open sequence 'id', play it and set its volume; returns id or -1.
 * (Role inferred: the battle music/jingle sequence.)  Also resets the master volume to 0. */
s32 seq_start(s16 id, s16 vol_l, s16 vol_r)
{
	s16 r = seq_open(id);

	if (r != id)
		return -1;
	seq_play();
	seq_set_volume(vol_l, vol_r);
	master_volume(0, 0);
	return r;
}

/* 0x8003557c master_volume - SPU main volume, scaled by master_scale; mono merges channels. */
void master_volume(s16 l, s16 r)
{
	s16 sl, sr;

	scaled_lr(l, r, &sl, &sr);
	spu_main_volume(sl, sr);
}
