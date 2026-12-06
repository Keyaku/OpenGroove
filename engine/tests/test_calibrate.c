/* test_calibrate.c — the SOUND DELAY's calibration (app/calibrate.h): when a clap is due, what moves it, and what its three
 * rows do; the heard clap's place on the bar is the output's real delay less the slider's. */
#include <math.h>
#include <stdio.h>

#include "../src/app/calibrate.h"
#include "../src/app/ui_sounds.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* Where the line is seen (0..1) as the first clap after `from` is heard, on an output that takes `real` seconds, the system
 * telling `told` of them; the passes `dt` apart. */
static double heard_at(bust_calibrate *c, double *now, double told, double const real, double picture, double const dt)
{
	double wait;
	while (!bust_calibrate_due(c, *now, told, picture, &wait)) {
		*now += dt;
	}
	return bust_calibrate_line(c, *now + wait + real - picture);
}

int main(void)
{
	printf("test: the sound delay's calibration\n");
	bust_settings *const s = bust_settings_create();
	static bust_calibrate c;
	/* the engine's own clap (no disc) */
	bust_sound_bank bank;
	CHECK(bust_announcer_fallback_bank(&bank), "the bank without a disc builds");
	bust_sfx *const sfx = bust_sfx_create(&bank);
	double const told = 0.09, extra = 0.15, picture = 0.0125;
	bust_calibrate_open(&c, s, sfx, 10.0);
	double loud = 0.0;
	for (u32 i = 0; c.clap && i < c.clap_rate / 25; i++) {
		loud += (double)c.clap[i] * c.clap[i];
	}
	loud = c.clap ? sqrt(loud / (c.clap_rate / 25)) * c.clap_volume / 128.0 : 0.0;
	CHECK(c.clap_frames > c.clap_rate / 4 && loud > 4000.0 && loud < 7000.0, "a clap as loud as the disc's (%.0f)", loud);
	CHECK(c.open && c.value == 0, "it opens on the setting (%d)", c.value);
	double now = 10.0;
	double at = heard_at(&c, &now, told, told + extra, picture, 1.0 / 120.0);
	CHECK(fabs(at - (BUST_CALIBRATE_GREEN + extra / BUST_CALIBRATE_PERIOD)) < 0.002, "at 0 ms the clap is heard past the green by the delay (%.4f)", at);
	for (int i = 0; i < 30; i++) {
		CHECK(bust_calibrate_input(&c, BUST_PAD_RIGHT), "Right is taken");
	}
	CHECK(c.value == 150, "30 steps are 150 ms (%d)", c.value);
	for (int i = 0; i < 5; i++) {
		at = heard_at(&c, &now, told, told + extra, picture, 1.0 / (30.0 + 25.0 * i));
		CHECK(fabs(at - BUST_CALIBRATE_GREEN) < 0.002, "at the output's own delay it is heard in the middle of the green (%.4f)", at);
	}
	CHECK(bust_settings_bt_delay(s) == 0, "the setting waits for APPLY");
	bust_calibrate_input(&c, BUST_PAD_DOWN);
	bust_calibrate_input(&c, BUST_PAD_CROSS);
	CHECK(!c.open && bust_settings_bt_delay(s) == 150, "APPLY keeps it (%d)", bust_settings_bt_delay(s));
	bust_calibrate_open(&c, s, sfx, now);
	bust_calibrate_slide(&c, 1000);
	CHECK(c.value == BUST_BT_DELAY_MAX, "the slider's end (%d)", c.value);
	bust_calibrate_slide(&c, 0);
	CHECK(c.value == BUST_BT_DELAY_MIN, "its start (%d)", c.value);
	bust_calibrate_input(&c, BUST_PAD_LEFT);
	CHECK(c.value == BUST_BT_DELAY_MIN, "it stops there (%d)", c.value);
	bust_calibrate_input(&c, BUST_PAD_UP);
	bust_calibrate_input(&c, BUST_PAD_CROSS);
	CHECK(!c.open && bust_settings_bt_delay(s) == 150, "DISCARD leaves the setting");
	bust_calibrate_open(&c, s, sfx, now);
	bust_calibrate_slide(&c, 500);
	bust_calibrate_input(&c, BUST_PAD_BACK);
	CHECK(!c.open && bust_settings_bt_delay(s) == 150, "BACK is DISCARD");
	/* a clap whose moment went by long ago is left out, not played late */
	bust_calibrate_open(&c, s, sfx, 0.0);
	double wait;
	CHECK(!bust_calibrate_due(&c, 0.5 + 20.25 * BUST_CALIBRATE_PERIOD, 0.0, 0.0, &wait) && c.next == 20, "the missed passes are skipped (%ld)", c.next);
	bust_calibrate_close(&c);
	bust_sfx_destroy(sfx);
	bust_sound_bank_free(&bank);
	bust_settings_destroy(s);
	if (failures) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("OK\n");
	return 0;
}
