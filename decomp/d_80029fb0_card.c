#ifndef BUST_NTSC_U
/*
 * d_80029fb0_card.c - memory card layer and the load/save dialogs
 * (EXE 0x8002aea4-0x8002cd5c).
 *
 * Layers, bottom up:
 *
 *   BIOS/libcard thunks        (outside this range; declared extern below)
 *   event helpers              card_wait_sw/hw, card_clear_sw/hw      0x8002aea4-0x8002b02c
 *   card operations            probe, format, file_exists,
 *                              save_block, load_block                 0x8002b084-0x8002b7c4
 *   4x retry wrappers          0x8002b76c, 0x8002b7c4, 0x8002b818, 0x8002b86c
 *   module init                0x8002b8c0
 *   dialogs (state machines)   card_load_ui 0x8002ba80, card_save_ui 0x8002c1f8
 *   dialog widgets             ui_select_default 0x8002cbb4, ui_yes_no 0x8002cbc4,
 *                              ui_draw_frame 0x8002cd5c
 *
 * The card file path is "bu00:BESCES-01313" (static string at 0x80055030); byte [2]
 * is patched to the port digit by card_set_port().
 *
 * Card routines (disasm; .claude/docs/mechanics/Options.md describes the options):
 *  - 0x8002b23c WRITES the block (create if missing, write 0x200 bytes, read back and
 *    compare); 0x8002b5f0 READS it.  The "load/save wrappers" 0x8002b818/0x8002b86c are
 *    therefore save (b818 -> b23c) and load (b86c -> b5f0).
 *  - 0x8002b15c formats the card (BIOS format("bu00:")) then re-loads the card;
 *    0x8002b1e8 is a file-exists test (open for read + close), not a directory listing.
 *  - 0x8002b084's return values: 0 ok, 1 new/unformatted card, 2 no card (timeout),
 *    -1 error.  There is no "3".
 *  - The EXE-side payload at 0x80051c04 persists 0x2a bytes, including five game
 *    settings at +0x22..+0x29 (see CardPayload).
 */
#else
/*
 * d_80029fb0_card.c - memory card layer and the load/save dialogs
 * (EXE 0x8002aea4-0x8002cd5c).
 *
 * Layers, bottom up:
 *
 *   BIOS/libcard thunks        (outside this range; declared extern below)
 *   event helpers              card_wait_sw/hw, card_clear_sw/hw      0x8002aea4-0x8002b02c
 *   card operations            probe, format, file_exists,
 *                              save_block, load_block                 0x8002b084-0x8002b7c4
 *   4x retry wrappers          0x8002b76c, 0x8002b7c4, 0x8002b818, 0x8002b86c
 *   module init                0x8002b8c0
 *   dialogs (state machines)   card_load_ui 0x8002ba80, card_save_ui 0x8002c1f8
 *   dialog widgets             ui_select_default 0x8002cbb4, ui_yes_no 0x8002cbc4,
 *                              ui_draw_frame 0x8002cd5c
 *
 * The card file path is "bu00:BESCES-01313" (static string at 0x80055030); byte [2]
 * is patched to the port digit by card_set_port().
 *
 * Card routines (disasm; .claude/docs/mechanics/Options.md describes the options):
 *  - 0x8002b23c WRITES the block (create if missing, write 0x300 bytes, read back and
 *    compare; NTSC: PAL 0x200 bytes); 0x8002b5f0 READS it.  The "load/save wrappers" 0x8002b818/0x8002b86c are
 *    therefore save (b818 -> b23c) and load (b86c -> b5f0).
 *  - 0x8002b15c formats the card (BIOS format("bu00:")) then re-loads the card;
 *    0x8002b1e8 is a file-exists test (open for read + close), not a directory listing.
 *  - 0x8002b084's return values: 0 ok, 1 new/unformatted card, 2 no card (timeout),
 *    -1 error.  There is no "3".
 *  - The EXE-side payload at 0x80051c04 persists 0x2a bytes, including five game
 *    settings at +0x22..+0x29 (see CardPayload).
 */
#endif
#include "types.h"

/* ------------------------------------------------------------------ BIOS API */

/* B-table (0xb0) thunks at 0x80050bf0..0x80050cd0, one `li t1,N; jr t2` stub each. */
extern s32 OpenEvent(u32 cls, u32 spec, u32 mode, void *handler);	/* 0x80050bf0 B(08) */
extern s32 TestEvent(s32 ev);						/* 0x80050c10 B(0b) */
extern s32 EnableEvent(s32 ev);						/* 0x80050c20 B(0c) */
extern s32 bios_open(const char *name, u32 flags);			/* 0x80050c80 B(32) */
extern s32 bios_lseek(s32 fd, s32 off, s32 whence);			/* 0x80050c90 B(33) */
extern s32 bios_read(s32 fd, void *buf, s32 n);				/* 0x80050ca0 B(34) */
extern s32 bios_write(s32 fd, const void *buf, s32 n);			/* 0x80050cb0 B(35) */
extern s32 bios_close(s32 fd);						/* 0x80050cc0 B(36) */
extern s32 bios_format(const char *dev);				/* 0x80050cd0 B(41) */

/* libcard thunks. */
extern void card_info(s32 chan);	/* 0x8004fde0 A(ab) _card_info, chan = port << 4 */
extern void card_load(s32 chan);	/* 0x8004fdf0 A(ac) _card_load */
extern void card_clear(s32 chan);	/* 0x8004fe00       _card_clear (wrapper) */
extern void card_bu_init(void);		/* 0x8004fdd0 A(70) _bu_init */
extern void card_init(s32 pad_enable);	/* 0x8004fe60       InitCARD */
extern void card_start(void);		/* 0x8004fecc       StartCARD */

#define BIOS_FREAD	0x0001u
#define BIOS_FWRITE	0x0002u
#define BIOS_FCREAT	0x0200u
#define BIOS_BLOCKS(n)	((u32)(n) << 16)	/* create size in 8 KB blocks */

/* Event class / spec / mode (libcard). */
#define EVC_SW_CARD	0xf4000001u
#define EVC_HW_CARD	0xf0000011u
#define EVS_IOE		0x0004u	/* operation finished */
#define EVS_ERROR	0x8000u
#define EVS_TIMEOUT	0x0100u
#define EVS_NEWCARD	0x2000u
#define EVMD_NOINTR	0x2000u

/* ------------------------------------------------------------------ globals */

/* 8 event handles: sw events then hw events, each in the order IOE, ERROR, TIMEOUT, NEWCARD. */
#define CARD_SW_EVENT(i)	MEMS32(0x80069390u + (i) * 4)
#define CARD_HW_EVENT(i)	MEMS32(0x800693a0u + (i) * 4)

enum { CARD_EV_IOE = 0, CARD_EV_ERROR = 1, CARD_EV_TIMEOUT = 2, CARD_EV_NEWCARD = 3 };

#ifndef BUST_NTSC_U
/* "bu00:BESCES-01313": [2] = port digit. */
#else
/* "bu00:BASCUS-94263" (NTSC; PAL "bu00:BESCES-01313"): [2] = port digit. */
#endif
#define CARD_PATH		((char *)(uintptr_t)0x80055030u)
#ifndef BUST_NTSC_U
/* Header template for the 0x200-byte card block: first 0x100 bytes of the block.
 * Byte +3 is the block count used when creating the file. */
