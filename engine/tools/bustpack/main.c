/* bustpack — converts the user's own disc into the engine's asset pack.
 *
 *   bustpack pack   --disc DIR --out game.bustpak [--music flac] [--quick]
 *   bustpack list   game.bustpak
 *   bustpack unpack game.bustpak --out DIR
 *   bustpack verify game.bustpak --disc DIR
 *   bustpack extract IMAGE --out DIR
 *   bustpack obb    --disc DIR --out OUTDIR [--version-code N]
 *   bustpack icons  [--disc DIR | game.bustpak] --out OUTDIR
 *   bustpack bundle --release FILE (--disc DIR | --pack FILE) --out FILE   (bundle.c)
 *
 * obb writes the pack as OUTDIR/main.N.io.opengroove.engine.obb (N defaults to 1), the Android app's
 * expansion file (.claude/docs/engine/ANDROID.md): the pack itself under the name Android gives an app's OBB.
 *
 * icons writes the application icons (.claude/docs/engine/DISTRIBUTION.md): OUTDIR/steam/, OUTDIR/android/res/ (ports/android/build.sh takes
 * that tree with ICONS=OUTDIR) and OUTDIR/ios/. From the disc or the pack, the save's icon and the title's logo; with neither, the text
 * "OpenGroove". Made from the disc they are game content: write them outside the repository.
 *
 * DIR is a disc tree: the DFS directories (STAGEE, PLAYER1E, PLAYER2,
 * PLAYER3E, PLAYER4, DFS1), BIN1, the executable, and RAW XA sectors in XA/ (packed per song, in chunks: xa/songNN.xac).
 * --disc also takes a disc image (IMAGE: a .cue, a raw .bin or a cooked .iso;
 * src/format/discimg.h): it is extracted to OUT.tree/ first and the tree is
 * removed afterwards. A cooked .iso has no music or movie audio.
 * The legacy readers are used here and nowhere at run time. The format is
 * specified in .claude/docs/engine/DISTRIBUTION.md.
 *
 * The pack holds copyrighted game content: write it outside the repository.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <sys/stat.h>

#include "../../src/app/audio_export.h"
#include "../../src/app/disc_pack.h"
#include "../../src/app/icons.h"
#include "../../src/app/packs.h"
#include "../../src/app/paths.h"
#include "../../src/format/assets.h"
#include "../../src/format/discimg.h"
#include "../../src/format/music.h"
#include "../../src/game/region.h"
#include "../../src/pack/cdsector.h"
#include "../../src/pack/crc32.h"
#include "../../src/pack/deflate.h"
#include "../../src/pack/flac.h"
#include "../../src/pack/movie.h"
#include "../../src/pack/pack.h"
#include "../../src/pack/texture_png.h"
#include "../../src/script/content.h"
#include "bundle.h"

/* Two clips' samples equal (each decoded from its source when it is not resident). */
static bool same_samples(bust_sound const *a, bust_sound const *b)
{
	s16 *oa, *ob;
	s16 const *const pa = bust_sound_samples(a, &oa), *const pb = bust_sound_samples(b, &ob);
	bool const same = pa && pb && !memcmp(pa, pb, (size_t)a->frames * 2);
	bust_free(oa);
	bust_free(ob);
	return same;
}

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define dfs_dirs bust_disc_dfs_dirs
#define file_dirs bust_disc_file_dirs
#define list_dir bust_disc_list_dir
#define free_names bust_disc_free_names
static bool g_quick;        /* --quick: the songs and movies out of their coders (a larger pack, made sooner) */
static bool g_flac_music;   /* --music flac: the songs also as decoded FLAC (editable; about 2.8 times the XA's size) */

/* ── list and unpack ───────────────────────────────────────────────────────── */

static int cmd_list(char const *path)
{
	bust_pack *p = bust_pack_open(path);
	if (!p) {
		fprintf(stderr, "bustpack: cannot open %s\n", path); return 1;
	}
	for (u32 i = 0; i < bust_pack_count(p); i++) {
		printf("%-8s %10llu  %s\n", bust_pack_kind_at(p, i) == BUST_PACK_PNG ? "png" : bust_pack_kind_at(p, i) == BUST_PACK_FLAC ? "flac" : "data",
			(unsigned long long)bust_pack_size_at(p, i), bust_pack_name(p, i));
	}
	printf("%u entries\n", bust_pack_count(p));
	bust_pack_close(p);
	return 0;
}

