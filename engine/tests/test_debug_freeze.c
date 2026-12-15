/* test_debug_freeze.c — the debug freeze the player's way, under OpenGL and under Vulkan: the game itself, off screen,
 * runs scripts/auto/debug_freeze.lua under ENHANCED (F9 freezes a round, N steps one game frame and freezes again, each
 * stepped frame drawn on its tick and not between two, F9 resumes). The captures at a battle tick stand on this
 * (scripts/auto/ab_shots.lua): a stepped frame drawn at the wall clock's moment differs from run to run. The script's
 * failures make the game exit 1. Needs the disc tree (argv[1]). */
#include "auto_runs.h"

int main(int const argc, char **const argv)
{
	static auto_runs const t = { "debug_freeze", "debug_freeze", "preset 3\nshow_logos 0\nshow_intro 0\n", 120, "debug freeze: done", "step:" };
	return auto_runs_main(&t, argc, argv);
}
