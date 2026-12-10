/* spirv — one of the Vulkan back end's shaders (GLSL 450) compiled to SPIR-V with the engine's compiler (glslang:
 * src/gfx/shc.h), for tools/vk_spirv.sh, which writes the words into src/gfx/vk/spirv.h.
 *   build/spirv IN.vert|IN.frag OUT.spv [DEFINE...]   (each DEFINE as `#define DEFINE 1` before the text)
 * The words are written little-endian. Exit 1 with the compiler's message when the text does not compile. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/gfx/shc.h"
#include "../../src/util/bust_a_groove.h"

enum { DEFINES_MAX = 8 };

static char *read_all(char const *const path, size_t *const len)
{
	FILE *const f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	char *text = NULL;
	if (fseek(f, 0, SEEK_END) == 0) {
		long const n = ftell(f);
		text = n >= 0 && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)n + 1) : NULL;
		if (text && fread(text, 1, (size_t)n, f) != (size_t)n) {
			free(text);
			text = NULL;
		}
		*len = n >= 0 ? (size_t)n : 0;
	}
	fclose(f);
	return text;
}

int main(int const argc, char **const argv)
{
	if (argc < 3 || argc - 3 > DEFINES_MAX) {
		fprintf(stderr, "usage: spirv IN.vert|IN.frag OUT.spv [DEFINE...] (up to %d)\n", DEFINES_MAX);
		return 2;
	}
	char const *const in = argv[1];
	size_t const n = strlen(in);
	bool const vertex = n > 5 && !strcmp(in + n - 5, ".vert");
	if (!vertex && !(n > 5 && !strcmp(in + n - 5, ".frag"))) {
		fprintf(stderr, "spirv: %s: a .vert or a .frag\n", in);
		return 2;
	}
	size_t len = 0;
	char *const text = read_all(in, &len);
	if (!text) {
		fprintf(stderr, "spirv: %s cannot be read\n", in);
		return 1;
	}
	char const *defines[DEFINES_MAX];
	for (int k = 3; k < argc; k++) {
		defines[k - 3] = argv[k];
	}
	char err[600] = "";
	size_t words = 0;
	u32 *const spv = bust_shc_compile(text, len, vertex ? BUST_SHC_VERTEX : BUST_SHC_FRAGMENT, defines, argc - 3, &words, err, sizeof err);
	free(text);
	bust_shc_release(false);
	if (!spv) {
		fprintf(stderr, "spirv: %s: %s\n", in, err);
		return 1;
	}
	u8 *const raw = malloc(words * 4);
	FILE *const f = raw ? fopen(argv[2], "wb") : NULL;
	bool ok = f != NULL;
	if (ok) {
		for (size_t k = 0; k < words; k++) {
			wr32(raw + k * 4, spv[k]);
		}
		ok = fwrite(raw, 4, words, f) == words;
		ok = fclose(f) == 0 && ok;
	}
	free(raw);
	bust_free(spv);
	if (!ok) {
		fprintf(stderr, "spirv: %s cannot be written\n", argv[2]);
		return 1;
	}
	return 0;
}
