/* test_settings_sweep.c — every settings change a player can make, made the player's way and timed: the game itself,
 * off screen, runs scripts/auto/settings_sweep.lua under OpenGL and under Vulkan (each options page's every tab, row and
 * value applied as the page applies it, every shader picked and its every parameter, then a round with them on). A loop
 * pass over the script's budget after a change is a freeze in the menus and fails the test (the script's failures make
 * the game exit 1). Each run has a settings file of its own in this test's scratch configuration, uncapped and without
 * vsync, so the sweep is not paced by a display. Needs the disc tree (argv[1]). */
#include "auto_runs.h"

int main(int const argc, char **const argv)
{
	static auto_runs const t = { "settings_sweep", "settings_sweep", "render_hz 0\nvsync 0\n", 900, "settings sweep:", NULL };
	return auto_runs_main(&t, argc, argv);
}
