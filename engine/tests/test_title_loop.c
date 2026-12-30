/* test_title_loop.c — the title left alone, through the real game loop (scripts/auto/title_loop.lua), given a disc tree:
 * the title, its demo, the logos and the opening movie. No round is held under the logos and the movie (the demo's goes
 * before them, with its song: main.c demo_input) nor at the title (bust_setup_round_out when the front end takes over),
 * and the movie's pictures make no texture slots (gfx.c tex_reuse_slot: a movie makes and frees a texture a picture). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_title_loop: no disc tree given: skipped\nOK\n");
		return 0;
	}
	char const *const out_path = "build/test-run/title_loop.out";
	char cmd[2048];
	snprintf(cmd, sizeof cmd, "mkdir -p build/test-run && SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy timeout 600 ./build/bust_a_groove --disc '%s' "
		"--auto scripts/auto/title_loop.lua > %s 2>&1", argv[1], out_path);
	int const rc = system(cmd);
	static char out[1 << 18];
	FILE *const f = fopen(out_path, "r");
	size_t const n = f ? fread(out, 1, sizeof out - 1, f) : 0;
	if (f) {
		fclose(f);
	}
	out[n] = 0;
	for (char const *l = out; l && *l;) {
		char const *const e = strchr(l, '\n');
		if (!strncmp(l, "auto:", 5) || !strncmp(l, "FAIL", 4) || !strncmp(l, "title loop:", 11)) {
			printf("  %.*s\n", e ? (int)(e - l) : (int)strlen(l), l);
		}
		l = e ? e + 1 : NULL;
	}
	CHECK(rc == 0, "the run passes its own checks (exit %d)", rc);
	CHECK(strstr(out, "title loop: ") != NULL, "the turn was played to its end");
	remove(out_path);
	if (failures) {
		printf("test_title_loop: %d FAILED\n", failures);
		return 1;
	}
	printf("test_title_loop: OK\n");
	return 0;
}
