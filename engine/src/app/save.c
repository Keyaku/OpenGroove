/* save.c — the save data. */
#include "save.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../pack/crc32.h"
#include "paths.h"

void bust_save_init(bust_save *const s)
{
	if (!s) {
		return;
	}
	memset(s, 0, sizeof(*s));
	memcpy(s->payload, BUST_SAVE_SIGNATURE, strlen(BUST_SAVE_SIGNATURE));
}

bool bust_save_valid(bust_save const *const s)
{
	if (!s) {
		return false;
	}
	return memcmp(s->payload, BUST_SAVE_SIGNATURE, strlen(BUST_SAVE_SIGNATURE)) == 0;
}

u32 bust_save_checksum(bust_save const *const s)
{
	if (!s) {
		return 0;
	}
	u32 sum = 0;
	for (int i = 0; i < BUST_SAVE_CHECKSUM_WORDS; i++) {
		sum ^= rd32(s->payload + i * 4);
	}
	return sum;
}

u32 bust_save_crc(bust_save const *const s)
{
	if (!s) {
		return 0;
	}
	return bust_crc32(0, s->payload, BUST_SAVE_PAYLOAD_SIZE);
}

bool bust_save_checksum_ok(bust_save const *const s)
{
	if (!s) {
		return false;
	}
	/* The checksum word sits in the block, just past the payload, so
	 * this is only meaningful for a block that has been read whole. The
	 * file's reader compares the word it read instead. */
	u32 const stored = rd32(s->payload + BUST_SAVE_CHECKSUM_WORDS * 4);
	return stored == bust_save_checksum(s);
}

u8 bust_save_dancer_flag(bust_save const *const s, int const dancer)
{
	if (!s || dancer < 0 || dancer >= BUST_SAVE_FLAG_COUNT) {
		return 0;
	}
	return s->payload[BUST_SAVE_FLAGS_OFFSET + dancer];
}

void bust_save_set_dancer_flag(bust_save *const s, int const dancer, u8 const value)
{
	if (!s || dancer < 0 || dancer >= BUST_SAVE_FLAG_COUNT) {
		return;
	}
	s->payload[BUST_SAVE_FLAGS_OFFSET + dancer] = value;
}

u8 bust_save_difficulty(bust_save const *const s)
{
	if (!s) {
		return 1;
	}
	u8 const d = s->payload[BUST_SAVE_DIFFICULTY_OFFSET];
	return d <= 2 ? d : 1;
}

void bust_save_set_difficulty(bust_save *const s, u8 const value)
{
	if (!s) {
		return;
	}
	s->payload[BUST_SAVE_DIFFICULTY_OFFSET] = value <= 2 ? value : 1;
}

u16 bust_save_master(bust_save const *const s)
{
	if (!s) {
		return 0;
	}
	return rd16(s->payload + BUST_SAVE_MASTER_OFFSET);
}

void bust_save_set_master(bust_save *const s, u16 const value)
{
	if (!s) {
		return;
	}
	wr16(s->payload + BUST_SAVE_MASTER_OFFSET, value);
}

bool bust_save_read(bust_save *const s, char const *const path)
{
	if (!s || !path) {
		return false;
	}
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	/* The file is the payload, the checksum word, and (marker 3) the CRC. */
	u8 buf[BUST_SAVE_FILE_SIZE_CRC];
	size_t const got = fread(buf, 1, sizeof(buf), f);
	bool const err = ferror(f) != 0;
	fclose(f);
	if (err || got < BUST_SAVE_FILE_SIZE_XOR) {
		return false;
	}
	memcpy(s->payload, buf, BUST_SAVE_PAYLOAD_SIZE);
	if (!bust_save_valid(s)) {
		return false;
	}
	/* The stored checksum must match the payload's. */
	u32 const stored = rd32(buf + BUST_SAVE_PAYLOAD_SIZE);
	if (stored != bust_save_checksum(s)) {
		return false;
	}
	/* A block that declares the CRC must carry it, and it must match. The
	 * earlier files are exactly 260 bytes, so a longer file with another
	 * marker has a damaged marker. */
	bool const has_crc = s->payload[BUST_SAVE_FORMAT_OFFSET] == BUST_SAVE_FORMAT_CRC;
	if (has_crc != (got >= BUST_SAVE_FILE_SIZE_CRC)) {
		return false;
	}
	if (has_crc && rd32(buf + BUST_SAVE_FILE_SIZE_XOR) != bust_save_crc(s)) {
		return false;
	}
	return true;
}

size_t bust_save_file_bytes(bust_save const *const s, u8 buf[BUST_SAVE_FILE_SIZE_CRC])
{
	/* The XOR word follows the payload, and the CRC-32 after it when the
	 * payload says it has one. */
	memcpy(buf, s->payload, BUST_SAVE_PAYLOAD_SIZE);
	wr32(buf + BUST_SAVE_PAYLOAD_SIZE, bust_save_checksum(s));
	if (s->payload[BUST_SAVE_FORMAT_OFFSET] != BUST_SAVE_FORMAT_CRC) {
		return BUST_SAVE_FILE_SIZE_XOR;
	}
	wr32(buf + BUST_SAVE_FILE_SIZE_XOR, bust_save_crc(s));
	return BUST_SAVE_FILE_SIZE_CRC;
}

bool bust_save_write(bust_save const *const s, char const *const path)
{
	if (!s || !path) {
		return false;
	}
	u8 buf[BUST_SAVE_FILE_SIZE_CRC];
	size_t const size = bust_save_file_bytes(s, buf);

	/* The write is atomic: a temporary beside the target, then a rename
	 * over it, so an interrupted write cannot leave a half-written save. */
	char tmp[1024];
	FILE *const f = bust_atomic_open(path, tmp, sizeof tmp, "wb");
	if (!f) {
		return false;
	}
	return bust_atomic_close(f, tmp, path, fwrite(buf, 1, size, f) == size);
}

char const *bust_save_default_path(void)
{
	static char path[1200];
	snprintf(path, sizeof(path), "%ssave.bin", bust_config_dir());
	return path;
}
