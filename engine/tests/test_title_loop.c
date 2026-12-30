/* test_title_loop.c — the title left alone, through the real game loop under OpenGL and under Vulkan
 * (scripts/auto/title_loop.lua), given a disc tree: the title, its demo, the logos and the opening movie. No round is
 * held under the logos and the movie (the demo's goes before them, with its song: main.c demo_input) nor at the title
 * (bust_setup_round_out when the front end takes over), and the movie's pictures make no texture slots (gfx.c
 * tex_reuse_slot: a movie makes and frees a texture a picture). Uncapped, without vsync and at the console's top speed:
 * the title's wait and the demo are counted in game frames, not in seconds. */
#include "auto_runs.h"

int main(int const argc, char **const argv)
{
	static auto_runs const t = { "title_loop", "title_loop", "render_hz 0\nvsync 0\n", 300, "title loop:", "title loop:" };
	return auto_runs_main(&t, argc, argv);
}
