/* opengroove-setup — the installer at the head of a prepared package for Windows and Linux (`bustpack bundle`,
 * .claude/docs/engine/DISTRIBUTION.md "Prepared packages").
 *
 * The package is this program with a zip archive after it whose offsets count from the file's start (so any zip tool also
 * opens it). Its entries are stored, not deflated:
 *
 *   setup.txt          key=value lines: version, edition, pack (the pack's file name), program (the game, under app/)
 *   app/...            the release's tree (bin/, scripts/, the licences)
 *   pack/NAME          the game's pack, made from the player's disc
 *   icon.png           the menu icon (Linux), optional
 *
 * Installing puts the tree in the program directory (Linux: $XDG_DATA_HOME/OpenGroove; Windows:
 * %LOCALAPPDATA%\Programs\OpenGroove), the pack where the engine reads its packs (<data dir>/packs/, app/paths.c's data
 * directory) and makes it the remembered disc (<data dir>/last_disc), adds the menu entry (Linux: a desktop entry; Windows:
 * a Start menu shortcut and an entry under Settings > Apps), copies this program without the archive into the program
 * directory as the uninstaller, then starts the game.
 *
 *   opengroove-setup [--no-launch] [--yes]   install (the package); --yes skips the question on Windows
 *   opengroove-setup --uninstall [--yes]     remove the program, its menu entries and the pack it installed; settings and
 *                                            saves stay
 *
 * Plain C with the system's own interfaces (POSIX; Win32, the shell's shortcut interface and the registry), so it runs with
 * nothing beside it.
 */
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <io.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windows.h>
#define SEP '\\'
#define fseeko _fseeki64
#define ftello _ftelli64
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define SEP '/'
#endif

#define APP_NAME "OpenGroove"
#define APP_ID "io.github.Keyaku.OpenGroove"
#define DATA_NAME "bust_a_groove"   /* app/paths.c BUST_APP_NAME */
#define MANIFEST "installed.txt"
enum { PATH_MAX_ = 2048 };

static bool g_yes;

/* ── messages ───────────────────────────────────────────────────────────────── */

static void say(char const *const fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	fflush(stdout);
}

#ifdef _WIN32
static wchar_t *wide(char const *s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
	wchar_t *const w = malloc((size_t)(n > 0 ? n : 1) * sizeof *w);
	if (!w) {
		exit(1);
	}
	if (n <= 0 || !MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) {
		w[0] = 0;
	}
	return w;
}

static void narrow(wchar_t const *const w, char *const out, size_t n)
{
	if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL)) {
		out[0] = 0;
	}
}

static bool ask(char const *const text)
{
	if (g_yes) {
		return true;
	}
	wchar_t *const t = wide(text);
	int const r = MessageBoxW(NULL, t, L"" APP_NAME, MB_YESNO | MB_ICONQUESTION);
	free(t);
	return r == IDYES;
}

