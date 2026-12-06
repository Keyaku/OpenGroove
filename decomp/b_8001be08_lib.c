/*
 * b_8001be08_lib.c - range 0x8001be08-0x80022204, slice "lib": libgte-style
 * matrix / projection helpers, the word memcpy, the BPE (byte-pair) decoder,
 * the CD file loaders, the archive magic checks and the font-system bring-up.
 *
 * Every function carries its EXE address.  GTE (COP2) registers are written
 * with their data/control register NUMBERS (Ghidra spells them rd<<11, e.g.
 * 0x4800 = reg 9 = IR1); the named constants below give the numbers.
 */
#include <stdbool.h>
#include "types.h"

/* ---- GTE data registers (COP2 data, mtc2/mfc2/lwc2/swc2 numbering) ---- */
enum {
	GTE_VXY0 = 0,  GTE_VZ0 = 1,  GTE_VXY1 = 2,  GTE_VZ1 = 3,
	GTE_VXY2 = 4,  GTE_VZ2 = 5,
	GTE_IR0  = 8,  GTE_IR1 = 9,  GTE_IR2 = 10, GTE_IR3 = 11,
	GTE_SXY0 = 12, GTE_SXY1 = 13, GTE_SXY2 = 14,
	GTE_SZ1  = 17, GTE_SZ2 = 18, GTE_SZ3 = 19,
	GTE_MAC1 = 25, GTE_MAC2 = 26, GTE_MAC3 = 27
};

/* ---- GTE command words used here ---- */
#define GTE_GPF_SF1   0x0198003du /* GPF  MAC = IR * IR0 >> 12 */
#define GTE_GPL_SF1   0x01a8003eu /* GPL  MAC = MAC + IR * IR0 >> 12 */
#define GTE_RTPS      0x00180001u /* RTPS single-vertex perspective transform */
#define GTE_RTPT      0x00280030u /* RTPT three-vertex perspective transform */

/* ---- globals ---- */
#define SIN_TABLE(i)        MEMS16(0x80051cc8u + (u32)(i) * 2u) /* 4096+1024 s16: sin at a, cos at a+0x400 (4096 = one turn, 1.0 = 4096) */
#define ASCIFONT_BUF      0x800b0288u                         /* scratch load buffer for the font DFS / jocyus DFS */
#define TEXT_FONT_TABLE(f) MEM32(0x80067510u + (u32)(f) * 4u) /* see b_8001be08_text.c */
#define STR_BACKSLASH     0x80010208u                         /* ".rodata": the two bytes "\\" + NUL, copied as the first two path bytes */

/* ---- BIOS / SDK callees outside this slice ---- */
extern void *fn_80050230(void *dst, const void *src, u32 n);   /* BIOS A0 0x2a memcpy thunk (a0..a2 pass through) */
extern void *fn_80050240(void *dst, s32 value, u32 n);         /* BIOS A0 0x2b memset thunk */
extern char *fn_800501e0(char *dst, const char *src);          /* BIOS A0 0x15 strcat thunk */
extern void  fn_80050c60(void);                                /* syscall 1 EnterCriticalSection */
extern void  fn_80050b90(void);                                /* BIOS A0 0x44 FlushCache */
extern void  fn_80050c70(void);                                /* syscall 2 ExitCriticalSection */
extern s32   fn_80048e80(const char *name, void *dest, u32 nbytes); /* libcd CdReadFile(file, addr, nbyte); nonzero = started (inferred from the 3-arg shape) */
extern s32   fn_80048c9c(s32 mode, u8 *result);                /* libcd CdReadSync(mode, result); >0 busy, 0 done, <0 error */
extern s32   fn_80047a90(void *cdl_file, const char *name);    /* libcd CdSearchFile(CdlFILE *, name); nonzero = found */
extern s32   fn_80045d4c(s32 cmd, const void *param, u8 *result); /* libcd CdControl(cmd, param, result) */
extern void  fn_8004ce2c(s32 arg);                             /* libgpu sync-type call; role not established in this slice */
extern s32   fn_8004b808(s16 *v0, s16 *v1, s16 *v2);          /* RotTransPers3-style: RTPT on three SVECTOR pointers */
extern void  fn_8004b330(u32 *sxy0, u32 *sxy1, u32 *sxy2);     /* ReadSXY3: stores SXY0..2 (inferred from the call in rot_trans_pers_n) */
extern void  fn_8004b310(u32 *sz0, u32 *sz1, u32 *sz2);        /* ReadSZ3: stores three SZ words */
extern s32   rot_trans_pers(s16 *v, u32 *sxy, u8 *p, s32 *flag); /* 0x8004b5d0 seed name; returns the OT depth (SZ >> 2) */
extern void  fn_80038798(const void *tim_name_list, void *archive, s32 arg);
extern void  fn_8004d250(void *ot, s32 n);                     /* ClearOTagR-style: init an n-entry OT */
extern void  text_clear_all(void);                             /* 0x8001e9dc, defined in b_8001be08_text.c */
extern void  text_font_setup(s32 font, s32 x, s32 y, s16 clut_x, s16 clut_y); /* 0x8001efb0 */

