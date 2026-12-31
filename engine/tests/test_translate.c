/* test_translate.c — the port's text in the disc's language: loading, lookup, fallback, the template dump. */
#include <stdio.h>
#include <string.h>

#include <sys/stat.h>

#include "../src/app/translate.h"
#include "../src/format/lang.h"

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } \
} while (0)

int main(void)
{
	printf("test: the port's translations\n");
	char const *const dir = "/tmp/test_translate_dir";
	mkdir(dir, 0700);
	char p[256];
	snprintf(p, sizeof p, "%s/lang", dir);
	mkdir(p, 0700);
	snprintf(p, sizeof p, "%s/lang/f.txt", dir);
	FILE *f = fopen(p, "w");
	if (!f) {
		printf("FAIL: %s cannot be written\n", p);
		return 1;
	}
	fputs("# comment\nPC SETTINGS=R}EGLAGES PC\nLANGUAGE=LANGUE\nUNDONE=\nVSYNC=VSYNC\nACCENTS=Réglages àëü ñ ç âô äö ß ÿ ¿É?\nNUMBERS=%d ips, %s assigné, %5.1f ms, 100%% fait\n", f);
	fclose(f);

	bust_lang_set(0);
	CHECK(bust_tr_load(dir) == 0, "English loads nothing");
	CHECK(!strcmp(bust_tr("LANGUAGE"), "LANGUAGE"), "English is the key");
	bust_lang_set(1);
	CHECK(bust_tr_load(dir) == 5, "five translations (a line without text is skipped)");
	CHECK(!strcmp(bust_tr("PC SETTINGS"), "R}EGLAGES PC"), "translated");
	CHECK(!strcmp(bust_tr("UNDONE"), "UNDONE"), "an empty entry falls back");
	CHECK(!strcmp(bust_tr("ACCENTS"), "RE}GLAGES A`E~U~ N{ C| A^O^ A~O~ SS Y E}?"), "UTF-8 accents become the disc's codes: %s", bust_tr("ACCENTS"));
	CHECK(!strcmp(bust_tr("NUMBERS"), "%d IPS, %s ASSIGNE}, %5.1f MS, 100%% FAIT"), "printf conversions stay as written: %s", bust_tr("NUMBERS"));
	char const *const k = "SOUND";
	CHECK(bust_tr(k) == k, "a missing key returns the same pointer");
	bust_tr_record(true);
	bust_tr("GAME OPTIONS");
	bust_tr("1920X1080");
	bust_tr("LANGUAGE");
	CHECK(bust_tr_dump("/tmp/test_translate_dump.txt"), "dump written");
	char buf[512] = { 0 };
	f = fopen("/tmp/test_translate_dump.txt", "r");
	if (f) {
		fread(buf, 1, sizeof buf - 1, f); fclose(f);
	}
	CHECK(strstr(buf, "GAME OPTIONS=\n") != NULL, "the missing string is in the template");
	CHECK(!strstr(buf, "1920X1080") && !strstr(buf, "LANGUAGE="), "numbers and translated strings are not");
	/* a language change keeps the text the table before it handed out, however many changes came first */
	for (int n = 1; n <= 12; n++) {
		char const *const held = bust_tr("PC SETTINGS");
		CHECK(bust_tr_reload(dir) == 5, "change %d loads", n);
		CHECK(!strcmp(held, "R}EGLAGES PC"), "a text held over change %d still reads", n);
	}
	bust_tr_free();
	bust_lang_set(0);
	remove(p);
	remove("/tmp/test_translate_dump.txt");
	if (failures) {
		return 1;
	}
	printf("OK\n");
	return 0;
}
