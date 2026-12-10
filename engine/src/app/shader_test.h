/* shader_test.h — the SHADERS page's BENCHMARK screen: what the chosen shader effects cost on this device, measured when
 * the player asks for it (the page's BENCHMARK, Start, then YES) and nowhere else. The measurement itself is main.c's
 * (shader_test_step: one step a pass, the screen drawn between them); this screen says which step runs, how far the test
 * is, and at the end the frame rates with and without the effects. .claude/docs/engine/SHADERS.md "Cost". */
#ifndef BUST_APP_SHADER_TEST_H
#define BUST_APP_SHADER_TEST_H

#include "../gfx/gfx.h"
#include "../util/bust_a_groove.h"
#include "frontend_draw.h"

typedef enum {
	BUST_STEST_LOADING,    /* the test's battle frame read and set up */
	BUST_STEST_WITHOUT,    /* timed without the effects */
	BUST_STEST_COMPILING,  /* the effects compiled and set on the test's back end */
	BUST_STEST_WITH,       /* timed with them */
	BUST_STEST_DONE,       /* the frame rates shown, OK */
	BUST_STEST_FAILED,     /* the test could not run, OK */
} bust_shader_test_stage;

typedef struct bust_shader_test {
	bool open;
	bool stop;          /* BACK while it measures: main.c ends the test at its next step */
	int stage;          /* bust_shader_test_stage */
	int permille;       /* how far the test is */
	int fps_with, fps_without;
	bool slow;          /* renderer_bench.h bust_bench_shader_slow */
	int cue;            /* the menus' sound of the last input, 0 none */
	bool drawn_art;     /* this frame's drawing had the disc's art: the plain text stays off */
} bust_shader_test;

void bust_shader_test_open(bust_shader_test *t);
void bust_shader_test_close(bust_shader_test *t);
/* The measurement's progress and its end (main.c). */
void bust_shader_test_progress(bust_shader_test *t, int stage, int permille);
void bust_shader_test_result(bust_shader_test *t, int fps_with, int fps_without, bool slow);
void bust_shader_test_fail(bust_shader_test *t);
/* The pad: once the test has ended, Cross, Start or BACK closes the screen; while it measures, BACK stops it. True when
 * the input was taken. */
bool bust_shader_test_input(bust_shader_test *t, u32 buttons);
/* A click or a tap on a row: true on the OK row (the confirm goes through). */
bool bust_shader_test_point(bust_shader_test const *t, int row);
/* The screen in the disc's art (the frame's list), else, after the frame, in the plain text of the settings pages
 * without game data. */
void bust_shader_test_draw_art(bust_shader_test *t, bust_renderer *r, bust_fe_art const *art, u32 ticks);
void bust_shader_test_draw(bust_shader_test *t, bust_renderer *r);

#endif