/* 0x8001dfac rot_matrix - libgte RotMatrix: m = Rz(rz) * Ry(ry) * Rx(rx)
 * (composition: .claude/docs/decomp/Functions.md).
 *
 * angles: s16 {rx, ry, rz}, 4096 = one turn (low 12 bits used).
 * m: 3x3 s16 row-major (MATRIX.m, 9 halfwords at +0..+0x10).
 * sin/cos come from the table at 0x80051cc8; the GTE's GPF/GPL
 * (MAC = IR * IR0 >> 12, GPL adds to the previous MAC) do the 12-bit
 * fixed-point multiplies.  The GPF/GPL results also overwrite IR1..IR3 (the
 * GTE saturates MAC into IR), so the IR registers that are NOT re-written
 * before a command carry the previous result: the sequence below is kept
 * exactly as in the binary.  Cells read straight off the stores:
 *   m[0][0] = cy*cz   m[1][0] = sz*cy   m[2][0] = -sy
 *   m[2][1] = sx*cy   m[2][2] = cx*cy
 * m[0][1], m[0][2], m[1][1], m[1][2] come from the later GPL steps.
 */
void rot_matrix(const u16 *angles, u16 *m)
{
	s32 sx = SIN_TABLE(angles[0] & 0xfff);
	s32 cx = SIN_TABLE((angles[0] & 0xfff) + 0x400);
	s16 sy = SIN_TABLE(angles[1] & 0xfff);
	s16 cy = SIN_TABLE((angles[1] & 0xfff) + 0x400);
	s32 sz = SIN_TABLE(angles[2] & 0xfff);
	s16 cz = SIN_TABLE((angles[2] & 0xfff) + 0x400);
	u32 sz_cy, sx_cy, cx_cy, sy_cz, t_a, t_b;

	/* pass 1: IR0 = cy, IR = (sz, sx, cx) -> MAC = (sz*cy, sx*cy, cx*cy) */
	setCopReg(2, GTE_IR0, cy);
	setCopReg(2, GTE_IR1, sz);
	setCopReg(2, GTE_IR2, sx);
	setCopReg(2, GTE_IR3, cx);
	copFunction(2, GTE_GPF_SF1);

	/* pass 2: IR0 = cz, IR = (sy, -sx, cx); the results of pass 1 are read first */
	setCopReg(2, GTE_IR0, cz);
	setCopReg(2, GTE_IR1, sy);
	setCopReg(2, GTE_IR2, -sx);
	setCopReg(2, GTE_IR3, cx);
	sz_cy = getCopReg(2, GTE_MAC1);
	sx_cy = getCopReg(2, GTE_MAC2);
	cx_cy = getCopReg(2, GTE_MAC3);
	copFunction(2, GTE_GPF_SF1);

	/* pass 3: IR0 = sy*sz >> 12 (CPU), IR2 = cx, IR3 = sx; MAC1 of pass 2 = sy*cz */
	setCopReg(2, GTE_IR0, (u32)((s32)sy * sz >> 12));
	setCopReg(2, GTE_IR2, cx);
	setCopReg(2, GTE_IR3, sx);
	sy_cz = getCopReg(2, GTE_MAC1);
	copFunction(2, GTE_GPL_SF1);
	m[3] = (u16)sz_cy;                       /* m[1][0] */
	m[7] = (u16)sx_cy;                       /* m[2][1] */
	m[8] = (u16)cx_cy;                       /* m[2][2] */

	/* pass 4 */
	setCopReg(2, GTE_IR0, sz);
	setCopReg(2, GTE_IR2, -cx);
	setCopReg(2, GTE_IR3, sx);
	t_a = getCopReg(2, GTE_MAC2);
	t_b = getCopReg(2, GTE_MAC3);
	copFunction(2, GTE_GPF_SF1);

	/* pass 5 */
	setCopReg(2, GTE_IR0, sy_cz);
	setCopReg(2, GTE_IR2, sx);
	setCopReg(2, GTE_IR3, cx);
	m[5] = (u16)t_a;                         /* m[1][2] */
	m[4] = (u16)t_b;                         /* m[1][1] */
	copFunction(2, GTE_GPL_SF1);

	m[6] = (u16)-sy;                         /* m[2][0] */
	m[0] = (u16)((s32)cy * (s32)cz >> 12);   /* m[0][0] */
	m[1] = (u16)getCopReg(2, GTE_MAC2);      /* m[0][1] */
	m[2] = (u16)getCopReg(2, GTE_MAC3);      /* m[0][2] */
}