static int cmd_unpack(char const *path, char const *out)
{
	bust_pack *p = bust_pack_open(path);
	if (!p) {
		fprintf(stderr, "bustpack: cannot open %s\n", path); return 1;
	}
	int bad = 0;
	for (u32 i = 0; i < bust_pack_count(p); i++) {
		char const *name = bust_pack_name(p, i);
		size_t n = 0;
		u8 *d = bust_pack_get(p, name, &n);
		if (!d) {
			fprintf(stderr, "bustpack: %s is damaged\n", name); bad++; continue;
		}
		char full[1200], dir[1200];
		snprintf(full, sizeof(full), "%s/%s", out, name);
		if (!strncmp(name, "cds/", 4) && bust_movie_is(d, n)) {   /* a movie: its raw sectors again, as file/<path> */
			size_t rn = 0;
			u8 *raw = bust_movie_unpack(d, n, true, &rn);
			bust_free(d);
			if (!raw) {
				fprintf(stderr, "bustpack: %s is damaged\n", name); bad++; continue;
			}
			d = raw; n = rn;
			snprintf(full, sizeof(full), "%s/file/%s", out, name + 4);
		}
		size_t const fl = strlen(full);
		bust_texture tex;
		if (!strncmp(name, "arc/", 4) && fl > 4 && !strcmp(full + fl - 4, ".tim") && bust_tim_decode(d, n, &tex)) {
			/* a texture: the disc's TIM as PNGs any tool opens (NNN.png, and NNN.pal.png for an indexed one's palettes) */
			bust_texture_pngs png;
			bool const ok = bust_texture_encode(&tex, &png);
			bust_texture_free(&tex);
			bust_free(d);
			if (!ok) {
				fprintf(stderr, "bustpack: %s does not convert\n", name); bad++; continue;
			}
			snprintf(dir, sizeof(dir), "%s", full);
			char *const sl = strrchr(dir, '/');
			if (sl) {
				*sl = 0; bust_make_dirs(dir);
			}
			if (png.pal_png) {
				char pal[1300];
				snprintf(pal, sizeof pal, "%.*s.pal.png", (int)(fl - 4), full);
				FILE *const pf = fopen(pal, "wb");
				if (pf) {
					fwrite(png.pal_png, 1, png.pal_len, pf); fclose(pf);
				} else {
					bad++;
				}
			}
			memcpy(full + fl - 4, ".png", 4);
			d = png.main_png; n = png.main_len;
			bust_free(png.pal_png);
		}
		snprintf(dir, sizeof(dir), "%s", full);
		char *const slash = strrchr(dir, '/');
		if (slash) {
			*slash = 0; bust_make_dirs(dir);
		}
		FILE *f = fopen(full, "wb");
		if (f) {
			fwrite(d, 1, n, f); fclose(f);
		} else {
			bad++;
		}
		bust_free(d);
	}
	bust_pack_close(p);
	printf("unpacked %u entries to %s\n", bust_pack_count(p) ? 1u : 0u, out);
	return bad ? 1 : 0;
}

/* ── verify ────────────────────────────────────────────────────────────────── */

typedef struct { bust_assets *pack; int bad, songs; } verify_ctx;

static bool same_texture(bust_texture const *a, bust_texture const *b)
{
	if (a->w != b->w || a->h != b->h || a->direct != b->direct) {
		printf("  size or kind: %ux%u/%d vs %ux%u/%d\n", a->w, a->h, a->direct, b->w, b->h, b->direct); return false;
	}
	if (a->direct) {
		bool ok = !memcmp(a->rgba, b->rgba, (size_t)a->w * a->h * 4);
		if (!ok) {
			printf("  rgba plane differs\n");
		}
		return ok;
	}
	if (a->clut_count != b->clut_count) {
		printf("  clut rows %u vs %u\n", a->clut_count, b->clut_count); return false;
	}
	if (memcmp(a->index, b->index, (size_t)a->w * a->h)) {
		printf("  index plane differs\n"); return false;
	}
	for (size_t i = 0; i < (size_t)a->clut_count * 256; i++) {
		if (a->clut[i] != b->clut[i]) {
			printf("  clut[%zu] (row %zu col %zu) %04x vs %04x\n", i, i / 256, i % 256, a->clut[i], b->clut[i]); return false;
		}
	}
	return true;
}

static void verify_song_cb(void *const user, char const *const name, s16 const *const pcm, u32 const frames, u32 const rate)
{
	verify_ctx *v = (verify_ctx *)user;
	char path[200];
	snprintf(path, sizeof(path), "audio/music/%s.flac", name);
	size_t n = 0;
	u8 *d = bust_pack_get(bust_assets_pack(v->pack), path, &n);
	bust_flac_audio fa;
	bool ok = d && bust_flac_decode(d, n, &fa) && fa.frames == frames && fa.channels == 2 && fa.rate == rate
		&& !memcmp(fa.pcm, pcm, (size_t)frames * 4);
	if (ok) {
		bust_free(fa.pcm);
	}
	bust_free(d);
	if (!ok) {
		printf("MISMATCH %s\n", path); v->bad++;
	}
	v->songs++;
}

