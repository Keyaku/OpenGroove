/* test_data_check.c — the game data's check (script/content.c data_check, bust_content_data_problems): a content root that
 * is not whole (dancers without a rig, stages without a floor) or of another version is told, and the disc's own content
 * is not.
 *   build/test_test_data_check <disc tree>   (skips without one) */
#include <stdlib.h>

#include <sys/stat.h>

#include "../src/script/content.h"
#include "testutil.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void put(char const *const path, char const *const text)
{
	FILE *const f = fopen(path, "w");
	if (f) {
		fputs(text, f); fclose(f);
	}
}

static bool told(char const *const word)
{
	for (int i = 0; i < bust_content_data_problems(); i++) {
		if (strstr(bust_content_data_problem(i), word)) {
			return true;
		}
	}
	return false;
}

int main(int const argc, char **const argv)
{
	if (argc < 2 || !argv[1][0]) {
		printf("test_data_check: no disc tree, skipped\n"); return 0;
	}
	bust_assets *const as = bust_assets_open(argv[1]);
	if (!as) {
		printf("test_data_check: no disc tree, skipped\n"); return 0;
	}

	/* a root stamped with a version no engine has, holding a dancer without a rig and a stage without a floor: what the
	 * extractors left when they ran over a pack. The extraction that follows (the version differs) rewrites what it makes;
	 * the two files it does not make stay, and are told. */
	char const *const root = "/tmp/bust-test-data-check";
	char path[256];
	if (system("rm -rf /tmp/bust-test-data-check") != 0) {
		return 1;
	}
	mkdir(root, 0700);
	snprintf(path, sizeof path, "%s/dancers", root); mkdir(path, 0700);
	snprintf(path, sizeof path, "%s/stages", root); mkdir(path, 0700);
	snprintf(path, sizeof path, "%s/dancers/zzzz.bdat", root); put(path, "[dancer]\nid = 99\ncode = ZZZZ\n");
	snprintf(path, sizeof path, "%s/stages/zzzz.bdat", root); put(path, "[stage]\nid = 99\ncode = ZZZZ\n");
	snprintf(path, sizeof path, "%s/version.bdat", root); put(path, "[content]\nversion = 1\n");
	bust_content_ensure(as, "scripts", root);
	CHECK(bust_content_data_problems() >= 2, "a root with a rigless dancer and a floorless stage is told (%d problems)", bust_content_data_problems());
	CHECK(told("no rig") && told("zzzz"), "the dancer without a rig is named");
	CHECK(told("no floor"), "the stage without a floor is told");
	for (int i = 0; i < bust_content_data_problems(); i++) {
		printf("  %s\n", bust_content_data_problem(i));
	}
	snprintf(path, sizeof path, "%s/dancers/zzzz.bdat", root); remove(path);
	snprintf(path, sizeof path, "%s/stages/zzzz.bdat", root); remove(path);

	/* the same root without the two: the disc's own content, whole and of this version */
	bust_content_ensure(as, "scripts", root);
	CHECK(bust_content_data_problems() == 0, "the disc's content has no problem (%d: %s)", bust_content_data_problems(), bust_content_data_problem(0));
	if (system("rm -rf /tmp/bust-test-data-check") != 0) {
		failures++;   /* the disc's content is not left behind */
	}
	printf(failures ? "FAILED\n" : "OK\n");
	return failures != 0;
}
