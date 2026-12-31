/* test_loading_frames.c — the loading page seen frame by frame, through the real game loop under OpenGL and under Vulkan
 * (scripts/auto/loading_frames.lua), given a disc tree. The page stands still from its first frame to its last, so every
 * frame is the same file: no touch bar of the select or buttons of the last round over the first one (main.c
 * round_load_begin), none drawn with the places its textures had before the round's build packed the GPU's atlas again
 * (main.c loading_build), and the lettering smoothed in all of them. With a touch screen's buttons, on a screen on its side
 * and an upright one, and with the settings that fill the atlas: the textures and the lettering at 4X. Under Vulkan the
 * window's own picture is compared too (its pixels, with the buttons' layer). The script checks that the round then opens
 * with its HUD (battle.h BUST_ROUND_COVERED_TICKS). */
#include "auto_runs.h"

/* The whole file, its length in *n; NULL when it cannot be read. */
static char *file_read(char const *const path, long *const n)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	char *data = NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (*n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0) {
		data = malloc((size_t)*n);
		if (data && fread(data, 1, (size_t)*n, f) != (size_t)*n) {
			free(data);
			data = NULL;
		}
	}
	fclose(f);
	return data;
}

/* One page's frames, FIRST to LAST with `end` after the number, each against the one in the middle: how many are unlike it. */
static int page_check(char const *const dir, char const *const run, int const page, int const first, int const last, char const *const end)
{
	char path[2200];
	long want = 0;
	snprintf(path, sizeof path, "%s/page-%05d%s", dir, (first + last) / 2, end);
	char *const still = file_read(path, &want);
	if (!still) {
		printf("FAIL: %s: page %d has no frame %s\n", run, page, path);
		return 1;
	}
	int bad = 0;
	for (int i = first; i <= last; i++) {
		long n = 0;
		snprintf(path, sizeof path, "%s/page-%05d%s", dir, i, end);
		char *const one = file_read(path, &n);
		if (!one || n != want || memcmp(one, still, (size_t)n) != 0) {
			printf("FAIL: %s: page %d: frame %d of %d is another picture (%s)\n", run, page, i - first + 1, last - first + 1, path);
			bad++;
		} else {
			remove(path);   /* the game's pictures, kept only for a failure */
		}
		free(one);
	}
	printf("%s: page %d%s: %d frames, %d unlike the rest\n", run, page, end, last - first + 1, bad);
	free(still);
	return bad;
}

/* The pages' frames, by the numbers the script logged. */
static int frames_check(char const *const dir, char const *const run)
{
	char path[2200], line[1024];
	int pages = 0, bad = 0, first, last;
	snprintf(path, sizeof path, "%s/out.txt", dir);
	FILE *const o = fopen(path, "r");
	while (o && fgets(line, sizeof line, o)) {
		char const *const at = strstr(line, "loading frames:");
		if (!at || sscanf(at, "loading frames: %d to %d", &first, &last) != 2) {
			continue;
		}
		pages++;
		bad += page_check(dir, run, pages, first, last, ".png");
		if (!strcmp(run, "Vulkan")) {
			bad += page_check(dir, run, pages, first, last, ".png.shown.png");
		}
	}
	if (o) {
		fclose(o);
	}
	if (pages != 2) {
		printf("FAIL: %s: %d pages where the script loads two rounds\n", run, pages);
		bad++;
	}
	return bad;
}

#define SETTINGS "preset 2\nrender_hz 60\nvsync 0\ntex_upscale 4\nfont_smooth 1\ntouch_buttons 1\nerror_line 0\nshow_logos 0\nshow_intro 0\n"

int main(int const argc, char **const argv)
{
	static auto_runs const wide = { "loading_frames", "loading_frames", SETTINGS "window 960 440\nwindow_of_type 0 960 440\n", 120, "loading frames: done",
		"loading frames:" };
	static auto_runs const tall = { "loading_frames_tall", "loading_frames", SETTINGS "window 400 760\nwindow_of_type 0 400 760\n", 120, "loading frames: done",
		"loading frames:" };
	char const *const env = "BUST_TOUCH_SIM=1 BUST_MOBILE_SIM=2 BUST_SHOT_SHOWN=1";
	int const a = auto_runs_checked(&wide, env, frames_check, argc, argv);
	return auto_runs_checked(&tall, env, frames_check, argc, argv) || a;
}
