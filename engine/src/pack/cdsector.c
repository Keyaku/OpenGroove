/* cdsector.c — RAW Mode 2 sectors without their derivable bytes (cdsector.h). */
#include "cdsector.h"

#include <string.h>

enum {
	CDS_RAW = 0x01,      /* the sector as it is: not Mode 2, or another sync */
	CDS_HEADER = 0x02,   /* its header is stored (not the one before's plus one) */
	CDS_COPY = 0x04,     /* the subheader's copy is stored (it differs) */
	CDS_FORM2 = 0x08,
	CDS_TAIL = 0x10,     /* the bytes after the data are stored (not the sums) */
	CDS_NO_EDC = 0x20,   /* Form 2 with a zero EDC (the standard allows it) */
	CDS_VIDEO = 0x40,    /* Form 1: the data after its first 32 bytes is not here (BUST_CDS_VIDEO bytes) */
	CDS_GROUPS = 0x40,   /* Form 2 sound: each sound group's header stored once (XA_STORED bytes of data, not 2324) */
	CDS_CODED = 0x80,    /* Form 2 sound: the groups' live parameters and sound are not here (BUST_CDS_SOUND bytes) */
};

/* An XA sound sector's data: 18 sound groups of 128 bytes, then 20 bytes. A group opens with 16 header bytes that are
 * 8 written twice (4, their copy, 4, their copy), then 112 of sound. */
enum {
	XA_GROUPS = 18,
	XA_STORED = XA_GROUPS * 120 + 20,
};

static bool groups_copied(u8 const *data)
{
	for (int g = 0; g < XA_GROUPS; g++) {
		u8 const *const h = data + g * 128;
		if (memcmp(h, h + 4, 4) || memcmp(h + 8, h + 12, 4)) {
			return false;
		}
	}
	return true;
}

static void groups_pack(u8 const *data, u8 *out)
{
	for (int g = 0; g < XA_GROUPS; g++, data += 128, out += 120) {
		memcpy(out, data, 4);
		memcpy(out + 4, data + 8, 4);
		memcpy(out + 8, data + 16, 112);
	}
	memcpy(out, data, 20);
}

static void groups_unpack(u8 const *in, u8 *data)
{
	for (int g = 0; g < XA_GROUPS; g++, data += 128, in += 120) {
		memcpy(data, in, 4);
		memcpy(data + 4, in, 4);
		memcpy(data + 8, in + 4, 4);
		memcpy(data + 12, in + 4, 4);
		memcpy(data + 16, in + 8, 112);
	}
	memcpy(data, in, 20);
}

/* A sector's sound as it is kept apart (cdsector.h BUST_CDS_SOUND): each group's bytes 4..11, then its 112 of sound. */
static void sound_take(u8 const *data, u8 *sound)
{
	for (int g = 0; g < XA_GROUPS; g++, data += 128, sound += 120) {
		memcpy(sound, data + 4, 8);
		memcpy(sound + 8, data + 16, 112);
	}
}

static void sound_give(u8 const *sound, u8 *data)
{
	for (int g = 0; g < XA_GROUPS; g++, data += 128, sound += 120) {
		memcpy(data + 4, sound, 8);
		memcpy(data + 16, sound + 8, 112);
	}
}

/* What is left of a sound sector's data with its sound apart: each group's bytes 0..3 and 12..15 where they are not the
 * copies (144 bytes), then the 20 bytes after the groups. */
static size_t rest_pack(u8 const *const data, bool const copies, u8 *const out)
{
	u8 *o = out;
	if (!copies) {
		for (int g = 0; g < XA_GROUPS; g++, o += 8) {
			memcpy(o, data + g * 128, 4);
			memcpy(o + 4, data + g * 128 + 12, 4);
		}
	}
	memcpy(o, data + XA_GROUPS * 128, 20);
	return (size_t)(o - out) + 20;
}

static void rest_unpack(u8 const *in, bool const copies, u8 *const data)
{
	for (int g = 0; g < XA_GROUPS; g++) {
		u8 *const h = data + g * 128;
		if (copies) {
			memcpy(h, h + 4, 4); memcpy(h + 12, h + 8, 4);
		} else {
			memcpy(h, in, 4); memcpy(h + 12, in + 4, 4); in += 8;
		}
	}
	memcpy(data + XA_GROUPS * 128, in, 20);
}

static u8 const sync_bytes[12] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };

static u8 ecc_f[256], ecc_b[256];
static u32 edc_tab[256];
static bool tabs_made;

