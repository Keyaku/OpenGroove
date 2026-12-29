/* save.h — the save data.
 *
 * The original saved to a PS1 Memory Card: one 8 KB block, one file
 * ("bu00"), with a 256-byte payload that the game wrote and read back.
 *
 * The payload is small, and the port should keep it small. It holds:
 *
 *   +0x00  the signature "BUST_A_GROOVE" and three NULs
 *   +0x10  clear_flag_a, clear_flag_b, unlock_char5, unlock_char3
 *   +0x14  fourteen bytes, one per dancer: 1 once that dancer cleared a run
 *   +0x22  the alternate-song flag
 *   +0x23  the mono flag, +0x24 the CD volume (u16), +0x26 a u16
 *   +0x28  the difficulty, +0x29 the prompt flag
 *
 * The bytes at +0x10..+0x21 are the clear/unlock record (game/records.h; decomp/b_8001be08_modes.c mode_record_clear and
 * d_80029fb0_card.c, the card dialogs). The port's own extension (bytes 0x50.. and 0xe0..) is written under a format marker.
 *
 * The block is protected by an XOR checksum: the last word of a 31-word
 * region holds the XOR of the first 31. A payload that fails the checksum
 * is a failed load, and the original said so rather than loading garbage.
 *
 * The XOR covers only the first 124 bytes (the original's layout, kept as
 * is). The port's own bytes (0x80..0xff) are covered by a CRC-32 of the whole
 * 256-byte payload, in files with the format marker BUST_SAVE_FORMAT_CRC:
 *
 *   file = payload[256] | xor word (u32 LE) | crc32 of payload[256] (u32 LE)
 *
 * Earlier files (marker 0 or BUST_SAVE_FORMAT) are 260 bytes, without the CRC,
 * and are read as before.
 *
 * The port keeps the original's *shape* - a small block, a signature, a
 * checksum - but stores it in a file, and it holds the progress the modern
 * game tracks rather than the original's fourteen flag bytes.
 *
 * The RE is in the parent repo's .claude/docs/decomp/Functions.md and the report the
 * option-screen and card work produced.
 */
#ifndef BUST_APP_SAVE_H
#define BUST_APP_SAVE_H

#include "../util/bust_a_groove.h"

/* The signature the original wrote. */
#define BUST_SAVE_SIGNATURE "BUST_A_GROOVE"
enum { BUST_SAVE_SIGNATURE_LEN = 16 };

/* The payload's size: the original's 256 bytes, kept so the port's file is
 * the same shape. */
enum { BUST_SAVE_PAYLOAD_SIZE = 256 };

/* The offset of the master word, the per-dancer flags, and the tail. */
enum {
	BUST_SAVE_MASTER_OFFSET = 0x10,
	BUST_SAVE_FLAGS_OFFSET = 0x14,
	BUST_SAVE_FLAG_COUNT = 14,
	BUST_SAVE_ALT_OFFSET = 0x22,
	BUST_SAVE_DIFFICULTY_OFFSET = 0x28,
};
/* The port's extension area: byte 0xff holds the format marker (2 = the
 * layout above; a block without it was written by the earlier port layout and
 * its +0x10..+0x21 bytes are not a clear record). */
enum {
	BUST_SAVE_FORMAT_OFFSET = 0xff,
	BUST_SAVE_FORMAT = 2,
};
/* The same layout as BUST_SAVE_FORMAT, in a file that carries the CRC-32 of
 * the payload after the XOR word (264 bytes). */
enum { BUST_SAVE_FORMAT_CRC = 3 };
/* The file's size without and with the CRC trailer. */
enum {
	BUST_SAVE_FILE_SIZE_XOR = BUST_SAVE_PAYLOAD_SIZE + 4,
	BUST_SAVE_FILE_SIZE_CRC = BUST_SAVE_PAYLOAD_SIZE + 8,
	BUST_SAVE_MODES_OFFSET = 0x2c,
	BUST_SAVE_MODE_COUNT = 6,
};
/* The port's cheats / handicaps / challenges (game/mods.h bust_mods_pack): 8 bytes, a marker then the values. */
enum { BUST_SAVE_MODS_OFFSET = 0x38 };
/* The port's goofs (game/mods.h bust_mods_pack_goofs): 4 bytes, a marker, BROKEN MODE, SELF ATTACK and GIANT, Free Play's curve + 1. */
enum { BUST_SAVE_GOOFS_OFFSET = 0x40 };
/* The Story rounds won and their score sum (s32 each; Free Play's PAST SCORES curve). */
enum { BUST_SAVE_STORY_OFFSET = 0x44 };
/* Story's stage order + 1 (0: a block written before it, ORIGINAL). */
enum { BUST_SAVE_ORDER_OFFSET = 0x4c };
/* The slot's name (the port's): BUST_SAVE_NAME_LEN bytes, NUL-padded; all NUL = the default name. Bytes
 * 0x64..0x6f were unused (the totals end at 0x63, the per-dancer scores start at 0x70). */
enum {
	BUST_SAVE_NAME_OFFSET = 0x64,
	BUST_SAVE_NAME_LEN = 10,
};

/* The block: the header, the payload, and the checksum word. */
enum { BUST_SAVE_CHECKSUM_WORDS = 31 };

typedef struct {
	u8 payload[BUST_SAVE_PAYLOAD_SIZE];
} bust_save;

/* A fresh save: the signature, and nothing else. */
void bust_save_init(bust_save *s);

/* True when the payload carries the signature. */
bool bust_save_valid(bust_save const *s);

/* The XOR checksum of the payload's first 31 words. */
u32 bust_save_checksum(bust_save const *s);

/* The CRC-32 of the whole 256-byte payload. */
u32 bust_save_crc(bust_save const *s);

/* True when the payload's checksum matches. */
bool bust_save_checksum_ok(bust_save const *s);

/* The per-dancer progress byte. */
u8 bust_save_dancer_flag(bust_save const *s, int dancer);
void bust_save_set_dancer_flag(bust_save *s, int dancer, u8 value);

/* The difficulty byte (+0x28), clamped to 0..2 on read; an invalid byte reads
 * as the default 1. */
u8 bust_save_difficulty(bust_save const *s);
void bust_save_set_difficulty(bust_save *s, u8 value);

/* The master word (+0x10, the two clear flags read as a u16; kept for the
 * old accessor). */
u16 bust_save_master(bust_save const *s);
void bust_save_set_master(bust_save *s, u16 value);

/* Reads a save file. Returns false when the file is missing, unreadable, or
 * does not carry the signature, fails the XOR checksum, or - when its format
 * marker is BUST_SAVE_FORMAT_CRC - is short or fails the CRC-32: the
 * original's "failed to load". The marker's other values are the caller's to
 * judge. */
bool bust_save_read(bust_save *s, char const *path);

/* Writes a save file: the XOR word, and the CRC-32 when the payload's marker
 * is BUST_SAVE_FORMAT_CRC. The write is atomic: a temporary beside the target,
 * flushed to the disk, then renamed over it. */
bool bust_save_write(bust_save const *s, char const *path);
/* The file's bytes as bust_save_write writes them, into buf; their count. */
size_t bust_save_file_bytes(bust_save const *s, u8 buf[BUST_SAVE_FILE_SIZE_CRC]);

/* The save's path: under the player's config directory. */
char const *bust_save_default_path(void);

#endif
