/* exe.c — the original's executable image. */
#include "exe.h"

#include <string.h>

#include "region.h"

bool bust_exe_from_bytes(bust_exe *const e, u8 const *const data, size_t const size)
{
	if (!e || !data || size < BUST_EXE_HEADER || memcmp(data, "PS-X EXE", 8) != 0) {
		return false;
	}
	e->data = data;
	e->size = size;
	return true;
}

bool bust_exe_open(bust_exe *const e, bust_assets *assets)
{
	if (!e || !assets) {
		return false;
	}
	size_t sz = 0;
	u8 const *d = bust_exe_file(assets, &sz);
	return d && bust_exe_from_bytes(e, d, sz);
}

u8 const *bust_exe_file(bust_assets *const assets, size_t *const size)
{
	char const *const name = bust_region_exe_name(bust_region_get());
	char alt[32];
	snprintf(alt, sizeof alt, "%s;1", name);
	u8 const *const d = bust_assets_file(assets, name, size);
	return d ? d : bust_assets_file(assets, alt, size);
}

static bool has_raw(bust_exe const *const e, u32 const vaddr, u32 const len)
{
	if (!e || !e->data || vaddr < BUST_EXE_LOAD_ADDR) {
		return false;
	}
	u64 const off = (u64)(vaddr - BUST_EXE_LOAD_ADDR) + BUST_EXE_HEADER;
	return off + len <= e->size;
}

bool bust_exe_has(bust_exe const *const e, u32 vaddr, u32 const len) { return has_raw(e, bust_ra(vaddr), len); }

static u8 const *at(bust_exe const *const e, u32 vaddr, u32 const len)
{
	vaddr = bust_ra(vaddr);
	if (!has_raw(e, vaddr, len)) {
		return NULL;
	}
	return e->data + (vaddr - BUST_EXE_LOAD_ADDR) + BUST_EXE_HEADER;
}

u8 const *bust_exe_bytes(bust_exe const *const e, u32 const vaddr, u32 const len) { return at(e, vaddr, len); }

u8 bust_exe_u8(bust_exe const *const e, u32 const vaddr)
{
	u8 const *const p = at(e, vaddr, 1);
	return p ? p[0] : 0;
}

s8 bust_exe_s8(bust_exe const *const e, u32 const vaddr) { return (s8)bust_exe_u8(e, vaddr); }

u16 bust_exe_u16(bust_exe const *const e, u32 const vaddr)
{
	u8 const *const p = at(e, vaddr, 2);
	return p ? rd16(p) : 0;
}

s16 bust_exe_s16(bust_exe const *const e, u32 const vaddr) { return (s16)bust_exe_u16(e, vaddr); }

u32 bust_exe_u32(bust_exe const *const e, u32 const vaddr)
{
	u8 const *const p = at(e, vaddr, 4);
	return p ? rd32(p) : 0;
}

u32 bust_exe_ptr(bust_exe const *const e, u32 const vaddr)
{
	return bust_ra_pal(bust_exe_u32(e, vaddr));
}

void bust_exe_string(bust_exe const *const e, u32 const vaddr, char *const out, size_t const n)
{
	size_t i = 0;
	for (; i + 1 < n && bust_exe_has(e, vaddr + (u32)i, 1); i++) {
		char const c = (char)bust_exe_u8(e, vaddr + (u32)i);
		if (!c) {
			break;
		}
		out[i] = c;
	}
	out[i] = 0;
}
