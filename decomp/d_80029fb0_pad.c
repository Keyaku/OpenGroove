/*
 * d_80029fb0_pad.c - pad sampling, input-history ring and the move-sequence
 * matcher (EXE 0x80029fb0-0x8002a20c).
 *
 * Data flow, once per vblank (frame-tick callback 0x8001dda8):
 *
 *   BIOS pad receive buffers (0x800687f8, 0x22 bytes per port)
 *     -> pad_sample()        0x80029fb0  inverts to a pressed mask, edge-detects,
 *                                        writes the 2-port "live template"
 *     -> pad_history_push()  0x8002a060  copies the template into the 150-entry
 *                                        per-port history ring
 *     -> pad_match_moves()   0x8002a118  searches the ring for a move's step list
 *
 * All addresses below are EXE virtual addresses read from the lui/addiu
 * immediates of the code (see .claude/docs/decomp/d_80029fb0.md).
 */
#include "types.h"

/* ------------------------------------------------------------------ globals */

/* Raw SIO pad receive buffer, one 0x22-byte record per port.
 * [0] = status (0xff = no pad), [1] = pad type (0x41 = digital),
 * [2] = first button byte  (SELECT L3 R3 START UP RIGHT DOWN LEFT, active low),
 * [3] = second button byte (L2 R2 L1 R1 TRIANGLE CIRCLE CROSS SQUARE, active low).
 * (disasm 0x80029fb0). */
#define PAD_RAW_RECORD_SIZE	0x22
#define PAD_PORT_COUNT		2
#define PAD_RAW_BASE		0x800687f8u
#define PAD_RAW_BUF(port, i)	MEM8(PAD_RAW_BASE + (port) * PAD_RAW_RECORD_SIZE + (i))

/* s16[2]: status | type<<8 of each port, kept for other code. */
#define PAD_ID_WORD(port)	MEM16(0x800691a8u + (port) * 2)

/* History ring cursor (index of the newest entry) and the ring base.
 * Player 0's ring is at 0x80068840, player 1's at +0x4b0. */
#define PAD_HISTORY_HEAD		MEMS32(0x800691a0u)
#define PAD_RING_BASE		0x80068840u
#define PAD_RING_PLAYER_STRIDE	0x4b0u
#define PAD_RING_LEN		150	/* 0x96 entries */

/* The live template the sampler fills: 8 bytes per port, see PadSample. */
#define PAD_TEMPLATE_BASE	0x800691b0u

/* High nibble of byte 0x800691a4 selects which direction category of the
 * move list is searched (inferred: written by overlay/turn code). */
#define PAD_DIR_NIBBLE_BYTE	MEM8(0x800691a4u)

/* u8[10]: bitmask per move-list slot, tested against the direction nibble.
 * Static data in the EXE image (shape read from the image). */
#define PAD_SLOT_MASK(i)	MEM8(0x80055024u + (i))
#define PAD_SLOT_COUNT		10

/* ------------------------------------------------------------------- types */

/* One port's record in the live template written by pad_sample(). */
typedef struct {
	u16 held;	/* +0 pressed mask (inverted raw word) */
	u16 rise;	/* +2 buttons newly pressed this frame */
	u16 fall;	/* +4 buttons newly released this frame */
	u16 prev;	/* +6 copy of the previous frame's held mask */
} PadSample;

/* One entry of a port's history ring (8 bytes; +6 unused here). */
typedef struct {
	u16 held;	/* +0 */
	u16 rise;	/* +2 */
	u16 fall;	/* +4 */
	u16 pad;	/* +6 */
} PadHistEntry;

/*
 * Pressed-mask bit layout produced by pad_sample(): word = ~((byte2 << 8) | byte3).
 *
 *   0x0100 SELECT  0x0800 START   0x1000 UP   0x2000 RIGHT  0x4000 DOWN  0x8000 LEFT
 *   0x0001 L2  0x0002 R2  0x0004 L1  0x0008 R1
 *   0x0010 TRIANGLE  0x0020 CIRCLE  0x0040 CROSS  0x0080 SQUARE
 *
 * (from the instruction sequence; the UI code at 0x8002cbc4 uses CROSS
 * to confirm and LEFT/RIGHT to move the YES/NO cursor, which is coherent with it.)
 */
#define PAD_BTN_FACE_MASK	0x00f0u	/* triangle/circle/cross/square */
#define PAD_BTN_DPAD_MASK	0xf000u

/* --------------------------------------------------------------- functions */

/*
 * 0x80029fb0 pad_sample - read both ports' raw pad bytes into the live template.
 *
 * out[port] = { held, rise, fall, prev }.  A port that reports "no pad" (byte0 ==
 * 0xff) or a non-digital type (byte1 != 0x41) has its button bytes forced to 0xff
 * in the raw buffer, i.e. reads as nothing pressed.
 */
void pad_sample(PadSample *out)
{
	int port;

	for (port = 0; port < PAD_PORT_COUNT; port++) {
		u8 status = PAD_RAW_BUF(port, 0);
		u8 type = PAD_RAW_BUF(port, 1);
		u16 held, prev, changed;

		PAD_ID_WORD(port) = (u16)(status + (u16)type * 0x100);

		if (status == 0xff || type != 0x41) {
			PAD_RAW_BUF(port, 2) = 0xff;
			PAD_RAW_BUF(port, 3) = 0xff;
		}

		/* active-low -> pressed mask */
		held = (u16)~((PAD_RAW_BUF(port, 2) << 8) | PAD_RAW_BUF(port, 3));
		prev = out[port].prev;
		out[port].held = held;
		out[port].prev = held;
		changed = held ^ prev;
		out[port].rise = held & changed;
		out[port].fall = prev & changed;
	}
}