#else
/* Header template for the 0x300-byte card block (NTSC; PAL 0x200): its first 0x200 bytes, the
 * 0x80-byte save header (icon flag 0x13 = three icon frames) and three 0x80-byte 4 bpp icon
 * frames (NTSC; PAL 0x100 bytes: flag 0x11, one frame; the NTSC template holds PAL's frame as
 * its second).  Byte +3 is the block count used when creating the file. */
#endif
#define CARD_HEADER_TEMPLATE	((const u8 *)(uintptr_t)0x80055044u)
#ifndef BUST_NTSC_U
#define CARD_HEADER_SIZE	0x100
#define CARD_BLOCK_SIZE	0x200
#else
#define CARD_HEADER_SIZE	0x200	/* NTSC: PAL 0x100 (0x8002b1c4 `addiu a0, v0, 0x200`) */
#define CARD_PAYLOAD_OFF	0x200	/* NTSC: PAL 0x100; offset of payload copy A */
#define CARD_BLOCK_SIZE	0x300	/* NTSC: PAL 0x200 */
#endif
#define CARD_COPY_SIZE		0x80	/* one payload copy incl. checksum slot */
#define CARD_CHECK_WORDS	31	/* words XORed; the 32nd holds the XOR */

/*
 * The persisted payload, at 0x80051c04.  Only the first 0x2a bytes are
 * ever copied to/from the card.  Offsets +0x00..+0x21 are owned by other code
 * (signature, master word, per-dancer progress: see Options.md); the settings
 * are written/read by the dialogs below.  +0x22/+0x26/+0x28/+0x29 are inferred to be
 * option-screen values; +0x23 is the mono flag, +0x24 the CD volume (0x8003cb14
 * feeds them to CdMix).
 */
#define PAYLOAD_BASE		0x80051c04u
#define PAYLOAD_COPY_SIZE	0x2a
#define PAYLOAD_U8(off)		MEM8(PAYLOAD_BASE + (off))
#define PAYLOAD_U16(off)	MEM16(PAYLOAD_BASE + (off))

enum {
	PAYLOAD_SETTING_A = 0x22,	/* u8  <- g_800615d4 (role not known) */
	PAYLOAD_MONO_FLAG = 0x23,	/* u8  <- g_800615cc (1 = mono mix; 0x8003cb14, 0x80043ef0) */
	PAYLOAD_CD_VOLUME = 0x24,	/* u16 <- g_80097a9a (CdMix volume) */
	PAYLOAD_SETTING_B = 0x26,	/* u16 <- g_80077658 */
	PAYLOAD_SETTING_C = 0x28,	/* u8  <- g_80068762 */
	PAYLOAD_SETTING_D = 0x29	/* u8  <- g_80068768 (u32 in RAM, byte on the card) */
};

#define ALT_SONG_FLAG		MEM8(0x800615d4u)
#define MONO_MODE		MEM8(0x800615ccu)
#define CD_VOLUME	MEM8(0x80097a9au)
#define MASTER_SCALE		MEM16(0x80077658u)
#define DIFFICULTY		MEM8(0x80068762u)
#define HUD_PROMPTS_ON		MEM32(0x80068768u)

/* ------------------------------------------------------------------- callees */

extern void sfx_update(void);					/* 0x80034fc8 voice-slot refresh */
extern s32 sfx_play(u32 id, s32 a, s32 b, s32 c);		/* 0x80035204 start a sound effect */
extern void ui_text_clear_all(void);				/* 0x8001e9dc clear the 30 text slots */
extern void ui_text_put(s32 col, s32 slot, const char *s);	/* 0x8001ea68 */
extern void set_cd_volume(u8 vol);				/* 0x8003cb14 CdMix from vol and the mono flag */
extern void sound_mode_mono(void);				/* 0x80043ef0 g_80098c08 = 1 */
extern void sound_mode_stereo(void);				/* 0x80043f00 g_80098c08 = 0 */
extern void SetSprt(void *p);					/* 0x8004fcc0 len 4, code 0x64 */
extern void SetPolyF4(void *p);					/* 0x8004fc40 len 5, code 0x28 */
extern void SetSemiTrans(void *p, s32 on);			/* 0x8004fb60 */
extern void SetDrawMode(void *p, s32 dfe, s32 dtd, u32 tpage);	/* 0x8004fd40 (DR_MODE, code 0xe1) */

/* ------------------------------------------------------------- BIOS event layer */

/*
 * 0x8002aea4 card_wait_sw - busy-poll the four software card events and return the
 * index (CARD_EV_*) of the first one that fired.
 */
u32 card_wait_sw(void)
{
	for (;;) {
		if (TestEvent(CARD_SW_EVENT(CARD_EV_IOE)) == 1)
			return CARD_EV_IOE;
		if (TestEvent(CARD_SW_EVENT(CARD_EV_ERROR)) == 1)
			return CARD_EV_ERROR;
		if (TestEvent(CARD_SW_EVENT(CARD_EV_TIMEOUT)) == 1)
			return CARD_EV_TIMEOUT;
		if (TestEvent(CARD_SW_EVENT(CARD_EV_NEWCARD)) == 1)
			return CARD_EV_NEWCARD;
	}
}

/* 0x8002af3c card_clear_sw - discard any pending software card events (TestEvent resets them). */
void card_clear_sw(void)
{
	TestEvent(CARD_SW_EVENT(0));
	TestEvent(CARD_SW_EVENT(1));
	TestEvent(CARD_SW_EVENT(2));
	TestEvent(CARD_SW_EVENT(3));
}

/* 0x8002af94 card_wait_hw - as card_wait_sw for the hardware card events. */
u32 card_wait_hw(void)
{
	for (;;) {
		if (TestEvent(CARD_HW_EVENT(CARD_EV_IOE)) == 1)
			return CARD_EV_IOE;
		if (TestEvent(CARD_HW_EVENT(CARD_EV_ERROR)) == 1)
			return CARD_EV_ERROR;
		if (TestEvent(CARD_HW_EVENT(CARD_EV_TIMEOUT)) == 1)
			return CARD_EV_TIMEOUT;
		if (TestEvent(CARD_HW_EVENT(CARD_EV_NEWCARD)) == 1)
			return CARD_EV_NEWCARD;
	}
}

/* 0x8002b02c card_clear_hw - discard any pending hardware card events. */
void card_clear_hw(void)
{
	TestEvent(CARD_HW_EVENT(0));
	TestEvent(CARD_HW_EVENT(1));
	TestEvent(CARD_HW_EVENT(2));
	TestEvent(CARD_HW_EVENT(3));
}

/* ------------------------------------------------------------ card operations */

enum {
	CARD_PROBE_OK = 0,
	CARD_PROBE_UNFORMATTED = 1,	/* _card_load reported a new card (inferred meaning) */
	CARD_PROBE_NO_CARD = 2,		/* _card_info timed out */
	CARD_PROBE_ERROR = -1
};

/*
 * 0x8002b130 card_set_port - patch the port digit of the card path.  port 0 -> '0',
 * port 1 -> '1'; any other value forces '0' and fails.  Returns 0 / -1.
 */
s32 card_set_port(s32 port)
{
	if (port == 0) {
		CARD_PATH[2] = '0';
	} else {
		CARD_PATH[2] = '1';
		if (port != 1) {
			CARD_PATH[2] = '0';
			return -1;
		}
	}
	return 0;
}

/*
 * 0x8002b084 card_probe - check the card in `port`: info, optional clear on a swapped
 * card, then load.  Returns a CARD_PROBE_* value.
 */
