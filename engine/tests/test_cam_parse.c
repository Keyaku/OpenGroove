/* test_cam_parse.c — the camera-path parser (model/stage.c bust_cam_parse) on hand-made bins, no disc: the four record
 * modes camera_path_fetch (0x80016f14) reads, the section's own target when bit 14 is clear, the roll with bit 15, and the
 * strict checks that make it the detector of the camera bin. */
#include <stdio.h>
#include <string.h>

#include "../src/model/stage.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static size_t put16(u8 *const b, size_t o, s32 const v) { b[o] = (u8)v; b[o + 1] = (u8)(v >> 8); return o + 2; }
static size_t put32(u8 *const b, size_t o, u32 const v) { o = put16(b, o, (s32)(v & 0xffff)); return put16(b, o, (s32)(v >> 16)); }

int main(void)
{
	u8 bin[256];
	size_t o = 0;
	/* mode 0: count 3, the section's target (7, 8, 9), eyes (i, 10 i, 100 i): size 10 + 3 x 6 = 28 */
	o = put32(bin, o, 28);
	o = put16(bin, o, 3);
	o = put16(bin, o, 0x0000);
	o = put16(bin, o, 7); o = put16(bin, o, 8); o = put16(bin, o, 9);
	for (int i = 0; i < 3; i++) {
		o = put16(bin, o, i); o = put16(bin, o, 10 * i); o = put16(bin, o, 100 * i);
	}
	/* mode 3: count 2, eye, target, roll: size 4 + 2 x 14 = 32 */
	o = put32(bin, o, 32);
	o = put16(bin, o, 2);
	o = put16(bin, o, 0xc000);
	for (int i = 0; i < 2; i++) {
		o = put16(bin, o, -i); o = put16(bin, o, -2 * i); o = put16(bin, o, -3 * i);
		o = put16(bin, o, 50 + i); o = put16(bin, o, 60 + i); o = put16(bin, o, 70 + i);
		o = put16(bin, o, 0x100 * (i + 1));
	}
	o = put32(bin, o, 0);

	bust_cam_path cam;
	CHECK(bust_cam_parse(&cam, bin, o) == 2, "two sections");
	bust_cam_section const *const s0 = &cam.sections[0], *const s1 = &cam.sections[1];
	CHECK(s0->record_count == 3 && s0->records[2].eye[0] == 2 && s0->records[2].eye[1] == 20 && s0->records[2].eye[2] == 200,
		"mode 0: the eyes at a stride of 6");
	CHECK(s0->records[1].target[0] == 7 && s0->records[1].target[1] == 8 && s0->records[1].target[2] == 9 && !s0->records[1].has_roll,
		"mode 0: every record takes the section's target, no roll");
	CHECK(s1->record_count == 2 && s1->records[1].eye[2] == -3 && s1->records[1].target[0] == 51 && s1->records[1].target[2] == 71,
		"mode 3: eye and target per record at a stride of 14");
	CHECK(s1->records[0].has_roll && s1->records[0].roll == 0x100 && s1->records[1].roll == 0x200, "mode 3: the roll");

	bust_cam_free(&cam);
	CHECK(cam.count == 0 && !cam.records, "freed: empty");

	/* the detector stays strict: a size that does not fit the mode, trailing bytes */
	u8 bad[256];
	memcpy(bad, bin, o);
	put32(bad, 0, 30);
	CHECK(bust_cam_parse(&cam, bad, o) == 0, "a size off the mode's is refused");
	CHECK(bust_cam_parse(&cam, bin, o + 2) == 0, "trailing bytes: refused");

	/* mode 2, the section's target and a roll per 8-byte record: count 1 is the last block (10 + 8 is not a multiple of 4;
	 * the walker's size & ~3 step puts the terminator two bytes into the record, here written as zeros) */
	o = 0;
	o = put32(bin, o, 18);
	o = put16(bin, o, 1);
	o = put16(bin, o, 0x8000);
	o = put16(bin, o, 1); o = put16(bin, o, 2); o = put16(bin, o, 3);
	o = put16(bin, o, 40); o = put16(bin, o, 41); o = put16(bin, o, 0);
	o = put16(bin, o, 0); put16(bin, o, 0);
	CHECK(bust_cam_parse(&cam, bin, 4 + (18 & ~3u) + 4) == 1 && cam.sections[0].records[0].eye[1] == 41
		&& cam.sections[0].records[0].target[2] == 3 && cam.sections[0].records[0].has_roll && cam.sections[0].records[0].roll == 0,
		"mode 2: the eye, the section's target and the roll at +6");

	bust_cam_free(&cam);

	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