/* 0x8001e0ec memcpy_words - word-wise memcpy; when either pointer is not
 * 4-byte aligned it falls back to the BIOS memcpy.
 * ODD (from the disassembly): the word path RETURNS dst + n (the
 * advanced destination, like mempcpy); the fallback returns the original dst.
 */
u32 *memcpy_words(u32 *dst, const u32 *src, u32 n)
{
	if (((uintptr_t)dst & 3) != 0 || ((uintptr_t)src & 3) != 0) {
		fn_80050230(dst, src, n);
		return dst;
	}
	const u32 *word_end = (const u32 *)((const u8 *)src + (n & ~3u));
	const u8 *tail_end = (const u8 *)word_end + (n & 3u);

	while (src != word_end)
		*dst++ = *src++;
	const u8 *bsrc = (const u8 *)src;
	u8 *bdst = (u8 *)dst;
	while (bsrc != tail_end)
		*bdst++ = *bsrc++;
	return (u32 *)bdst;
}

/* 0x8001e17c matrix_copy - copy 32 bytes (a libgte MATRIX: 9 s16 + pad + 3 s32 translation) from src to dst. */
void matrix_copy(u32 *dst, const u32 *src)
{
	for (int i = 0; i < 8; i++)
		dst[i] = src[i];
}

/* 0x8001e1c4 scale_matrix - libgte ScaleMatrix(m, v): m[r][c] = m[r][c] * v[c] >> 12.
 * m: 3x3 s16 row-major.  scale: three s32 (VECTOR) words, only the low 16
 * bits of each are used (lwc2 to IR0).  Each column c is run through GPF with
 * IR0 = scale[c]; rows are read as (m[0][c], m[1][c], m[2][c]) at +0,+6,+0xc
 * (+2c).  The MAC reads are pipelined one step behind the GPF issue (kept).
 */
