/* crc32.c — see crc32.h. */
#include "crc32.h"

/* table[0] is the byte-at-a-time table; table[k][n] is the CRC of the byte n followed by k zero bytes, so that four
 * bytes go through in one step (four look-ups that do not wait for one another) instead of four in a chain. */
enum { STEP = 4 };
static u32 table[STEP][256];
static bool ready;

static void make_table(void)
{
	for (u32 n = 0; n < 256; n++) {
		u32 c = n;
		for (int k = 0; k < 8; k++) {
			c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
		}
		table[0][n] = c;
	}
	for (u32 n = 0; n < 256; n++) {
		for (int k = 1; k < STEP; k++) {
			table[k][n] = table[0][table[k - 1][n] & 0xff] ^ (table[k - 1][n] >> 8);
		}
	}
	ready = true;
}

u32 bust_crc32(u32 crc, void const *const data, size_t const n)
{
	if (!ready) {
		make_table();
	}
	u8 const *p = (u8 const *)data;
	size_t left = n;
	crc = ~crc;
	for (; left >= STEP; left -= STEP, p += STEP) {
		u32 const w = crc ^ rd32(p);
		crc = table[3][w & 0xff] ^ table[2][w >> 8 & 0xff] ^ table[1][w >> 16 & 0xff] ^ table[0][w >> 24];
	}
	for (; left; left--, p++) {
		crc = table[0][(crc ^ *p) & 0xff] ^ (crc >> 8);
	}
	return ~crc;
}

u32 bust_adler32(u32 const adler, void const *const data, size_t const n)
{
	u8 const *const p = (u8 const *)data;
	u32 a = adler & 0xffff, b = adler >> 16;
	for (size_t i = 0; i < n; i++) {
		a = (a + p[i]) % 65521u;
		b = (b + a) % 65521u;
	}
	return (b << 16) | a;
}
