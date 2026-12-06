/* test_save.c — the save block.
 *
 * The original wrote one 8 KB memory-card block holding a 256-byte
 * payload: the signature, a master word, fourteen per-dancer progress
 * bytes, and an XOR checksum over 31 words. The port keeps that shape and
 * stores it in a file.
 */
#include <stdio.h>
#include <string.h>

#include "../src/app/save.h"
#include "../src/util/bust_a_groove.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	char const *const path = "/tmp/bust-test-save.bin";
	remove(path);

	/* A fresh save carries the signature. */
	bust_save s;
	bust_save_init(&s);
	CHECK(bust_save_valid(&s), "a fresh save is valid");
	CHECK(!bust_save_checksum_ok(&s), "a fresh save's checksum is not yet right");
	CHECK(strcmp((char const *)s.payload, "BUST_A_GROOVE") == 0,
		"the payload carries the signature");

	/* The per-dancer bytes. */
	for (int i = 0; i < BUST_SAVE_FLAG_COUNT; i++) {
		bust_save_set_dancer_flag(&s, i, (u8)(i + 1));
	}
	for (int i = 0; i < BUST_SAVE_FLAG_COUNT; i++) {
		CHECK(bust_save_dancer_flag(&s, i) == (u8)(i + 1),
			"the dancer %d's byte", i);
	}
	/* The master word. */
	bust_save_set_master(&s, 0x1234);
	CHECK(bust_save_master(&s) == 0x1234, "the master word round-trips");

	/* The checksum: the last word holds the XOR of the first 31. */
	u32 const sum = bust_save_checksum(&s);

	/* The write and the read. The word after the payload is the checksum. */
	CHECK(bust_save_write(&s, path), "the save is written");
	{
		u8 raw[BUST_SAVE_FILE_SIZE_CRC];
		FILE *const rf = fopen(path, "rb");
		size_t const n = rf ? fread(raw, 1, sizeof(raw), rf) : 0;
		if (rf) {
			fclose(rf);
		}
		CHECK(n == BUST_SAVE_FILE_SIZE_XOR, "a file without the CRC marker is 260 bytes (%zu)", n);
		CHECK(n >= BUST_SAVE_FILE_SIZE_XOR && rd32(raw + BUST_SAVE_PAYLOAD_SIZE) == sum,
			"the stored word is the checksum");
	}
	bust_save t;
	CHECK(bust_save_read(&t, path), "the save is read back");
	CHECK(bust_save_valid(&t), "the save read back is valid");
	CHECK(bust_save_master(&t) == 0x1234, "the master word survives");
	for (int i = 0; i < BUST_SAVE_FLAG_COUNT; i++) {
		CHECK(bust_save_dancer_flag(&t, i) == (u8)(i + 1),
			"the dancer %d's byte survives", i);
	}

	/* A missing file is a failed load, not a crash. */
	remove(path);
	CHECK(!bust_save_read(&t, path), "a missing save is a failed load");

	/* A damaged file: the signature is wrong, so it is a failed load. */
	FILE *f = fopen(path, "wb");
	if (f) {
		u8 buf[BUST_SAVE_PAYLOAD_SIZE + 4];
		memset(buf, 0, sizeof(buf));
		memcpy(buf, "NOT_A_GAME", 10);
		fwrite(buf, 1, sizeof(buf), f);
		fclose(f);
	}
	CHECK(!bust_save_read(&t, path), "a file with the wrong signature is a failed load");

	/* A file with the right signature but a broken checksum. */
	f = fopen(path, "wb");
	if (f) {
		u8 buf[BUST_SAVE_PAYLOAD_SIZE + 4];
		memset(buf, 0, sizeof(buf));
		memcpy(buf, BUST_SAVE_SIGNATURE, strlen(BUST_SAVE_SIGNATURE));
		/* a corrupted payload word, and the stale checksum */
		buf[0x30] = 0xff;
		fwrite(buf, 1, sizeof(buf), f);
		fclose(f);
	}
	CHECK(!bust_save_read(&t, path), "a file with a broken checksum is a failed load");

	/* The CRC format: 264 bytes, the CRC over all 256 payload bytes. */
	bust_save_init(&s);
	s.payload[BUST_SAVE_FORMAT_OFFSET] = BUST_SAVE_FORMAT_CRC;
	s.payload[0x90] = 0x5a;
	CHECK(bust_save_write(&s, path), "the CRC save is written");
	u8 raw[BUST_SAVE_FILE_SIZE_CRC + 4];
	f = fopen(path, "rb");
	size_t const n = f ? fread(raw, 1, sizeof(raw), f) : 0;
	if (f) {
		fclose(f);
	}
	CHECK(n == BUST_SAVE_FILE_SIZE_CRC, "a CRC save is 264 bytes (%zu)", n);
	CHECK(n == BUST_SAVE_FILE_SIZE_CRC && rd32(raw + BUST_SAVE_FILE_SIZE_XOR) == bust_save_crc(&s),
		"the CRC trailer is the CRC-32 of the payload");
	CHECK(bust_save_read(&t, path) && t.payload[0x90] == 0x5a, "the CRC save reads back");
	/* A flipped byte in each region is detected: the marker, and bytes past the XOR's reach. */
	int const offs[] = { 0xff, 0x90, 0xe3, 0x50 };
	for (int k = 0; k < 4; k++) {
		u8 dmg[BUST_SAVE_FILE_SIZE_CRC];
		memcpy(dmg, raw, sizeof(dmg));
		dmg[offs[k]] ^= 0x01;
		f = fopen(path, "wb");
		if (f) {
			fwrite(dmg, 1, sizeof(dmg), f); fclose(f);
		}
		CHECK(!bust_save_read(&t, path), "a flipped byte at 0x%02x is detected", offs[k]);
	}
	/* A CRC-marked file missing its CRC is a failed load. */
	f = fopen(path, "wb");
	if (f) {
		fwrite(raw, 1, BUST_SAVE_FILE_SIZE_XOR, f); fclose(f);
	}
	CHECK(!bust_save_read(&t, path), "a CRC-marked file without its CRC is a failed load");
	/* The earlier format (marker 2, 260 bytes) still reads. */
	bust_save_init(&s);
	s.payload[BUST_SAVE_FORMAT_OFFSET] = BUST_SAVE_FORMAT;
	s.payload[0x90] = 0x77;
	CHECK(bust_save_write(&s, path), "the old-format save is written");
	CHECK(bust_save_read(&t, path) && t.payload[0x90] == 0x77, "an old-format save still reads");

	remove(path);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