static void notify(bool const error, char const *const text)
{
	fprintf(error ? stderr : stdout, "%s\n", text);
	if (g_yes) {
		return;
	}
	wchar_t *const t = wide(text);
	MessageBoxW(NULL, t, L"" APP_NAME, MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
	free(t);
}
#else
static bool ask(char const *const text)
{
	(void)text;
	return true;   /* opening the package is the consent; a terminal shows what happens */
}

/* An error also as a dialog where a desktop's tool for one exists (the package is usually opened from a file manager). */
static void notify(bool const error, char const *const text)
{
	fprintf(error ? stderr : stdout, "%s\n", text);
	if (!error || g_yes || (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY"))) {
		return;
	}
	char const *const tools[][3] = { { "kdialog", "--error", NULL }, { "zenity", "--error", "--text" } };
	for (int i = 0; i < 2; i++) {
		char probe[64];
		snprintf(probe, sizeof probe, "command -v %s > /dev/null 2>&1", tools[i][0]);
		if (system(probe) != 0) {
			continue;
		}
		pid_t const pid = fork();
		if (pid == 0) {
			if (tools[i][2]) {
				execlp(tools[i][0], tools[i][0], tools[i][1], tools[i][2], text, (char *)NULL);
			} else {
				execlp(tools[i][0], tools[i][0], tools[i][1], text, (char *)NULL);
			}
			_exit(127);
		}
		return;
	}
}
#endif

static _Noreturn void fail(char const *const fmt, ...)
{
	char text[2048];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	notify(true, text);
	exit(1);
}

/* ── files, in UTF-8 paths ──────────────────────────────────────────────────── */

static FILE *u8open(char const *const path, char const *const mode)
{
#ifdef _WIN32
	wchar_t *const p = wide(path), *m = wide(mode);
	FILE *const f = _wfopen(p, m);
	free(p);
	free(m);
	return f;
#else
	return fopen(path, mode);
#endif
}

static bool is_dir(char const *const path)
{
#ifdef _WIN32
	wchar_t *const p = wide(path);
	DWORD const a = GetFileAttributesW(p);
	free(p);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
	struct stat st;
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static bool exists(char const *const path)
{
#ifdef _WIN32
	wchar_t *p = wide(path);
	DWORD const a = GetFileAttributesW(p);
	free(p);
	return a != INVALID_FILE_ATTRIBUTES;
#else
	struct stat st;
	return lstat(path, &st) == 0;
#endif
}

static bool make_dir(char const *const path)
{
#ifdef _WIN32
	wchar_t *p = wide(path);
	bool const ok = CreateDirectoryW(p, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
	free(p);
	return ok;
#else
	return mkdir(path, 0755) == 0 || errno == EEXIST;
#endif
}

/* Every directory up to the last separator of `path` (the file's own name is left out). */
static bool make_parents(char const *const path)
{
	char buf[PATH_MAX_];
	snprintf(buf, sizeof buf, "%s", path);
	for (char *p = buf + 1; *p; p++) {
		if (*p != '/' && *p != '\\') {
			continue;
		}
		if (p > buf && p[-1] == ':') {
			continue;   /* a drive */
		}
		char const c = *p;
		*p = 0;
		if (!is_dir(buf) && !make_dir(buf)) {
			return false;
		}
		*p = c;
	}
	return true;
}

static bool remove_file(char const *const path)
{
#ifdef _WIN32
	wchar_t *p = wide(path);
	bool const ok = DeleteFileW(p) != 0;
	free(p);
	return ok;
#else
	return unlink(path) == 0;
#endif
}

static bool move_file(char const *const from, char const *const to)
{
#ifdef _WIN32
	wchar_t *const a = wide(from), *const b = wide(to);
	bool const ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING) != 0;
	free(a);
	free(b);
	return ok;
#else
	return rename(from, to) == 0;
#endif
}

/* A directory and everything in it. */
static bool remove_tree(char const *const path)
{
	if (!is_dir(path)) {
		return !exists(path) || remove_file(path);
	}
	bool ok = true;
#ifdef _WIN32
	char pat[PATH_MAX_];
	snprintf(pat, sizeof pat, "%s\\*", path);
	wchar_t *const wp = wide(pat);
	WIN32_FIND_DATAW fd;
	HANDLE const h = FindFirstFileW(wp, &fd);
	free(wp);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) {
				continue;
			}
			char name[1024], child[PATH_MAX_];
			narrow(fd.cFileName, name, sizeof name);
			snprintf(child, sizeof child, "%s\\%s", path, name);
			ok &= remove_tree(child);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	wchar_t *const w = wide(path);
	ok &= RemoveDirectoryW(w) != 0;
	free(w);
#else
	DIR *const d = opendir(path);
	for (struct dirent const *e = d ? readdir(d) : NULL; e; e = readdir(d)) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
			continue;
		}
		char child[PATH_MAX_];
		snprintf(child, sizeof child, "%s/%s", path, e->d_name);
		struct stat st;
		if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
			ok &= remove_tree(child);
		} else {
			ok &= unlink(child) == 0;
		}
	}
	if (d) {
		closedir(d);
	}
	ok &= rmdir(path) == 0;
#endif
	return ok;
}

/* The file's text in a caller-freed buffer, NULL when unreadable. */
static char *read_text(char const *const path)
{
	FILE *const f = u8open(path, "rb");
	if (!f) {
		return NULL;
	}
	fseeko(f, 0, SEEK_END);
	long long const n = ftello(f);
	fseeko(f, 0, SEEK_SET);
	char *s = n >= 0 && n < (1 << 20) ? malloc((size_t)n + 1) : NULL;
	if (s && fread(s, 1, (size_t)n, f) != (size_t)n) {
		free(s); s = NULL;
	}
	if (s) {
		s[n] = 0;
	}
	fclose(f);
	return s;
}

