/* test_bdat.c — the data file reader (src/script/bdat.h): sections, keys, tables, numbers, strings, and the errors. */
#include <stdio.h>
#include <string.h>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include "../src/script/bdat.h"
#include "../src/script/bdat_lua.h"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static bdat *parse(char const *const text, char *const err)
{
	return bdat_parse(text, strlen(text), "t.bdat", err, 256);
}

int main(void)
{
	char err[256];
	char const *const text =
		"# a dancer\n"
		"[dancer]\n"
		"code = FRIE   # its code\n"
		"scale=132\n"
		"announce = 0x2020 0x2021\n"
		"name = \"Some Name\"\n"
		"neg = -0x10 -3\n"
		"\n"
		"[rig: node child sibling]\n"
		"0  1 -1\n"
		"\t1  -1  2   # a comment\n"
		"[empty: a b]\n";
	bdat *const f = parse(text, err);
	CHECK(f != NULL, "parses (%s)", err);
	if (!f) {
		return 1;
	}
	int const d = bdat_section(f, "dancer"), r = bdat_section(f, "rig");
	CHECK(d == 0 && r == 1 && bdat_section(f, "none") == -1, "the sections (%d, %d)", d, r);
	char s[32];
	CHECK(bdat_text(f, d, "code", s, sizeof s) && !strcmp(s, "FRIE"), "a word (%s)", s);
	CHECK(bdat_text(f, d, "name", s, sizeof s) && !strcmp(s, "Some Name"), "a string (%s)", s);
	CHECK(bdat_int(f, d, "scale", -1) == 132, "a key stuck to its =");
	s64 v[4];
	CHECK(bdat_ints(f, d, "announce", v, 4) == 2 && v[0] == 0x2020 && v[1] == 0x2021, "hex values");
	CHECK(bdat_ints(f, d, "neg", v, 4) == 2 && v[0] == -16 && v[1] == -3, "negative values");
	CHECK(bdat_ints(f, d, "code", v, 4) == -1, "a word is not an integer");
	CHECK(bdat_ints(f, d, "missing", v, 4) == -1 && !bdat_has(f, d, "missing") && bdat_int(f, d, "missing", 7) == 7, "an absent key");
	CHECK(bdat_key_line(f, d, "announce") == 5, "a key's line");
	CHECK(bdat_columns(f, r) == 3 && bdat_column(f, r, "sibling") == 2 && bdat_column(f, r, "x") == -1, "the columns");
	CHECK(bdat_rows(f, r) == 2, "two rows");
	CHECK(bdat_row_ints(f, r, 1, v, 4) == 3 && v[0] == 1 && v[1] == -1 && v[2] == 2, "a row with a comment");
	CHECK(bdat_row_line(f, r, 1) == 11, "a row's line (%d)", bdat_row_line(f, r, 1));
	CHECK(bdat_rows(f, bdat_section(f, "empty")) == 0, "an empty table");
	err[0] = 0;
	bdat_fail(f, 11, err, sizeof err, "bad");
	CHECK(!strcmp(err, "t.bdat:11: bad"), "a reader's error (%s)", err);
	bdat_fail(f, 12, err, sizeof err, "later");
	CHECK(!strcmp(err, "t.bdat:11: bad"), "the first error kept");
	CHECK(bdat_count(f, d, "announce") == 2 && bdat_count(f, d, "x") == -1, "a key's value count");
	CHECK(bdat_text_at(f, d, "neg", 1, s, sizeof s) && !strcmp(s, "-3"), "a value at a place (%s)", s);
	CHECK(bdat_keys(f, d) == 5 && bdat_key_name(f, d, 2, s, sizeof s) && !strcmp(s, "announce") && bdat_key_ints(f, d, 2, v, 4) == 2 && v[1] == 0x2021,
		"the keys in order");
	bdat_free(f);
	{   /* repeated sections */
		bdat *const g = parse("[r]\na = 1\n[x]\nb = 2\n[r]\na = 3\n", err);
		int const a = bdat_section_next(g, -1, "r"), b = bdat_section_next(g, a, "r");
		CHECK(a == 0 && b == 2 && bdat_section_next(g, b, "r") == -1 && bdat_int(g, b, "a", 0) == 3, "repeated sections (%d, %d)", a, b);
		bdat_free(g);
	}

	static struct { char const *text, *msg; } const bad[] = {
		{ "code = 1\n", "t.bdat:1: a line before any section" },
		{ "[t: a b]\n1 2 3\n", "t.bdat:2: 3 values for 2 columns" },
		{ "[t: a b]\nk = 1\n", "t.bdat:2: a table's row cannot be a key" },
		{ "[s]\n1 2\n", "t.bdat:2: a key = values line is required" },
		{ "[s]\nname = \"open\n", "t.bdat:2: an unclosed string" },
		{ "[s\n", "t.bdat:1: a section without its ]" },
		{ "[two words]\n", "t.bdat:1: a section's name is one word" },
	};
	for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		bdat *g = parse(bad[i].text, err);
		CHECK(!g && !strcmp(err, bad[i].msg), "error %zu: %s (want %s)", i, err, bad[i].msg);
		bdat_free(g);
	}
	{
		/* bdat_lua.h: the tables a section makes (CONTENT.md "The `.bdat` grammar"), checked by a Lua expression */
		char const *const src =
			"[b]\nscript = stages.x\nn = -0x10\nlist = 1 2 3\none[] = 7\nrows[] = 1 2\nrows[] = 5\n"
			"a.b.c = yes\na.d[] = 1 2\non = true\noff = false\nname = \"two words\"\n"
			"imm = @imm(0x801e20f4,shr=6)\nneg = @imm(0x10,neg)\nwide = @imm(0x20,wide,shr=8)\nnode = @node(0x30)\n"
			"data = @u16(0x40,12,4)\nkeep = @u8(0x50,24,4,3)\nsham = @shamt(0x60)\n"
			"seq = @seq(@imm(0x70),1,-,@imm(0x80))\n"
			"[t: on off]\n1 2\n3 x\n";
		char const *const expect =
			"local t, r = ...\n"
			"return t.script == 'stages.x' and math.type(t.n) == 'integer' and t.n == -16 and #t.list == 3 and t.list[3] == 3 and\n"
			"  #t.one == 1 and t.one[1] == 7 and t.rows[1][2] == 2 and t.rows[2] == 5 and t.a.b.c == 'yes' and t.a.d[1][2] == 2 and\n"
			"  t.on == true and t.off == false and t.name == 'two words' and\n"
			"  t.imm.disc == 'imm' and t.imm.at == 0x801e20f4 and t.imm.shr == 6 and t.neg.neg == true and t.wide.wide == true and\n"
			"  t.wide.shr == 8 and t.node.disc == 'imm' and t.node.shr == 8 and t.node.at == 0x30 and t.data.disc == 'u16' and\n"
			"  t.data.n == 12 and t.data.group == 4 and t.keep.keep == 3 and t.sham.disc == 'shamt' and t.seq.disc == 'seq' and\n"
			"  t.seq.first.at == 0x70 and t.seq.step == 1 and t.seq.n == nil and t.seq.to.at == 0x80 and\n"
			"  #r == 2 and r[1].on == 1 and r[2].off == 'x'\n";
		bdat *g = parse(src, err);
		lua_State *const L = luaL_newstate();
		luaL_requiref(L, "_G", luaopen_base, 1);
		luaL_requiref(L, "math", luaopen_math, 1);
		lua_settop(L, 0);
		CHECK(g && L, "parse the step 3 sample: %s", err);
		if (g && L) {
			CHECK(luaL_loadstring(L, expect) == LUA_OK, "the check compiles");
			CHECK(bdat_push_section(L, g, 0, err, 256), "section b: %s", err);
			CHECK(bdat_push_section(L, g, 1, err, 256), "table t: %s", err);
			CHECK(lua_pcall(L, 2, 1, 0) == LUA_OK && lua_toboolean(L, -1), "the tables' values (%s)", lua_tostring(L, -1));
		}
		bdat_free(g);
		struct { char const *text, *msg; } const badv[] = {
			{ "[b]\nk = @nope(1)\n", "t.bdat:2: an unknown descriptor: @nope(1)" },
			{ "[b]\nk = @imm\n", "t.bdat:2: a descriptor is @kind(...): @imm" },
			{ "[b]\nk = @imm()\n", "t.bdat:2: an address is required: @imm()" },
		};
		for (size_t i = 0; i < sizeof badv / sizeof badv[0]; i++) {
			g = parse(badv[i].text, err);
			err[0] = 0;
			CHECK(g && !bdat_push_section(L, g, 0, err, 256) && !strcmp(err, badv[i].msg), "value error %zu: %s (want %s)", i, err, badv[i].msg);
			bdat_free(g);
		}
		lua_close(L);
	}
	if (failures) {
		printf("FAILURES\n"); return 1;
	}
	printf("OK\n");
	return 0;
}
