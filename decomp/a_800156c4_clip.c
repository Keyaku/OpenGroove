/*
 * a_800156c4_clip.c - e1 clip player and matrix-blend helpers (0x800156c4-0x80016b30, 0x80016edc).
 *
 * Range 0x800156c4-0x8001ba88, slice "clip".  Every function follows the
 * disassembly; the GTE sequences (Ghidra renders them as setCopReg/copFunction with
 * lost register operands) are rewritten as the plain fixed-point arithmetic they
 * perform.  Clip stream format: .claude/docs/formats/Animations.md "e1 clip stream".
 * Details: .claude/docs/decomp/a_800156c4.md.
 */
#include "types.h"

/* ---- globals / callees --------------------------------------------------- */
#define stage_ctx   MEM32(0x80097a2c)	/* StageCtx *; byte 0 = stage id */
#define STAGE_ID(ctx)   (*(volatile u8 *)(uintptr_t)(ctx))
#define STAGE_SPECIAL   11			/* stage id with the narrow camera/scale variants */
#define inv_sqrt_tab(i) MEMS16(0x80010000u + 2u * (u32)(i))	/* 192 x s16 = round(4096 * sqrt(0x40 / (0x40 + i))), at the very start of the EXE image */

extern void fn_8001e17c(MATRIX *dst, const MATRIX *src);	/* CopyMatrix (dst, src) */
extern void fn_8001dfac(const s16 euler[3], MATRIX *out);	/* libgte RotMatrix: M = Rz*Ry*Rx, 4096 = 360 deg */

#define TRACK_COUNT       30		/* tracks (node slots) in a character's pose */
#define TRACK_INVALID     ((s32)0x80000000)	/* MATRIX.t[0] sentinel: track has no data */
#define NODEMAP_NONE      0xff		/* node-map byte: no channel group for this track */

/* ---- GTE helpers (portable equivalents) ---------------------------------- */

/* Leading bits equal to the sign bit, 1..32: COP2 LZCR. */
static u32 lzcr(s32 v)
{
	u32 x = (u32)(v ^ (v >> 31));
	u32 n = 0;
	if (x == 0)
		return 32;
	while (!(x & 0x80000000u)) {
		x <<= 1;
		n++;
	}
	return n;
}

/*
 * 0x800156c4 vec3_blend_s16 - out[i] = (a[i]*wa >> 12) + (b[i]*wb >> 12).
 * GTE GPF (sf=1) on a then GPL (sf=1) on b with IR0 = weight; the two products are
 * floored separately.  The weights are loaded into the 16-bit IR0, so 0x1000 is the
 * largest useful weight.  Result stored truncated to s16 (MAC read, not IR).
 */
static void vec3_blend_s16(const s16 a[3], const s16 b[3], s32 wa, s32 wb, s16 out[3])
{
	for (int i = 0; i < 3; i++)
		out[i] = (s16)(((a[i] * wa) >> 12) + ((b[i] * wb) >> 12));
}

/*
 * 0x800158d4 vec3_normalize_table - normalise an s16 triple to ~4096 length.
 * Custom ABI: input in t0..t2, output in t0..t2 (modelled as v[]).  sum = |v|^2
 * (SQR); shift the leading-bit-aligned sum into [0x40,0xff] to index the
 * inverse-sqrt table, multiply (GPF sf=0), then shift right by (31 - lz) / 2.
 * A zero vector is not special-cased in the original (lz = 32, normalised sum 0, table index -0x40,
 * i.e. a read before the image start); callers never pass one.
 */
static void vec3_normalize_table(s16 v[3])
{
	u32 sum = (u32)((s32)v[0] * v[0] + (s32)v[1] * v[1] + (s32)v[2] * v[2]);
	u32 lz = lzcr((s32)sum) & ~1u;
	s32 out_shift = ((s32)(31 - lz)) >> 1;
	s32 e = (s32)lz - 0x18;
	s32 norm = e >= 0 ? (s32)(sum << e) : (s32)sum >> (0x18 - lz);
	s32 recip = inv_sqrt_tab(norm - 0x40);

	for (int i = 0; i < 3; i++)
		v[i] = (s16)(((s32)v[i] * recip) >> (out_shift & 31));
}