static void tabs_make(void)
{
	if (tabs_made) {
		return;
	}
	for (u32 i = 0; i < 256; i++) {
		u32 const j = (i << 1) ^ (i & 0x80 ? 0x11d : 0);
		ecc_f[i] = (u8)j;
		ecc_b[i ^ j] = (u8)i;
		u32 edc = i;
		for (int k = 0; k < 8; k++) {
			edc = (edc >> 1) ^ (edc & 1 ? 0xd8018001u : 0);
		}
		edc_tab[i] = edc;
	}
	tabs_made = true;
}

static u32 edc_of(u8 const *p, size_t n)
{
	u32 edc = 0;
	while (n--) {
		edc = (edc >> 8) ^ edc_tab[(edc ^ *p++) & 0xff];
	}
	return edc;
}

/* One of the two Reed-Solomon parities over the 2064 bytes from the header on (`src`), into dest. */
static void ecc_parity(u8 const *const src, u32 const major_count, u32 const minor_count, u32 const major_mult, u32 const minor_inc, u8 *const dest)
{
	u32 const size = major_count * minor_count;
	for (u32 major = 0; major < major_count; major++) {
		u32 index = (major >> 1) * major_mult + (major & 1);
		u8 a = 0, b = 0;
		for (u32 minor = 0; minor < minor_count; minor++) {
			u8 const t = src[index];
			index += minor_inc;
			if (index >= size) {
				index -= size;
			}
			a ^= t;
			b ^= t;
			a = ecc_f[a];
		}
		a = ecc_b[ecc_f[a] ^ b];
		dest[major] = a;
		dest[major + major_count] = a ^ b;
	}
}

/* A Form 1 sector's EDC and ECC from its bytes before them (Mode 2: the ECC takes the header as zeros). */
static void form1_sums(u8 *const sec)
{
	wr32(sec + 0x818, edc_of(sec + 0x10, 0x808));
	u8 head[4];
	memcpy(head, sec + 12, 4);
	memset(sec + 12, 0, 4);
	ecc_parity(sec + 12, 86, 24, 2, 86, sec + 0x81c);
	ecc_parity(sec + 12, 52, 43, 86, 88, sec + 0x8c8);
	memcpy(sec + 12, head, 4);
}

static u8 bcd_inc(u8 const v, u8 const limit, bool *const carry)
{
	u8 lo = (u8)((v & 15) + 1), hi = (u8)(v >> 4);
	if (lo == 10) {
		lo = 0; hi++;
	}
	u8 const r = (u8)(hi << 4 | lo);
	*carry = r == limit;
	return *carry ? 0 : r;
}

/* The header after `h`: the next frame of its minute, second, frame (BCD, 75 frames a second), the same mode. */
static void header_next(u8 const h[4], u8 out[4])
{
	bool carry;
	out[0] = h[0]; out[1] = h[1]; out[3] = h[3];
	out[2] = bcd_inc(h[2], 0x75, &carry);
	if (carry) {
		out[1] = bcd_inc(h[1], 0x60, &carry);
		if (carry) {
			out[0] = bcd_inc(h[0], 0xa0, &carry);
		}
	}
}

u8 *bust_cds_pack(u8 const *const raw, u32 const sectors, size_t *const size) { return bust_cds_pack_apart(raw, sectors, size, NULL, NULL, NULL, NULL); }

u8 *bust_cds_pack_sound(u8 const *const raw, u32 const sectors, size_t *const size, u8 *const sound, u8 *const stereo, u32 *const sound_sectors)
{
	return bust_cds_pack_apart(raw, sectors, size, sound, stereo, sound_sectors, NULL);
}

bool bust_cds_form1(u8 const *s) { return !memcmp(s, sync_bytes, 12) && s[15] == 2 && !(s[18] & 0x20); }

