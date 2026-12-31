/* test_loading_frames.c — the loading page seen frame by frame, through the real game loop under OpenGL and under Vulkan
 * (scripts/auto/loading_frames.lua), given a disc tree. The page stands still from its first frame to its last, so every
 * frame is the same file: no touch bar of the select over the first one (main.c round_load_begin), and none drawn with the
 * places its textures had before the round's build packed the GPU's atlas again (main.c loading_build). With a touch
 * screen's buttons, and with the settings that fill the atlas: the textures and the lettering at 4X. */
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

/* The page's frames, by the numbers the script logged, each against the one in the middle of the page. */
static int frames_check(char const *const dir, char const *const run)
{
	char path[2200], line[1024];
	int first = 0, last = -1;
	snprintf(path, sizeof path, "%s/out.txt", dir);
	FILE *const o = fopen(path, "r");
	while (o && fgets(line, sizeof line, o)) {
		char const *const at = strstr(line, "loading frames:");
		if (at && sscanf(at, "loading frames: %d to %d", &first, &last) != 2) {
			last = -1;
		}
	}
	if (o) {
		fclose(o);
	}
	long want = 0;
	snprintf(path, sizeof path, "%s/page-%05d.png", dir, (first + last) / 2);
	char *const page = file_read(path, &want);
	if (last <= first || !page) {
		printf("FAIL: %s: no frames of the page (%d to %d)\n", run, first, last);
		free(page);
		return 1;
	}
	int bad = 0;
	for (int i = first; i <= last; i++) {
		long n = 0;
		snprintf(path, sizeof path, "%s/page-%05d.png", dir, i);
		char *const one = file_read(path, &n);
		if (!one || n != want || memcmp(one, page, (size_t)n) != 0) {
			printf("FAIL: %s: frame %d of the page's %d is another picture (%s)\n", run, i - first + 1, last - first + 1, path);
			bad++;
		}
		free(one);
	}
	printf("%s: %d frames of the page, %d unlike the rest\n", run, last - first + 1, bad);
	for (int i = 1; !bad && i <= last; i++) {   /* the game's pictures, kept only for a failure */
		snprintf(path, sizeof path, "%s/page-%05d.png", dir, i);
		remove(path);
	}
	free(page);
	return bad;
}

int main(int const argc, char **const argv)
{
	static auto_runs const t = { "loading_frames", "loading_frames",
		"preset 2\nrender_hz 60\nvsync 0\ntex_upscale 4\nfont_smooth 1\ntouch_buttons 1\nerror_line 0\nshow_logos 0\nshow_intro 0\n", 120, "loading frames:",
		"loading frames:" };
	return auto_runs_checked(&t, "BUST_TOUCH_SIM=1", frames_check, argc, argv);
}