static bool write_text(char const *const path, char const *const text)
{
	if (!make_parents(path)) {
		return false;
	}
	FILE *const f = u8open(path, "wb");
	if (!f) {
		return false;
	}
	size_t const n = strlen(text);
	bool const ok = fwrite(text, 1, n, f) == n;
	return fclose(f) == 0 && ok;
}

/* ── where things go ────────────────────────────────────────────────────────── */

static char const *env(char const *const name)
{
#ifdef _WIN32
	static char buf[4][PATH_MAX_];
	static int k;
	wchar_t *const w = wide(name);
	wchar_t const *const v = _wgetenv(w);
	free(w);
	if (!v || !*v) {
		return NULL;
	}
	char *const out = buf[k++ & 3];
	narrow(v, out, PATH_MAX_);
	return out;
#else
	char const *const v = getenv(name);
	return v && *v ? v : NULL;
#endif
}

/* The engine's data directory, as app/paths.c makes it: $XDG_DATA_HOME, else the home directory's .local/share (HOME,
 * then USERPROFILE on Windows), then the application's name. No trailing separator. */
static void data_dir(char *const out, size_t n)
{
	char const *const x = env("XDG_DATA_HOME");
	if (x) {
		snprintf(out, n, "%s/%s", x, DATA_NAME); return;
	}
	char const *h = env("HOME");
#ifdef _WIN32
	if (!h) {
		h = env("USERPROFILE");
	}
#endif
	snprintf(out, n, "%s/.local/share/%s", h ? h : ".", DATA_NAME);
}

/* The program's directory. */
static void program_dir(char *const out, size_t n)
{
#ifdef _WIN32
	char const *l = env("LOCALAPPDATA");
	if (!l) {
		fail("LOCALAPPDATA is not set.");
	}
	snprintf(out, n, "%s\\Programs\\%s", l, APP_NAME);
#else
	char const *const x = env("XDG_DATA_HOME"), *const h = env("HOME");
	if (x) {
		snprintf(out, n, "%s/%s", x, APP_NAME);
	} else {
		snprintf(out, n, "%s/.local/share/%s", h ? h : ".", APP_NAME);
	}
#endif
}

static void self_path(char *const out, size_t n)
{
#ifdef _WIN32
	wchar_t w[PATH_MAX_];
	DWORD const k = GetModuleFileNameW(NULL, w, PATH_MAX_);
	if (!k || k >= PATH_MAX_) {
		fail("Cannot find the installer's own file.");
	}
	narrow(w, out, n);
#else
	ssize_t const k = readlink("/proc/self/exe", out, n - 1);
	if (k <= 0) {
		fail("Cannot find the installer's own file.");
	}
	out[k] = 0;
#endif
}

/* ── the archive ────────────────────────────────────────────────────────────── */

typedef struct {
	char name[512];
	uint32_t crc, size, mode;
	uint64_t data;   /* the bytes' offset in the file */
} entry;

typedef struct {
	FILE *f;
	entry *e;
	int count;
	uint64_t start;   /* the first entry's local header: where the installer's own bytes end */
} archive;

static uint32_t rd16(unsigned char const *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32(unsigned char const *p) { return rd16(p) | rd16(p + 2) << 16; }

static uint32_t crc32_add(uint32_t crc, unsigned char const *p, size_t n)
{
	static uint32_t table[256];
	if (!table[1]) {
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int k = 0; k < 8; k++) {
				c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
			}
			table[i] = c;
		}
	}
	crc = ~crc;
	while (n--) {
		crc = table[(crc ^ *p++) & 0xff] ^ (crc >> 8);
	}
	return ~crc;
}

