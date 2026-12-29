/* mdec.h — the PlayStation's motion decoder (MDEC), for the STR movies.
 *
 * A frame is a bitstream of 16x16 macroblocks, each six 8x8 blocks (Cr, Cb and
 * four Y), stored column by column. Each block is a 10-bit DC value followed
 * by variable-length (run, level) AC codes (the MPEG-1 intra table, which the
 * console's games use almost without exception) and an end-of-block code; the
 * quantisation scale is the frame's. The decode is the hardware's integer
 * arithmetic:
 *
 *   dequantise   DC: dc * quant[0];  AC: (level * quant[k] * qscale + 4) >> 3
 *   IDCT         two passes of a fixed cosine matrix, 64-bit sums, each result
 *                rounded from 32 fractional bits, clamped to -128..127 (summed
 *                from the coefficients that are not zero: the same sums)
 *   colour       Y + 128 plus the chroma terms in 16-bit fixed point:
 *                1.402 Cr; -0.3437 Cb - 0.7143 Cr; 1.772 Cb (chroma doubled
 *                in both directions, no filtering)
 *
 * Only the version 2 bitstream is decoded: every movie on the disc is version
 * 2 (checked). Version 3 differs in the DC coding.
 *
 * The bitstream is read as 16-bit little-endian words, bits taken from the top
 * of each word. See ../../../.claude/docs/formats/Str.md.
 */
#ifndef BUST_FORMAT_MDEC_H
#define BUST_FORMAT_MDEC_H

#include "../util/bust_a_groove.h"

typedef enum {
	BUST_MDEC_OK = 0,
	BUST_MDEC_BAD_HEADER,      /* the 8-byte bitstream header is not 0x3800 / version 2 */
	BUST_MDEC_BAD_CODE,        /* a variable-length code that is not in the table */
	BUST_MDEC_BAD_RUN,         /* a run past the 64th coefficient */
	BUST_MDEC_TRUNCATED        /* the stream ended before the last macroblock */
} bust_mdec_status;

/* Decodes one frame. `data` is the frame's bitstream as the STR chunks carry
 * it (the 8-byte header, then the codes); `width` and `height` are the
 * picture's, and `out` receives width * height 0xAARRGGBB pixels. On an error
 * the macroblocks decoded so far are in `out` and the rest are black. */
bust_mdec_status bust_mdec_decode(u8 const *data, size_t size, int width, int height,
	u32 *out);
/* The same picture as width * height * 4 bytes, R, G, B and 255: a direct texture's plane (format/texture.h). */
bust_mdec_status bust_mdec_decode_rgba(u8 const *data, size_t size, int width, int height, u8 *rgba);

/* The AC codes' table, for a coder of the bitstream (pack/mdcodec.h). The code the next 16 bits of a stream open
 * with: its length without the sign bit that follows it (0: none of the table's; the end of block `10` and the escape
 * `000001` are not in it), its run and its level (1 or more). And the code of a run and a level: its length and bits,
 * 0 where the table has none (the escape's case). */
int bust_mdec_ac_read(u32 next16, int *run, int *level);
int bust_mdec_ac_code(int run, int level, u32 *code);

/* The status as a short name. */
char const *bust_mdec_status_name(bust_mdec_status s);

#endif