void scale_matrix(s16 *m, const u32 *scale)
{
	u32 c0_r0, c0_r1, c0_r2, c1_r0, c1_r1, c1_r2;

	setCopReg(2, GTE_IR0, scale[0]);
	setCopReg(2, GTE_IR1, m[0]);
	setCopReg(2, GTE_IR2, m[3]);
	setCopReg(2, GTE_IR3, m[6]);
	copFunction(2, GTE_GPF_SF1);
	setCopReg(2, GTE_IR0, scale[1]);
	setCopReg(2, GTE_IR1, m[1]);
	setCopReg(2, GTE_IR2, m[4]);
	setCopReg(2, GTE_IR3, m[7]);
	c0_r0 = getCopReg(2, GTE_MAC1);
	c0_r1 = getCopReg(2, GTE_MAC2);
	c0_r2 = getCopReg(2, GTE_MAC3);
	copFunction(2, GTE_GPF_SF1);
	setCopReg(2, GTE_IR0, scale[2]);
	setCopReg(2, GTE_IR1, m[2]);
	setCopReg(2, GTE_IR2, m[5]);
	setCopReg(2, GTE_IR3, m[8]);
	c1_r0 = getCopReg(2, GTE_MAC1);
	c1_r1 = getCopReg(2, GTE_MAC2);
	c1_r2 = getCopReg(2, GTE_MAC3);
	copFunction(2, GTE_GPF_SF1);
	m[0] = (s16)c0_r0;
	m[3] = (s16)c0_r1;
	m[6] = (s16)c0_r2;
	m[1] = (s16)c1_r0;
	m[4] = (s16)c1_r1;
	m[7] = (s16)c1_r2;
	m[2] = (s16)getCopReg(2, GTE_MAC1);
	m[5] = (s16)getCopReg(2, GTE_MAC2);
	m[8] = (s16)getCopReg(2, GTE_MAC3);
}

/* 0x8001e278 rot_trans_pers_n - libgte RotTransPersN-style: project n SVECTORs
 * (8 bytes each: x,y,z,pad) with the current GTE matrix.
 *   sxy[i] = packed screen XY (SXY2), sz[i] = depth word.
 * n < 6  : RTPT in groups of 3 via fn_8004b808 (+ReadSXY3/ReadSZ3), the rest one
 *          vertex at a time via rot_trans_pers; those single-vertex depths are
 *          stored as (OT depth << 2).
 * n >= 6 : software-pipelined RTPT, 3 vertices per pass, raw SZ1..SZ3 stored;
 *          a leftover of 1 uses RTPS, a leftover of 2 runs RTPT with V2 = V0
 *          and keeps only the first two results.
 * ODD: for n < 6 the group loop is a do/while with an UNSIGNED
 * compare against n-2, so n == 0 and n == 1 still run one 3-vertex group
 * (n == 2 skips it).  The n >= 6 pre-loads read up to 3 vertices past the end
 * of the array (harmless reads).
 */
