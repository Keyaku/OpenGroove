#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../pack/flac.h"

/* The cue table of the bank whose header is sub `head` (the layout of
 * sfx_bank_load_index, 0x80034e08: n banks, then three tables of n subs - VAB
 * headers, VAB bodies, cue tables). Record i belongs to VAB program i; its
 * `extra & 0x3fff` is the default pitch (note * 128 + fine) and its params'
 * bits 6..12 the default volume. The clip is the VAG of the program's tone
 * whose key range holds the note (VagAtr: +4 centre note, +6 min, +7 max,
 * +22 VAG index). */
static void sound_bank_cues(bust_sound_bank *const out, sedt_archive const *sedt, u32 const head, u32 const body,
	vab_header const *const h, u32 const hoff, int const first)
{
	u32 const n = sedt->count / 3;
	if (n == 0 || head >= n || body != n + head) {
		return;
	}
	sedt_sub const *const cs = &sedt->subs[2 * n + head];
	if (cs->size < 4) {
		return;
	}
	u8 const *const ct = sedt->data + cs->off;
	u32 const count = rd32(ct);
	if (4 + (size_t)count * 8 > cs->size) {
		return;
	}
	out->cues = bust_realloc(out->cues, (size_t)(out->cue_count + (int)count) * sizeof(bust_sound_cue));
	if (!out->cues) {
		out->cue_count = 0; return;
	}
	for (u32 i = 0; i < count; i++) {
		u8 const *const rec = ct + 4 + 8 * i;
		u32 const params = rd16(rec + 2), extra = rd32(rec + 4);
		u32 const note = (extra & 0x3fff) >> 7, fine = extra & 0x7f;
		bust_sound_cue *const c = &out->cues[out->cue_count++];
		c->cue = rd16(rec);
		c->sound = -1;
		c->rate = 0;
		c->volume = (int)((params >> 6) & 0x7f);
		c->bank = (int)head;
		c->gain = BUST_SOUND_GAIN_FULL;
		c->pan_tone = c->pan_prog = 64;
		if (i >= h->nprog) {
			continue;
		}
		/* the volumes libsnd multiplies into a key-on (0x80043230: VabHdr +0x18 master, ProgAtr +1 mvol / +4 mpan,
		 * VagAtr +2 vol / +3 pan), read below with the tone */
		u8 const *const vh = hoff + 0x20 + 16 * (size_t)i + 5 <= sedt->size ? sedt->data + hoff : NULL;
		int const master = vh ? vh[0x18] : 127, pvol = vh ? vh[0x20 + 16 * i + 1] : 127;
		if (vh) {
			c->pan_prog = vh[0x20 + 16 * i + 4];
		}
		for (u32 t = 0; t < 16; t++) {
			u32 const a = h->tone_base + 32 * (i * 16 + t);
			if (a + 32 > sedt->size) {
				break;
			}
			u8 const *const tone = sedt->data + a;
			s16 vag = (s16)rd16(tone + 22);
			if (vag < 1 || (u32)vag > h->nvag) {
				continue;
			}
			if (note < tone[6] || note > tone[7]) {
				continue;
			}
			c->sound = first + vag - 1;
			c->gain = master * pvol * tone[2];
			c->pan_tone = tone[3];
			double const rate = 44100.0 * pow(2.0, ((double)note - (double)tone[4]) / 12.0 + (double)fine / (12.0 * 128.0));
			c->rate = (u32)(rate + 0.5);
			break;
		}
	}
}

bool bust_sound_decode_sedt(bust_sound_bank *const out, u8 const *data, size_t const size)
{
	memset(out, 0, sizeof(*out));
	sedt_archive sedt;
	if (!sedt_open(&sedt, data, size)) {
		return false;
	}

	u32 heads[32], bodies[32];
	u32 const np = sedt_pair_vabs(&sedt, heads, bodies, 32);
	for (u32 p = 0; p < np; p++) {
		vab_header h;
		u32 const hoff = sedt.subs[heads[p]].off;
		if (!vab_parse(sedt.data, sedt.size, hoff, &h)) {
			continue;
		}
		u32 boff = sedt.subs[bodies[p]].off;
		u32 const bsize = sedt.subs[bodies[p]].size;

		int const first = out->count;   /* the bank's clips follow the earlier banks' */
		u32 pos = 0;
		for (u32 vag = 1; vag <= h.nvag; vag++) {
			u32 sz = vab_vag_size(sedt.data, sedt.size, &h, vag);
			if (!sz || pos + sz > bsize) {
				break;
			}
			/* the clip stays as its ADPCM blocks (decoded when played): its length and loop are read from the blocks' flags */
			s32 loop = -1;
			u32 got = vag_measure(sedt.data + boff + pos, sz, &loop);
			u32 const rate = vab_vag_rate(vab_center_note(sedt.data, sedt.size, &h, vag));

			out->sounds = bust_realloc(out->sounds,
				(size_t)(out->count + 1) * sizeof(bust_sound));
			bust_sound *s = &out->sounds[out->count++];
			snprintf(s->name, sizeof(s->name), "v%02u", vag);
			s->pcm = NULL;
			s->src = bust_alloc(sz);
			if (!s->src) {
				out->count--; break;
			}
			memcpy(s->src, sedt.data + boff + pos, sz); s->src_size = sz; s->src_kind = BUST_SOUND_VAG;
			s->frames = got;
			s->rate = rate;
			s->loop_start = loop;
			pos += sz;
		}
		sound_bank_cues(out, &sedt, heads[p], bodies[p], &h, hoff, first);
	}
	sedt_close(&sedt);
	return out->count > 0;
}

void bust_sound_bank_free(bust_sound_bank *const b)
{
	if (!b) {
		return;
	}
	for (int i = 0; i < b->count; i++) {
		bust_free(b->sounds[i].pcm); bust_free(b->sounds[i].src);
	}
	bust_free(b->sounds);
	bust_free(b->cues);
	memset(b, 0, sizeof(*b));
}

s16 const *bust_sound_samples(bust_sound const *s, s16 **const owned)
{
	*owned = NULL;
	if (!s) {
		return NULL;
	}
	if (s->pcm || !s->src) {
		return s->pcm;
	}
	s16 *pcm = NULL;
	if (s->src_kind == BUST_SOUND_VAG) {
		pcm = bust_alloc((size_t)(s->src_size * 2 > s->frames ? s->src_size * 2 : s->frames) * sizeof(s16));
		s32 loop = -1;
		if (pcm && vag_decode_loop(s->src, s->src_size, pcm, s->src_size * 2, &loop) < s->frames) {
			bust_free(pcm); pcm = NULL;
		}
	} else if (s->src_kind == BUST_SOUND_FLAC) {
		bust_flac_audio fa;
		if (bust_flac_decode(s->src, s->src_size, &fa)) {
			if (fa.channels == 1 && fa.frames >= s->frames) {
				pcm = fa.pcm;
			} else {
				bust_free(fa.pcm);
			}
		}
	}
	*owned = pcm;
	return pcm;
}
