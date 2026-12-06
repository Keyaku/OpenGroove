/* test_exe_image.c — the EXE image reader (game/exe.h) on a hand-made PS-X EXE: the header check, little-endian reads at any
 * alignment, signed reads, pointers, strings, and every read past either end of the image giving 0 / NULL / false. */
#include <stdio.h>
#include <string.h>

#include "../src/game/exe.h"
#include "../src/game/region.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

enum { BODY = 0x400 };
#define BASE BUST_EXE_LOAD_ADDR

int main(void)
{
	printf("test: the EXE image reader\n");
	bust_region_set(BUST_REGION_PAL);
	static u8 img[BUST_EXE_HEADER + BODY];
	memset(img, 0, sizeof img);
	memcpy(img, "PS-X EXE", 8);
	u8 *const body = img + BUST_EXE_HEADER;
	for (int i = 0; i < BODY; i++) {
		body[i] = (u8)(i * 3 + 1);
	}
	wr32(body + 0x10, 0x8001beefu);            /* a pointer */
	wr16(body + 0x20, 0xff80);                 /* a signed 16 */
	body[0x30] = 0x85;                         /* a signed 8 */
	memcpy(body + 0x40, "hello world", 12);    /* a string with its NUL */
	memset(body + BODY - 3, 'z', 3);           /* a string that runs to the image's end */

	bust_exe e;
	CHECK(bust_exe_from_bytes(&e, img, sizeof img) && e.size == sizeof img && e.data == img, "a PS-X EXE is accepted");
	CHECK(!bust_exe_from_bytes(&e, img, BUST_EXE_HEADER - 1), "shorter than the header is refused");
	static u8 bad[BUST_EXE_HEADER];
	memcpy(bad, img, 8);
	bad[3] = 'x';
	CHECK(!bust_exe_from_bytes(&e, bad, sizeof bad), "a wrong magic is refused");
	CHECK(!bust_exe_from_bytes(NULL, img, sizeof img) && !bust_exe_from_bytes(&e, NULL, 100), "NULL arguments are refused");
	CHECK(bust_exe_from_bytes(&e, img, BUST_EXE_HEADER), "a header-only image is a (empty) EXE");
	CHECK(!bust_exe_has(&e, BASE, 1), "and holds no bytes");
	CHECK(bust_exe_from_bytes(&e, img, sizeof img), "reopen");

	/* reads: the address maps to the file offset + 0x800 */
	CHECK(bust_exe_u8(&e, BASE) == body[0] && bust_exe_u8(&e, BASE + 7) == body[7], "u8 at the load address");
	CHECK(bust_exe_u16(&e, BASE + 5) == rd16(body + 5) && bust_exe_u32(&e, BASE + 9) == rd32(body + 9), "unaligned u16 / u32 are little-endian");
	CHECK(bust_exe_u32(&e, BASE + 0x10) == 0x8001beefu && bust_exe_ptr(&e, BASE + 0x10) == 0x8001beefu, "a pointer on PAL is its own");
	CHECK(bust_exe_s16(&e, BASE + 0x20) == -128 && bust_exe_u16(&e, BASE + 0x20) == 0xff80, "s16 sign (%d)", bust_exe_s16(&e, BASE + 0x20));
	CHECK(bust_exe_s8(&e, BASE + 0x30) == (s8)0x85 && bust_exe_u8(&e, BASE + 0x30) == 0x85, "s8 sign (%d)", bust_exe_s8(&e, BASE + 0x30));
	CHECK(bust_exe_bytes(&e, BASE + 0x40, 12) == body + 0x40 && !memcmp(bust_exe_bytes(&e, BASE + 0x40, 5), "hello", 5), "bytes points into the image");

	/* the ends: the last byte reads, one past does not */
	CHECK(bust_exe_has(&e, BASE, BODY) && !bust_exe_has(&e, BASE, BODY + 1), "has: the whole body, not one more");
	CHECK(bust_exe_has(&e, BASE + BODY - 1, 1) && !bust_exe_has(&e, BASE + BODY, 1), "has: the last byte, not the next");
	CHECK(bust_exe_u8(&e, BASE + BODY - 1) == 'z' && bust_exe_u8(&e, BASE + BODY) == 0, "u8 at the end and past it");
	CHECK(bust_exe_u16(&e, BASE + BODY - 1) == 0 && bust_exe_u32(&e, BASE + BODY - 3) == 0 && bust_exe_u32(&e, BASE + BODY - 4) != 0, "a read straddling the end is 0");
	CHECK(bust_exe_bytes(&e, BASE + BODY - 4, 5) == NULL && bust_exe_bytes(&e, BASE + BODY - 4, 4) != NULL, "bytes: the table must fit");
	CHECK(!bust_exe_has(&e, BASE - 1, 1) && bust_exe_u8(&e, BASE - 1) == 0 && bust_exe_u32(&e, 0) == 0, "below the load address nothing reads");
	CHECK(!bust_exe_has(&e, 0xffffffffu, 2) && bust_exe_u32(&e, 0xfffffffeu) == 0, "an address at the top of the space wraps to nothing");
	CHECK(bust_exe_u8(NULL, BASE) == 0 && bust_exe_u32(NULL, BASE) == 0 && !bust_exe_has(NULL, BASE, 1) && bust_exe_bytes(NULL, BASE, 1) == NULL, "a NULL image reads nothing");
	bust_exe const z = { NULL, 0 };
	CHECK(!bust_exe_has(&z, BASE, 1) && bust_exe_u16(&z, BASE) == 0, "an image with no data reads nothing");

	/* strings */
	char s[32];
	bust_exe_string(&e, BASE + 0x40, s, sizeof s);
	CHECK(!strcmp(s, "hello world"), "a string (%s)", s);
	bust_exe_string(&e, BASE + 0x40, s, 6);
	CHECK(!strcmp(s, "hello"), "a string cut to the buffer (%s)", s);
	bust_exe_string(&e, BASE + 0x40, s, 1);
	CHECK(s[0] == 0, "a one-byte buffer holds the NUL");
	bust_exe_string(&e, BASE + BODY - 3, s, sizeof s);
	CHECK(!strcmp(s, "zzz"), "a string cut at the image's end (%s)", s);
	bust_exe_string(&e, BASE + BODY + 10, s, sizeof s);
	CHECK(s[0] == 0, "a string past the end is empty");

	/* the NTSC edition reads the same address through its own map: a PAL address with no mapping in an image too small stays 0 */
	bust_region_set(BUST_REGION_NTSC_U);
	(void)bust_exe_u32(&e, BASE + 0x10);   /* the translated read stays inside the image or gives 0 */
	CHECK(bust_exe_has(&e, BASE - 0x10000, 4) == false, "NTSC: below the image is nothing");
	bust_region_set(BUST_REGION_PAL);

	if (failures) {
		printf("%d failure(s)\n", failures); return 1;
	}
	printf("OK\n");
	return 0;
}
