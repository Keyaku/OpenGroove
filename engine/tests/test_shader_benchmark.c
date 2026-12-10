/* test_shader_benchmark.c — the SHADERS page's BENCHMARK the player's way, under OpenGL and under Vulkan: the game itself,
 * off screen, runs scripts/auto/shader_benchmark.lua (BENCHMARK off without an effect; Start asks; NO measures nothing;
 * YES runs the test's screen to its frame rates and OK closes it; BACK stops one under way; a round started after it has
 * no measurement behind its loading page). The script's failures make the game exit 1. Each run has a settings file of
 * its own in this test's scratch configuration, at the game's normal rate (the menus read their input on their ticks).
 * Needs the disc tree (argv[1]). */
#include "auto_runs.h"

int main(int const argc, char **const argv)
{
	static auto_runs const t = { "shader_benchmark", "shader_benchmark", "", 300, "the loading page's slowest pass", "shader test:" };
	return auto_runs_main(&t, argc, argv);
}