s32 card_probe(s32 port)
{
	u32 ev;
	s32 chan = port << 4;

	card_clear_sw();
	card_info(chan);
	ev = card_wait_sw();
	if (ev != CARD_EV_ERROR) {
		if (ev == CARD_EV_TIMEOUT)
			return CARD_PROBE_NO_CARD;
		if (ev == CARD_EV_NEWCARD) {
			card_clear_hw();
			card_clear(chan);
			card_wait_hw();
		}
		card_clear_sw();
		card_load(chan);
		ev = card_wait_sw();
		if (ev != CARD_EV_ERROR && ev != CARD_EV_TIMEOUT)
			return ev == CARD_EV_NEWCARD;
	}
	return CARD_PROBE_ERROR;
}

/*
 * 0x8002b15c card_format - format the card in `port` with the BIOS, then re-load it.
 * Returns 0 on success, -1 otherwise.  (Options.md called this "open the save file".)
 */
s32 card_format(s32 port)
{
	char dev[8];
	s32 ev;

	if (card_set_port(port) != 0)
		return -1;
	dev[0] = CARD_PATH[0];	/* "bu00:" */
	dev[1] = CARD_PATH[1];
	dev[2] = CARD_PATH[2];
	dev[3] = CARD_PATH[3];
	dev[4] = CARD_PATH[4];
	dev[5] = '\0';
	if (bios_format(dev) != 1)
		return -1;
	card_clear_sw();
	card_load(port << 4);
	ev = card_wait_sw();
	return ev == CARD_EV_IOE ? 0 : -1;
}

/* 0x8002b1e8 card_file_exists - 0 if the save file can be opened for reading, else -1. */
s32 card_file_exists(s32 port)
{
	s32 fd;

	if (card_set_port(port) != 0)
		return -1;
	fd = bios_open(CARD_PATH, BIOS_FREAD);
	if (fd == -1)
		return -1;
	bios_close(fd);
	return 0;
}

#ifndef BUST_NTSC_U
/*
 * 0x8002b23c card_save_block - write the settings to the card and verify.
 *
 * Block layout (0x200 bytes): [0x000..0x100) header template at 0x80055044;
 * [0x100..0x180) payload copy A (0x2a bytes, rest zero) with the XOR checksum of its first
 * 31 words in word 31 (+0x17c); [0x180..0x200) payload copy B with the same checksum
 * (+0x1fc).  Creates the file (header[3] blocks) when it does not exist.
 *
 * Returns 0 ok, 1 if the file could not be created, -1 on any other failure.
 * (Options.md called this "read the save block"; see the file header.)
 */
#else
/*
 * 0x8002b23c card_save_block - write the settings to the card and verify.
 *
 * Block layout (0x300 bytes): [0x000..0x200) header template at 0x80055044 (header + 3 icon frames);
 * [0x200..0x280) payload copy A (0x2a bytes, rest zero) with the XOR checksum of its first
 * 31 words in word 31 (+0x27c); [0x280..0x300) payload copy B with the same checksum
 * (+0x2fc).  Creates the file (header[3] blocks) when it does not exist.
 *
 * Returns 0 ok, 1 if the file could not be created, -1 on any other failure.
 * (Options.md called this "read the save block"; see the file header.)
 * NTSC: the block is 0x300 bytes (PAL 0x200): the payload copies move from 0x100/0x180 to
 * 0x200/0x280, two 0x300-byte stack buffers (frame 0x628, PAL 0x428).
 */
#endif
s32 card_save_block(s32 port)
{
	u8 buf[CARD_BLOCK_SIZE];
	u8 verify[CARD_BLOCK_SIZE];
	u32 sum, *w;
	s32 fd, n, i;

	if (card_set_port(port) != 0)
		return -1;

	for (i = 0; i < CARD_BLOCK_SIZE; i++)
		buf[i] = 0;
	for (i = 0; i < CARD_HEADER_SIZE; i++)
		buf[i] = CARD_HEADER_TEMPLATE[i];
	for (i = 0; i < PAYLOAD_COPY_SIZE; i++) {
#ifndef BUST_NTSC_U
		buf[CARD_HEADER_SIZE + i] = PAYLOAD_U8(i);
		buf[CARD_HEADER_SIZE + CARD_COPY_SIZE + i] = PAYLOAD_U8(i);
#else
		buf[CARD_PAYLOAD_OFF + i] = PAYLOAD_U8(i);
		buf[CARD_PAYLOAD_OFF + CARD_COPY_SIZE + i] = PAYLOAD_U8(i);
#endif
	}
	sum = 0;
#ifndef BUST_NTSC_U
	w = (u32 *)(buf + CARD_HEADER_SIZE);
#else
	w = (u32 *)(buf + CARD_PAYLOAD_OFF);
#endif
	for (i = 0; i < CARD_CHECK_WORDS; i++)
		sum ^= w[i];
	w[CARD_CHECK_WORDS] = sum;
#ifndef BUST_NTSC_U
	((u32 *)(buf + CARD_HEADER_SIZE + CARD_COPY_SIZE))[CARD_CHECK_WORDS] = sum;
#else
	((u32 *)(buf + CARD_PAYLOAD_OFF + CARD_COPY_SIZE))[CARD_CHECK_WORDS] = sum;
#endif

	if (card_probe(port) != 0)
		return -1;

	if (card_file_exists(port) != 0) {
		fd = bios_open(CARD_PATH, BIOS_BLOCKS(CARD_HEADER_TEMPLATE[3]) | BIOS_FCREAT);
		if (fd == -1)
			return 1;
		bios_close(fd);
	}

	fd = bios_open(CARD_PATH, BIOS_FWRITE);
	if (fd == -1)
		return -1;
	n = bios_write(fd, buf, CARD_BLOCK_SIZE);
	bios_close(fd);
	if (n != CARD_BLOCK_SIZE)
		return -1;

	fd = bios_open(CARD_PATH, BIOS_FREAD);
	if (fd == -1)
		return -1;
	n = bios_read(fd, verify, CARD_BLOCK_SIZE);
	bios_close(fd);
	if (n != CARD_BLOCK_SIZE)
		return -1;
	for (i = 0; i < CARD_BLOCK_SIZE; i++) {
		if (buf[i] != verify[i])
			return -1;
	}
	return 0;
}

/*
 * 0x8002b5a8 card_check_copy - XOR of 31 words must equal the 32nd.  0 ok, -1 bad.
 */
s32 card_check_copy(const u32 *copy)
{
	u32 sum = 0;
	s32 i;

	for (i = 0; i < CARD_CHECK_WORDS; i++)
		sum ^= copy[i];
	return copy[CARD_CHECK_WORDS] == sum ? 0 : -1;
}

#ifndef BUST_NTSC_U
/*
 * 0x8002b5f0 card_load_block - read the two payload copies (file offset 0x100, 0x100
 * bytes), use copy A if its checksum is good else copy B, and copy 0x2a bytes to
 * 0x80051c04.  Returns 0 / -1.  (Options.md called this "write the save block".)
 */
#else
/*
 * 0x8002b5f0 card_load_block - read the two payload copies (file offset 0x200, 0x100
 * bytes), use copy A if its checksum is good else copy B, and copy 0x2a bytes to
 * 0x80051c04.  Returns 0 / -1.  (Options.md called this "write the save block".)
 * NTSC: the seek offset is 0x200 (PAL 0x100); the 0x100-byte read is unchanged.
 */