u8 *bust_cds_pack_apart(u8 const *raw, u32 sectors, size_t *size, u8 *sound, u8 *stereo, u32 *sound_sectors, u8 const *video)
{
	tabs_make();
	u32 coded = 0;
	/* the fields and the data are at most the sectors themselves */
	u8 *const out = bust_alloc(8 + (size_t)sectors * (1 + BUST_CD_SECTOR));
	u8 *const data = bust_alloc((size_t)sectors * BUST_CD_SECTOR + 1);
	if (!out || !data) {
		bust_free(out); bust_free(data); return NULL;
	}
	memcpy(out, "CDS1", 4);
	wr32(out + 4, sectors);
	u8 *const flags = out + 8, *f = flags + sectors, *d = data;
	u8 expect[4] = { 0, 0, 0, 0 };
	bool have = false;
	u8 work[BUST_CD_SECTOR];
	for (u32 i = 0; i < sectors; i++) {
		u8 const *s = raw + (size_t)i * BUST_CD_SECTOR;
		u8 fl = 0;
		if (memcmp(s, sync_bytes, 12) || s[15] != 2) {
			flags[i] = CDS_RAW;
			memcpy(d, s, BUST_CD_SECTOR);
			d += BUST_CD_SECTOR;
			have = false;
			continue;
		}
		if (!have || memcmp(s + 12, expect, 4)) {
			fl |= CDS_HEADER; memcpy(f, s + 12, 4); f += 4;
		}
		header_next(s + 12, expect);
		have = true;
		memcpy(f, s + 16, 4); f += 4;
		if (memcmp(s + 16, s + 20, 4)) {
			fl |= CDS_COPY; memcpy(f, s + 20, 4); f += 4;
		}
		if (s[18] & 0x20) {
			fl |= CDS_FORM2;
			if (sound && (s[18] & 0x04) && !(s[19] & 0x10)) {   /* four-bit sound: kept apart */
				fl |= CDS_CODED;
				if (groups_copied(s + 24)) {
					fl |= CDS_GROUPS;
				}
				sound_take(s + 24, sound + (size_t)coded * BUST_CDS_SOUND);
				stereo[coded++] = s[19] & 1;
				d += rest_pack(s + 24, (fl & CDS_GROUPS) != 0, d);
			} else if ((s[18] & 0x04) && groups_copied(s + 24)) {
				fl |= CDS_GROUPS; groups_pack(s + 24, d); d += XA_STORED;
			} else {
				memcpy(d, s + 24, 2324); d += 2324;
			}
			u32 const edc = rd32(s + 0x92c);
			if (edc == 0) {
				fl |= CDS_NO_EDC;
			} else if (edc != edc_of(s + 0x10, 0x91c)) {
				fl |= CDS_TAIL; memcpy(d, s + 0x92c, 4); d += 4;
			}
		} else {
			if (video && video[i]) {
				fl |= CDS_VIDEO; memcpy(d, s + 24, 32); d += 32;
			} else {
				memcpy(d, s + 24, 2048); d += 2048;
			}
			memcpy(work, s, 0x818);
			form1_sums(work);
			if (memcmp(work + 0x818, s + 0x818, 280)) {
				fl |= CDS_TAIL; memcpy(d, s + 0x818, 280); d += 280;
			}
		}
		flags[i] = fl;
	}
	memcpy(f, data, (size_t)(d - data));
	*size = (size_t)(f - out) + (size_t)(d - data);
	bust_free(data);
	if (sound_sectors) {
		*sound_sectors = coded;
	}
	return out;
}

bool bust_cds_is(u8 const *const cds, size_t const size) { return cds && size >= 8 && !memcmp(cds, "CDS1", 4); }

u32 bust_cds_sectors(u8 const *const cds, size_t const cds_size)
{
	if (!bust_cds_is(cds, cds_size)) {
		return 0;
	}
	u32 const sectors = rd32(cds + 4);
	return (size_t)sectors > cds_size - 8 ? 0 : sectors;
}

/* A sector's lengths in the form, by its flags: its fields, its data. */
static size_t fields_of(u8 const fl) { return fl & CDS_RAW ? 0 : 4 + (fl & CDS_HEADER ? 4u : 0) + (fl & CDS_COPY ? 4u : 0); }

static size_t data_of(u8 const fl)
{
	if (fl & CDS_RAW) {
		return BUST_CD_SECTOR;
	}
	if (!(fl & CDS_FORM2)) {
		return (fl & CDS_VIDEO ? 32u : 2048u) + (fl & CDS_TAIL ? 280u : 0);
	}
	return (fl & CDS_CODED ? (fl & CDS_GROUPS ? 20u : 164u) : fl & CDS_GROUPS ? XA_STORED : 2324u) + (fl & CDS_TAIL ? 4u : 0);
}

bool bust_cds_read_begin(bust_cds_reader *const r, u8 const *const cds, size_t const cds_size, bool const sums)
{
	memset(r, 0, sizeof *r);
	if (!bust_cds_is(cds, cds_size)) {
		return false;
	}
	tabs_make();
	u32 const sectors = rd32(cds + 4);
	if ((size_t)sectors > cds_size - 8) {
		return false;
	}
	u8 const *const flags = cds + 8, *const end = cds + cds_size;
	/* the fields' length, from the flags: the data follows them */
	size_t fields = 0, need = 0;
	for (u32 i = 0; i < sectors; i++) {
		fields += fields_of(flags[i]);
		need += data_of(flags[i]);
	}
	u8 const *f = flags + sectors;
	if ((size_t)(end - f) < fields || (size_t)(end - f) - fields != need) {
		return false;
	}
	r->flags = flags;
	r->f = f;
	r->d = f + fields;
	r->sectors = sectors;
	r->sums = sums;
	return true;
}