/* The archive after the program; false when the file has none (the installed uninstaller). */
static bool archive_open(char const *const path, archive *const a)
{
	memset(a, 0, sizeof *a);
	a->f = u8open(path, "rb");
	if (!a->f) {
		return false;
	}
	unsigned char end[22];
	if (fseeko(a->f, -22, SEEK_END) != 0 || fread(end, 1, 22, a->f) != 22 || rd32(end) != 0x06054b50u) {
		return false;
	}
	uint32_t const count = rd16(end + 10), cd_size = rd32(end + 12), cd_off = rd32(end + 16);
	unsigned char *const cd = malloc(cd_size ? cd_size : 1);
	if (!cd || fseeko(a->f, cd_off, SEEK_SET) != 0 || fread(cd, 1, cd_size, a->f) != cd_size) {
		free(cd); return false;
	}
	a->e = calloc(count ? count : 1, sizeof *a->e);
	a->start = UINT64_MAX;
	size_t at = 0;
	for (uint32_t i = 0; i < count; i++) {
		if (at + 46 > cd_size || rd32(cd + at) != 0x02014b50u) {
			free(cd); return false;
		}
		unsigned char const *const h = cd + at;
		uint32_t const method = rd16(h + 10), nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
		if (method != 0 || nlen >= sizeof a->e[0].name || at + 46 + nlen > cd_size) {
			free(cd); return false;
		}
		entry *const e = &a->e[a->count++];
		memcpy(e->name, h + 46, nlen);
		e->name[nlen] = 0;
		e->crc = rd32(h + 16);
		e->size = rd32(h + 24);
		e->mode = rd32(h + 38) >> 16;
		uint64_t const local = rd32(h + 42);
		if (local < a->start) {
			a->start = local;
		}
		unsigned char lh[30];
		if (fseeko(a->f, (long long)local, SEEK_SET) != 0 || fread(lh, 1, 30, a->f) != 30 || rd32(lh) != 0x04034b50u) {
			free(cd); return false;
		}
		e->data = local + 30 + rd16(lh + 26) + rd16(lh + 28);
		at += 46 + nlen + xlen + clen;
	}
	free(cd);
	return a->count > 0;
}

static entry const *archive_find(archive const *const a, char const *const name)
{
	for (int i = 0; i < a->count; i++) {
		if (!strcmp(a->e[i].name, name)) {
			return &a->e[i];
		}
	}
	return NULL;
}

/* An entry's name is a plain relative path: no absolute one, drive, `..` part or backslash. */
static bool plain_name(char const *s)
{
	if (!*s || *s == '/' || strchr(s, '\\') || strchr(s, ':')) {
		return false;
	}
	for (char const *p = s; *p; p = strchr(p, '/') ? strchr(p, '/') + 1 : p + strlen(p)) {
		if (!strncmp(p, "..", 2) && (p[2] == '/' || !p[2])) {
			return false;
		}
	}
	return true;
}

/* Bytes [from, from + n) of the archive's file into `out` (opened by the caller), CRC checked when `crc` is given. */
static bool copy_range(archive *const a, uint64_t from, uint64_t n, FILE *const out, uint32_t const *const crc)
{
	static unsigned char buf[1 << 20];
	if (fseeko(a->f, (long long)from, SEEK_SET) != 0) {
		return false;
	}
	uint32_t c = 0;
	while (n) {
		size_t const k = n < sizeof buf ? (size_t)n : sizeof buf;
		if (fread(buf, 1, k, a->f) != k || fwrite(buf, 1, k, out) != k) {
			return false;
		}
		if (crc) {
			c = crc32_add(c, buf, k);
		}
		n -= k;
	}
	return !crc || c == *crc;
}

/* An entry written to `path` through path.part. */
static bool extract(archive *const a, entry const *const e, char const *const path)
{
	char tmp[PATH_MAX_];
	snprintf(tmp, sizeof tmp, "%s.part", path);
	if (!make_parents(path)) {
		return false;
	}
	FILE *const out = u8open(tmp, "wb");
	if (!out) {
		return false;
	}
	bool ok = copy_range(a, e->data, e->size, out, &e->crc);
	ok = fclose(out) == 0 && ok;
#ifndef _WIN32
	if (ok) {
		chmod(tmp, e->mode & 0111 ? 0755 : 0644);
	}
#endif
	if (ok) {
		remove_file(path);
	}
	if (!ok || !move_file(tmp, path)) {
		remove_file(tmp); return false;
	}
	return true;
}