#endif
s32 card_load_block(s32 port)
{
	u32 copies[0x100 / 4];
	const u32 *use;
	s32 fd, n, i;

	if (card_set_port(port) != 0)
		return -1;
	fd = bios_open(CARD_PATH, BIOS_FREAD);
	if (fd == -1)
		return -1;
#ifndef BUST_NTSC_U
	if (bios_lseek(fd, CARD_HEADER_SIZE, 0) == -1)
#else
	if (bios_lseek(fd, CARD_PAYLOAD_OFF, 0) == -1)
#endif
		return -1;	/* original leaks the descriptor here */
	n = bios_read(fd, copies, 0x100);
	bios_close(fd);
	if (n != 0x100)
		return -1;

	use = &copies[0];
	if (card_check_copy(use) != 0) {
		use = &copies[CARD_COPY_SIZE / 4];
		if (card_check_copy(use) != 0)
			return -1;
	}
	for (i = 0; i < PAYLOAD_COPY_SIZE; i++)
		PAYLOAD_U8(i) = ((const u8 *)use)[i];
	return 0;
}

/* 0x8002b76c card_probe_retry - up to 4 tries while card_probe returns -1. */
s32 card_probe_retry(s32 port)
{
	s32 r = 0, tries;

	for (tries = 1; tries <= 4; tries++) {
		r = card_probe(port);
		if ((u32)r < 3)
			return r;
	}
	return r;
}

/* 0x8002b7c4 card_format_retry - up to 4 tries; 0 on success, else -1. */
s32 card_format_retry(s32 port)
{
	s32 tries;

	for (tries = 1; tries <= 4; tries++) {
		if (card_format(port) == 0)
			return 0;
	}
	return -1;
}

/* 0x8002b818 card_save_retry - up to 4 tries of card_save_block; returns the last result. */
s32 card_save_retry(s32 port)
{
	s32 r = 0, tries;

	for (tries = 1; tries <= 4; tries++) {
		r = card_save_block(port);
		if (r == 0)
			return 0;
	}
	return r;
}

/* 0x8002b86c card_load_retry - up to 4 tries of card_load_block; 0 on success, else -1. */
s32 card_load_retry(s32 port)
{
	s32 tries;

	for (tries = 1; tries <= 4; tries++) {
		if (card_load_block(port) == 0)
			return 0;
	}
	return -1;
}

/*
 * 0x8002b8c0 card_module_init - open and enable the 8 card events, then
 * InitCARD / StartCARD / _bu_init.
 */
void card_module_init(void)
{
	static const u16 specs[4] = { EVS_IOE, EVS_ERROR, EVS_TIMEOUT, EVS_NEWCARD };
	int i;

	for (i = 0; i < 4; i++)
		CARD_SW_EVENT(i) = OpenEvent(EVC_SW_CARD, specs[i], EVMD_NOINTR, 0);
	for (i = 0; i < 4; i++)
		CARD_HW_EVENT(i) = OpenEvent(EVC_HW_CARD, specs[i], EVMD_NOINTR, 0);
	for (i = 0; i < 4; i++)
		EnableEvent(CARD_SW_EVENT(i));
	for (i = 0; i < 4; i++)
		EnableEvent(CARD_HW_EVENT(i));
	card_init(1);
	card_start();
	card_bu_init();
}

/* ---------------------------------------------------------------- dialog state */

/* Dialog state, all s16 unless noted. */
#define DLG_PROBE	MEMS16(0x800693b0u)	/* last card_probe_retry result */
#define DLG_MSG		MEMS16(0x800693b2u)	/* first message id to show, -1 = none */
#define DLG_LINES	MEMS16(0x800693b4u)	/* number of message lines */
#define DLG_COLOUR	MEMS16(0x800693b6u)	/* text colour selector (g_8006845a) */
#define DLG_TIMER	MEMS16(0x800693b8u)	/* frame countdown */
#define MEMS8(a)	(*(volatile s8 *)(uintptr_t)(a))
#define DLG_CHOICE	MEMS8(0x800693bau)	/* 0 / 1 = highlighted option of the two-way prompt */
#define DLG_STATE	MEMS32(0x800674f0u)	/* mode sub-state (shared global, see docs) */
#define DLG_DONE_FLAG	MEM32(0x800674f4u)
#define TEXT_FONT	MEM16(0x80068458u)	/* attr high nibble source (font/size) */
#define TEXT_PALETTE	MEM16(0x8006845au)	/* attr low nibble source */
#define LANGUAGE	MEM8(0x80061498u)	/* 0..4 = E F G I S */
#define ACTIVE_PLAYER	MEM8(0x80068782u)
/* Rising-edge pad word of the active player's processed pad record. */
#define PAD_EDGE(p)	MEM16(0x800687eau + (p) * 8)

#define PADBTN_CROSS	0x0040u
#define PADBTN_RIGHT	0x2000u
#define PADBTN_LEFT	0x8000u

#define SFX_UI_SELECT	0x24u	/* confirm / cancel click */
#define SFX_UI_ACTION	0x25u	/* accepted a prompt */
#define SFX_UI_CURSOR	0x101u	/* YES/NO moved */

/* Message table: strings at ((char ***)0x80055428)[lang][id]; x column byte table at
 * ((u8 **)0x8005543c)[lang][id]; y of line 0 by line count at 0x80055468 / 0x80055474 (s16, stride 4). */
#define MSG_STRING(lang, id)	(((const char **)(uintptr_t)MEM32(0x80055428u + (lang) * 4))[id])
#define MSG_X(lang, id)		(((const u8 *)(uintptr_t)MEM32(0x8005543cu + (lang) * 4))[id])
#define MSG_Y_LOAD(lines)	MEMS16(0x80055468u + ((lines) - 1) * 4)
#define MSG_Y_SAVE(lines)	MEMS16(0x80055474u + ((lines) - 1) * 4)
#define PUSH_PROMPT_STRING(l)	((const char *)(uintptr_t)MEM32(0x80055480u + (l) * 4))
#define PUSH_PROMPT_X(l)	MEM16(0x80055450u + (l) * 2)
#define PUSH_ICON_X(l)		MEM16(0x8005545cu + (l) * 2)
#define LABEL_YES(l)		((const char *)(uintptr_t)MEM32(0x80055494u + (l) * 4))
#define LABEL_NO(l)		((const char *)(uintptr_t)MEM32(0x800554a8u + (l) * 4))

/* Message ids (English text paraphrased; ids from the table at 0x80055428). */
enum {
	MSG_NO_CARD = 0,		/* card not inserted */
	MSG_CARD_ERROR = 1,
	MSG_LOAD_OK = 2,
	MSG_NO_SAVES = 3,
	MSG_SAVE_FAILED = 4,
	MSG_UNFORMATTED = 5,		/* + 6: "do you wish to format?" (2 lines) */
	MSG_LOAD_QUERY = 9,
	MSG_LOADING = 10,
	MSG_CARD_REMOVED = 11,		/* + 12: "continue the load?" (2 lines) */
	MSG_LOAD_FAILED = 13,
	MSG_FORMATTING = 14,
	MSG_SAVE_QUERY = 16,
	MSG_OVERWRITE_QUERY = 17,	/* + 18 (2 lines, 1 in French) */
	MSG_SAVING = 19,
	MSG_SAVE_OK = 20,
	MSG_BLOCK_NEEDED = 21,		/* + 22: "no blocks available" (2 lines) */
	MSG_CARD_REMOVED_SAVE = 23,	/* + 24: "continue the save?" (2 lines, 3 in Italian) */
	MSG_REINSERT = 26		/* 3 lines: push the button when a card has been placed in the slot */
};

/* Common dialog sub-states. */
enum {
	DLG_ST_INIT = 0,
	DLG_ST_PROBE = 1,
	DLG_ST_WAIT_BUTTON = 99,	/* show message + "push button" prompt */
	DLG_ST_EXIT = 100
};