void rot_trans_pers_n(s16 *v, u32 *sxy, u32 *sz, u32 n)
{
	if (n < 6) {
		u32 done = 0;
		u8 p_unused[4];
		s32 flag_unused;

		if (n != 2) {
			u32 groups_end = n - 2; /* unsigned: wraps for n < 2 */
			do {
				fn_8004b808(v, v + 4, v + 8);
				v += 12;
				sxy += 3;
				sz += 3;
				fn_8004b330(sxy - 3, sxy - 2, sxy - 1);
				fn_8004b310(sz - 3, sz - 2, sz - 1);
				done += 3;
			} while (done < groups_end);
		}
		for (; done < n; done++) {
			*sz = (u32)rot_trans_pers(v, sxy, p_unused, &flag_unused) << 2;
			v += 4;
			sxy += 1;
			sz += 1;
		}
		return;
	}

	{
		s32 left;
		const u32 *vw = (const u32 *)v;

		/* prime V0..V2 */
		setCopReg(2, GTE_VXY0, vw[0]);
		setCopReg(2, GTE_VZ0,  vw[1]);
		setCopReg(2, GTE_VXY1, vw[2]);
		setCopReg(2, GTE_VZ1,  vw[3]);
		setCopReg(2, GTE_VXY2, vw[4]);
		setCopReg(2, GTE_VZ2,  vw[5]);
		left = (s32)n - 2;
		do {
			copFunction(2, GTE_RTPT);
			vw += 6;
			sxy += 3;
			sz += 3;
			left -= 3;
			/* pre-load the next three vertices while the RTPT retires */
			setCopReg(2, GTE_VXY0, vw[0]);
			setCopReg(2, GTE_VZ0,  vw[1]);
			setCopReg(2, GTE_VXY1, vw[2]);
			setCopReg(2, GTE_VZ1,  vw[3]);
			setCopReg(2, GTE_VXY2, vw[4]);
			setCopReg(2, GTE_VZ2,  vw[5]);
			sxy[-3] = getCopReg(2, GTE_SXY0);
			sxy[-2] = getCopReg(2, GTE_SXY1);
			sxy[-1] = getCopReg(2, GTE_SXY2);
			sz[-3]  = getCopReg(2, GTE_SZ1);
			sz[-2]  = getCopReg(2, GTE_SZ2);
			sz[-1]  = getCopReg(2, GTE_SZ3);
		} while (left > 0);

		left += 2;
		if (left == 0)
			return;
		if (left - 1 == 0) {
			/* one vertex left (already loaded as V0) */
			copFunction(2, GTE_RTPS);
			sxy[0] = getCopReg(2, GTE_SXY2);
			sz[0]  = getCopReg(2, GTE_SZ3);
		} else {
			/* two left: V2 := V0 so the RTPT has a valid third vertex */
			u32 v0xy = getCopReg(2, GTE_VXY0);
			u32 v0z  = getCopReg(2, GTE_VZ0);
			setCopReg(2, GTE_VXY2, v0xy);
			setCopReg(2, GTE_VZ2,  v0z);
			copFunction(2, GTE_RTPT);
			sxy[0] = getCopReg(2, GTE_SXY0);
			sxy[1] = getCopReg(2, GTE_SXY1);
			sz[0]  = getCopReg(2, GTE_SZ1);
			sz[1]  = getCopReg(2, GTE_SZ2);
		}
	}
}

/* 0x8001e454 bpe_decode - Philip Gage byte-pair-encoding decoder (.claude/docs/formats/Containers.md "BPE_").
 *
 * src : the "BPE_" container.  Header: +0 magic, +4 total file size, BIG-ENDIAN
 *       u32 (end of data = src + that), +8 first block.
 * dst : output.  Returns the end of the output; *src_end = input read pointer
 *       at exit.
 * Working tables live in the scratchpad: left[256] at 0x1f800008,
 * right[256] at 0x1f800108, the expansion stack at 0x1f800208 growing upward.
 * The routine also saves/restores the callee-saved s0/s1 at 0x1f800000/4
 * because it uses them as scratch (compiler artefact, no behavioural role).
 *
 * Per block:
 *   1. left[i] = i (right[] is NOT reset between blocks).
 *   2. pair table: i = 0; loop { c = *p++; if (c > 127) { i += c - 127; c = 0;
 *      if (i == 256) break; } for (k = 0..c) { left[i] = *p++; if (left[i] != i)
 *      right[i] = *p++; i++ } until i == 256 }.
 *   3. size = (p[0] << 8) | p[1] (big-endian), p += 2.
 *   4. expand: repeat size times: take a byte from the stack top if the stack
 *      is non-empty, else the next input byte; if left[b] == b emit it, else
 *      push right[b] then left[b] (left on top).
 * Blocks repeat until the input pointer reaches src + total size.
 */
#define BPE_LEFT   ((u8 *)(uintptr_t)0x1f800008u)
#define BPE_RIGHT  ((u8 *)(uintptr_t)0x1f800108u)
#define BPE_STACK  ((u8 *)(uintptr_t)0x1f800208u)