int bust_cds_read_sound(bust_cds_reader const *const r)
{
	if (r->at >= r->sectors || !(r->flags[r->at] & CDS_CODED)) {
		return 0;
	}
	/* the coding byte: the subheader's fourth, after the header where that is stored */
	return r->f[(r->flags[r->at] & CDS_HEADER ? 4 : 0) + 3] & 1 ? 2 : 1;
}

u8 const *bust_cds_read_video(bust_cds_reader const *const r)
{
	if (r->at >= r->sectors) {
		return NULL;
	}
	u8 const fl = r->flags[r->at];
	return (fl & (CDS_RAW | CDS_FORM2 | CDS_VIDEO)) == CDS_VIDEO ? r->d : NULL;
}

bool bust_cds_read_sector(bust_cds_reader *const r, u8 const *const apart, u8 *const s)
{
	if (r->at >= r->sectors) {
		return false;
	}
	u8 const fl = r->flags[r->at];
	u8 const *const sound = apart;
	if (!(fl & CDS_RAW) && (fl & (fl & CDS_FORM2 ? CDS_CODED : CDS_VIDEO)) && !apart) {
		return false;
	}
	r->at++;
	u8 const *f = r->f, *d = r->d;
	r->f += fields_of(fl);
	r->d += data_of(fl);
	if (fl & CDS_RAW) {
		memcpy(s, d, BUST_CD_SECTOR); return true;
	}
	memset(s, 0, BUST_CD_SECTOR);
	memcpy(s, sync_bytes, 12);
	if (fl & CDS_HEADER) {
		memcpy(s + 12, f, 4); f += 4;
	} else {
		memcpy(s + 12, r->expect, 4);
	}
	header_next(s + 12, r->expect);
	memcpy(s + 16, f, 4); f += 4;
	if (fl & CDS_COPY) {
		memcpy(s + 20, f, 4);
	} else {
		memcpy(s + 20, s + 16, 4);
	}
	if (fl & CDS_FORM2) {
		if (fl & CDS_CODED) {
			sound_give(sound, s + 24);
			rest_unpack(d, (fl & CDS_GROUPS) != 0, s + 24);
			d += fl & CDS_GROUPS ? 20 : 164;
		} else if (fl & CDS_GROUPS) {
			groups_unpack(d, s + 24); d += XA_STORED;
		} else {
			memcpy(s + 24, d, 2324); d += 2324;
		}
		if (fl & CDS_TAIL) {
			memcpy(s + 0x92c, d, 4);
		} else if (!(fl & CDS_NO_EDC) && r->sums) {
			wr32(s + 0x92c, edc_of(s + 0x10, 0x91c));
		}
	} else {
		if (fl & CDS_VIDEO) {
			memcpy(s + 24, d, 32); memcpy(s + 56, apart, BUST_CDS_VIDEO); d += 32;
		} else {
			memcpy(s + 24, d, 2048); d += 2048;
		}
		if (fl & CDS_TAIL) {
			memcpy(s + 0x818, d, 280);
		} else if (r->sums) {
			form1_sums(s);
		}
	}
	return true;
}

bool bust_cds_unpack_into(u8 const *const cds, size_t const cds_size, bool const sums, u8 *const out, size_t const cap)
{
	bust_cds_reader r;
	if (!bust_cds_read_begin(&r, cds, cds_size, sums) || (size_t)r.sectors * BUST_CD_SECTOR > cap) {
		return false;
	}
	for (u32 i = 0; i < r.sectors; i++) {
		if (!bust_cds_read_sector(&r, NULL, out + (size_t)i * BUST_CD_SECTOR)) {
			return false;
		}
	}
	return true;
}

u8 *bust_cds_unpack(u8 const *const cds, size_t const cds_size, bool const sums, size_t *const size)
{
	u32 const sectors = bust_cds_sectors(cds, cds_size);
	if (!bust_cds_is(cds, cds_size) || (!sectors && rd32(cds + 4))) {
		return NULL;
	}
	size_t const n = (size_t)sectors * BUST_CD_SECTOR;
	u8 *const out = bust_alloc(n ? n : 1);
	if (!out) {
		return NULL;
	}
	if (!bust_cds_unpack_into(cds, cds_size, sums, out, n)) {
		bust_free(out); return NULL;
	}
	*size = n;
	return out;
}