/* ---------------------------------------------------------------- widgets */

/* 0x8002cbb4 ui_select_default - highlight the second option of the prompt. */
void ui_select_default(void)
{
	DLG_CHOICE = 1;
}

/*
 * 0x8002cbc4 ui_yes_no - draw the two option labels and handle input.
 * LEFT/RIGHT toggles the highlighted option (sound 0x101); CROSS confirms.
 * Returns the highlighted option (0 or 1) on CROSS, else -1.
 */
s32 ui_yes_no(void)
{
	u32 edge;

	TEXT_FONT = 2;
	TEXT_PALETTE = (DLG_CHOICE == 0) ? 6 : 7;
	MEM16(0x80067a2cu) = (LANGUAGE > 1) ? 0x28 : 0x3c;
	MEM16(0x80067a2cu) = 0xec - MEM16(0x80067a2cu);	/* option 0 label x (text slot 10) */
#ifndef BUST_NTSC_U
	MEM16(0x80067a2eu) = 0xe8;
#else
	MEM16(0x80067a2eu) = 0xc8;	/* NTSC: PAL 0xe8 */
#endif
	ui_text_put(0, 10, LABEL_YES(LANGUAGE));

	TEXT_PALETTE = (DLG_CHOICE == 1) ? 6 : 7;
	MEM16(0x80067aacu) = 0x114;	/* option 1 label x (text slot 11) */
#ifndef BUST_NTSC_U
	MEM16(0x80067aaeu) = 0xe8;
#else
	MEM16(0x80067aaeu) = 0xc8;	/* NTSC: PAL 0xe8 */
#endif
	ui_text_put(0, 11, LABEL_NO(LANGUAGE));

	edge = PAD_EDGE(ACTIVE_PLAYER);
	if ((edge & PADBTN_RIGHT) != 0 || (edge & PADBTN_LEFT) != 0) {
		DLG_CHOICE ^= 1;
		sfx_play(SFX_UI_CURSOR, -1, -1, -1);
	}
	if ((PAD_EDGE(ACTIVE_PLAYER) & PADBTN_CROSS) == 0)
		return -1;
	return DLG_CHOICE;
}

/* ---- GPU packet pool used by the dialog frame ---- */

typedef struct { u32 tag; u32 code; } DR_MODE_PKT;	/* 2 words */

#define PRIM_POOL	MEM32(0x80056d9cu)	/* next free word in the primitive pool */
#define OT_HEAD		MEM32(0x8007753cu)	/* pointer to the ordering-table entry packets are inserted at */

/* Texture atlas record of the dialog frame (written by overlay/loader code).
 * (NTSC-U: the record is at 0x800ae6e4, 0x118 lower, ui_draw_frame's lui / addiu; decomp/map_ntsc translates it.) */
#define FRAME_U		MEM8(0x800ae98au)
#define FRAME_V		MEM8(0x800ae98bu)
#define FRAME_CLUT	MEM16(0x800ae990u)
#define FRAME_TPAGE	MEM16(0x800ae992u)
/* Same for the "push button" glyph. */
#define GLYPH_U		MEM8(0x800ae89au)
#define GLYPH_V		MEM8(0x800ae89bu)
#define GLYPH_CLUT	MEM16(0x800ae8a0u)
#define GLYPH_TPAGE	MEM16(0x800ae8a2u)

/* addPrim: insert `p` right after the OT entry (tag = len<<24 | next address). */
static void ot_add(u32 *ot, void *p)
{
	u32 *tag = (u32 *)p;

	*tag = (*tag & 0xff000000u) | (*ot & 0xffffffu);
	*ot = (*ot & 0xff000000u) | ((u32)(uintptr_t)p & 0xffffffu);
}

/*
 * Emit one textured sprite preceded by its draw-mode packet (7 words from the pool):
 * DR_MODE(0,1) + SPRT(2..6), grey 0x80 modulation, then insert both into the OT
 * (sprite first, so the draw-mode ends up in front of it).
 */
static void ui_emit_sprite(s16 x, s16 y, u8 u, u8 v, u16 clut, u16 w, u16 h, u16 tpage, int semi)
{
	DR_MODE_PKT *dr = (DR_MODE_PKT *)(uintptr_t)PRIM_POOL;
	SPRT *sp = (SPRT *)(dr + 1);
	u32 *ot = (u32 *)(uintptr_t)OT_HEAD;

	PRIM_POOL += 7 * 4;
	SetSprt(sp);
	if (semi)
		SetSemiTrans(sp, 1);
	sp->r0 = sp->g0 = sp->b0 = 0x80;
	sp->x0 = x;
	sp->y0 = y;
	sp->u0 = u;
	sp->v0 = v;
	sp->clut = clut;
	sp->w = (s16)w;
	sp->h = (s16)h;
	SetDrawMode(dr, 1, 1, tpage);
	ot_add(ot, sp);
	ot_add(ot, dr);
}

/* Emit one black semi-transparent POLY_F4 rectangle (6 words from the pool). */
static void ui_emit_rect(s16 x0, s16 y0, s16 x1, s16 y1)
{
	POLY_F4 *q = (POLY_F4 *)(uintptr_t)PRIM_POOL;
	u32 *ot = (u32 *)(uintptr_t)OT_HEAD;

	PRIM_POOL += 6 * 4;
	SetPolyF4(q);
	q->r0 = q->g0 = q->b0 = 0;
	q->x0 = x0;
	q->y0 = y0;
	q->x1 = x1;
	q->y1 = y0;
	q->x2 = x0;
	q->y2 = y1;
	q->x3 = x1;
	q->y3 = y1;
	SetSemiTrans(q, 1);
	ot_add(ot, q);
}

#ifndef BUST_NTSC_U
/*
 * 0x8002cd5c ui_draw_frame - the dialog box: four 8x8 corner sprites, 54 top and 54
 * bottom 8x2 edge sprites, 10+10 vertical 2x8 edge sprites, then three black
 * semi-transparent POLY_F4 bands (0x28..0x1d8 x 0x54..0x5c, 0x20..0x1e0 x 0x5c..0xac,
 * 0x28..0x1d8 x 0xac..0xb4).  Atlas coordinates come from the FRAME_* record.
 * Order matters: packets are inserted at the OT head, later = drawn earlier.
 */
#else
/*
 * 0x8002cd5c ui_draw_frame - the dialog box: four 8x8 corner sprites, 54 top and 54
 * bottom 8x2 edge sprites, 10+10 vertical 2x8 edge sprites, then three black
 * semi-transparent POLY_F4 bands (0x28..0x1d8 x 0x4c..0x54, 0x20..0x1e0 x 0x54..0x9c,
 * 0x28..0x1d8 x 0x9c..0xa4).
 * NTSC: the box is 16 lines shorter and 8 higher (PAL bands 0x54..0x5c, 0x5c..0xac, 0xac..0xb4,
 * edge rows 0x54 / 0xb4, 10 vertical edge sprites a side; NTSC 9).  Atlas coordinates come from the FRAME_* record.
 * Order matters: packets are inserted at the OT head, later = drawn earlier.
 */