static int cmd_verify(char const *const packpath, char const *disc)
{
	bust_assets *disk = bust_assets_open(disc);
	bust_assets *pk = bust_assets_open_pack_file(packpath);
	if (!disk || !pk) {
		fprintf(stderr, "bustpack: cannot open the disc or the pack\n"); return 1;
	}
	bust_assets_set_exact(pk, true);   /* the movies' sectors as the disc has them, their sums included */
	int archives = 0, entries = 0, bad = 0, tims = 0;
	for (int d = 0; d < bust_disc_dfs_dir_count; d++) {
		char path[600];
		snprintf(path, sizeof(path), "%s/%s", disc, dfs_dirs[d]);
		int n;
		for (int ex = 0; ex < 2; ex++) {
		char **const names = list_dir(path, ex ? ".BPE" : ".DFS", &n);
		for (int i = 0; i < n; i++) {
			char rel[300];
			snprintf(rel, sizeof(rel), "%s/%s", dfs_dirs[d], names[i]);
			/* each archive is closed once compared: a whole disc has more of them than may be open at once */
			int const mx = bust_assets_mark(disk), my = bust_assets_mark(pk);
			bust_archive *x = bust_assets_archive(disk, rel), *y = bust_assets_archive(pk, rel);
			if (!x || !y || bust_archive_count(x) != bust_archive_count(y)) {
				printf("MISMATCH %s: archive\n", rel); bad++;
				bust_assets_release_since(disk, mx); bust_assets_release_since(pk, my);
				continue;
			}
			archives++;
			for (u32 k = 0; k < bust_archive_count(x); k++) {
				entries++;
				bust_entry_kind const kind = bust_archive_kind(x, k);
				if (kind != bust_archive_kind(y, k)) {
					printf("MISMATCH %s/%u: kind\n", rel, k); bad++; continue;
				}
				bool ok = true;
				if (kind == BUST_ENTRY_RAW) {
					size_t sa = 0, sb = 0;
					u8 const *da = bust_archive_raw(x, k, &sa), *db = bust_archive_raw(y, k, &sb);
					ok = sa == sb && (sa == 0 || (da && db && !memcmp(da, db, sa)));
				} else if (kind == BUST_ENTRY_TEXTURE) {
					bust_texture ta, tb;
					bool const oa = bust_archive_texture(x, k, &ta), ob = bust_archive_texture(y, k, &tb);
					ok = oa && ob && same_texture(&ta, &tb);
					if (oa) {
						bust_texture_free(&ta);
					}
					if (ob) {
						bust_texture_free(&tb);
					}
					{   /* a pack that holds the TIM holds the disc's bytes */
						char tn[400];
						snprintf(tn, sizeof tn, "arc/%s/%03u.tim", rel, k);
						bust_pack const *pp = bust_assets_pack(pk);
						if (ok && pp && bust_pack_find(pp, tn) >= 0) {
							size_t pn = 0, dn = 0;
							u8 *pt = bust_pack_get(pp, tn, &pn);
							u8 const *dt = bust_archive_raw(x, k, &dn);
							ok = pt && dt && pn == dn && !memcmp(pt, dt, pn);
							tims++;
							bust_free(pt);
						}
					}
				} else {
					bust_sound_bank sa, sb;
					bool const oa = bust_archive_sounds(x, k, &sa), ob = bust_archive_sounds(y, k, &sb);
					ok = oa && ob && sa.count == sb.count && sa.cue_count == sb.cue_count;
					for (int c = 0; ok && c < sa.cue_count; c++) {
						ok = sa.cues[c].cue == sb.cues[c].cue && sa.cues[c].sound == sb.cues[c].sound
							&& sa.cues[c].rate == sb.cues[c].rate && sa.cues[c].volume == sb.cues[c].volume
							&& sa.cues[c].bank == sb.cues[c].bank;
					}
					for (int c = 0; ok && c < sa.count; c++) {
						ok = sa.sounds[c].frames == sb.sounds[c].frames && sa.sounds[c].rate == sb.sounds[c].rate
							&& sa.sounds[c].loop_start == sb.sounds[c].loop_start
							&& !strcmp(sa.sounds[c].name, sb.sounds[c].name)
							&& same_samples(&sa.sounds[c], &sb.sounds[c]);
					}
					if (oa) {
						bust_sound_bank_free(&sa);
					}
					if (ob) {
						bust_sound_bank_free(&sb);
					}
				}
				if (!ok) {
					printf("MISMATCH %s entry %u (%s)\n", rel, k, kind == BUST_ENTRY_RAW ? "raw" : kind == BUST_ENTRY_TEXTURE ? "texture" : "sounds"); bad++;
				}
			}
			bust_assets_release_since(disk, mx); bust_assets_release_since(pk, my);
		}
		free_names(names, n);
		}
	}
	int files = 0;
	for (int d = 0; d < bust_disc_file_dir_count; d++) {
		char path[600];
		snprintf(path, sizeof(path), "%s/%s", disc, file_dirs[d]);
		int n;
		char **const names = list_dir(path, NULL, &n);
		for (int i = 0; i < n; i++) {
			char rel[300];
			snprintf(rel, sizeof(rel), "%s/%s", file_dirs[d], names[i]);
			size_t sa = 0, sb = 0;
			u8 const *da = bust_assets_file(disk, rel, &sa), *db = bust_assets_file(pk, rel, &sb);
			if (!da) {
				continue;
			}
			if (!strcmp(file_dirs[d], "XA")) {
				continue;   /* the songs' sectors are compared below (an older pack's FLAC songs after them) */
			}
			files++;
			if (!db || sa != sb || memcmp(da, db, sa)) {
				printf("MISMATCH %s\n", rel); bad++;
			}
		}
		free_names(names, n);
	}
	for (int f = 0; f < bust_disc_root_file_count; f++) {
		size_t sa = 0, sb = 0;
		u8 const *da = bust_assets_file(disk, bust_disc_root_files[f], &sa), *db = bust_assets_file(pk, bust_disc_root_files[f], &sb);
		if (!da) {
			continue;
		}
		files++;
		if (!db || sa != sb || memcmp(da, db, sa)) {
			printf("MISMATCH %s\n", bust_disc_root_files[f]); bad++;
		}
	}
	{   /* the songs' sectors (a pack from before them has file/XA/, compared above) */
		bust_music *ma = bust_music_create(disc), *mb = bust_music_create_assets(pk);
		for (int song = 0; ma && mb && song < BUST_XA_SONGS; song++) {
			u8 *a = NULL, *b = NULL;
			u32 na = 0, nb = 0;
			bool ra = false, rb = false;
			if (!bust_music_song_sectors(ma, song, &a, &na, &ra)) {
				continue;
			}
			files++;
			if (!bust_music_song_sectors(mb, song, &b, &nb, &rb) || na != nb || ra != rb
				|| memcmp(a, b, (size_t)na * (ra ? BUST_XA_SECTOR_SIZE : BUST_XA_LOGICAL_SIZE))) {
				printf("MISMATCH song %d's sectors\n", song); bad++;
			}
			bust_free(a);
			bust_free(b);
		}
		bust_music_destroy(ma);
		bust_music_destroy(mb);
	}
	verify_ctx v = { pk, 0, 0 };
	size_t probe_n = 0;
	u8 *probe = bust_pack_get(bust_assets_pack(pk), "audio/music/song00.flac", &probe_n);
	if (probe) {
		bust_free(probe); bust_audio_for_each_xa_track(disc, verify_song_cb, &v);
	}
	bad += v.bad;
	printf("verified %d archives (%d entries, %d textures as the disc's bytes), %d files, %d songs: %s\n", archives, entries, tims, files,
		v.songs, bad ? "MISMATCHES FOUND" : "all identical");
	bust_assets_close(disk);
	bust_assets_close(pk);
	return bad ? 1 : 0;
}

