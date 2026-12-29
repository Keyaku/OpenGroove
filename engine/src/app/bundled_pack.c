/* bundled_pack.c — see bundled_pack.h. */
#include "bundled_pack.h"

#include <stdio.h>
#include <string.h>

#include <sys/stat.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>

#include "../game/region.h"
#include "disc_setup.h"
#include "paths.h"

bool bust_bundled_pack_find(char *src, size_t const n, u64 *size)
{
#ifdef __ANDROID__
	snprintf(src, n, "%s", BUST_BUNDLED_PACK_NAME);   /* a relative name: SDL reads it from the APK's assets */
#else
	char const *const base = SDL_GetBasePath();
	if (!base) {
		return false;
	}
	snprintf(src, n, "%s%s", base, BUST_BUNDLED_PACK_NAME);
#endif
	SDL_IOStream *const io = SDL_IOFromFile(src, "rb");
	if (!io) {
		return false;
	}
	Sint64 const s = SDL_GetIOSize(io);
	SDL_CloseIO(io);
	if (s <= 0) {
		return false;
	}
	if (size) {
		*size = (u64)s;
	}
	return true;
}

bool bust_bundled_pack_copy(char const *src, char const *const dest, void (*progress)(void *user, int done_mb, int total_mb), void *const user)
{
	SDL_IOStream *const in = SDL_IOFromFile(src, "rb");
	if (!in) {
		return false;
	}
	Sint64 const size = SDL_GetIOSize(in);
	struct stat st;
	if (size > 0 && stat(dest, &st) == 0 && (Sint64)st.st_size == size) {
		SDL_CloseIO(in); return true;
	}
	char tmp[1200];
	snprintf(tmp, sizeof tmp, "%s.part", dest);
	FILE *const out = fopen(tmp, "wb");
	if (!out) {
		SDL_CloseIO(in); return false;
	}
	enum { BLOCK = 1 << 20 };
	u8 *const buf = bust_alloc(BLOCK);
	Sint64 copied = 0;
	size_t got;
	bool ok = buf != NULL;
	while (ok && (got = SDL_ReadIO(in, buf, BLOCK)) > 0) {
		if (fwrite(buf, 1, got, out) != got) {
			ok = false; break;
		}
		copied += (Sint64)got;
		if (progress) {
			progress(user, (int)(copied >> 20), (int)(size >> 20));
		}
	}
	bust_free(buf);
	SDL_CloseIO(in);
	if (fclose(out) != 0 || copied != size) {
		ok = false;
	}
	if (!ok || !bust_replace_file(tmp, dest)) {
		remove(tmp); return false;
	}
	return true;
}

bool bust_bundled_pack_install_desktop(void)
{
	char src[1200];
	u64 size = 0;
	if (!bust_bundled_pack_find(src, sizeof src, &size)) {
		return false;
	}
	bust_pack_info info;
	if (!bust_pack_info_read(src, &info) || info.region >= BUST_REGION_COUNT) {
		bust_warnf("bundled pack %s: not a pack\n", src); return false;
	}
	char dest[1200];
	bust_pack_path_for(info.region, dest, sizeof dest);
	struct stat st;
	if (stat(dest, &st) == 0 && (u64)st.st_size == size) {
		return false;   /* installed before */
	}
	if (!bust_make_dirs(bust_packs_dir())) {
		return false;
	}
	bust_infof("installing the bundled pack into %s\n", dest);
	if (!bust_bundled_pack_copy(src, dest, NULL, NULL)) {
		bust_errorf("cannot install the bundled pack into %s\n", dest); return false;
	}
	char last[1200];
	snprintf(last, sizeof last, "%slast_disc", bust_data_dir());
	FILE *const lf = fopen(last, "w");
	if (lf) {
		fprintf(lf, "%s\n", dest); fclose(lf);
	}
	return true;
}