/* A setup.txt value. */
static void setup_value(char const *const text, char const *const key, char *const out, size_t const n)
{
	out[0] = 0;
	size_t const k = strlen(key);
	for (char const *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		if (!strncmp(l, key, k) && l[k] == '=') {
			char const *const v = l + k + 1;
			size_t m = strcspn(v, "\r\n");
			if (m >= n) {
				m = n - 1;
			}
			memcpy(out, v, m);
			out[m] = 0;
			return;
		}
	}
}

/* ── menu entries ───────────────────────────────────────────────────────────── */

#ifdef _WIN32
static void start_menu_link(char *const out, size_t const n)
{
	char const *const a = env("APPDATA");
	snprintf(out, n, "%s\\Microsoft\\Windows\\Start Menu\\Programs\\%s.lnk", a ? a : ".", APP_NAME);
}

static bool make_shortcut(char const *const link, char const *const target, char const *const dir)
{
	bool ok = false;
	HRESULT const init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	IShellLinkW *const sl = NULL;
	if (SUCCEEDED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl))) {
		wchar_t *const t = wide(target), *const d = wide(dir), *const l = wide(link);
		IShellLinkW_SetPath(sl, t);
		IShellLinkW_SetWorkingDirectory(sl, d);
		IShellLinkW_SetIconLocation(sl, t, 0);
		IPersistFile *const pf = NULL;
		if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf))) {
			ok = SUCCEEDED(IPersistFile_Save(pf, l, TRUE));
			IPersistFile_Release(pf);
		}
		IShellLinkW_Release(sl);
		free(t);
		free(d);
		free(l);
	}
	if (SUCCEEDED(init)) {
		CoUninitialize();
	}
	return ok;
}

#define UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME

static void reg_text(HKEY k, wchar_t const *const name, char const *const value)
{
	wchar_t *const v = wide(value);
	RegSetValueExW(k, name, 0, REG_SZ, (BYTE const *)v, (DWORD)((wcslen(v) + 1) * sizeof *v));
	free(v);
}

static void reg_dword(HKEY k, wchar_t const *const name, DWORD const value)
{
	RegSetValueExW(k, name, 0, REG_DWORD, (BYTE const *)&value, sizeof value);
}

