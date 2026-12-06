/* jpeg.h — JPEG reading (baseline and progressive Huffman, 8-bit; .claude/docs/engine/CONTENT.md "glTF dancers").
 *
 * The engine's own decoder (no third-party code): baseline (SOF0, SOF1) and progressive (SOF2) frames with spectral
 * selection and successive approximation, restart intervals, one component (grayscale) or three (YCbCr, JFIF), any
 * sampling factors 1..4 (chroma drawn nearest, not smoothed). Not read: arithmetic coding, lossless and hierarchical
 * frames, 12-bit samples, four components (CMYK).
 */
#ifndef BUST_PACK_JPEG_H
#define BUST_PACK_JPEG_H

#include "png.h"

/* Decodes a JPEG into an image of 1 (grayscale) or 3 (RGB) channels. False on anything it does not read and on
 * corruption. */
bool bust_jpeg_decode(u8 const *data, size_t n, bust_image *out);

/* A PNG or a JPEG, told by its signature. */
bool bust_image_decode(u8 const *data, size_t n, bust_image *out);

#endif