/*
 * 0x8002a060 pad_history_push - append the live template to both ports' rings.
 *
 * The cursor is incremented first and wraps to 0 at PAD_RING_LEN, so it always
 * indexes the newest entry.  Only held/rise/fall are copied.
 */
void pad_history_push(void)
{
	const PadSample *tmpl = (const PadSample *)(uintptr_t)PAD_TEMPLATE_BASE;
	PadHistEntry *ring0 = (PadHistEntry *)(uintptr_t)PAD_RING_BASE;
	PadHistEntry *ring1 = (PadHistEntry *)(uintptr_t)(PAD_RING_BASE + PAD_RING_PLAYER_STRIDE);
	s32 cur;

	PAD_HISTORY_HEAD = PAD_HISTORY_HEAD + 1;
	if (PAD_HISTORY_HEAD >= PAD_RING_LEN)
		PAD_HISTORY_HEAD = 0;
	cur = PAD_HISTORY_HEAD;

	ring0[cur].rise = tmpl[0].rise;
	ring0[cur].held = tmpl[0].held;
	ring0[cur].fall = tmpl[0].fall;
	ring1[cur].rise = tmpl[1].rise;
	ring1[cur].held = tmpl[1].held;
	ring1[cur].fall = tmpl[1].fall;
}

/*
 * 0x8002a20c pad_match_sequence - does a step list occur in the last `frames`
 * entries of a history ring?
 *
 * `seq` points at a step record: byte 0 is skipped (header, role unknown), then
 * step bytes, terminated by 0xff.  Each step byte has the d-pad nibble in bits
 * 7-4 (0x10 up, 0x20 right, 0x40 down, 0x80 left, in the pressed-mask layout) and
 * the face-button nibble in bits 3-0 (0x1 triangle, 0x2 circle, 0x4 cross, 0x8 square).
 *
 * The window starts `frames` entries back from the cursor (inclusive of the
 * newest entry) and walks forward with wrap at PAD_RING_LEN.  For each entry:
 *   1. if any d-pad bit changed (rise|fall, word bits 15-12) and the held d-pad
 *      nibble (held >> 8 & 0xf0) equals the current step byte, advance; if the
 *      next byte is 0xff -> match;
 *   2. then, with the possibly-advanced step pointer, if any face bit changed
 *      (word bits 7-4) and the held face nibble (held >> 4 & 0xf) equals the
 *      current step byte, advance; match on 0xff.
 * Quirk (preserved): step 2 uses the pointer already advanced by step 1, so one
 * frame can consume two step bytes.  A non-matching frame does not reset
 * progress, so the steps only need to occur in order, not consecutively.
 *
 * Returns 0 on match, -1 otherwise.
 */
s32 pad_match_sequence(const PadHistEntry *ring, const u8 *seq, s32 frames)
{
	s32 idx = (PAD_HISTORY_HEAD + 1) - frames;
	s32 n;

	seq++;	/* skip header byte */
	if (idx < 0)
		idx += PAD_RING_LEN;

	for (n = 0; n < frames; n++) {
		const PadHistEntry *e = &ring[idx];
		u32 dpad_held = (e->held >> 8) & 0xf0;
		u32 face_held = (e->held >> 4) & 0xf;

		if ((((e->fall | e->rise) >> 8) & 0xf0) != 0 && dpad_held == *seq) {
			seq++;
			if (*seq == 0xff)
				return 0;
		}
		if ((((e->fall | e->rise) >> 4) & 0xf) != 0 && face_held == *seq) {
			seq++;
			if (*seq == 0xff)
				return 0;
		}

		idx++;
		if (idx >= PAD_RING_LEN)
			idx = 0;
	}
	return -1;
}

/*
 * 0x8002a118 pad_matcher - find the move whose step
 * list matches the recent input.
 *
 * `move_lists` is an array of PAD_SLOT_COUNT pointers, one per direction
 * category; a pointer of 0xffffffff means "no list".  Each list is an array of
 * 8-byte records { u32 step_record_ptr; s32 move_id } ending with a record whose
 * step_record_ptr is 0.  A list is searched only when
 * (PAD_DIR_NIBBLE_BYTE >> 4) & PAD_SLOT_MASK(slot) is non-zero.
 *
 * Returns the id of the first move whose steps match, or -1.
 */
typedef struct {
	const u8 *steps;	/* +0 step record (see pad_match_sequence) */
	s32 move_id;		/* +4 */
} MoveRecord;

s32 pad_matcher(const PadHistEntry *ring, MoveRecord *const *move_lists, s32 frames)
{
	u8 dir_nibble = PAD_DIR_NIBBLE_BYTE >> 4;
	int slot;

	for (slot = 0; slot < PAD_SLOT_COUNT; slot++) {
		const MoveRecord *rec;

		if ((dir_nibble & PAD_SLOT_MASK(slot)) == 0)
			continue;
		rec = move_lists[slot];
		if (rec == (const MoveRecord *)(uintptr_t)0xffffffffu)
			continue;
		for (; rec->steps != 0; rec++) {
			if (pad_match_sequence(ring, rec->steps, frames) >= 0)
				return rec->move_id;
		}
	}
	return -1;
}