/* The entry under Settings > Apps (the current user's), with the uninstaller as its command. */
static void register_uninstall(char const *const prog, char const *const version, unsigned long long bytes)
{
	HKEY k;
	if (RegCreateKeyExW(HKEY_CURRENT_USER, UNINSTALL_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) {
		return;
	}
	char buf[PATH_MAX_ + 64];
	reg_text(k, L"DisplayName", APP_NAME);
	reg_text(k, L"DisplayVersion", version);
	reg_text(k, L"Publisher", APP_NAME " contributors");
	reg_text(k, L"InstallLocation", prog);
	snprintf(buf, sizeof buf, "%s\\bin\\bust_a_groove.exe", prog);
	reg_text(k, L"DisplayIcon", buf);
	snprintf(buf, sizeof buf, "\"%s\\opengroove-setup.exe\" --uninstall", prog);
	reg_text(k, L"UninstallString", buf);
	reg_dword(k, L"NoModify", 1);
	reg_dword(k, L"NoRepair", 1);
	reg_dword(k, L"EstimatedSize", (DWORD)(bytes >> 10));
	RegCloseKey(k);
}
#else
static void desktop_file(char *const out, size_t const n)
{
	char const *const x = env("XDG_DATA_HOME"), *const h = env("HOME");
	if (x) {
		snprintf(out, n, "%s/applications/%s.desktop", x, APP_ID);
	} else {
		snprintf(out, n, "%s/.local/share/applications/%s.desktop", h ? h : ".", APP_ID);
	}
}

/* A desktop entry's Exec argument, quoted as the spec asks. */
static void exec_quote(char const *s, char *const out, size_t const n)
{
	size_t k = 0;
	if (k + 1 < n) {
		out[k++] = '"';
	}
	while (*s && k + 3 < n) {
		if (*s == '"' || *s == '`' || *s == '$' || *s == '\\') {
			out[k++] = '\\';
		}
		if (*s == '%') {
			out[k++] = '%';
		}
		out[k++] = *s;
		s++;
	}
	if (k + 1 < n) {
		out[k++] = '"';
	}
	out[k] = 0;
}
#endif

/* ── install and uninstall ──────────────────────────────────────────────────── */

static void launch(char const *const program, char const *const dir)
{
#ifdef _WIN32
	wchar_t *const p = wide(program), *const d = wide(dir);
	STARTUPINFOW si;
	memset(&si, 0, sizeof si);
	si.cb = sizeof si;
	PROCESS_INFORMATION pi;
	if (CreateProcessW(p, NULL, NULL, NULL, FALSE, 0, NULL, d, &si, &pi)) {
		CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
	}
	free(p);
	free(d);
#else
	if (fork() == 0) {
		setsid();
		if (chdir(dir) != 0) {
			_exit(127);
		}
		execl(program, program, (char *)NULL);
		_exit(127);
	}
#endif
}

static int install(char const *const self, archive *const a, bool run)
{
	entry const *const se = archive_find(a, "setup.txt");
	if (!se || se->size > 65536) {
		fail("This package is damaged: it has no setup.txt.");
	}
	char text[65537];
	if (fseeko(a->f, (long long)se->data, SEEK_SET) != 0 || fread(text, 1, se->size, a->f) != se->size) {
		fail("This package cannot be read.");
	}
	text[se->size] = 0;
	char version[64], edition[128], pack_name[256], program[256];
	setup_value(text, "version", version, sizeof version);
	setup_value(text, "edition", edition, sizeof edition);
	setup_value(text, "pack", pack_name, sizeof pack_name);
	setup_value(text, "program", program, sizeof program);
	if (!plain_name(pack_name) || strchr(pack_name, '/') || !plain_name(program)) {
		fail("This package is damaged: setup.txt is not valid.");
	}
	char pack_entry[300];
	snprintf(pack_entry, sizeof pack_entry, "pack/%s", pack_name);
	entry const *const pe = archive_find(a, pack_entry);
	if (!pe) {
		fail("This package is damaged: it holds no game data.");
	}

	char prog[PATH_MAX_], data[PATH_MAX_], pack[PATH_MAX_ + 300], staging[PATH_MAX_ + 8], old[PATH_MAX_ + 8];
	program_dir(prog, sizeof prog);
	data_dir(data, sizeof data);
	snprintf(pack, sizeof pack, "%s/packs/%s", data, pack_name);
	char question[PATH_MAX_ * 3];
	snprintf(question, sizeof question, "Install %s %s with the game data of your %s disc, for this user?\n\nProgram: %s\nGame data: %s",
		APP_NAME, version, edition, prog, pack);
	if (!ask(question)) {
		return 0;
	}

	/* the tree into a fresh directory beside the old one, then swapped in, so a failure leaves the old install whole */
	snprintf(staging, sizeof staging, "%s.new", prog);
	snprintf(old, sizeof old, "%s.old", prog);
	remove_tree(staging);
	remove_tree(old);
	say("Installing %s %s into %s\n", APP_NAME, version, prog);
	unsigned long long bytes = 0;
	for (int i = 0; i < a->count; i++) {
		entry const *const e = &a->e[i];
		if (strncmp(e->name, "app/", 4) || !e->name[4] || e->name[strlen(e->name) - 1] == '/') {
			continue;
		}
		if (!plain_name(e->name)) {
			fail("This package is damaged: %s is not a plain name.", e->name);
		}
		char path[PATH_MAX_ * 2];
		snprintf(path, sizeof path, "%s/%s", staging, e->name + 4);
		if (!extract(a, e, path)) {
			remove_tree(staging); fail("Cannot write %s.", path);
		}
		bytes += e->size;
	}
	entry const *const icon = archive_find(a, "icon.png");
	char path[PATH_MAX_ * 2];
	if (icon) {
		snprintf(path, sizeof path, "%s/icon.png", staging);
		if (!extract(a, icon, path)) {
			remove_tree(staging); fail("Cannot write %s.", path);
		}
	}
	/* the uninstaller: this program without the archive */
#ifdef _WIN32
	snprintf(path, sizeof path, "%s/opengroove-setup.exe", staging);
#else
	snprintf(path, sizeof path, "%s/opengroove-setup", staging);
#endif
	{
		FILE *const out = u8open(path, "wb");
		if (!out || !copy_range(a, 0, a->start, out, NULL) || fclose(out) != 0) {
			remove_tree(staging); fail("Cannot write %s.", path);
		}
#ifndef _WIN32
		chmod(path, 0755);
#endif
	}
	if (is_dir(prog) && !move_file(prog, old)) {
		remove_tree(staging); fail("Cannot replace %s: is the game still running?", prog);
	}
	if (!move_file(staging, prog)) {
		move_file(old, prog); fail("Cannot move the program into %s.", prog);
	}
	remove_tree(old);

	say("Installing the game data into %s\n", pack);
	if (!extract(a, pe, pack)) {
		fail("Cannot write the game data to %s (is there %u MB free?).", pack, (unsigned)(pe->size >> 20) + 1);
	}
	bytes += pe->size;
	snprintf(path, sizeof path, "%s/last_disc", data);
	char line[PATH_MAX_ + 304];
	snprintf(line, sizeof line, "%s\n", pack);
	if (!write_text(path, line)) {
		fail("Cannot write %s.", path);
	}

	char game[PATH_MAX_ * 2], bin[PATH_MAX_ * 2], menu[PATH_MAX_];
	snprintf(game, sizeof game, "%s%c%s", prog, SEP, program);
#ifdef _WIN32
	for (char *p = game; *p; p++) {
		if (*p == '/') {
			*p = '\\';
		}
	}
#endif
	snprintf(bin, sizeof bin, "%s", game);
	char *const slash = strrchr(bin, SEP);
	if (slash) {
		*slash = 0;
	}
#ifdef _WIN32
	start_menu_link(menu, sizeof menu);
	if (!make_parents(menu) || !make_shortcut(menu, game, bin)) {
		say("Cannot make the Start menu shortcut %s\n", menu);
	}
	register_uninstall(prog, version, bytes);
#else
	desktop_file(menu, sizeof menu);
	char qgame[PATH_MAX_ * 2 + 16], qsetup[PATH_MAX_ * 2 + 16], qdir[PATH_MAX_ * 2 + 16], setup_path[PATH_MAX_ + 32], entry_text[PATH_MAX_ * 8];
	snprintf(setup_path, sizeof setup_path, "%s/opengroove-setup", prog);
	exec_quote(game, qgame, sizeof qgame);
	exec_quote(setup_path, qsetup, sizeof qsetup);
	snprintf(qdir, sizeof qdir, "%s", bin);
	char icon_line[PATH_MAX_ + 16];
	if (icon) {
		snprintf(icon_line, sizeof icon_line, "Icon=%s/icon.png\n", prog);
	} else {
		snprintf(icon_line, sizeof icon_line, "Icon=%s\n", APP_ID);
	}
	snprintf(entry_text, sizeof entry_text,
		"[Desktop Entry]\nType=Application\nName=%s\nGenericName=Dance battle game engine\nComment=Play Bust a Groove from your own disc\n"
		"Exec=%s\nPath=%s\n%sTerminal=false\nCategories=Game;ArcadeGame;\nKeywords=dance;rhythm;music;PlayStation;\n"
		"PrefersNonDefaultGPU=true\nStartupWMClass=bust_a_groove\nActions=uninstall;\n\n"
		"[Desktop Action uninstall]\nName=Uninstall\nExec=%s --uninstall\n",
		APP_NAME, qgame, qdir, icon_line, qsetup);
	if (!write_text(menu, entry_text)) {
		say("Cannot write the menu entry %s\n", menu);
	}
	chmod(menu, 0755);
#endif
	/* what the uninstaller removes besides the program's directory */
	snprintf(path, sizeof path, "%s/" MANIFEST, prog);
	snprintf(text, sizeof text, "pack=%s\nmenu=%s\nlast_disc=%s/last_disc\n", pack, menu, data);
	if (!write_text(path, text)) {
		say("Cannot write %s\n", path);
	}

	say("Installed. Start %s from the %s.\n", APP_NAME,
#ifdef _WIN32
		"Start menu"
#else
		"application menu"
#endif
	);
	(void)self;
	(void)bytes;
	if (run) {
		launch(game, bin);
	}
	return 0;
}

/* The directory the uninstaller sits in (the program's directory) and everything the manifest names. */
static int uninstall(char const *const prog)
{
	char path[PATH_MAX_ + 32];
	snprintf(path, sizeof path, "%s/" MANIFEST, prog);
	char *const text = read_text(path);
	if (!text) {
		fail("%s is not an installed %s (no %s).", prog, APP_NAME, MANIFEST);
	}
	char question[PATH_MAX_ * 2];
	snprintf(question, sizeof question, "Remove %s and the game data it installed? Your settings and saves are kept.\n\n%s", APP_NAME, prog);
	if (!ask(question)) {
		free(text); return 0;
	}
	char pack[PATH_MAX_], menu[PATH_MAX_], last[PATH_MAX_];
	setup_value(text, "pack", pack, sizeof pack);
	setup_value(text, "menu", menu, sizeof menu);
	setup_value(text, "last_disc", last, sizeof last);
	free(text);
	if (pack[0]) {
		remove_file(pack);
	}
	if (menu[0]) {
		remove_file(menu);
	}
	if (last[0] && pack[0]) {   /* forgotten only when it names the pack removed */
		char *const l = read_text(last);
		if (l && !strncmp(l, pack, strlen(pack))) {
			remove_file(last);
		}
		free(l);
	}
#ifdef _WIN32
	RegDeleteKeyW(HKEY_CURRENT_USER, UNINSTALL_KEY);
#endif
	bool removed = remove_tree(prog);
#ifdef _WIN32
	for (int i = 0; !removed && i < 40; i++) {   /* the uninstaller that started this copy may still be closing */
		Sleep(250);
		removed = remove_tree(prog);
	}
#endif
	if (!removed) {
		fail("Some files in %s could not be removed: is the game still running?", prog);
	}
	notify(false, APP_NAME " is removed. Settings and saves are kept.");
	return 0;
}

int main(int const argc, char **const argv)
{
	bool run = true, remove = false;
	char const *from = NULL;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--no-launch")) {
			run = false;
		} else if (!strcmp(argv[i], "--yes")) {
			g_yes = true;
		} else if (!strcmp(argv[i], "--uninstall")) {
			remove = true;
		} else if (!strcmp(argv[i], "--uninstall-from-env")) {
			from = env("OPENGROOVE_UNINSTALL_FROM");
		} else {
			fprintf(stderr, "usage: %s [--no-launch] [--yes] | --uninstall [--yes]\n", argv[0]);
			return 2;
		}
	}
	char self[PATH_MAX_];
	self_path(self, sizeof self);
	if (from) {
		return uninstall(from);   /* Windows: the temporary copy */
	}
	if (remove) {
		char prog[PATH_MAX_];
		snprintf(prog, sizeof prog, "%s", self);
		char *const s = strrchr(prog, SEP);
		if (s) {
			*s = 0;
		}
#ifdef _WIN32
		/* a running program cannot delete its own file: a copy in the temporary directory does the work */
		wchar_t tmpdir[MAX_PATH], copy[MAX_PATH + 64];
		GetTempPathW(MAX_PATH, tmpdir);
		_snwprintf(copy, MAX_PATH + 64, L"%lsopengroove-uninstall-%lu.exe", tmpdir, (unsigned long)GetCurrentProcessId());
		wchar_t *const ws = wide(self);
		bool const copied = CopyFileW(ws, copy, FALSE) != 0;
		free(ws);
		if (!copied) {
			fail("Cannot copy the uninstaller to the temporary directory.");
		}
		wchar_t *const wp = wide(prog);
		SetEnvironmentVariableW(L"OPENGROOVE_UNINSTALL_FROM", wp);   /* inherited by the copy */
		free(wp);
		wchar_t cmd[MAX_PATH + 128];
		_snwprintf(cmd, sizeof cmd / sizeof *cmd, L"\"%ls\" --uninstall-from-env%ls", copy, g_yes ? L" --yes" : L"");
		STARTUPINFOW si;
	memset(&si, 0, sizeof si);
	si.cb = sizeof si;
		PROCESS_INFORMATION pi;
		if (!CreateProcessW(copy, cmd, NULL, NULL, FALSE, 0, NULL, tmpdir, &si, &pi)) {
			fail("Cannot start the uninstaller.");
		}
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		return 0;
#else
		return uninstall(prog);
#endif
	}
	archive a;
	if (!archive_open(self, &a)) {
		fprintf(stderr, "%s: this program holds no package; give --uninstall to remove the installed game\n", argv[0]);
		return 2;
	}
	return install(self, &a, run);
}