static void usage(void)
{
	fprintf(stderr,
		"usage: bustpack pack   --disc DIR --out game.bustpak [--music flac] [--quick]\n"
		"       bustpack list   game.bustpak\n"
		"       bustpack info   game.bustpak\n"
		"       bustpack unpack game.bustpak --out DIR\n"
		"       bustpack verify game.bustpak --disc DIR\n"
		"       bustpack extract IMAGE --out DIR\n"
		"       bustpack obb    --disc DIR --out OUTDIR [--version-code N]\n"
		"       bustpack icons  [--disc DIR | game.bustpak] --out OUTDIR\n"
		"       bustpack bundle --release FILE (--disc DIR | --pack FILE) --out FILE [--quick]\n"
		"                       [--keystore FILE --ks-alias NAME [--ks-pass SPEC] [--key-pass SPEC]]\n"
		"DIR (--disc) is a disc tree or an image: .cue, raw .bin, cooked .iso\n");
}

int main(int const argc, char **const argv)
{
	if (argc < 3) {
		usage(); return 2;
	}
	bust_engine_dirs_init(argv[0]);   /* the engine's scripts beside the program, whatever the working directory */
	if (!strcmp(argv[1], "bundle")) {
		return bustpack_bundle(argc, argv);
	}
	char const *cmd = argv[1], *disc = NULL, *out = NULL, *pack = NULL;
	int version_code = 1;
	int i = 2;
	while (i < argc) {
		if (!strcmp(argv[i], "--disc") && i + 1 < argc) {
			disc = argv[++i];
		} else if (!strcmp(argv[i], "--out") && i + 1 < argc) {
			out = argv[++i];
		} else if (!strcmp(argv[i], "--music") && i + 1 < argc) {
			g_flac_music = !strcmp(argv[++i], "flac");
		} else if (!strcmp(argv[i], "--quick")) {
			g_quick = true;
		} else if (!strcmp(argv[i], "--version-code") && i + 1 < argc) {
			version_code = atoi(argv[++i]);
		} else {
			pack = argv[i];
		}
		i++;
	}
	if (!strcmp(cmd, "extract") && pack && out) {
		return bust_disc_extract(pack, out, NULL) ? 0 : 1;
	}
	static char obb_path[900];
	if (!strcmp(cmd, "obb") && disc && out) {
		if (version_code < 1) {
			fprintf(stderr, "bustpack: --version-code must be positive\n"); return 2;
		}
		if (!bust_make_dirs(out)) {
			fprintf(stderr, "bustpack: cannot make %s\n", out); return 1;
		}
		snprintf(obb_path, sizeof obb_path, "%s/main.%d.io.opengroove.engine.obb", out, version_code);
		out = obb_path;
		cmd = "pack";
	}
	if ((!strcmp(cmd, "pack") && disc && out) || (!strcmp(cmd, "verify") && pack && disc)) {
		bust_disc_tree *t = NULL;
		char const *tree = bust_disc_resolve(disc, out ? out : pack, &t);
		if (!tree) {
			return 1;
		}
		int const r = !strcmp(cmd, "pack") ? bust_disc_pack(tree, out, (g_flac_music ? BUST_DISC_PACK_FLAC : 0) | (g_quick ? BUST_DISC_PACK_QUICK : 0), NULL, NULL) : cmd_verify(pack, tree);
		bust_disc_tree_remove(t);
		return r;
	}
	if (!strcmp(cmd, "icons") && out) {
		bust_disc_tree *t = NULL;
		char const *tree = disc ? bust_disc_resolve(disc, out, &t) : NULL;
		if (disc && !tree) {
			return 1;
		}
		bust_assets *const a = tree ? bust_assets_open(tree) : pack ? bust_assets_open_pack_file(pack) : NULL;
		if ((disc || pack) && !a) {
			fprintf(stderr, "bustpack: cannot open %s; the engine's icons\n", disc ? disc : pack);
		}
		int const n = bust_icons_write(a, out);
		if (a) {
			bust_assets_close(a);
		}
		bust_disc_tree_remove(t);
		if (n < 0) {
			fprintf(stderr, "bustpack: cannot write the icons under %s\n", out); return 1;
		}
		printf("wrote %d icons\n", n);
		return 0;
	}
	if (!strcmp(cmd, "info") && pack) {   /* what the engine tells of the pack, and its row for app/known_packs.inc */
		bust_pack_info in;
		if (!bust_pack_info_read(pack, &in)) {
			fprintf(stderr, "bustpack: %s is not a pack\n", pack); return 1;
		}
		printf("%s: %s, content version %d%s, %s%s, %llu bytes\n", pack, in.region < BUST_REGION_COUNT ? bust_region_name((bust_region)in.region) : "no disc",
			in.content_version, in.current ? " (this engine's)" : "", bust_pack_origin_name(in.origin),
			in.origin >= BUST_PACK_MODDED ? in.fair ? " (texts and textures)" : " (changes the game)" : "", (unsigned long long)in.size);
		if (in.region < BUST_REGION_COUNT) {
			printf("\t{ 0x%08xu, %d, %d },\n", (unsigned)in.fingerprint, in.region, in.content_version);
		}
		return 0;
	}
	if (!strcmp(cmd, "list") && pack) {
		return cmd_list(pack);
	}
	if (!strcmp(cmd, "unpack") && pack && out) {
		return cmd_unpack(pack, out);
	}
	usage();
	return 2;
}
