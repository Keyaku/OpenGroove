/*
 * c_80022958_sys.c - the hardware timer 2 service (0x80029dd4-0x80029e98) and
 * the pad system initialisation (0x80029eb4).
 *
 * Timer: root counter 2 (event descriptor 0xf2000002, PsyQ RCntCNT2) is
 * programmed to count to 0xffff in interrupt mode; each wrap runs
 * rcnt2_overflow_handler, which bumps a high word, so rcnt2_read() returns a
 * 32-bit free-running count: (overflows << 16) + counter.  Its sole reader is
 * the timer callback registered by the boot code (b_8001be08_boot.c:
 * timer_sample = rcnt2_read()).
 */
#include "c_80022958.h"

/* BIOS / libapi wrappers in the i-range (names from the PsyQ API they implement) */
extern void EnterCriticalSection(void);						/* 0x80050c60 (syscall 1) */
extern void ExitCriticalSection(void);						/* 0x80050c70 (syscall 2) */
extern u32  OpenEvent(u32 desc, u32 spec, u32 mode, void (*handler)(void));	/* 0x80050bf0 (B0:08) */
extern s32  EnableEvent(u32 event);						/* 0x80050c20 (B0:0c) */
extern s32  SetRCnt(u32 spec, u16 target, u32 mode);				/* 0x80050d00 */
extern s32  StartRCnt(u32 spec);						/* 0x80050dd4 */
extern s32  StopRCnt(u32 spec);							/* 0x80050e38 */
extern s32  GetRCnt(u32 spec);							/* 0x80050d9c */
extern void InitPAD(void *buf0, s32 len0, void *buf1, s32 len1);		/* 0x80050f1c */
extern s32  StartPAD(void);							/* 0x80050fac */

#define RCNT2_EVENT         0xf2000002u	/* RCntCNT2 */
#define EVSP_INT            2u		/* EvSpINT */
#define EVMD_INTR           0x1000u	/* EvMdINTR / RCntMdINTR */
#define rcnt2_overflows     MEMS32(0x800687e0)	/* number of 0xffff wraps since rcnt2_start */

/* 0x80029e98 - root counter 2 interrupt handler: one more 16-bit wrap. */
void rcnt2_overflow_handler(void)
{
	rcnt2_overflows = rcnt2_overflows + 1;
}

/* 0x80029dd4 - open/enable the counter-2 event with the overflow handler and start counting to 0xffff. */
void rcnt2_start(void)
{
	u32 ev;

	EnterCriticalSection();
	ev = OpenEvent(RCNT2_EVENT, EVSP_INT, EVMD_INTR, rcnt2_overflow_handler);
	EnableEvent(ev);
	ExitCriticalSection();
	SetRCnt(RCNT2_EVENT, 0xffff, EVMD_INTR);
	StartRCnt(RCNT2_EVENT);
}

/* 0x80029e40 - stop the counter and clear the overflow count. */
void rcnt2_stop(void)
{
	StopRCnt(RCNT2_EVENT);
	rcnt2_overflows = 0;
}

/* 0x80029e68 - 32-bit timer value: (overflows << 16) + counter 2. */
s32 rcnt2_read(void)
{
	s32 low = GetRCnt(RCNT2_EVENT);

	return rcnt2_overflows * 0x10000 + low;
}

/* ------------------------------------------------------------------------ */
/* 0x80029eb4 pad_system_init                                                */
/* ------------------------------------------------------------------------ */

#define PAD_HISTORY_HEAD     MEMS32(0x800691a0)	/* ring index of the newest history entry */
#define PAD_RING_BASE       0x80068840u		/* 2 players x 0x96 entries x 8 bytes, player stride 0x4b0 */
#define PAD_RAW_BASE        0x800687f8u		/* 2 raw SIO receive buffers, 0x22 bytes each */
#define PAD_TEMPLATE_BASE   0x800691b0u		/* 2 x 8-byte live templates */

/*
 * 0x80029eb4 - clear the pad history rings, the raw SIO buffers and the live
 * templates, then register the two receive buffers with the pad library
 * (InitPAD, StartPAD).  d_80029fb0_pad.c describes the buffers' contents.
 */
void pad_system_init(void)
{
	s32 p, i;

	PAD_HISTORY_HEAD = 0;
	for (p = 0; p < 2; p++) {
		for (i = 0; i < 0x96; i++) {
			u32 e = PAD_RING_BASE + (u32)p * 0x4b0u + (u32)i * 8u;

			MEM16(e + 2) = 0;
			MEM16(e + 0) = 0;
			MEM16(e + 4) = 0;
			MEM16(e + 6) = 0;
		}
	}
	for (p = 0; p < 2; p++)
		for (i = 0; i < 0x22; i++)
			MEM8(PAD_RAW_BASE + (u32)p * 0x22u + (u32)i) = 0;
	for (p = 0; p < 2; p++) {
		u32 t = PAD_TEMPLATE_BASE + (u32)p * 8u;

		MEM16(t + 0) = 0;
		MEM16(t + 2) = 0;
		MEM16(t + 4) = 0;
		MEM16(t + 6) = 0;
	}
	InitPAD((void *)(uintptr_t)PAD_RAW_BASE, 0x22, (void *)(uintptr_t)(PAD_RAW_BASE + 0x22), 0x22);
	StartPAD();
}