/*
 * 0x80015738 matrix_blend_ortho - blend `count` MATRIX pairs and re-orthonormalise.
 * dst = a*weight_a + b*(0x1000 - weight_a) on rows 1 and 2 only; row 0 is rebuilt as
 * row1 x row2 (GTE OP, sf=1), row 2 as row0 x row1, then all three rows are normalised.
 * Elements whose a->t[0] is TRACK_INVALID are skipped (dst untouched).  Translations are
 * NOT blended here; callers lerp them with vec_lerp32.  The GTE rotation diagonal is saved
 * and restored around the cross products (Ghidra shows ctc2 pairs); no other GTE state
 * survives the call.  0x80015998 is the loop-continuation of this function (a Ghidra split),
 * it advances a, b, dst by one MATRIX and re-enters the loop at 0x80015794.
 * Cross products take the low 16 bits of each MAC (the IR registers are written with mtc2).
 */
void matrix_blend_ortho(const MATRIX *a, const MATRIX *b, MATRIX *dst, s32 weight_a, s32 count)
{
	s32 weight_b = 0x1000 - weight_a;

	for (s32 i = 0; i < count; i++, a++, b++, dst++) {
		s16 row1[3], row2[3], n0[3], row2n[3];

		if (a->t[0] == TRACK_INVALID)
			continue;
		vec3_blend_s16(a->m[1], b->m[1], weight_a, weight_b, row1);
		vec3_blend_s16(a->m[2], b->m[2], weight_a, weight_b, row2);

		/* n0 = row1 x row2 */
		n0[0] = (s16)(((int64_t)row2[2] * row1[1] - (int64_t)row2[1] * row1[2]) >> 12);
		n0[1] = (s16)(((int64_t)row2[0] * row1[2] - (int64_t)row2[2] * row1[0]) >> 12);
		n0[2] = (s16)(((int64_t)row2[1] * row1[0] - (int64_t)row2[0] * row1[1]) >> 12);
		/* row2' = n0 x row1 */
		row2n[0] = (s16)(((int64_t)row1[2] * n0[1] - (int64_t)row1[1] * n0[2]) >> 12);
		row2n[1] = (s16)(((int64_t)row1[0] * n0[2] - (int64_t)row1[2] * n0[0]) >> 12);
		row2n[2] = (s16)(((int64_t)row1[1] * n0[0] - (int64_t)row1[0] * n0[1]) >> 12);

		vec3_normalize_table(row1);
		vec3_normalize_table(row2n);
		vec3_normalize_table(n0);
		for (int k = 0; k < 3; k++) {
			dst->m[1][k] = row1[k];
			dst->m[2][k] = row2n[k];
			dst->m[0][k] = n0[k];
		}
	}
}

/* ---- length-prefixed block lists ----------------------------------------- */

/*
 * 0x800159e4 block_list_ptrs - walk {s32 size; payload[size]} blocks until size == 0,
 * storing each payload address in out[]; returns the block count.
 */
s32 block_list_ptrs(const s32 *blk, const void **out)
{
	s32 n = 0;

	while (*blk != 0) {
		*out++ = blk + 1;
		blk = (const s32 *)((const u8 *)(blk + 1) + *blk);
		n++;
	}
	return n;
}

/*
 * 0x80016edc block_list_ptrs_aligned - as block_list_ptrs but the size is a u32 whose
 * low two bits are masked (sizes are 4-aligned).  Used by the stage loader to build
 * StageCtx.index_ptr (the camera-section table).
 */
s32 block_list_ptrs_aligned(const u32 *blk, const void **out)
{
	s32 n = 0;

	while (*blk != 0) {
		*out++ = blk + 1;
		blk = (const u32 *)((const u8 *)(blk + 1) + (*blk & ~3u));
		n++;
	}
	return n;
}

/*
 * 0x80015a14 clip_frame_counts - for every clip in the character's clip table, copy the
 * header u16 at clip+4 (raw keyframe count) into the u16 array at CH_CLIP_FRAMES.
 */
void clip_frame_counts(void *ch)
{
	u32 n = CH_PTR(ch, u32, CH_CLIP_COUNT);
	u32 **clips = CH_PTR(ch, u32 **, CH_CLIP_TABLE);
	u16 *frames = CH_PTR(ch, u16 *, CH_CLIP_FRAMES);

	for (u32 i = 0; i < n; i++)
		frames[i] = *(const u16 *)((const u8 *)clips[i] + 4);
}