u8 *bpe_decode(const u8 *src, u8 *dst, const u8 **src_end)
{
	const u8 *end = src + (((u32)src[4] << 24) | ((u32)src[5] << 16) | ((u32)src[6] << 8) | src[7]);
	const u8 *p = src + 8;

	while (p < end) {
		u8 *sp = BPE_STACK;
		u32 i = 0, c, size;

		for (u32 k = 0; k < 256; k++)
			BPE_LEFT[k] = (u8)k;

		/* pair table */
		do {
			c = *p++;
			if ((s32)c - 0x7f > 0) {
				i += c - 0x7f;
				if (i == 256)
					break;
				c = 0;
			}
			for (u32 last = i + c;; i++) {
				BPE_LEFT[i] = *p++;
				if (BPE_LEFT[i] != i)
					BPE_RIGHT[i] = *p++;
				if (i == last) {
					i++;
					break;
				}
			}
		} while (i != 256);

		size = ((u32)p[0] << 8) | p[1];
		p += 2;

		for (;;) {
			u8 b;
			if (sp == BPE_STACK) {
				if (size-- == 0)
					break;
				b = *p++;
			} else {
				b = *--sp;
			}
			if (BPE_LEFT[b] == b) {
				*dst++ = b;
			} else {
				sp[0] = BPE_RIGHT[b];
				sp[1] = BPE_LEFT[b];
				sp += 2;
			}
		}
	}
	*src_end = p;
	return dst;
}

/* 0x8001e5f0 cd_load_file_sync - read a whole file from the disc root into dest and wait.
 * Path = "\" + name (the two bytes at 0x80010208, then BIOS strcat).  CdReadFile
 * is retried until the sync status is 0; the sync result is polled while > 0.
 * ODD: if CdReadFile returns 0 the `sync` value tested next is the
 * caller's s1 register (never set here), i.e. effectively undefined; it is
 * modelled as 0 (= return 0, no retry) below.  Returns the CdReadFile result.
 */
s32 cd_load_file_sync(const char *name, void *dest)
{
	char path[0x50];
	u8 result[8];
	s32 started, sync = 0;

	path[0] = (char)MEM8(STR_BACKSLASH);
	path[1] = (char)MEM8(STR_BACKSLASH + 1);
	fn_80050240(path + 2, 0, 0x4e);
	fn_800501e0(path, name);
	do {
		started = fn_80048e80(path, dest, 0);
		if (started != 0) {
			do {
				sync = fn_80048c9c(1, result);
			} while (sync > 0);
		}
	} while (sync != 0);
	return started;
}

/* 0x8001e694 cd_load_file_start - same path building; retry CdReadFile until it is accepted. No sync wait. */
void cd_load_file_start(const char *name, void *dest)
{
	char path[0x50];

	path[0] = '\\';
	path[1] = 0;
	fn_80050240(path + 2, 0, 0x4e);
	fn_800501e0(path, name);
	while (fn_80048e80(path, dest, 0) == 0)
		;
}

/* 0x8001e70c cd_read_poll - one CdReadSync(1) poll, result ignored. */
void cd_read_poll(void)
{
	u8 result[8];

	fn_80048c9c(1, result);
}

/* 0x8001e730 cd_seek_file - CdSearchFile(name) then CdControl(0x15 = CdlSeekL, &file.pos). */
void cd_seek_file(const char *name)
{
	u8 cdl_file[24]; /* CdlFILE: pos[4], size, name[16] */
	u8 result[8];

	if (fn_80047a90(cdl_file, name) != 0)
		fn_80045d4c(0x15, cdl_file, result);
}

/* 0x8001e768 overlay_install - copy a code blob into place and flush the I-cache.
 * blob: +0 u32 (not read here), +4 u32 copy_size, +8 u32 zero_size, +0xc payload.
 * Copies payload to dest, zeroes zero_size bytes after it (BSS), then
 * fn_8004ce2c(0) and EnterCriticalSection / FlushCache / ExitCriticalSection.
 */
void overlay_install(const u8 *blob, u8 *dest)
{
	u32 copy_size = *(const u32 *)(blob + 4);
	u32 zero_size = *(const u32 *)(blob + 8);
	u8 *p;

	memcpy_words((u32 *)dest, (const u32 *)(blob + 0xc), copy_size);
	p = dest + copy_size;
	for (u32 i = 0; i < zero_size; i++)
		*p++ = 0;
	fn_8004ce2c(0);
	fn_80050c60();
	fn_80050b90();
	fn_80050c70();
}

