/* crc32.c — see crc32.h. */
#include "crc32.h"

static u32 table[256];
static bool ready;

static void make_table(void)
{
	for (u32 n = 0; n < 256; n++) {
		u32 c = n;
		for (int k = 0; k < 8; k++) {
			c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
		}
		table[n] = c;
	}
	ready = true;
}

u32 bust_crc32(u32 crc, void const *const data, size_t const n)
{
	if (!ready) {
		make_table();
	}
	u8 const *const p = (u8 const *)data;
	crc = ~crc;
	for (size_t i = 0; i < n; i++) {
		crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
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
