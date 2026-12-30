/* test_extract_dancer.c — the hand swaps and the node maps computed by running each dancer overlay's char_event_a hook
 * (extract/extract_hands.c) equal what the content scripts hold after the write and the load; their counts per dancer are
 * 6 each, HIRO 8, none for SYOW, PET and SHOP. */
#include <stdio.h>
#include <string.h>

#include "../src/extract/extract_dancer.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

int main(int const argc, char **const argv)
{
	bust_assets *a = bust_assets_open(argc > 1 ? argv[1] : ".");
	if (!a || !bust_content_ensure_default(a)) {
		printf("no disc or content; skipped\nOK\n"); return 0;
	}
	size_t exe_size = 0;
	u8 const *exe = bust_assets_file(a, "SCES_013.13", &exe_size);
	int total = 0;
	for (int id = 0; id < BUST_ROSTER_DISC; id++) {
		bust_char_def const *c = bust_content_dancer(bust_content_get(), id);
		size_t sz = 0;
		u8 const *dfs = bust_assets_file(a, c->texture[0][0], &sz);
		bust_hand_def h[BUST_CONTENT_HAND_SWAPS];
		int n = bust_extract_hands(exe, exe_size, dfs, sz, id, h, BUST_CONTENT_HAND_SWAPS);
		if (n < 0) {
			n = 0;
		}
		int bad = n != c->hand_count;
		for (int k = 0; k < n && k < c->hand_count; k++) {
			if (h[k].cmd != c->hands[k].cmd || h[k].parent != c->hands[k].parent || h[k].child != c->hands[k].child) {
				bad++;
			}
		}
		int const want = !strcmp(c->code, "HIRO") ? 8 : !strcmp(c->code, "SYOW") || !strcmp(c->code, "PET") || !strcmp(c->code, "SHOP") ? 0 : 6;
		total += n;
		printf("  %s: %d swaps computed, %d in the scripts, %d differ\n", c->code, n, c->hand_count, bad);
		CHECK(!bad && n == want, "%s's hand swaps round-trip (%d, want %d)", c->code, n, want);
		s8 map[30];
		bool const got = bust_extract_node_map(exe, exe_size, dfs, sz, id, map);
		CHECK(got && c->has_node_map && !memcmp(map, c->node_map, 30), "%s's node map round-trips", c->code);
		if (!strcmp(c->code, "HIRO") || !strcmp(c->code, "PINK")) {
			bool ident = true;
			for (int k = 0; k < 30; k++) {
				ident &= map[k] == (k < 19 ? k : -1);
			}
			CHECK(ident, "%s's node map is the identity over groups 0..18", c->code);
		}
	}
	printf("  %d swaps in all\n", total);
	bust_assets_close(a);
	printf("%s\n", failures ? "FAILURES" : "OK");
	return failures ? 1 : 0;
}