#endif
void ui_draw_frame(void)
{
	u16 clut = FRAME_CLUT + 0x180;
	u16 tpage = FRAME_TPAGE;
	int row, i;

	/* corners (semi-transparent) */
#ifndef BUST_NTSC_U
	ui_emit_sprite(0x20, 0x54, FRAME_U - 0x40, FRAME_V, clut, 8, 8, tpage, 1);
	ui_emit_sprite(0x1d8, 0x54, FRAME_U - 0x38, FRAME_V, clut, 8, 8, tpage, 1);
	ui_emit_sprite(0x20, 0xac, FRAME_U - 0x40, FRAME_V + 8, clut, 8, 8, tpage, 1);
	ui_emit_sprite(0x1d8, 0xac, FRAME_U - 0x38, FRAME_V + 8, clut, 8, 8, tpage, 1);
#else
	ui_emit_sprite(0x20, 0x4c, FRAME_U - 0x40, FRAME_V, clut, 8, 8, tpage, 1);	/* NTSC: PAL 0x54 */
	ui_emit_sprite(0x1d8, 0x4c, FRAME_U - 0x38, FRAME_V, clut, 8, 8, tpage, 1);	/* NTSC: PAL 0x54 */
	ui_emit_sprite(0x20, 0x9c, FRAME_U - 0x40, FRAME_V + 8, clut, 8, 8, tpage, 1);	/* NTSC: PAL 0xac */
	ui_emit_sprite(0x1d8, 0x9c, FRAME_U - 0x38, FRAME_V + 8, clut, 8, 8, tpage, 1);	/* NTSC: PAL 0xac */
#endif

#ifndef BUST_NTSC_U
	/* horizontal edges: row 0 at y = 0x54, row 1 at y = 0xb4 */
#else
	/* horizontal edges: row 0 at y = 0x4c, row 1 at y = 0xa4 */
#endif
	for (row = 0; row < 2; row++) {
		for (i = 0; i < 0x36; i++)
#ifndef BUST_NTSC_U
			ui_emit_sprite(0x28 + i * 8, 0x54 + row * 0x60, FRAME_U - 0x30, FRAME_V + 8, clut, 8, 2, tpage, 0);
#else
			ui_emit_sprite(0x28 + i * 8, 0x4c + row * 0x58, FRAME_U - 0x30, FRAME_V + 8, clut, 8, 2, tpage, 0);	/* NTSC: PAL 0x54 + row * 0x60 */
#endif
	}

	/* vertical edges */
#ifndef BUST_NTSC_U
	for (i = 1; i <= 10; i++) {
		ui_emit_sprite(0x20, 0x54 + i * 8, FRAME_U - 0x30, FRAME_V, clut, 2, 8, tpage, 0);
		ui_emit_sprite(0x1de, 0x54 + i * 8, FRAME_U - 0x30, FRAME_V, clut, 2, 8, tpage, 0);
#else
	for (i = 1; i <= 9; i++) {	/* NTSC: PAL i <= 10 */
		ui_emit_sprite(0x20, 0x4c + i * 8, FRAME_U - 0x30, FRAME_V, clut, 2, 8, tpage, 0);	/* NTSC: PAL 0x54 */
		ui_emit_sprite(0x1de, 0x4c + i * 8, FRAME_U - 0x30, FRAME_V, clut, 2, 8, tpage, 0);	/* NTSC: PAL 0x54 */
#endif
	}

#ifndef BUST_NTSC_U
	ui_emit_rect(0x28, 0x54, 0x1d8, 0x5c);
	ui_emit_rect(0x20, 0x5c, 0x1e0, 0xac);
	ui_emit_rect(0x28, 0xac, 0x1d8, 0xb4);
#else
	ui_emit_rect(0x28, 0x4c, 0x1d8, 0x54);	/* NTSC: PAL 0x54, 0x5c */
	ui_emit_rect(0x20, 0x54, 0x1e0, 0x9c);	/* NTSC: PAL 0x5c, 0xac */
	ui_emit_rect(0x28, 0x9c, 0x1d8, 0xa4);	/* NTSC: PAL 0xac, 0xb4 */
#endif
}

/* ------------------------------------------------------- dialog common parts */

/* The 0x80067528 text-slot array: 30 slots of 0x80 bytes (see 0x8001ea14). */
typedef struct {
	u32 flags;	/* +0x00 bit 0 = occupied */
	s16 x;		/* +0x04 */
	s16 y;		/* +0x06 */
	u8 chars[0x3c];	/* +0x08 */
	u8 attr[0x3c];	/* +0x44 font<<4 | colour */
} TextSlot;

#define TEXT_SLOT(i)	((volatile TextSlot *)(uintptr_t)(0x80067528u + (i) * 0x80))

/* Send the dialog's 1..3 message lines to the text slots, then draw the box. */
static void dlg_draw(s16 y_table_save)
{
	s16 y_off = 0;
	int i;

	if (DLG_LINES > 0 && DLG_MSG != -1) {
		for (i = 0; i < DLG_LINES; i++) {
			TEXT_FONT = 1;
			TEXT_PALETTE = DLG_COLOUR;
			TEXT_SLOT(i)->x = MSG_X(LANGUAGE, DLG_MSG + i);
			TEXT_SLOT(i)->y = (y_table_save ? MSG_Y_SAVE(DLG_LINES) : MSG_Y_LOAD(DLG_LINES)) + y_off;
			y_off += 0x12;
			ui_text_put(0, i, MSG_STRING(LANGUAGE, DLG_MSG + i));
		}
		ui_draw_frame();
	}
}

/*
 * State 99: show the "push button" prompt (text slot 5 + a button glyph sprite) and
 * leave via state 100 when CROSS is pressed.  Returns 1 if CROSS was pressed.
 */
static int dlg_wait_button(void)
{
	u32 *glyph_base = (u32 *)(uintptr_t)PRIM_POOL;
	DR_MODE_PKT *dr = (DR_MODE_PKT *)glyph_base;
	SPRT *sp = (SPRT *)(dr + 1);
	u32 *ot;

	TEXT_PALETTE = 2;
	MEM16(0x800677acu) = PUSH_PROMPT_X(LANGUAGE);	/* slot 5 x */
#ifndef BUST_NTSC_U
	MEM16(0x800677aeu) = 0xe8;			/* slot 5 y */
#else
	MEM16(0x800677aeu) = 0xc8;			/* NTSC: PAL 0xe8; slot 5 y */
#endif
	TEXT_FONT = 2;
	ui_text_put(0, 5, PUSH_PROMPT_STRING(LANGUAGE));

	PRIM_POOL += 7 * 4;
	SetSprt(sp);
	sp->r0 = sp->g0 = sp->b0 = 0x80;
	sp->x0 = PUSH_ICON_X(LANGUAGE);
#ifndef BUST_NTSC_U
	sp->y0 = 0xe6;
#else
	sp->y0 = 0xc6;	/* NTSC: PAL 0xe6 */
#endif
	sp->u0 = GLYPH_U;
	sp->v0 = GLYPH_V - 0x58;
	sp->w = 0x12;
	sp->h = 0xd;
	sp->clut = GLYPH_CLUT + 0x280;
	SetDrawMode(dr, 1, 1, GLYPH_TPAGE);
	ot = (u32 *)(uintptr_t)OT_HEAD;
	ot_add(ot, sp);
	ot_add(ot, dr);

	return (PAD_EDGE(ACTIVE_PLAYER) & PADBTN_CROSS) != 0;
}

/* ------------------------------------------------------------------ load dialog */

/*
 * 0x8002ba80 card_load_ui - per-frame state machine for "load game from memory card".
 * DLG_STATE values:
 *   0   reset
 *   1   probe the card: ok -> 2; error/unformatted/no-card -> message, state 99
 *   2   "load data?" yes/no; yes -> 3, no -> 100
 *   3   "loading..." for 2 frames -> 4
 *   4   load: ok -> apply settings, "load ok", state 99; fail with card present ->
 *       "no saves found", state 99; card gone -> 5
 *   5   "card removed, continue?" yes/no; yes -> 6, no -> "load failed", state 99
 *   6   "put the card back, push button" -> 7 on CROSS (timer = 60)
 *   7   60 frame wait -> 1
 *   99  show message + push-button prompt; CROSS -> 100
 *   100 clear the done flag and return to state 0
 */
void card_load_ui(void)
{
	s16 timer;
	s32 r;
	int draw_only = 0;

	ui_text_clear_all();
	sfx_update();
	timer = DLG_TIMER;

	switch (DLG_STATE) {
	case 0:
		DLG_PROBE = -1;
		DLG_MSG = -1;
		DLG_LINES = 0;
		DLG_TIMER = 0;
		DLG_COLOUR = 0;
		DLG_STATE = DLG_STATE + 1;
		timer = DLG_TIMER;
		break;

	case 1:
		DLG_PROBE = (s16)card_probe_retry(0);
		if (DLG_PROBE == CARD_PROBE_OK) {
			ui_select_default();
			DLG_STATE = DLG_STATE + 1;
			break;
		}
		if (DLG_PROBE == CARD_PROBE_ERROR)
			DLG_MSG = MSG_CARD_ERROR;
		else if (DLG_PROBE == CARD_PROBE_UNFORMATTED)
			DLG_MSG = MSG_UNFORMATTED;
		else if (DLG_PROBE == CARD_PROBE_NO_CARD)
			DLG_MSG = MSG_NO_CARD;
		else {
			draw_only = 1;
			break;
		}
		DLG_COLOUR = 2;
		DLG_LINES = 1;
		DLG_STATE = DLG_ST_WAIT_BUTTON;
		break;

	case 2:
		DLG_COLOUR = 0;
		DLG_MSG = MSG_LOAD_QUERY;
		DLG_LINES = 1;
		r = ui_yes_no();
		if (r == 0) {
			DLG_TIMER = 2;
			DLG_STATE = DLG_STATE + 1;
			sfx_play(SFX_UI_ACTION, -1, -1, -1);
		} else if (r == 1) {
			DLG_STATE = DLG_ST_EXIT;
			sfx_play(SFX_UI_SELECT, -1, -1, -1);
		}
		draw_only = 1;
		break;

	case 3:
		if (timer < 1) {
			DLG_STATE = DLG_STATE + 1;
			break;
		}
		DLG_COLOUR = 0;
		DLG_MSG = MSG_LOADING;
		DLG_LINES = 1;
		timer = timer - 1;
		break;

	case 4:
		if (card_load_retry(0) == 0) {
			DLG_COLOUR = 0;
			DLG_MSG = MSG_LOAD_OK;
			DLG_LINES = 1;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
			/* apply the loaded settings */
			CD_VOLUME = PAYLOAD_U8(PAYLOAD_CD_VOLUME);
			ALT_SONG_FLAG = PAYLOAD_U8(PAYLOAD_SETTING_A);
			MONO_MODE = PAYLOAD_U8(PAYLOAD_MONO_FLAG);
			MASTER_SCALE = PAYLOAD_U16(PAYLOAD_SETTING_B);
			DIFFICULTY = PAYLOAD_U8(PAYLOAD_SETTING_C);
			HUD_PROMPTS_ON = PAYLOAD_U8(PAYLOAD_SETTING_D);
			set_cd_volume(PAYLOAD_U8(PAYLOAD_CD_VOLUME));
			if (MONO_MODE == 1)
				sound_mode_mono();
			else
				sound_mode_stereo();
			draw_only = 1;
			break;
		}
		if (card_probe_retry(0) != CARD_PROBE_NO_CARD) {
			DLG_MSG = MSG_NO_SAVES;
			DLG_COLOUR = 2;
			DLG_LINES = 1;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
			break;
		}
		ui_select_default();	/* card gone: fall into the "removed" prompt */
		DLG_STATE = DLG_STATE + 1;
		break;

	case 5:
		DLG_COLOUR = 2;
		DLG_MSG = MSG_CARD_REMOVED;
		DLG_LINES = 2;
		r = ui_yes_no();
		if (r == 0) {
			DLG_STATE = DLG_STATE + 1;
		} else if (r == 1) {
			DLG_LINES = 1;
			DLG_MSG = MSG_LOAD_FAILED;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
			DLG_COLOUR = 2;
		} else {
			draw_only = 1;
			break;
		}
		sfx_play(SFX_UI_SELECT, -1, -1, -1);
		draw_only = 1;
		break;

	case 6:
		DLG_COLOUR = 1;
		DLG_MSG = MSG_REINSERT;
		DLG_LINES = 3;
		if ((PAD_EDGE(ACTIVE_PLAYER) & PADBTN_CROSS) != 0) {
			DLG_TIMER = 0x3c;
			DLG_STATE = DLG_STATE + 1;
			sfx_play(SFX_UI_SELECT, -1, -1, -1);
			draw_only = 1;
		}
		break;

	case 7:
		timer = timer - 1;
		if (DLG_TIMER < 1) {
			DLG_STATE = DLG_ST_PROBE;
			timer = DLG_TIMER;
		}
		break;

	case DLG_ST_WAIT_BUTTON:
		if (dlg_wait_button()) {
			sfx_play(SFX_UI_SELECT, -1, -1, -1);
			DLG_STATE = DLG_ST_EXIT;
		}
		break;

	case DLG_ST_EXIT:
		DLG_DONE_FLAG = 0;
		DLG_STATE = 0;
		break;
	}

	if (!draw_only)
		DLG_TIMER = timer;
	dlg_draw(0);
}

/* ------------------------------------------------------------------ save dialog */

/*
 * 0x8002c1f8 card_save_ui - per-frame state machine for "save game to memory card".
 * DLG_STATE values:
 *   0   reset
 *   1   probe: ok -> 2; unformatted -> 0x14; no card/error -> message, 99
 *   2   file exists? "overwrite?" -> 3 ; absent: "save data?" -> 4   (yes/no prompts)
 *   3,4 yes: re-probe, (3: file must still exist, 4: must still be absent) -> 5, else 1;
 *       no -> 100
 *   5   "saving..." 2 frames, then copy the settings into the payload -> 6
 *   6   save: ok -> "save ok", 99; no space -> "block needed", 99; other -> re-probe:
 *       unformatted -> 0x14, no card -> 7, ok -> "save failed", 99
 *   7   "card removed, continue?" yes -> 8, no -> "save failed", 99
 *   8   "put the card back, push button" -> 9 on CROSS (timer = 60)
 *   9   60 frame wait -> 1
 *   0x14 "unformatted, format?" yes/no; yes: -> 0x15 if probe says unformatted, else 1
 *   0x15 "formatting..." 2 frames -> 0x16
 *   0x16 format (4 tries): ok -> 1, fail -> 0x17
 *   0x17 report no-card or error, 99
 *   99 / 100 as in the load dialog
 */
void card_save_ui(void)
{
	s16 timer;
	s32 r;
	int draw_only = 0;

	ui_text_clear_all();
	sfx_update();
	timer = DLG_TIMER;

	switch (DLG_STATE) {
	case 0:
		DLG_PROBE = -1;
		DLG_MSG = -1;
		DLG_LINES = 0;
		DLG_TIMER = 0;
		DLG_COLOUR = 0;
		DLG_STATE = DLG_STATE + 1;
		timer = DLG_TIMER;
		break;

	case 1:
		DLG_PROBE = (s16)card_probe_retry(0);
		if (DLG_PROBE == CARD_PROBE_OK) {
			DLG_STATE = DLG_STATE + 1;
		} else if (DLG_PROBE == CARD_PROBE_ERROR) {
			DLG_COLOUR = 2;
			DLG_MSG = MSG_CARD_ERROR;
			DLG_LINES = 1;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
		} else if (DLG_PROBE == CARD_PROBE_UNFORMATTED) {
			ui_select_default();
			DLG_STATE = 0x14;
		} else if (DLG_PROBE == CARD_PROBE_NO_CARD) {
			DLG_MSG = MSG_NO_CARD;
			DLG_LINES = 1;
			DLG_COLOUR = 2;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
		} else {
			draw_only = 1;
		}
		break;

	case 2:
		if (card_file_exists(0) == 0) {
			DLG_COLOUR = 1;
			DLG_MSG = MSG_OVERWRITE_QUERY;
			DLG_LINES = (LANGUAGE == 1) ? 1 : 2;
			ui_select_default();
			DLG_STATE = 3;
		} else {
			DLG_COLOUR = 0;
			DLG_MSG = MSG_SAVE_QUERY;
			DLG_LINES = 1;
			ui_select_default();
			DLG_STATE = 4;
		}
		break;

	case 3:
	case 4:
		r = ui_yes_no();
		if (r != 0) {
			if (r == 1) {
				DLG_STATE = DLG_ST_EXIT;
				sfx_play(SFX_UI_SELECT, -1, -1, -1);
			}
			draw_only = 1;
			break;
		}
		DLG_TIMER = 2;
		sfx_play(SFX_UI_ACTION, -1, -1, -1);
		if (DLG_STATE == 3) {
			/* overwrite case: card must probe ok and the file must still exist */
			if (card_probe_retry(0) != 0 || card_file_exists(0) != 0)
				DLG_STATE = DLG_ST_PROBE;
			else
				DLG_STATE = 5;
		} else {
			/* new-file case: card ok and the file still absent */
			if (card_probe_retry(0) == 0 && card_file_exists(0) != 0)
				DLG_STATE = 5;
			else
				DLG_STATE = DLG_ST_PROBE;
		}
		timer = DLG_TIMER;
		break;

	case 5:
		if (timer < 1) {
			DLG_STATE = DLG_STATE + 1;
			PAYLOAD_U8(PAYLOAD_MONO_FLAG) = MONO_MODE;
			PAYLOAD_U16(PAYLOAD_CD_VOLUME) = CD_VOLUME;
			PAYLOAD_U16(PAYLOAD_SETTING_B) = MASTER_SCALE;
			PAYLOAD_U8(PAYLOAD_SETTING_C) = DIFFICULTY;
			PAYLOAD_U8(PAYLOAD_SETTING_D) = (u8)HUD_PROMPTS_ON;
			PAYLOAD_U8(PAYLOAD_SETTING_A) = ALT_SONG_FLAG;
		} else {
			DLG_MSG = MSG_SAVING;
			DLG_COLOUR = 0;
			DLG_LINES = 1;
			timer = timer - 1;
		}
		break;

	case 6:
		r = card_save_retry(0);
		if (r == 0) {
			DLG_COLOUR = 0;
			DLG_MSG = MSG_SAVE_OK;
			DLG_LINES = 1;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
		} else if (r == 1) {
			DLG_COLOUR = 2;
			DLG_MSG = MSG_BLOCK_NEEDED;
			DLG_LINES = 2;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
		} else {
			DLG_PROBE = (s16)card_probe_retry(0);
			if (DLG_PROBE == CARD_PROBE_UNFORMATTED) {
				ui_select_default();
				DLG_STATE = 0x14;
			} else if (DLG_PROBE == CARD_PROBE_NO_CARD) {
				ui_select_default();
				DLG_STATE = DLG_STATE + 1;
			} else if (DLG_PROBE == CARD_PROBE_OK) {
				DLG_COLOUR = 2;
				DLG_MSG = MSG_SAVE_FAILED;
				DLG_LINES = 1;
				DLG_STATE = DLG_ST_WAIT_BUTTON;
			} else {
				draw_only = 1;
			}
		}
		break;

	case 7:
		DLG_COLOUR = 2;
		DLG_MSG = MSG_CARD_REMOVED_SAVE;
		DLG_LINES = (LANGUAGE == 2) ? 3 : 2;
		r = ui_yes_no();
		if (r == 0) {
			DLG_STATE = DLG_STATE + 1;
		} else if (r == 1) {
			DLG_COLOUR = 2;
			DLG_MSG = MSG_SAVE_FAILED;
			DLG_LINES = 1;
			DLG_STATE = DLG_ST_WAIT_BUTTON;
		} else {
			draw_only = 1;
			break;
		}
		sfx_play(SFX_UI_SELECT, -1, -1, -1);
		draw_only = 1;
		break;

	case 8:
		DLG_COLOUR = 1;
		DLG_MSG = MSG_REINSERT;
		DLG_LINES = 3;
		if ((PAD_EDGE(ACTIVE_PLAYER) & PADBTN_CROSS) != 0) {
			DLG_TIMER = 0x3c;
			DLG_STATE = DLG_STATE + 1;
			sfx_play(SFX_UI_SELECT, -1, -1, -1);
			draw_only = 1;
		}
		break;

	case 9:
		timer = timer - 1;
		if (DLG_TIMER < 1) {
			DLG_STATE = DLG_ST_PROBE;
			timer = DLG_TIMER;
		}
		break;

	case 0x14:
		DLG_COLOUR = 2;
		DLG_MSG = MSG_UNFORMATTED;
		DLG_LINES = 2;
		r = ui_yes_no();
		if (r != 0) {
			if (r == 1) {
				DLG_STATE = DLG_ST_EXIT;
				sfx_play(SFX_UI_SELECT, -1, -1, -1);
			}
			draw_only = 1;
			break;
		}
		DLG_TIMER = 2;
		sfx_play(SFX_UI_SELECT, -1, -1, -1);
		if (card_probe_retry(0) == CARD_PROBE_UNFORMATTED) {
			DLG_STATE = 0x15;
			timer = DLG_TIMER;
		} else {
			DLG_STATE = DLG_ST_PROBE;
			timer = DLG_TIMER;
		}
		break;

	case 0x15:
		if (timer > 0) {
			DLG_MSG = MSG_FORMATTING;
			DLG_COLOUR = 0;
			DLG_LINES = 1;
			timer = timer - 1;
		} else {
			DLG_STATE = 0x16;
		}
		break;

	case 0x16:
		if (card_format_retry(0) == 0)
			DLG_STATE = DLG_ST_PROBE;
		else
			DLG_STATE = 0x17;
		break;

	case 0x17:
		DLG_PROBE = (s16)card_probe_retry(0);
		DLG_COLOUR = 2;
		DLG_MSG = (DLG_PROBE == CARD_PROBE_NO_CARD) ? MSG_NO_CARD : MSG_CARD_ERROR;
		DLG_LINES = 1;
		DLG_STATE = DLG_ST_WAIT_BUTTON;
		break;

	case DLG_ST_WAIT_BUTTON:
		if (dlg_wait_button()) {
			DLG_STATE = DLG_ST_EXIT;
			sfx_play(SFX_UI_SELECT, -1, -1, -1);
		}
		draw_only = 1;
		break;

	case DLG_ST_EXIT:
		DLG_DONE_FLAG = 0;
		DLG_STATE = 0;
		break;
	}

	if (!draw_only)
		DLG_TIMER = timer;
	dlg_draw(1);
}