/*
 * 0x80015a68 follow_two_offsets - for each of n pointers: p = src[i]; p += *(s32 *)p;
 * dst[i] = p + *(s32 *)p (two chained self-relative byte offsets).  Used on the stage
 * 3 clip pointer array to fill StageCtx.clip_sorted.  Role: not known (offset chain,
 * purpose not established).
 */
void follow_two_offsets(const s32 *const *src, const void **dst, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		const u8 *p = (const u8 *)src[i];

		p += *(const s32 *)p;
		dst[i] = p + *(const s32 *)p;
	}
}

/* ---- clip bind / rewind / seek ------------------------------------------- */

/*
 * 0x80015aa8 clip_bind - bind a clip to a player.  `clip` points at clip+4 (the hdrlen
 * word).  Header: +0 hdrlen, +4 u16 keyframes, +6 u8 rate, +7 u8 ngroups, +8 node_ids[].
 * Records start at (u8 *)clip + hdrlen + 4, each {u16 len; s16 seed; deltas...} with the
 * next record at deltas + len - 4: first 3 = root x,y,z, then 3 per group in node_ids order.
 * Seeds go to value[][] and seed[][]; delta cursors to orig[]/live[].  Only axis 0 of every
 * group slot is zeroed to mark "absent" (other axes keep stale pointers, never read).
 */
void clip_bind(const u32 *clip, u16 clip_id, ClipPlayer *cp)
{
	const u8 *hdr = (const u8 *)clip;
	u32 hdrlen = clip[0];
	u32 ngroups = hdr[7];
	const u8 *rec;

	cp->clip_id = clip_id;
	cp->clip = clip;
	cp->frame_count = (u16)clip[1];
	for (int s = 1; s < CLIP_SLOTS; s++) {
		cp->live[s * 3] = 0;
		cp->orig[s * 3] = 0;
	}
	cp->cur_kf = 0;

	rec = hdr + hdrlen + 4;
	for (int axis = 0; axis < 3; axis++) {		/* root translation */
		u16 len = *(const u16 *)rec;
		s16 seed = (s16)(rec[2] | rec[3] << 8);

		cp->value[0][axis] = seed;
		cp->seed[0][axis] = seed;
		cp->live[axis] = rec + 4;
		cp->orig[axis] = rec + 4;
		rec += len;			/* (rec + 4) + (len - 4) */
	}
	for (u32 g = 0; g < ngroups; g++) {
		u32 id = hdr[8 + g];

		for (int axis = 0; axis < 3; axis++) {
			u16 len = *(const u16 *)rec;
			s16 seed = (s16)(rec[2] | rec[3] << 8);
			u32 slot = id + 1;

			cp->value[slot][axis] = seed;
			cp->seed[slot][axis] = seed;
			cp->live[slot * 3 + axis] = rec + 4;
			cp->orig[slot * 3 + axis] = rec + 4;
			rec += len;
		}
	}
}

/* 0x80015c00 clip_rewind - restore the delta cursors and seed values; cur_kf = 0. */
void clip_rewind(ClipPlayer *cp)
{
	for (int i = 0; i < CLIP_SLOTS * 3; i++)
		cp->live[i] = cp->orig[i];
	for (int s = 0; s < CLIP_SLOTS; s++) {		/* 8 bytes per slot: seeds + pad */
		for (int k = 0; k < 4; k++)
			cp->value[s][k] = cp->seed[s][k];
	}
	cp->cur_kf = 0;
}

/*
 * 0x80015c64 clip_seek - move the player to keyframe `target` (counted in raw frames;
 * divided by the clip's rate to a stored-keyframe index) by integrating deltas.
 * Delta codes (one per stored keyframe per channel):
 *   root slot : byte 0x80 -> 2 bytes follow, big-endian u16 added; else s8(byte)
 *   euler slot: byte 0xf0..0xff -> sign-extended 12-bit {b, next}; else (b - 0x78) as s8
 * Seeking backwards rewinds first.
 */