/* 0x8001e7f4 is_dfs - first u32 == "DFS_" (0x5f534644 little-endian) */
bool is_dfs(const u32 *header)
{
	return *header == 0x5f534644u;
}

/* 0x8001e80c is_dbi - first u32 == "DBI_" (0x5f494244 little-endian) */
bool is_dbi(const u32 *header)
{
	return *header == 0x5f494244u;
}

/* 0x8001e824 is_bpe - first u32 == "BPE_" (0x5f455042 little-endian).
 * Not recognised as a function by the decompiler listing; 6 instructions,
 * Read from the bytes (.claude/docs/formats/Containers.md). */
bool is_bpe(const u32 *header)
{
	return *header == 0x5f455042u;
}

/* 0x8001e83c archive_subentry - DFS/DBI directory lookup.
 * Directory entry i (8 bytes at base + 8 + 8*i): {offset, size}.  Returns the
 * size and stores base + offset in *data. */
u32 archive_subentry(const u8 *base, s32 index, const u8 **data)
{
	const u32 *entry = (const u32 *)(base + (u32)index * 8u);

	*data = base + entry[2]; /* +8: offset of entry `index` */
	return entry[3];         /* +0xc: size of entry `index` */
}

/* 0x8001e860 text_system_init - bring up the debug/UI text system and load its font.
 * buf/size: the primitive buffer (two halves, one per frame buffer; see
 * b_8001be08_text.c).  Sets font 0 / palette 0, the four glyph-table
 * pointers, clears all 30 text rows, initialises the two 3-entry ordering
 * tables, loads dfs1\ascifont.dfs (retried until the buffer starts with
 * "DFS_"), uploads the font TIM and registers the four font faces. */
#define TEXT_FONT      MEM8(0x80068458u)
#define TEXT_PALETTE   MEM8(0x8006845au)
#define TEXT_GLYPHS_0      MEM32(0x80067510u)
#define TEXT_GLYPHS_1      MEM32(0x80067514u)
#define TEXT_GLYPHS_2      MEM32(0x80067518u)
#define TEXT_GLYPHS_3      MEM32(0x8006751cu)
#define TEXT_PRIM_BUF0     MEM32(0x80068428u)
#define TEXT_PRIM_BUF1     MEM32(0x8006842cu)
#define TEXT_PRIM_BUF_SIZE MEM32(0x8006845cu)
#define TEXT_COLOR_WORD    MEM32(0x80067520u)
#define TEXT_OT_0          0x80068460u
#define TEXT_OT_1          0x8006846cu

void text_system_init(u32 buf, u32 size)
{
	TEXT_PALETTE = 0;
	TEXT_FONT = 0;
	TEXT_GLYPHS_0 = 0x80054558u;
	TEXT_GLYPHS_1 = 0x8005473cu;
	TEXT_GLYPHS_2 = 0x80054920u;
	TEXT_GLYPHS_3 = 0x80054b04u;
	text_clear_all();
	TEXT_PRIM_BUF1 = buf + (size >> 1);
	TEXT_PRIM_BUF0 = buf;
	TEXT_PRIM_BUF_SIZE = size;
	fn_8004d250((void *)(uintptr_t)TEXT_OT_0, 3);
	fn_8004d250((void *)(uintptr_t)TEXT_OT_1, 3);
	do {
		cd_load_file_sync("dfs1\\ascifont.dfs", (void *)(uintptr_t)ASCIFONT_BUF);
	} while (!is_dfs((const u32 *)(uintptr_t)ASCIFONT_BUF));
	fn_80038798((const void *)(uintptr_t)0x800544f8u, (void *)(uintptr_t)ASCIFONT_BUF, 0);
	text_font_setup(0, 0x380, 0x28, 0x380, 0xf0);
	text_font_setup(1, 0x380, 0x00, 0x380, 0xf1);
	text_font_setup(2, 0x390, 0x28, 0x380, 0xf4);
	text_font_setup(3, 0x392, 0x50, 0x380, 0xfc);
	TEXT_COLOR_WORD = 0x7f7f7fu;
}