void clip_seek(ClipPlayer *cp, u16 clip_id, const u32 *clip, u32 target)
{
	u32 rate = ((const u8 *)clip)[6];

	if (clip != cp->clip)
		clip_bind(clip, clip_id, cp);
	if (rate > 1) {
		if (target == (u32)(cp->frame_count - 1))
			target = (u32)(((s32)cp->frame_count - 2) / (s32)rate + 1);
		else
			target = target / rate;
	}
	if (cp->frame_count <= target)
		target = (u32)cp->frame_count - 1;
	if (target == cp->cur_kf)
		return;
	if (target < cp->cur_kf)
		clip_rewind(cp);

	for (u32 slot = 0; slot < CLIP_SLOTS; slot++) {
		if (cp->live[slot * 3] == 0)
			continue;
		for (u32 axis = 0; axis < 3; axis++) {
			const u8 *p = cp->live[slot * 3 + axis];
			s32 acc = 0;
			s16 delta_sum = 0;

			if (target != cp->cur_kf) {
				for (u32 n = 0; n < target - cp->cur_kf; n++) {
					u32 b = *p++;
					s32 d;

					if (slot == 0) {
						if (b != 0x80) {
							d = (s8)b;
						} else {
							d = (s32)(((u32)p[0] << 8) | p[1]);
							p += 2;
						}
					} else if ((b & 0xf0) == 0xf0) {
						d = (s32)((((b << 8) | *p++) << 20)) >> 20;	/* signext12 */
					} else {
						d = (s8)(b - 0x78);
					}
					acc += d;
					delta_sum = (s16)acc;
				}
			}
			cp->value[slot][axis] = (s16)(cp->value[slot][axis] + delta_sum);
			cp->live[slot * 3 + axis] = p;
		}
	}
	cp->cur_kf = target;
}

/*
 * 0x80015e44 clip_sample_root - seek the character's player to `frame` of `clip` and
 * return the root translation (halved: engine value = decoded / 2) in out[3].
 * `frame` is rounded UP to a multiple of the rate of the clip at CH_CLIP_INDEX (sic: the
 * rate is read from the character's current clip index, not from `clip`).  In stage 11 a
 * character with CH_FLAG5 == 0 gets the root scaled down by 8.
 */
void clip_sample_root(void *ch, u16 clip_id, const u32 *clip, s32 out[3], s32 frame)
{
	u32 **table = CH_PTR(ch, u32 **, CH_CLIP_TABLE);
	u32 rate = ((const u8 *)table[CH_PTR(ch, s32, CH_CLIP_INDEX)])[6];
	ClipPlayer *cp = &CH_PTR(ch, ClipPlayer, CH_CLIP_PLAYER);

	if (rate > 1)
		frame = (s32)((((u32)frame + rate) - 1) / rate * rate);
	clip_seek(cp, clip_id, clip, (u32)frame);
	for (int i = 0; i < 3; i++)
		out[i] = cp->value[0][i] >> 1;
	if (STAGE_ID(stage_ctx) == STAGE_SPECIAL && CH_PTR(ch, s8, CH_FLAG5) == 0) {
		out[0] >>= 3;
		out[2] >>= 3;
		out[1] >>= 3;
	}
}

/*
 * 0x80015f4c clip_apply_tracks - turn the player's current values into 30 track MATRIXes.
 * Track 0 translation = root values halved (x,y,z).  For track i: group = nodemap[i];
 * 0xff, or a group whose slot has no cursor, marks the track invalid (t[0] = TRACK_INVALID,
 * rest of the matrix untouched).  Otherwise the euler triple of the group goes through
 * RotMatrix into the track matrix, and tracks other than 0 get t[0] = 0 (t[1], t[2] stay as they were).
 * `cp` is the ClipPlayer (the original passes WorkCel+0x3700).
 */
void clip_apply_tracks(ClipPlayer *cp, MATRIX *tracks, const u8 *nodemap)
{
	tracks[0].t[0] = cp->value[0][0] >> 1;
	tracks[0].t[1] = cp->value[0][1] >> 1;
	tracks[0].t[2] = cp->value[0][2] >> 1;
	for (u32 i = 0; i < TRACK_COUNT; i++) {
		u32 id = nodemap[i];

		if (id == NODEMAP_NONE || cp->live[(id + 1) * 3] == 0) {
			tracks[i].t[0] = TRACK_INVALID;
		} else {
			fn_8001dfac(cp->value[id + 1], &tracks[i]);
			if (i != 0)
				tracks[i].t[0] = 0;
		}
	}
}

/* 0x80016b30 tracks_copy_valid - copy every valid track matrix (t[0] != TRACK_INVALID) src -> dst. */
void tracks_copy_valid(const MATRIX *src, MATRIX *dst)
{
	for (u32 i = 0; i < TRACK_COUNT; i++) {
		if (src[i].t[0] != TRACK_INVALID)
			fn_8001e17c(&dst[i], &src[i]);
	}
}
